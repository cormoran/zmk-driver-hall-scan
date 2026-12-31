// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_behavior_hall_move
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <cormoran/hall/core.h>
#include "motion.h"

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

#define SLOTS 8
#define RELAY IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT)
#define PERIPHERAL (IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
#if RELAY
#include <zmk/event_manager.h>
#if PERIPHERAL
#include <zmk/split/peripheral.h>
#else
#include <zmk/split/central.h>
#endif

// Subscriptions are independent of the Studio monitor. Slot indices stay
// stable for the duration of a press. Reject late replies after reassignment.
struct hall_watch {
    uint32_t positions[SLOTS];
    uint16_t generation;
    uint8_t source, mask, period;
};
struct hall_values {
    uint16_t generation;
    uint8_t source, levels[SLOTS];
};
ZMK_EVENT_DECLARE(hall_watch);
ZMK_EVENT_IMPL(hall_watch);
ZMK_EVENT_DECLARE(hall_values);
ZMK_EVENT_IMPL(hall_values);
ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(hall_watch, Hm1, source)
ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(hall_values, Hn1, source)
#endif

#if PERIPHERAL
#if RELAY
ZMK_RELAY_EVENT_HANDLE(hall_watch, Hm1, source)
static struct k_spinlock lock;
static struct hall_watch subscription;
static int64_t expires;
static void sample(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(sampling, sample);

static void sample(struct k_work *work) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    struct hall_watch req = subscription;
    bool enabled = req.mask && k_uptime_get() < expires;
    k_spin_unlock(&lock, k);
    if (!enabled)
        return;
    struct hall_values reply = {.generation = req.generation,
                                .source = ZMK_RELAY_EVENT_SOURCE_SELF};
    for (int i = 0; i < SLOTS; i++)
        if (req.mask & BIT(i))
            reply.levels[i] = hall_travel(req.positions[i]);
    raise_hall_values(reply);
    k_work_schedule(&sampling, K_MSEC(req.period));
}

static int watch(const zmk_event_t *eh) {
    const struct hall_watch *next = as_hall_watch(eh);
    if (next->period < 8 || next->period > 50)
        return ZMK_EV_EVENT_HANDLED;
    k_spinlock_key_t k = k_spin_lock(&lock);
    bool restart = subscription.generation != next->generation || !subscription.mask ||
                   k_uptime_get() >= expires;
    subscription = *next;
    expires = k_uptime_get() + 750;
    k_spin_unlock(&lock, k);
    if (restart || !next->mask)
        k_work_reschedule(&sampling, K_NO_WAIT);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_watch_rx, watch);
ZMK_SUBSCRIPTION(hall_watch_rx, hall_watch);
#else
#error "Hall input on a split peripheral requires ZMK_SPLIT_RELAY_EVENT"
#endif
#else
#include <zephyr/input/input.h>
#include <zephyr/dt-bindings/input/input-event-codes.h>
#include <drivers/behavior.h>
#include <zmk/events/position_state_changed.h>

BUILD_ASSERT(DT_NUM_INST_STATUS_OKAY(DT_DRV_COMPAT) == 1, "Include behaviors/hall_move.dtsi once");
BUILD_ASSERT(DT_HAS_COMPAT_STATUS_OKAY(cormoran_hall_input),
             "Define at least one Hall input device");

struct output {
    struct k_work_delayable timer;
    const struct device *dev;
    struct motion remainder;
    uint16_t period;
    uint8_t step, wheel_step;
};
struct contact {
    struct output *output;
    uint32_t position;
    uint8_t direction;
    bool remote;
};
static struct contact held[SLOTS];
static K_MUTEX_DEFINE(guard);

#if RELAY
ZMK_RELAY_EVENT_HANDLE(hall_values, Hn1, source)
static uint16_t generation;
static struct hall_values values;
static int64_t fresh_until;
static void subscribe(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(subscription, subscribe);
static void subscribe(struct k_work *work) {
    struct hall_watch req = {.source = ZMK_RELAY_EVENT_SOURCE_SELF, .period = 50};
    k_mutex_lock(&guard, K_FOREVER);
    req.generation = generation;
    for (int i = 0; i < SLOTS; i++) {
        if (!held[i].output || !held[i].remote)
            continue;
        req.mask |= BIT(i);
        req.positions[i] = held[i].position;
        req.period = CLAMP(held[i].output->period, 8, req.period);
    }
    k_mutex_unlock(&guard);
    raise_hall_watch(req);
    if (req.mask)
        k_work_schedule(&subscription, K_MSEC(250));
}
static int receive(const zmk_event_t *eh) {
    const struct hall_values *next = as_hall_values(eh);
    k_mutex_lock(&guard, K_FOREVER);
    if (next->generation == generation) {
        values = *next;
        fresh_until = k_uptime_get() + 150;
    }
    k_mutex_unlock(&guard);
    return ZMK_EV_EVENT_HANDLED;
}
ZMK_LISTENER(hall_move_rx, receive);
ZMK_SUBSCRIPTION(hall_move_rx, hall_values);
#endif

static void tick(struct k_work *work) {
    struct output *out = CONTAINER_OF(k_work_delayable_from_work(work), struct output, timer);
    struct motion motion = {0};
    k_mutex_lock(&guard, K_FOREVER);
    bool active = false;
    for (int i = 0; i < SLOTS; i++) {
        struct contact *key = &held[i];
        if (key->output != out)
            continue;
        active = true;
        uint8_t level;
#if RELAY
        if (key->remote)
            level = k_uptime_get() < fresh_until ? values.levels[i] : 0;
        else
#endif
            level = hall_travel(key->position);
        motion_add(&motion, key->direction, level,
                   key->direction >= HALL_WHEEL_UP ? out->wheel_step : out->step);
    }
    static const uint16_t codes[] = {INPUT_REL_X, INPUT_REL_Y, INPUT_REL_WHEEL, INPUT_REL_HWHEEL};
    int last = -1;
    for (int i = 0; i < ARRAY_SIZE(codes); i++) {
        motion.axis[i] = motion_tick(motion.axis[i], &out->remainder.axis[i]);
        if (motion.axis[i])
            last = i;
    }
    if (active)
        k_work_schedule(&out->timer, K_MSEC(out->period));
    k_mutex_unlock(&guard);
    for (int i = 0; i <= last; i++)
        if (motion.axis[i])
            input_report_rel(out->dev, codes[i], motion.axis[i], i == last, K_NO_WAIT);
}

static int init(const struct device *dev) {
    struct output *out = dev->data;
    out->dev = dev;
    k_work_init_delayable(&out->timer, tick);
    return 0;
}
#define OUTPUT(node)                                                                               \
    BUILD_ASSERT(DT_PROP(node, interval_ms) > 0 && DT_PROP(node, interval_ms) <= 1000);            \
    BUILD_ASSERT(DT_PROP(node, max_step) > 0 && DT_PROP(node, max_step) <= 127);                   \
    BUILD_ASSERT(DT_PROP(node, max_wheel_step) > 0 && DT_PROP(node, max_wheel_step) <= 127);       \
    BUILD_ASSERT(DT_PROP(node, device_id) <= 65535);                                               \
    static struct output DT_CAT(out_, node) = {.period = DT_PROP(node, interval_ms),               \
                                               .wheel_step = DT_PROP(node, max_wheel_step),        \
                                               .step = DT_PROP(node, max_step)};                   \
    DEVICE_DT_DEFINE(node, init, NULL, &DT_CAT(out_, node), NULL, POST_KERNEL,                     \
                     CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, NULL);
DT_FOREACH_STATUS_OKAY(cormoran_hall_input, OUTPUT)

// Duplicate IDs are a compile-time error.
#define LOOKUP(node)                                                                               \
    case DT_PROP(node, device_id):                                                                 \
        return DEVICE_DT_GET(node)->data;
static struct output *lookup(uint32_t id) {
    switch (id) {
        DT_FOREACH_STATUS_OKAY(cormoran_hall_input, LOOKUP)
    default:
        return NULL;
    }
}

static uint8_t origin(struct zmk_behavior_binding_event event) {
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
    return event.source;
#else
    return ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL;
#endif
}

// With guard held. Reject replies to the old set, but keep fresh readings
// for the other held keys until a new sample arrives or the lease expires.
static void changed(int index) {
#if RELAY
    values.levels[index] = 0;
    generation++;
    k_work_reschedule(&subscription, K_NO_WAIT);
#endif
}

static void drop(int i) {
    struct output *out = held[i].output;
    held[i].output = NULL;
    if (held[i].remote)
        changed(i);
    for (int j = 0; j < SLOTS; j++) {
        if (held[j].output == out)
            return;
    }
    k_work_cancel_delayable(&out->timer);
    out->remainder = (struct motion){0};
}

static int press(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    struct output *out = lookup(binding->param1);
    if (!out || binding->param2 > HALL_WHEEL_LEFT)
        return -EINVAL;
    bool remote = origin(event) != ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL;
    if (remote && !RELAY)
        return -ENOTSUP;
    k_mutex_lock(&guard, K_FOREVER);
    int slot = -1;
    bool active = false;
    for (int i = 0; i < SLOTS; i++) {
        if (!held[i].output)
            slot = i;
        if (held[i].output != out)
            continue;
        active = true;
        if (held[i].position == event.position && held[i].remote == remote) {
            k_mutex_unlock(&guard);
            return ZMK_BEHAVIOR_OPAQUE;
        }
    }
    if (slot < 0) {
        k_mutex_unlock(&guard);
        return -ENOSPC;
    }
    held[slot] = (struct contact){out, event.position, binding->param2, remote};
    if (remote)
        changed(slot);
    if (!active)
        k_work_reschedule(&out->timer, K_NO_WAIT);
    k_mutex_unlock(&guard);
    return ZMK_BEHAVIOR_OPAQUE;
}

static void release_position(uint32_t position, uint8_t source) {
    bool remote = source != ZMK_POSITION_STATE_CHANGE_SOURCE_LOCAL;
    k_mutex_lock(&guard, K_FOREVER);
    for (int i = 0; i < SLOTS; i++) {
        if (held[i].output && held[i].position == position && held[i].remote == remote)
            drop(i);
    }
    k_mutex_unlock(&guard);
}

static int release(struct zmk_behavior_binding *binding, struct zmk_behavior_binding_event event) {
    release_position(event.position, origin(event));
    return ZMK_BEHAVIOR_OPAQUE;
}

// Studio can replace a binding while the switch is held. The release may
// then invoke another behavior, and a layout switch can even remap the key.
static int motion_event(const zmk_event_t *eh) {
    const struct zmk_position_state_changed *pos = as_zmk_position_state_changed(eh);
    if (pos && !pos->state)
        release_position(pos->position, pos->source);
    return ZMK_EV_EVENT_BUBBLE;
}
ZMK_LISTENER(hall_motion, motion_event);
ZMK_SUBSCRIPTION(hall_motion, zmk_position_state_changed);

// Scanner disable also covers Studio discard, which can select a layout
// without raising a layout change event.
void hall_motion_reset(void) {
    k_mutex_lock(&guard, K_FOREVER);
    for (int i = 0; i < SLOTS; i++)
        if (held[i].output)
            drop(i);
    k_mutex_unlock(&guard);
}

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
#define OPTION(id, name)                                                                           \
    {.type = BEHAVIOR_PARAMETER_VALUE_TYPE_VALUE, .value = id, .display_name = name}
#define TARGET(node) OPTION(DT_PROP(node, device_id), DT_PROP(node, display_name)),
static const struct behavior_parameter_value_metadata targets[] = {
    DT_FOREACH_STATUS_OKAY(cormoran_hall_input, TARGET)};
static const struct behavior_parameter_value_metadata directions[] = {
    OPTION(HALL_X_POS, "+X"),
    OPTION(HALL_X_NEG, "-X"),
    OPTION(HALL_Y_POS, "+Y"),
    OPTION(HALL_Y_NEG, "-Y"),
    OPTION(HALL_WHEEL_UP, "Wheel Up"),
    OPTION(HALL_WHEEL_DOWN, "Wheel Down"),
    OPTION(HALL_WHEEL_RIGHT, "Wheel Right"),
    OPTION(HALL_WHEEL_LEFT, "Wheel Left")};
static const struct behavior_parameter_metadata_set set = {.param1_values = targets,
                                                           .param1_values_len = ARRAY_SIZE(targets),
                                                           .param2_values = directions,
                                                           .param2_values_len =
                                                               ARRAY_SIZE(directions)};
static const struct behavior_parameter_metadata metadata = {.sets = &set, .sets_len = 1};
#endif
static const struct behavior_driver_api api = {
    .binding_pressed = press,
    .binding_released = release,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif
};
BEHAVIOR_DT_INST_DEFINE(0, NULL, NULL, NULL, NULL, POST_KERNEL, CONFIG_KERNEL_INIT_PRIORITY_DEFAULT,
                        &api);
#endif
