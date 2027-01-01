// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_hall_multiplexer

#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/core.h>
#include "multiplexer_frame.h"

struct mux_io {
    const struct gpio_dt_spec *pins;
    const struct adc_dt_spec *adc;
    struct mux_frame frame;
};

static int mux_bit(const struct mux_io *io, unsigned bit, bool high) {
    return gpio_pin_set_dt(&io->pins[bit], high);
}

static void mux_delay(unsigned us) {
    if (us)
        k_busy_wait(us);
}

static int mux_adc(const struct mux_io *io, unsigned channel, uint16_t *sample) {
    const struct adc_dt_spec *spec = &io->adc[channel];
    struct adc_sequence sequence = {.buffer = sample, .buffer_size = sizeof(*sample)};
    int rc = adc_sequence_init_dt(spec, &sequence);
    return rc ? rc : adc_read_dt(spec, &sequence);
}

static int scan(const struct device *dev, uint16_t *samples) {
    const struct mux_io *io = dev->config;
    return mux_read(io, &io->frame, samples);
}

static int mux_init(const struct device *dev) {
    const struct mux_io *io = dev->config;
    for (unsigned i = 0; i < io->frame.bits; i++) {
        if (!gpio_is_ready_dt(&io->pins[i]))
            return -ENODEV;
        int rc = gpio_pin_configure_dt(&io->pins[i], GPIO_OUTPUT_INACTIVE);
        if (rc)
            return rc;
    }
    for (unsigned i = 0; i < io->frame.channels; i++) {
        const struct adc_dt_spec *adc = &io->adc[i];
        if (!adc_is_ready_dt(adc))
            return -ENODEV;
        if (adc->resolution != 12 || adc->channel_cfg.differential)
            return -EINVAL;
        int rc = adc_channel_setup_dt(adc);
        if (rc)
            return rc;
    }
    return 0;
}

#define MUX_BITS(n) DT_INST_PROP_LEN(n, address_gpios)
#define MUX_FIRST(node) DT_PROP(node, address_range_min)
#define MUX_LAST(node) DT_PROP(node, address_range_max)
#define MUX_CHECK(node)                                                                            \
    BUILD_ASSERT(DT_PROP_LEN(node, io_channels) == 1);                                             \
    BUILD_ASSERT(MUX_FIRST(node) <= MUX_LAST(node));                                               \
    BUILD_ASSERT(MUX_LAST(node) < BIT(DT_PROP_LEN(DT_PARENT(node), address_gpios)));
#define MUX_KEYS(node) +(MUX_LAST(node) - MUX_FIRST(node) + 1)
#define MUX_COUNT(n) (0 DT_INST_FOREACH_CHILD_STATUS_OKAY(n, MUX_KEYS))
#define MUX_PIN(node, prop, idx) GPIO_DT_SPEC_GET_BY_IDX(node, prop, idx),
#define MUX_ADC(node) ADC_DT_SPEC_GET(node),
#define MUX_RANGE(node) {MUX_FIRST(node), MUX_LAST(node)},
#define MUX_DEFINE(n)                                                                              \
    BUILD_ASSERT(MUX_BITS(n) >= 1 && MUX_BITS(n) <= 8);                                            \
    DT_INST_FOREACH_CHILD_STATUS_OKAY(n, MUX_CHECK)                                                \
    BUILD_ASSERT(MUX_COUNT(n) > 0 && MUX_COUNT(n) <= HALL_KEYS);                                   \
    static const struct mux_io mux_##n = {                                                         \
        .pins =                                                                                    \
            (const struct gpio_dt_spec[]){DT_INST_FOREACH_PROP_ELEM(n, address_gpios, MUX_PIN)},   \
        .adc = (const struct adc_dt_spec[]){DT_INST_FOREACH_CHILD_STATUS_OKAY(n, MUX_ADC)},        \
        .frame =                                                                                   \
            {                                                                                      \
                .ranges =                                                                          \
                    (const struct mux_range[]){DT_INST_FOREACH_CHILD_STATUS_OKAY(n, MUX_RANGE)},   \
                .channels = DT_INST_CHILD_NUM_STATUS_OKAY(n),                                      \
                .bits = MUX_BITS(n),                                                               \
                .settle_us = DT_INST_PROP(n, address_to_read_delay),                               \
            },                                                                                     \
    };                                                                                             \
    static const struct hall_backend_api api_##n = {.scan = scan, .count = MUX_COUNT(n)};          \
    DEVICE_DT_INST_DEFINE(n, mux_init, NULL, NULL, &mux_##n, POST_KERNEL, 80, &api_##n);
DT_INST_FOREACH_STATUS_OKAY(MUX_DEFINE)
