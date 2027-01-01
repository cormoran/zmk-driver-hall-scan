// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);
#include <zmk/event_manager.h>
#include <cormoran/hall/diagnostics.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h>
#else
#include <zmk/split/peripheral.h>
#endif
#endif
#define RELAY IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
#define CENTRAL IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#define SENSOR                                                                                     \
    (IS_ENABLED(CONFIG_DT_HAS_CORMORAN_HALL_KSCAN_ENABLED) ||                                      \
     IS_ENABLED(CONFIG_ZMK_HALL_TEST_LEVELS))
#if RELAY
struct hall_control {
    uint8_t source, action, enabled, key, layout;
};
ZMK_EVENT_DECLARE(hall_edit);
ZMK_EVENT_IMPL(hall_edit);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(hall_edit, He1, source)
ZMK_EVENT_DECLARE(hall_control);
ZMK_EVENT_IMPL(hall_control);
ZMK_EVENT_DECLARE(hall_page);
ZMK_EVENT_IMPL(hall_page);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(hall_control, Hd3, source)
ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(hall_page, Hp4, source)
#if CENTRAL
ZMK_RELAY_EVENT_HANDLE(hall_page, Hp4, source)
#else
ZMK_RELAY_EVENT_HANDLE(hall_edit, He1, source)
ZMK_RELAY_EVENT_HANDLE(hall_control, Hd3, source)
#endif
#endif
BUILD_ASSERT(sizeof(struct hall_record) == 12);
BUILD_ASSERT(sizeof(struct hall_page) <= 128);

static atomic_t deadline, positions_only;
static bool watching(void) {
    return (int32_t)((uint32_t)atomic_get(&deadline) - k_uptime_get_32()) > 0;
}
bool hall_adc_monitoring(void) { return watching() && !atomic_get(&positions_only); }
static void publish(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(pages, publish);
static void publish(struct k_work *work) {
    if (!watching())
        return;
#if SENSOR
    struct hall_page page = {0};
    if (hall_read_page(&page)) {
        if (atomic_get(&positions_only)) {
            for (int i = 0; i < page.size; i++) {
                struct hall_record *record = &page.records[i];
                *record = (struct hall_record){.position = record->position, .level = 255};
                page.filtered[i] = page.noise[i] = page.status[i] = 0;
            }
        }
#if RELAY && !CENTRAL
        page.source = ZMK_RELAY_EVENT_SOURCE_SELF;
        raise_hall_page(page);
#elif IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
        hall_send_page(&page);
#endif
    }
    k_work_schedule(&pages, K_MSEC(60));
#endif
}

static int local(enum hall_action action, bool enabled, uint8_t key, uint8_t layout) {
    if (action <= POSITIONS) {
        atomic_set(&positions_only, action == POSITIONS);
        atomic_set(&deadline, k_uptime_get_32() + (enabled ? 10000 : 0));
        if (enabled)
            k_work_schedule(&pages, K_NO_WAIT);
        return 0;
    }
#if SENSOR
    return hall_local_action(action, key, layout);
#else
    return -ENODEV;
#endif
}

int hall_edit_range(struct hall_edit *edit) {
#if RELAY && CENTRAL
    if (edit->key > 40) {
        edit->source = ZMK_RELAY_EVENT_SOURCE_SELF;
        return raise_hall_edit(*edit);
    }
#endif
#if SENSOR
    return hall_local_edit(edit);
#else
    return -ENODEV;
#endif
}

static int send_control(enum hall_action action, uint32_t first, bool enabled, uint8_t key,
                        uint8_t layout) {
    if (action > POSITIONS && first != 1 && first != 41)
        return -EINVAL;
#if RELAY && CENTRAL
    if (action <= POSITIONS || first == 41) {
        struct hall_control packet = {ZMK_RELAY_EVENT_SOURCE_SELF, action, enabled, key, layout};
        raise_hall_control(packet);
        if (first == 41)
            return 0;
    }
#else
    if (first == 41)
        return -ENODEV;
#endif
    return local(action, enabled, key, layout);
}

int hall_command(enum hall_action action, uint32_t first, bool enabled) {
    return send_control(action, first, enabled, 0, 0);
}

int hall_start(uint32_t first, uint32_t key, uint32_t layout) {
    if (layout > UINT8_MAX || (key && (key < first || key - first >= 40)))
        return -EINVAL;
    return send_control(START, first, false, key, layout);
}

#if RELAY && CENTRAL && IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
static int receive_page(const zmk_event_t *eh) {
    const struct hall_page *page = as_hall_page(eh);
    if (watching() && page->size <= ARRAY_SIZE(page->records) && page->first >= 41 &&
        page->first + page->size <= 81)
        hall_send_page(page);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_rx_page, receive_page);
ZMK_SUBSCRIPTION(hall_rx_page, hall_page);
#elif RELAY && !CENTRAL
static int receive_edit(const zmk_event_t *eh) {
#if SENSOR
    hall_local_edit(as_hall_edit(eh));
#endif
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_rx_edit, receive_edit);
ZMK_SUBSCRIPTION(hall_rx_edit, hall_edit);

static int receive_control(const zmk_event_t *eh) {
    const struct hall_control *ev = as_hall_control(eh);
    if (ev->action <= SAVE_PARTIAL)
        local(ev->action, ev->enabled, ev->key, ev->layout);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_rx_control, receive_control);
ZMK_SUBSCRIPTION(hall_rx_control, hall_control);
#endif
