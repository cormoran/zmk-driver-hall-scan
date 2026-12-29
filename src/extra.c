// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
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
#else
static struct hall_contacts local = {.source = ZMK_RELAY_EVENT_SOURCE_SELF};
static struct k_spinlock lock;
static void send_contacts(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(send_work, send_contacts);
static void send_contacts(struct k_work *work) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    struct hall_contacts next = local;
    k_spin_unlock(&lock, k);
    raise_hall_contacts(next);
    for (int i = 0; i < sizeof(next.bits); i++) {
        if (next.bits[i]) {
            k_work_schedule(&send_work, K_MSEC(100));
            break;
        }
    }
}
#endif
#endif

#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
// Reconcile the latest desired state instead of dropping releases if the
// system queue is delayed. Only this work item touches the applied bitmap.
static ATOMIC_DEFINE(desired, HALL_KEYS);
static uint8_t applied[HALL_KEYS / 8];
static void dispatch(struct k_work *work) {
    for (int i = 0; i < HALL_KEYS; i++) {
        bool down = atomic_test_bit(desired, i);
        uint8_t bit = BIT(i % 8);
        if (!!(applied[i / 8] & bit) != down) {
            applied[i / 8] ^= bit;
            hall_invoke(i + 1, UINT8_MAX, down);
        }
    }
}
static K_WORK_DEFINE(actions, dispatch);
#endif

void hall_extra(uint8_t col, bool pressed) {
#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    atomic_set_bit_to(desired, col, pressed);
    k_work_submit(&actions);
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
    k_spinlock_key_t k = k_spin_lock(&lock);
    if (pressed)
        local.bits[col / 8] |= BIT(col % 8);
    else
        local.bits[col / 8] &= ~BIT(col % 8);
    k_spin_unlock(&lock, k);
    k_work_reschedule(&send_work, K_NO_WAIT);
#endif
}
