// SPDX-License-Identifier: MIT
#include <string.h>
#include <zephyr/input/input.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <dt-bindings/zmk/hall_move.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/events/position_state_changed.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/kscan.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/frame.h>
#include <cormoran/hall/tuning.h>
#include <cormoran/hall/he.h>
#include <cormoran/hall/diagnostics.h>
#include <cormoran/hall/hall.pb.h>

// In-memory budgets for the generated messages, not their serialized sizes.
BUILD_ASSERT(sizeof(cormoran_hall_Request) <= 96);
BUILD_ASSERT(sizeof(cormoran_hall_Response) <= 28);
BUILD_ASSERT(sizeof(cormoran_hall_Snapshot) <= 148);
BUILD_ASSERT(sizeof(cormoran_hall_Tuning) <= 12);
BUILD_ASSERT(sizeof(((cormoran_hall_Extra *)0)->param1) == sizeof(uint32_t));
BUILD_ASSERT(sizeof(((cormoran_hall_Extra *)0)->param2) == sizeof(uint32_t));

static bool check_edits(void) {
    struct hall_page page = {0};
    struct hall_edit edit = {.key = 1, .count = 2, .token = 17, .size = 2, .endpoints = {62, 187}};
    if (hall_local_edit(&edit) || !hall_read_page(&page) || page.token != 17 ||
        page.records[0].up != 1000 || page.records[0].down != 3000 ||
        page.records[0].stored_down != 187 || !page.records[0].saved || !page.records[1].saved)
        return false;
    edit.layout = 1;
    if (hall_local_edit(&edit) != -EINVAL)
        return false;
    edit.layout = 0;
    edit.endpoints[1] = 62;
    if (hall_local_edit(&edit) != -ERANGE || !hall_read_page(&page) || page.records[0].down != 3000)
        return false;
    edit.endpoints[0] = edit.endpoints[1] = 0;
    return !hall_local_edit(&edit) && hall_read_page(&page) && !page.records[0].saved &&
           page.records[0].down == 2000 && page.records[1].down == 1992 && page.pending_key == 1 &&
           !hall_local_action(START, 2, 0) && hall_read_page(&page) && page.target == 2 &&
           hall_local_edit(&edit) == -EBUSY && !hall_local_action(CANCEL, 0, 0);
}

extern size_t hall_test_used(void);
// Exercise both a normal keymap position and an extra binding through
// the real driver, scanner, work timers and Zephyr input callbacks.
static int fast_count, slow_count, errors, stopped;
static bool moving, half_height;
static int wheel_count;
static void observe(struct input_event *evt, void *unused) {
    if (evt->dev == DEVICE_DT_GET(DT_NODELABEL(test_hall))) {
        if (evt->type != HALL_EV_HE || evt->code > 1 || evt->value < 0 || evt->value > 4000 ||
            !evt->sync)
            errors++;
        if (evt->code == HALL_HE_RC(0, 0) && evt->value == 2000)
            half_height = true;
    } else if (evt->dev == DEVICE_DT_GET(DT_NODELABEL(fast))) {
        if (evt->code == INPUT_REL_WHEEL) {
            if (evt->value != -1 || !evt->sync)
                errors++;
            wheel_count++;
            return;
        }
        fast_count++;
        if (evt->type != INPUT_EV_REL || evt->code != INPUT_REL_X || evt->value != 10 || !evt->sync)
            errors++;
    } else if (evt->dev == DEVICE_DT_GET(DT_NODELABEL(slow))) {
        slow_count++;
        if (evt->type != INPUT_EV_REL || evt->code != INPUT_REL_Y || evt->value != -2 || !evt->sync)
            errors++;
    }
}
INPUT_CALLBACK_DEFINE(NULL, observe, NULL);
static int move(uint32_t pos, uint32_t id, uint32_t dir, bool down) {
    struct zmk_behavior_binding b = {
        .behavior_dev = DEVICE_DT_NAME(DT_NODELABEL(hall_move)), .param1 = id, .param2 = dir};
    struct zmk_behavior_binding_event e = {.position = pos, .timestamp = k_uptime_get()};
    return zmk_behavior_invoke_binding(&b, e, down);
}
static void check_motion(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(motion_test, check_motion);
static void check_motion(struct k_work *work) {
    static int step;
    if (step == 0) {
        if (move(0, 4, HALL_X_POS, true) >= 0 || move(0, 3, 8, true) >= 0 ||
            move(0, 3, HALL_X_POS, true) || move(HALL_EXTRA_POSITION + 1, 9, HALL_Y_NEG, true))
            errors++;
        step++;
        k_work_schedule(&motion_test, K_MSEC(95));
    } else if (step == 1) {
        // A Studio edit can route key-up to a different behavior.
        raise_zmk_position_state_changed(
            (struct zmk_position_state_changed){.position = 0,
                                                .source = ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL,
                                                .state = false,
                                                .timestamp = k_uptime_get()});
        move(HALL_EXTRA_POSITION + 1, 9, HALL_Y_NEG, false);
        stopped = fast_count + slow_count;
        step++;
        k_work_schedule(&motion_test, K_MSEC(40));
    } else if (step == 2) {
        if (fast_count + slow_count != stopped)
            errors++;
        move(0, 3, HALL_X_POS, true);
        move(0, 9, HALL_X_POS, false);
        move(HALL_EXTRA_POSITION + 1, 9, HALL_Y_NEG, true);
        hall_motion_reset();
        step++;
        k_work_schedule(&motion_test, K_MSEC(40));
    } else if (step == 3) {
        if (move(0, 3, HALL_WHEEL_DOWN, true))
            errors++;
        step++;
        k_work_schedule(&motion_test, K_MSEC(40));
    } else {
        move(0, 3, HALL_WHEEL_DOWN, false);
        printk("Hall event HE wheel %s\n", half_height && wheel_count ? "passed" : "failed");
        if (errors || fast_count < slow_count * 2 || slow_count < 3 ||
            fast_count + slow_count != stopped)
            printk("Hall event motion failed %d %d %d %d\n", errors, fast_count, slow_count,
                   stopped);
        else
            printk("Hall event motion passed\n");
        printk("Hall event calibration %s\n", check_edits() ? "passed" : "failed");
    }
}

// Drive an above-threshold signal before saving, across the save, and
// while the ADC monitor is open. None may reach the kscan listener.
static void commission(struct k_work *work) {
    static int step;
    struct hall_page page = {0};
    struct hall_edit edit = {.key = 1, .count = 2, .token = 11, .size = 2, .endpoints = {62, 125}};
    if (step == 0) {
        if (!hall_read_page(&page) || page.pending_key != 1 || page.records[0].level < 25 ||
            page.records[0].up < 1098 || page.records[0].up > 1102 || hall_travel(0) ||
            hall_local_edit(&edit))
            errors++;
    } else if (step == 1) {
        edit.key = 2;
        edit.endpoints[0] = 187;
        edit.endpoints[1] = 250;
        if (!hall_read_page(&page) || page.pending_key != 2 || hall_local_edit(&edit))
            errors++;
    } else if (step == 2) {
        if (hall_travel(0) || hall_command(WATCH, 0, true))
            errors++;
    } else {
        if (!hall_adc_monitoring() || hall_travel(0) || hall_command(POSITIONS, 0, true) ||
            hall_adc_monitoring())
            errors++;
        printk("Hall event commissioning %s\n", errors ? "failed" : "passed");
        return;
    }
    step++;
    k_work_reschedule(k_work_delayable_from_work(work), K_MSEC(150));
}
static K_WORK_DELAYABLE_DEFINE(commission_work, commission);
static int frame;
static int64_t started;
static int sample(const struct device *dev, uint16_t *values) {
    if (!started) {
        started = k_uptime_get();
        k_work_schedule(&commission_work, K_MSEC(700));
    }
    int64_t elapsed = k_uptime_get() - started;
    if (elapsed < 550) {
        static bool high;
        high = !high;
        values[0] = high ? 1140 : 1060;
        values[1] = 3000;
        return 0;
    }
    if ((elapsed >= 650 && elapsed < 1010) || (elapsed >= 1120 && elapsed < 1160)) {
        values[0] = 1600;
        values[1] = 2400;
        return 0;
    }
    if (elapsed < 1300) {
        values[0] = 1000;
        values[1] = 3000;
        return 0;
    }
    static const uint16_t input[][2] = {
        {1240, 2596}, // 24%, 40% (overridden)
        {1252, 2192}, // 25%, 80%
        {1750, 2220}, // 75%, 78% (hysteresis)
        {1730, 4095}, // 73%, clipped
        {1720, 3000}, // primary held
        {1605, 3000}, // 60% release from peak despite remaining above primary
        {1625, 3000}, // 62% below re-press sensitivity
        {1636, 3000}, // 63% re-press from trough
        {2000, 3000}, // full travel
    };
    if (moving) {
        values[0] = 1504;
        values[1] = 3000;
        return 0;
    }
    if (frame == ARRAY_SIZE(input)) {
        return -EIO;
    }
    memcpy(values, input[frame++], sizeof(input[0]));
    return 0;
}

static const struct hall_backend_api api = {.scan = sample, .count = 2};
DEVICE_DT_DEFINE(DT_NODELABEL(fake_hall), NULL, NULL, NULL, NULL, POST_KERNEL, 80, &api);

static void record(const struct device *dev, uint32_t row, uint32_t col, bool pressed) {
    if (moving)
        return;
    printk("Hall event %d %u %u %d\n", frame, row, col, pressed);
    if (frame == 9 && !pressed) {
        moving = true;
        k_work_schedule(&motion_test, K_MSEC(10));
    }
}

static struct hall_pair effective_pair(uint8_t key) {
    struct hall_pair pairs[HALL_KEYS];
    struct hall_tuning tuning;
    hall_read_bank(key <= HALL_KEYS ? HALL_LOCAL : HALL_PEER, pairs, &tuning);
    return pairs[(key - 1) % HALL_KEYS];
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
    struct hall_tuning profile = HALL_TUNING_DEFAULT, bank;
    profile.rapid[0] = 0x34;
    if (hall_tuning_set(0, &profile) || hall_test_used() != 10 ||
        hall_tuning_set(1, &(struct hall_tuning){0}) || hall_test_used() != 12)
        errors++;
    struct hall_pair pairs[HALL_KEYS];
    hall_read_bank(HALL_LOCAL, pairs, &bank);
    if (bank.rapid[0] || bank.rapid[1] != 0x34 || hall_tuning_set(1, NULL) ||
        hall_tuning_set(0, &(struct hall_tuning)HALL_TUNING_DEFAULT))
        errors++;
    struct hall_setting choice = {
        .extra = 70,
        .behavior_id = zmk_behavior_get_local_id(DEVICE_DT_NAME(DT_NODELABEL(hall_move))),
        .param1 = 3,
        .param2 = HALL_X_POS};
    if (hall_set(80, choice) || hall_test_used() != 13)
        errors++;
    choice.primary = 31;
    choice.polarity = HALL_DECREASING;
    choice.exclusive_ms = 40;
    if (hall_set(80, choice) || hall_test_used() != 14 || hall_read(80).exclusive_ms != 40)
        errors++;
    hall_read_bank(HALL_PEER, pairs, &bank);
    if (pairs[39].primary != 31 || pairs[39].extra != 70 || pairs[39].polarity != HALL_DECREASING ||
        bank.exclusive_ms[39] != 40 || hall_set(80, (struct hall_setting){0}) || hall_test_used())
        errors++;
    hall_read_bank(HALL_PEER, pairs, &bank);
    if (bank.exclusive_ms[39] || pairs[39].primary != 25 || pairs[39].extra)
        errors++;
    printk("Hall event exclusive storage %s\n", errors ? "failed" : "passed");
    if (!device_is_ready(dev) || hall_level(1000, 1000, 1063, 64) != HALL_FAULT ||
        hall_level(1000, 1000, 1064, 64) != 0 || hall_level(0, 1000, 2000, 64) != HALL_FAULT ||
        hall_level(2001, 1000, 2000, 64) != 100 || hall_level(3001, 3000, 2000, 64) != 0 ||
        hall_test_used() != 0 || hall_set(1, (struct hall_setting){.primary = 3}) ||
        hall_test_used() != 2 || hall_read(1).primary != 3 ||
        hall_set(1, (struct hall_setting){0}) || hall_read(1).primary || hall_test_used() != 0 ||
        effective_pair(1).primary != 25 ||
        hall_set(0, (struct hall_setting){.primary = 25, .polarity = HALL_DECREASING}) ||
        hall_set(1, (struct hall_setting){.polarity = HALL_AUTOMATIC}) ||
        effective_pair(1).polarity != HALL_AUTOMATIC ||
        effective_pair(41).polarity != HALL_DECREASING || hall_test_used() != 4 ||
        hall_set(80, (struct hall_setting){.polarity = HALL_INCREASING}) ||
        hall_read(80).polarity != HALL_INCREASING || hall_set(80, (struct hall_setting){0}) ||
        effective_pair(80).polarity != HALL_DECREASING || hall_test_used() != 4 ||
        hall_set(1, (struct hall_setting){.polarity = 4}) != -EINVAL ||
        hall_set(2, (struct hall_setting){.primary = 40}) ||
        hall_set(0, (struct hall_setting){.primary = 2}) != -EINVAL ||
        hall_set(81, (struct hall_setting){.primary = 5}) != -EINVAL ||
        hall_tuning_set(1, &profile) || kscan_config(dev, record) || kscan_enable_callback(dev)) {
        printk("Hall event test failed\n");
    }
    return 0;
}
SYS_INIT(exercise, APPLICATION, 95);
