// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_hall_kscan
#include <zephyr/drivers/kscan.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/frame.h>

#define SCANNER DT_DRV_INST(0)
#define PROP(name) DT_PROP(SCANNER, name)
static const struct device *const sensor = DEVICE_DT_GET(DT_PHANDLE(SCANNER, sensor));
static const uint32_t released[] = PROP(released);
static const uint32_t bottom[] = PROP(bottom);
#define COUNT ARRAY_SIZE(released)

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1);
BUILD_ASSERT(COUNT == ARRAY_SIZE(bottom) && COUNT > 0 && COUNT <= HALL_KEYS);
BUILD_ASSERT(PROP(min_span) > 0 && PROP(min_span) < 4095 && PROP(poll_ms) > 0);

static uint8_t stages[COUNT];
static kscan_callback_t listener;
static bool enabled;
static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(wake, 0, 1);
static struct k_thread worker;
static K_THREAD_STACK_DEFINE(stack, 1536);

static void emit(uint8_t row, uint8_t col, bool pressed) {
    listener(DEVICE_DT_GET(SCANNER), row, col, pressed);
}

static void run(void *arg, void *unused1, void *unused2) {
    const struct hall_backend_api *api = sensor->api;
    const int first = IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
                          ? HALL_KEYS + 1
                          : 1;
    uint16_t samples[COUNT];
    uint8_t levels[COUNT];
    for (;;) {
        k_sem_take(&wake, K_FOREVER);
        for (;;) {
            k_mutex_lock(&lock, K_FOREVER);
            if (!enabled) {
                k_mutex_unlock(&lock);
                break;
            }
            int rc = api->scan(sensor, samples);
            for (int i = 0; i < COUNT; i++) {
                levels[i] = rc ? HALL_FAULT
                               : hall_level(samples[i], released[i], bottom[i], PROP(min_span));
                hall_step(&stages[i], i, levels[i], hall_get(first + i), emit);
            }
            hall_publish(levels, COUNT);
            k_mutex_unlock(&lock);
            k_msleep(PROP(poll_ms));
        }
    }
}

static int configure(const struct device *dev, kscan_callback_t callback) {
    if (!callback) {
        return -EINVAL;
    }
    k_mutex_lock(&lock, K_FOREVER);
    listener = callback;
    k_mutex_unlock(&lock);
    return 0;
}

static int enable(const struct device *dev) {
    k_mutex_lock(&lock, K_FOREVER);
    enabled = listener != NULL;
    int rc = enabled ? 0 : -EINVAL;
    k_mutex_unlock(&lock);
    if (!rc) {
        k_sem_give(&wake);
    }
    return rc;
}

static int disable(const struct device *dev) {
    /* Wait for the active frame to park the bus before returning. */
    k_mutex_lock(&lock, K_FOREVER);
    enabled = false;
    for (int i = 0; i < COUNT; i++) {
        hall_step(&stages[i], i, HALL_FAULT, (struct hall_pair){0}, emit);
    }
    uint8_t clear[COUNT] = {0};
    hall_publish(clear, COUNT);
    k_mutex_unlock(&lock);
    return 0;
}

static int init(const struct device *dev) {
    if (!device_is_ready(sensor)) {
        return -ENODEV;
    }
    const struct hall_backend_api *api = sensor->api;
    if (api->count != COUNT) {
        return -EINVAL;
    }
    k_thread_create(&worker, stack, K_THREAD_STACK_SIZEOF(stack), run, NULL, NULL, NULL,
                    K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
    return 0;
}

static const struct kscan_driver_api driver = {
    .config = configure,
    .enable_callback = enable,
    .disable_callback = disable,
};
DEVICE_DT_INST_DEFINE(0, init, NULL, NULL, NULL, POST_KERNEL, 90, &driver);
