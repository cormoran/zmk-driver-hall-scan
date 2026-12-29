// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <string.h>
#include "edges.h"
#include <cormoran/hall/core.h>
#include <zmk/event_manager.h>
#include <zephyr/logging/log.h>
LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#if IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h>
#else
#include <zmk/split/peripheral.h>
#endif
// Send a complete contact bitmap on transitions and while held. A lost
// release or disconnected peripheral must never leave a modifier down.
struct hall_contacts {
    uint8_t source, bits[HALL_KEYS / 8];
};
ZMK_EVENT_DECLARE(hall_contacts);
ZMK_EVENT_IMPL(hall_contacts);
ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(hall_contacts, Ha1, source)
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
ZMK_RELAY_EVENT_HANDLE(hall_contacts, Ha1, source)
#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
static struct hall_contacts remote;
static K_MUTEX_DEFINE(remote_lock);
static int64_t expires;
static void expire(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(timeout, expire);

static void apply(const struct hall_contacts *next) {
    for (int i = 0; i < HALL_KEYS; i++) {
        uint8_t bit = BIT(i % 8);
        if ((remote.bits[i / 8] ^ next->bits[i / 8]) & bit)
            hall_invoke(HALL_KEYS + 1 + i, next->source - 1, next->bits[i / 8] & bit);
    }
    remote = *next;
}
static void expire(struct k_work *work) {
    k_mutex_lock(&remote_lock, K_FOREVER);
    if (k_uptime_get() >= expires)
        apply(&(struct hall_contacts){.source = remote.source});
    k_mutex_unlock(&remote_lock);
}
static int receive(const zmk_event_t *eh) {
    k_mutex_lock(&remote_lock, K_FOREVER);
    apply(as_hall_contacts(eh));
    expires = k_uptime_get() + 500;
    k_work_reschedule(&timeout, K_MSEC(500));
    k_mutex_unlock(&remote_lock);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_contact_rx, receive);
ZMK_SUBSCRIPTION(hall_contact_rx, hall_contacts);
#endif
#endif
#endif

#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC) ||                                                      \
    (IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
static struct hall_edges edges;
static struct k_spinlock lock;
static void dispatch(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(actions, dispatch);

static void dispatch(struct k_work *work) {
    uint8_t col;
    bool down;
    k_spinlock_key_t k = k_spin_lock(&lock);
    bool changed = edge_pop(&edges, &col, &down);
    bool more = edges.count || edges.overflow;
#if !IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    struct hall_contacts next = {.source = ZMK_RELAY_EVENT_SOURCE_SELF};
    memcpy(next.bits, edges.applied, sizeof(next.bits));
#endif
    k_spin_unlock(&lock, k);
#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    if (changed)
        hall_invoke(col + 1, UINT8_MAX, down);
#else
    bool active = false;
    for (int i = 0; i < sizeof(next.bits); i++)
        active |= next.bits[i] != 0;
    if (changed || active)
        raise_hall_contacts(next);
    if (active && !more)
        k_work_schedule(&actions, K_MSEC(100));
#endif
    if (more)
        k_work_reschedule(&actions, K_NO_WAIT);
}

void hall_extra(uint8_t col, bool pressed) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    edge_push(&edges, col, pressed);
    k_spin_unlock(&lock, k);
    k_work_reschedule(&actions, K_NO_WAIT);
}
#else
void hall_extra(uint8_t col, bool pressed) {}
#endif
