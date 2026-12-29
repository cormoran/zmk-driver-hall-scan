// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_sleep_chain

#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
#include "sleep_chain_frame.h"

// Example layouts reserve key positions >=128 for the left side.
// The BLE peripheral position bitmap only contains 16 bytes.
#if DT_NODE_EXISTS(DT_NODELABEL(hall_requires_central)) && IS_ENABLED(CONFIG_ZMK_SPLIT) &&         \
    IS_ENABLED(CONFIG_ZMK_SPLIT_BLE)
BUILD_ASSERT(IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL),
             "This transform requires the left half as BLE central");
#endif

struct chain_io {
    struct gpio_dt_spec enable, data, clock, route;
    struct adc_dt_spec adc[2];
    struct chain_frame frame;
};

static int chain_enable(const struct chain_io *io, bool enabled) {
    return gpio_pin_set_dt(&io->enable, enabled);
}

static int chain_data(const struct chain_io *io, bool value) {
    return gpio_pin_set_dt(&io->data, value);
}

static int chain_clock(const struct chain_io *io, bool value) {
    return gpio_pin_set_dt(&io->clock, value);
}

static void chain_delay(unsigned us) { k_busy_wait(us); }

static int chain_adc(const struct chain_io *io, unsigned bus, uint16_t *sample) {
    const struct adc_dt_spec *spec = &io->adc[bus];
    struct adc_sequence sequence = {
        .buffer = sample,
        .buffer_size = sizeof(*sample),
    };
    int rc = adc_sequence_init_dt(spec, &sequence);
    return rc ? rc : adc_read_dt(spec, &sequence);
}

static int scan(const struct device *dev, uint16_t *samples) {
    const struct chain_io *io = dev->config;
    return chain_read(io, &io->frame, samples);
}

static int chain_init(const struct device *dev) {
    const struct chain_io *io = dev->config;
    const struct gpio_dt_spec *pins[] = {&io->enable, &io->data, &io->clock, &io->route};
    for (size_t i = 0; i < ARRAY_SIZE(pins); i++) {
        if (!pins[i]->port) {
            continue;
        }
        if (!gpio_is_ready_dt(pins[i])) {
            return -ENODEV;
        }
        int rc = gpio_pin_configure_dt(pins[i], pins[i] == &io->route ? GPIO_OUTPUT_ACTIVE
                                                                      : GPIO_OUTPUT_INACTIVE);
        if (rc) {
            return rc;
        }
    }
    for (size_t i = 0; i < ARRAY_SIZE(io->adc); i++) {
        const struct adc_dt_spec *spec = &io->adc[i];
        if (!adc_is_ready_dt(spec)) {
            return -ENODEV;
        }
        if (spec->resolution != 12 || spec->channel_cfg.differential) {
            return -EINVAL;
        }
        int rc = adc_channel_setup_dt(spec);
        if (rc) {
            return rc;
        }
    }
    return 0;
}

#define CHAIN_DEFINE(n)                                                                            \
    BUILD_ASSERT(DT_INST_PROP(n, chain_bits) > 0 && DT_INST_PROP(n, chain_bits) <= 32);            \
    BUILD_ASSERT(DT_INST_PROP(n, slot_mask) &&                                                     \
                 DT_INST_PROP(n, slot_mask) < BIT64(DT_INST_PROP(n, chain_bits)));                 \
    BUILD_ASSERT((DT_INST_PROP(n, second_mask) & ~DT_INST_PROP(n, slot_mask)) == 0);               \
    BUILD_ASSERT(DT_INST_GPIO_FLAGS(n, enable_gpios) == GPIO_ACTIVE_LOW);                          \
    BUILD_ASSERT(DT_INST_GPIO_FLAGS(n, data_gpios) == GPIO_ACTIVE_HIGH);                           \
    BUILD_ASSERT(DT_INST_GPIO_FLAGS(n, clock_gpios) == GPIO_ACTIVE_HIGH);                          \
    static const struct chain_io chain_##n = {                                                     \
        .enable = GPIO_DT_SPEC_INST_GET(n, enable_gpios),                                          \
        .data = GPIO_DT_SPEC_INST_GET(n, data_gpios),                                              \
        .clock = GPIO_DT_SPEC_INST_GET(n, clock_gpios),                                            \
        .route = GPIO_DT_SPEC_INST_GET_OR(n, adc_route_gpios, {0}),                                \
        .adc = {ADC_DT_SPEC_INST_GET_BY_IDX(n, 0), ADC_DT_SPEC_INST_GET_BY_IDX(n, 1)},             \
        .frame =                                                                                   \
            {                                                                                      \
                .slots = DT_INST_PROP(n, slot_mask),                                               \
                .second = DT_INST_PROP(n, second_mask),                                            \
                .bits = DT_INST_PROP(n, chain_bits),                                               \
                .settle_us = DT_INST_PROP(n, settle_us),                                           \
                .release_us = DT_INST_PROP(n, release_us),                                         \
            },                                                                                     \
    };                                                                                             \
    static const struct hall_backend_api api_##n = {                                               \
        .scan = scan,                                                                              \
        .count = __builtin_popcount(DT_INST_PROP(n, slot_mask)) +                                  \
                 __builtin_popcount(DT_INST_PROP(n, second_mask)),                                 \
    };                                                                                             \
    DEVICE_DT_INST_DEFINE(n, chain_init, NULL, NULL, &chain_##n, POST_KERNEL, 80, &api_##n);

DT_INST_FOREACH_STATUS_OKAY(CHAIN_DEFINE)
