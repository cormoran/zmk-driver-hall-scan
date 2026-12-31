// SPDX-License-Identifier: MIT
#include <cormoran/hall/core.h>
#include <cormoran/hall/diagnostics.h>
#include <cormoran/hall/tuning.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zmk/event_manager.h>
#if IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
#if IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
#include <zmk/split/central.h>
#else
#include <zmk/split/peripheral.h>
#endif
#endif
#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
#include <zmk/studio/core.h>
#endif

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define HALL_PERIPHERAL                                                                            \
    (IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
#define HALL_CENTRAL                                                                               \
    (IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT) && IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
#define STREAM_LEASE_MS 10000

// Both halves use little-endian fixed-width fields. Bump the relay identifiers if the layout
// changes.
struct hall_levels {
    uint8_t source, count, floor;
    uint8_t values[HALL_KEYS], contacts[(HALL_KEYS + 3) / 4], interval;
};
#if IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
_Static_assert(sizeof(struct hall_pair) == 2, "Unexpected Hall relay layout");
struct hall_config {
    uint8_t source, floor, interval;
    uint16_t remaining_ms;
    struct hall_pair pairs[HALL_KEYS];
};

// A separate packet keeps both payloads within the 128-byte relay budget.
struct hall_tuning_update {
    uint8_t source;
    struct hall_tuning profile;
};
_Static_assert(sizeof(struct hall_tuning_update) == 92, "Unexpected Hall tuning relay layout");
ZMK_EVENT_DECLARE(hall_tuning_update);
ZMK_EVENT_IMPL(hall_tuning_update);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(hall_tuning_update, Ht2, source)
ZMK_EVENT_DECLARE(hall_config);
ZMK_EVENT_IMPL(hall_config);
ZMK_EVENT_DECLARE(hall_levels);
ZMK_EVENT_IMPL(hall_levels);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(hall_config, Hc4, source)
ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(hall_levels, Hv2, source)
#if HALL_PERIPHERAL
ZMK_RELAY_EVENT_HANDLE(hall_config, Hc4, source)
ZMK_RELAY_EVENT_HANDLE(hall_tuning_update, Ht2, source)
#else
ZMK_RELAY_EVENT_HANDLE(hall_levels, Hv2, source)
#endif
#endif

// Copy frames under a short lock. Never encode, call Studio or relay in the scan thread.
static struct k_spinlock lock;
static struct hall_levels local;
static int64_t expires;
#if HALL_CENTRAL && IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
static struct hall_levels remote;
static int64_t last_remote;
#endif

void hall_publish(const uint8_t *levels, const uint8_t *stages, uint8_t count) {
    if (count > HALL_KEYS) {
        return;
    }
    k_spinlock_key_t key = k_spin_lock(&lock);
    local.count = count;
    memset(local.contacts, 0, sizeof(local.contacts));
    if (stages)
        for (int i = 0; i < count; i++)
            local.contacts[i / 4] |= (stages[i] & 3u) << (2 * (i % 4));
    memcpy(local.values, levels, count);
    k_spin_unlock(&lock, key);
}

// Always emit one final empty frame so the UI never retains a released key.
static bool filter(struct hall_levels *frame, bool *visible) {
    bool active = false;
    for (int i = 0; i < frame->count; i++) {
        uint8_t value = frame->values[i];
        if (value == HALL_FAULT || (value <= 100 && value >= frame->floor)) {
            active = true;
        } else {
            frame->values[i] = UINT8_MAX;
            frame->contacts[i / 4] &= ~(3u << (2 * (i % 4)));
        }
    }
    bool send = active || *visible;
    *visible = active;
    return send;
}

static void report(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(report_work, report);

static void report(struct k_work *work) {
    static bool visible;
    int64_t now = k_uptime_get();
    k_spinlock_key_t key = k_spin_lock(&lock);
    if (expires <= now) {
        k_spin_unlock(&lock, key);
        return;
    }
    struct hall_levels frame = local;
#if HALL_CENTRAL && IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    static bool remote_visible;
    struct hall_levels other = remote;
    // A dropped final relay packet or a disconnected half must also clear the UI.
    if (now - last_remote > 4 * frame.interval || other.floor != frame.floor) {
        memset(other.values, UINT8_MAX, sizeof(other.values));
    }
#endif
    k_spin_unlock(&lock, key);

    if (filter(&frame, &visible)) {
#if HALL_PERIPHERAL
        frame.source = ZMK_RELAY_EVENT_SOURCE_SELF;
        raise_hall_levels(frame);
#elif IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
        hall_notify(1, frame.values, frame.contacts, frame.count);
#endif
    }
#if HALL_CENTRAL && IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    if (filter(&other, &remote_visible)) {
        hall_notify(HALL_KEYS + 1, other.values, other.contacts, other.count);
    }
#endif
    k_work_schedule(&report_work, K_MSEC(frame.interval));
}

static void set_lease(uint16_t duration_ms, uint8_t floor, uint8_t interval) {
    int64_t now = k_uptime_get();
    k_spinlock_key_t key = k_spin_lock(&lock);
#if HALL_CENTRAL && IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
    if (!duration_ms || expires <= now || floor != local.floor) {
        memset(remote.values, UINT8_MAX, sizeof(remote.values));
    }
#endif
    local.floor = floor;
    local.interval = interval;
    expires = now + duration_ms;
    k_spin_unlock(&lock, key);
    if (duration_ms) {
        k_work_schedule(&report_work, K_NO_WAIT);
    }
}

void hall_stream(bool enabled, uint8_t floor, uint8_t interval) {
    set_lease(enabled ? STREAM_LEASE_MS : 0, floor, interval);
    hall_sync();
}

#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
static int on_lock(const zmk_event_t *eh) {
    if (as_zmk_studio_core_lock_state_changed(eh)->state == ZMK_STUDIO_CORE_LOCK_STATE_LOCKED) {
        hall_stream(false, 0, 50);
        hall_command(WATCH, 0, false);
    }
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(hall_lock, on_lock);
ZMK_SUBSCRIPTION(hall_lock, zmk_studio_core_lock_state_changed);
#endif

#if HALL_CENTRAL
static void sync_tuning(struct k_work *work) {
    struct hall_tuning_update tuning = {.source = ZMK_RELAY_EVENT_SOURCE_SELF};
    hall_tuning_export(&tuning.profile);
    raise_hall_tuning_update(tuning);
}
static K_WORK_DELAYABLE_DEFINE(tuning_work, sync_tuning);

static void sync_config(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(sync_work, sync_config);

static void sync_config(struct k_work *work) {
    struct hall_config config = {.source = ZMK_RELAY_EVENT_SOURCE_SELF};
    for (int i = 0; i < HALL_KEYS; i++) {
        config.pairs[i] = hall_get(HALL_KEYS + 1 + i);
    }
    int64_t now = k_uptime_get();
    k_spinlock_key_t key = k_spin_lock(&lock);
    config.floor = local.floor;
    // Bound the split link to 20 Hz even at the fastest local rate.
    config.interval = local.interval < 50 ? 50 : local.interval;
    config.remaining_ms = CLAMP(expires - now, 0, STREAM_LEASE_MS);
    k_spin_unlock(&lock, key);
    raise_hall_config(config);
    // At the default ATT MTU these two events need six writes each.
    // Give the split queue time to drain before sending the second one.
    k_work_reschedule(&tuning_work, K_MSEC(350));
    // Resend the complete effective bank to recover from a missed edit or reconnect.
    k_work_schedule(&sync_work, K_SECONDS(2));
}

void hall_sync(void) { k_work_reschedule(&sync_work, K_NO_WAIT); }

static int start_sync(void) {
    k_work_schedule(&sync_work, K_SECONDS(1));
    return 0;
}
SYS_INIT(start_sync, APPLICATION, CONFIG_APPLICATION_INIT_PRIORITY);

#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
static int receive_levels(const zmk_event_t *eh) {
    const struct hall_levels *ev = as_hall_levels(eh);
    if (ev->count && ev->count <= HALL_KEYS) {
        int64_t now = k_uptime_get();
        k_spinlock_key_t key = k_spin_lock(&lock);
        if (now < expires && local.floor == ev->floor) {
            remote = *ev;
            last_remote = now;
        }
        k_spin_unlock(&lock, key);
    }
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_receive_levels, receive_levels);
ZMK_SUBSCRIPTION(hall_receive_levels, hall_levels);
#endif
#else
void hall_sync(void) {}
#endif

#if HALL_PERIPHERAL
static int receive_tuning(const zmk_event_t *eh) {
    hall_tuning_import(&as_hall_tuning_update(eh)->profile);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_receive_tuning, receive_tuning);
ZMK_SUBSCRIPTION(hall_receive_tuning, hall_tuning_update);

static int receive_config(const zmk_event_t *eh) {
    const struct hall_config *ev = as_hall_config(eh);
    if (ev->interval < 50 || ev->interval > 250 || ev->floor > 100 ||
        ev->remaining_ms > STREAM_LEASE_MS) {
        return ZMK_EV_EVENT_HANDLED;
    }
    // Log only the first changed pair, avoiding chatter on repeated snapshots.
    uint8_t changed = 0;
    if (IS_ENABLED(CONFIG_ZMK_LOG_LEVEL_DBG)) {
        for (int i = 0; i < HALL_KEYS; i++) {
            struct hall_pair old = hall_get(HALL_KEYS + 1 + i);
            if (old.primary != ev->pairs[i].primary || old.extra != ev->pairs[i].extra ||
                old.polarity != ev->pairs[i].polarity) {
                changed = HALL_KEYS + 1 + i;
                break;
            }
        }
    }
    hall_import(ev->pairs);
    if (changed) {
        struct hall_pair updated = hall_get(changed);
        struct hall_tuning tuning;
        hall_tuning_read(&tuning);
        uint8_t rapid = tuning.rapid[changed - HALL_KEYS - 1];
        LOG_DBG("Hall key %u thresholds %u/%u polarity %u rapid %u/%u interval %u", changed,
                updated.primary, updated.extra, updated.polarity, rapid >> 4, rapid & 15,
                ev->interval);
    }
    set_lease(ev->remaining_ms, ev->floor, ev->interval);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_receive_config, receive_config);
ZMK_SUBSCRIPTION(hall_receive_config, hall_config);
#endif
