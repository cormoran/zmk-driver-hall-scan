// SPDX-License-Identifier: MIT
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/kscan.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/frame.h>

extern size_t hall_test_used(void);
static int frame;
static int64_t started;
static int sample(const struct device *dev, uint16_t *values) {
    if (!started)
        started = k_uptime_get();
    if (k_uptime_get() - started < 550) {
        values[0] = 1000;
        values[1] = 3000;
        return 0;
    }
    static const uint16_t input[][2] = {
        {1240, 2600}, // 24%, 40% (overridden)
        {1250, 2200}, // 25%, 80%
        {1750, 2220}, // 75%, 78% (hysteresis)
        {1730, 4095}, // 73%, clipped
        {1720, 3000}, // primary held
        {1220, 3000}, // release primary
        {2000, 3000}, // full travel
    };
    if (frame == ARRAY_SIZE(input)) {
        return -EIO;
    }
    memcpy(values, input[frame++], sizeof(input[0]));
    return 0;
}

static const struct hall_backend_api api = {.scan = sample, .count = 2};
DEVICE_DT_DEFINE(DT_NODELABEL(fake_hall), NULL, NULL, NULL, NULL, POST_KERNEL, 80, &api);

static void record(const struct device *dev, uint32_t row, uint32_t col, bool pressed) {
    printk("Hall event %d %u %u %d\n", frame, row, col, pressed);
}

static int exercise(void) {
    const struct device *dev = DEVICE_DT_GET(DT_NODELABEL(test_hall));
    const struct device *alt = DEVICE_DT_GET(DT_NODELABEL(alternate));
    if (kscan_enable_callback(dev) != -EINVAL || !device_is_ready(alt) ||
        kscan_config(alt, record) || kscan_enable_callback(alt) || kscan_config(dev, record) ||
        kscan_enable_callback(dev) != -EBUSY || kscan_disable_callback(alt)) {
        printk("Hall event layout switch failed\n");
        return -EINVAL;
    }
    if (!device_is_ready(dev) || hall_level(1000, 1000, 1063, 64) != HALL_FAULT ||
        hall_level(1000, 1000, 1064, 64) != 0 || hall_level(0, 1000, 2000, 64) != HALL_FAULT ||
        hall_level(2001, 1000, 2000, 64) != 100 || hall_level(3001, 3000, 2000, 64) != 0 ||
        hall_test_used() != 0 || hall_set(1, (struct hall_setting){.primary = 3}) ||
        hall_test_used() != 2 || hall_read(1).primary != 3 ||
        hall_set(1, (struct hall_setting){0}) || hall_read(1).primary || hall_test_used() != 0 ||
        hall_get(1).primary != 25 || hall_set(2, (struct hall_setting){.primary = 40}) ||
        hall_set(0, (struct hall_setting){.primary = 2}) != -EINVAL ||
        hall_set(81, (struct hall_setting){.primary = 5}) != -EINVAL || kscan_config(dev, record) ||
        kscan_enable_callback(dev)) {
        printk("Hall event test failed\n");
    }
    return 0;
}
SYS_INIT(exercise, APPLICATION, 95);
