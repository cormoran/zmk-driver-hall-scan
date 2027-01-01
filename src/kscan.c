// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_hall_kscan
#include <zephyr/drivers/kscan.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/signal.h>
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
#include <cormoran/hall/he.h>
#include <zephyr/input/input.h>
#endif
#include <cormoran/hall/profile.h>
#include <cormoran/hall/diagnostics.h>
#include <zephyr/settings/settings.h>
#include <zmk/physical_layouts.h>

// ZMK enables one physical layout at a time. Share the scan worker,
// calibration workspace and ADC buffers across its kscan devices.
struct scanner_config {
    const struct device *sensor;
    const uint16_t *released, *bottom;
    struct hall_codes defaults;
    uint16_t span;
    uint32_t poll_ms, idle_ms;
    uint16_t stroke;
    uint8_t overrides;
};
struct scanner_data {
    kscan_callback_t listener;
};
static const struct device *active_scanner;
static uint8_t stages[HALL_KEYS];
static K_MUTEX_DEFINE(lock);
static K_SEM_DEFINE(wake, 0, 1);
static struct k_thread worker;
static K_THREAD_STACK_DEFINE(stack, 2048);

#define PERSIST (IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE))
#define PERIPHERAL (IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
static struct hall_profile profiles[MAX(1, DT_NUM_INST_STATUS_OKAY(zmk_physical_layout))];
static struct calibration cal;
static struct hall_gate gate;
#define REQUIRE_SAVED IS_ENABLED(CONFIG_ZMK_HALL_REQUIRE_CALIBRATION)
static uint16_t samples[HALL_KEYS], filtered[HALL_KEYS];
static struct hall_filter filters[HALL_KEYS];
static struct hall_trigger triggers[HALL_KEYS];
static uint8_t levels[HALL_KEYS];
static struct hall_tuning tuning = HALL_TUNING_DEFAULT;
static uint32_t last_active;
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
static uint16_t last_height[HALL_KEYS];

static void report_height(int i, int depth, const struct scanner_config *cfg) {
    if (!cfg->stroke)
        return;
    uint16_t stroke = tuning.stroke_um ? tuning.stroke_um : cfg->stroke;
    uint16_t height = hall_height(depth, stroke);
    // No initial press on a muted scanner. Retry a full queue on the next scan.
    if (last_height[i] == height + 1 || (!gate.enabled && !last_height[i] && height == stroke))
        return;
    if (!input_report(active_scanner, HALL_EV_HE, HALL_HE_RC(0, i), height, true, K_NO_WAIT))
        last_height[i] = height + 1;
}
#endif
static uint8_t layout, cursor;
static int result;
static uint32_t edit_token;
#define FIRST_KEY (PERIPHERAL ? 41 : 1)
static zmk_matrix_transform_t transform;

#if PERSIST
static int load_profile(const char *name, size_t len, settings_read_cb read_cb, void *arg) {
    char *end;
    unsigned long index = strtoul(name, &end, 10);
    uint8_t bytes[2 + HALL_KEYS * sizeof(struct endpoints)];
    struct hall_profile record = {0};
    if (name == end || *end || index >= ARRAY_SIZE(profiles) || len > sizeof(bytes) ||
        read_cb(arg, bytes, len) != len || !decode_profile(&record, bytes, len))
        return -EINVAL;
    k_mutex_lock(&lock, K_FOREVER);
    profiles[index] = record;
    if (layout == index)
        cal.count = 0;
    k_mutex_unlock(&lock);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(hall_cal, "hall_cal", NULL, load_profile, NULL, NULL);
#endif

static void apply_key(const struct scanner_config *cfg, int i) {
    struct hall_profile *profile = &profiles[layout];
    struct endpoints p = decode_codes(profile->keys[i]);
    cal.saved[i] = profile->count == cal.count && valid_range(p, cal.span);
    if (cal.saved[i])
        cal.live[i] = p;
    else if (cfg->overrides)
        cal.live[i] = (struct endpoints){cfg->released[i], cfg->bottom[i]};
    else
        cal.live[i] = decode_codes(cfg->defaults);
    filters[i] = (struct hall_filter){0};
    triggers[i] = (struct hall_trigger){0};
    levels[i] = 0;
    cal.keys[i].quiet = 0;
    cal.zeroed[i] = cal.saved[i];
}

static void select_profile(const struct scanner_config *cfg, uint8_t count, uint32_t now) {
    const struct zmk_physical_layout *const *layouts;
    size_t n = zmk_physical_layouts_get_list(&layouts);
    int selected = zmk_physical_layouts_get_selected();
    if (selected < 0 || selected >= n || selected >= ARRAY_SIZE(profiles))
        selected = 0;
    if (cal.count == count && selected == layout)
        return;
    gate = (struct hall_gate){0};
    last_active = now;
    layout = selected;
    transform = n ? layouts[layout]->matrix_transform : NULL;
    cal.count = count;
    cal.span = cfg->span;
    for (int i = 0; i < count; i++)
        apply_key(cfg, i);
    edit_token = 0;
    result = 0;
    cursor = 0;
    begin_window(&cal, STARTUP, now);
}

static int commit_profile(const struct hall_profile *record, uint64_t mask, int offset) {
#if PERSIST || IS_ENABLED(CONFIG_ZMK_HALL_TEST)
#if PERSIST
    char path[20];
    snprintk(path, sizeof(path), "hall_cal/%u", layout);
    int rc = settings_save_one(path, record, profile_size(record->count));
    if (rc)
        return rc;
#endif
    profiles[layout] = *record;
    gate = (struct hall_gate){0};
    for (int i = 0; i < cal.count; i++)
        if (mask & (UINT64_C(1) << i))
            apply_key(active_scanner->config, i);
    cursor = offset;
    return 0;
#else
    return -ENOTSUP;
#endif
}

static int commit_range(int offset, const uint8_t *bytes, int size) {
    struct hall_profile record = profiles[layout];
    if (!update_profile(&record, cal.count, offset, bytes, size, cal.span))
        return -ERANGE;
    uint64_t mask = ((UINT64_C(1) << (size / 2)) - 1) << offset;
    return commit_profile(&record, mask, offset);
}

static int save_profile(bool partial) {
    struct hall_profile record = profiles[layout];
    uint64_t mask;
    int rc = stage_capture(&cal, partial, &record, &mask);
    if (rc)
        return rc;
    rc = commit_profile(&record, mask, cal.target ? cal.target - 1 : 0);
    if (!rc) {
        if (partial)
            for (int i = 0; i < cal.count; i++)
                if (cal.status[i] == CAL_STABLE && !(mask & (UINT64_C(1) << i)))
                    cal.status[i] = CAL_NO_SPAN;
        begin_window(&cal, IDLE, k_uptime_get_32());
    }
    return rc;
}

int hall_local_edit(const struct hall_edit *edit) {
    k_mutex_lock(&lock, K_FOREVER);
    int offset = (int)edit->key - FIRST_KEY;
    int rc;
    if (!active_scanner || !cal.count || cal.phase != IDLE)
        rc = -EBUSY;
    else if (edit->layout != layout || edit->count != cal.count || offset < 0 ||
             edit->size > sizeof(edit->endpoints) || !edit->token)
        rc = -EINVAL;
    else
        rc = commit_range(offset, edit->endpoints, edit->size);
    cal.failed = 0;
    edit_token = edit->token;
    result = rc;
    k_mutex_unlock(&lock);
    return rc;
}

int hall_local_action(enum hall_action action, uint8_t key, uint8_t expected_layout) {
    k_mutex_lock(&lock, K_FOREVER);
    edit_token = 0;
    cal.failed = 0;
    if (!active_scanner || !cal.count || cal.phase == STARTUP)
        result = -EBUSY;
    else if (action == START) {
        if (cal.phase != IDLE)
            result = -EBUSY;
        else if (key &&
                 (expected_layout != layout || key < FIRST_KEY || key >= FIRST_KEY + cal.count))
            result = -EINVAL;
        else {
            cal.target = key ? key - FIRST_KEY + 1 : 0;
            begin_window(&cal, RELEASE, k_uptime_get_32());
            result = 0;
        }
    } else if (action == SAVE || action == SAVE_PARTIAL)
        result = save_profile(action == SAVE_PARTIAL);
    else {
        begin_window(&cal, IDLE, k_uptime_get_32());
        result = 0;
    }
    int rc = result;
    k_mutex_unlock(&lock);
    return rc;
}

static uint8_t position(int row, int column) {
    int pos = transform ? zmk_matrix_transform_row_column_to_position(transform, row, column) : -1;
    return pos < 0 || pos >= 255 ? 255 : pos;
}

#if IS_ENABLED(CONFIG_ZMK_HALL_INPUT)
// Normal bindings carry a position in the active physical layout. Extra
// bindings carry a global Hall key ID above HALL_EXTRA_POSITION.
uint8_t hall_travel(uint32_t pos) {
    uint8_t level = 0;
    k_mutex_lock(&lock, K_FOREVER);
    if (active_scanner && cal.phase == IDLE && gate.enabled && !hall_adc_monitoring()) {
        for (int i = 0; i < cal.count; i++) {
            if (pos != HALL_EXTRA_POSITION + (PERIPHERAL ? HALL_KEYS : 0) + i + 1 &&
                (pos >= 255 || position(0, i) != pos))
                continue;
            level = levels[i];
            break;
        }
    }
    k_mutex_unlock(&lock);
    return level <= 100 ? level : 0;
}
#endif

bool hall_read_page(struct hall_page *page) {
    if (k_mutex_lock(&lock, K_NO_WAIT))
        return false;
    if (!active_scanner || !cal.count) {
        k_mutex_unlock(&lock);
        return false;
    }
    page->first = (PERIPHERAL ? 41 : 1) + cursor;
    page->count = cal.count;
    page->phase = cal.phase;
    page->layout = layout;
    int target = cal.failed ? cal.failed : cal.target;
    page->target = target ? FIRST_KEY + target - 1 : 0;
    page->min_span = cal.span;
    page->token = edit_token;
    page->saved = true;
    for (int i = 0; i < cal.count; i++)
        page->saved &= cal.saved[i];
    page->result = result;
    int pending = pending_key(&cal, REQUIRE_SAVED);
    page->pending_key = pending ? FIRST_KEY + pending - 1 : 0;
    page->size = MIN(ARRAY_SIZE(page->records), cal.count - cursor);
    for (int j = 0; j < page->size; j++, cursor++) {
        int i = cursor;
        bool capturing = cal.phase == CAPTURE && (!cal.target || i + 1 == cal.target);
        struct endpoints p = capturing ? cal.draft[i] : effective_range(&cal, i);
        page->filtered[j] = filtered[i];
        page->noise[j] = cal.noise[i];
        page->status[j] = calibration_status(&cal, i);
        uint8_t level = capturing ? hall_level(samples[i], p.up, p.down, cal.span) : levels[i];
        bool fault = !samples[i] || samples[i] >= 4095 ||
                     (capturing ? cal.keys[i].clipped : level == HALL_FAULT);
        struct hall_codes stored = cal.saved[i] ? profiles[layout].keys[i] : (struct hall_codes){0};
        page->records[j] =
            (struct hall_record){samples[i], p.up,  p.down,    position(0, i), cal.saved[i],
                                 level,      fault, stored.up, stored.down};
    }
    if (cursor == cal.count)
        cursor = 0;
    k_mutex_unlock(&lock);
    return true;
}

static void emit(uint8_t action, uint8_t col, bool pressed) {
    struct scanner_data *data = active_scanner->data;
    if (action)
        hall_extra(col, pressed);
    else
        data->listener(active_scanner, 0, col, pressed);
}

static void run(void *arg, void *unused1, void *unused2) {
    struct hall_pair limits[HALL_KEYS];
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
    int16_t depths[HALL_KEYS];
#endif
    for (;;) {
        k_sem_take(&wake, K_FOREVER);
        for (;;) {
            k_mutex_lock(&lock, K_FOREVER);
            if (!active_scanner) {
                k_mutex_unlock(&lock);
                break;
            }
            const struct scanner_config *cfg = active_scanner->config;
            const struct hall_backend_api *api = cfg->sensor->api;
            int64_t frame_start = k_uptime_ticks();
            int rc = api->scan(cfg->sensor, samples);
            uint32_t now = k_uptime_get_32();
            if (rc < 0 || rc > api->count)
                memset(samples, 0, sizeof(samples));
            else
                select_profile(cfg, rc ? rc : api->count, now);
            if (cal.phase >= RELEASE && now - cal.started >= 180000) {
                begin_window(&cal, IDLE, now);
                result = -ETIMEDOUT;
            }
            uint8_t prior_filter = tuning.filter;
            hall_read_bank(HALL_LOCAL, limits, &tuning);
            for (int i = 0; i < cal.count; i++)
                cal.polarity[i] = limits[i].polarity;
            if (!calibrate(&cal, samples, stages, now))
                result = cal.failed_rail ? -ERANGE : -EAGAIN;
            if (prior_filter != tuning.filter)
                memset(filters, 0, sizeof(filters));
            bool released = true;
            for (int i = 0; i < api->count; i++) {
                struct endpoints p = effective_range(&cal, i);
                filtered[i] = hall_filter_sample(&filters[i], samples[i], tuning.filter);
                int depth =
                    i < cal.count ? hall_curve(filtered[i], p.up, p.down, cal.span, &tuning) : -1;
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
                depths[i] = depth;
#endif
                levels[i] = i >= cal.count ? 0 : hall_depth(depth, &tuning);
                if (i < cal.count && levels[i] >= 3)
                    released = false;
            }
            bool allowed = cal.count && cal.phase == IDLE && !pending_key(&cal, REQUIRE_SAVED) &&
                           !hall_adc_monitoring();
            gate_update(&gate, allowed, released, now);
            if (!gate.enabled || !released)
                last_active = now;
            for (int i = 0; i < api->count; i++) {
                hall_step_timed(&stages[i], i, gate.enabled ? levels[i] : HALL_FAULT, limits[i],
                                emit, &triggers[i], tuning.hysteresis, tuning.rapid[i],
                                tuning.exclusive_ms[i], now);
                if (stages[i])
                    last_active = now;
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
                report_height(i, gate.enabled ? depths[i] : -1, cfg);
#endif
            }
            uint32_t delay = now - last_active >= 1000 ? cfg->idle_ms : cfg->poll_ms;
            hall_publish(levels, stages, cal.count);
            k_mutex_unlock(&lock);
            // Include acquisition and processing in the target period. If late,
            // sleep at least one tick to avoid starving the rest of the system.
            int64_t left = k_ms_to_ticks_ceil64(delay) - (k_uptime_ticks() - frame_start);
            k_sleep(K_TICKS(left > 0 ? left : 1));
        }
    }
}

static int configure(const struct device *dev, kscan_callback_t callback) {
    if (!callback) {
        return -EINVAL;
    }
    k_mutex_lock(&lock, K_FOREVER);
    struct scanner_data *data = dev->data;
    data->listener = callback;
    k_mutex_unlock(&lock);
    return 0;
}

static int enable(const struct device *dev) {
    k_mutex_lock(&lock, K_FOREVER);
    const struct scanner_data *data = dev->data;
    int rc = !data->listener ? -EINVAL : active_scanner && active_scanner != dev ? -EBUSY : 0;
    if (!rc)
        active_scanner = dev;
    k_mutex_unlock(&lock);
    if (!rc) {
        k_sem_give(&wake);
    }
    return rc;
}

static int disable(const struct device *dev) {
    /* Wait for the active frame to park the bus before returning. */
    k_mutex_lock(&lock, K_FOREVER);
    if (active_scanner != dev) {
        k_mutex_unlock(&lock);
        return 0;
    }
    const struct scanner_config *cfg = dev->config;
    const struct hall_backend_api *api = cfg->sensor->api;
    cal.count = 0;
    struct hall_pair limits[HALL_KEYS];
    hall_read_bank(HALL_LOCAL, limits, &tuning);
    for (int i = 0; i < api->count; i++) {
        triggers[i] = (struct hall_trigger){0};
        hall_step(&stages[i], i, HALL_FAULT, limits[i], emit);
#if IS_ENABLED(CONFIG_ZMK_HALL_HE_EVENTS)
        report_height(i, -1, cfg);
        last_height[i] = 0;
#endif
    }
    gate = (struct hall_gate){0};
    active_scanner = NULL;
    uint8_t clear[HALL_KEYS] = {0};
    hall_publish(clear, NULL, api->count);
    k_mutex_unlock(&lock);
#if IS_ENABLED(CONFIG_ZMK_HALL_INPUT) && !PERIPHERAL
    // Motion timers acquire the scan lock while sampling.
    hall_motion_reset();
#endif
    return 0;
}

static int init(const struct device *dev) {
    const struct scanner_config *cfg = dev->config;
    if (!device_is_ready(cfg->sensor)) {
        return -ENODEV;
    }
    const struct hall_backend_api *api = cfg->sensor->api;
    if (!api->count || api->count > HALL_KEYS || (cfg->overrides && api->count != cfg->overrides)) {
        return -EINVAL;
    }
    return 0;
}

static int start_worker(void) {
    k_thread_create(&worker, stack, K_THREAD_STACK_SIZEOF(stack), run, NULL, NULL, NULL,
                    K_PRIO_PREEMPT(5), 0, K_NO_WAIT);
    return 0;
}

static const struct kscan_driver_api driver = {
    .config = configure,
    .enable_callback = enable,
    .disable_callback = disable,
};
SYS_INIT(start_worker, POST_KERNEL, 91);

#define SCANNER_DEFINE(n)                                                                          \
    BUILD_ASSERT(DT_INST_PROP_LEN_OR(n, released, 0) == DT_INST_PROP_LEN_OR(n, bottom, 0));        \
    BUILD_ASSERT(DT_INST_PROP_LEN_OR(n, released, 0) <= HALL_KEYS);                                \
    BUILD_ASSERT(DT_INST_PROP(n, min_span) > 0 && DT_INST_PROP(n, min_span) < 4095 &&              \
                 DT_INST_PROP(n, poll_ms) > 0);                                                    \
    BUILD_ASSERT(DT_INST_PROP_OR(n, wait_period_press, 1) > 0 &&                                   \
                 DT_INST_PROP_OR(n, wait_period_idle, 1) > 0 &&                                    \
                 DT_INST_PROP(n, switch_height) <= 10000);                                         \
    BUILD_ASSERT(DT_INST_PROP(n, default_released) <= 255 &&                                       \
                 DT_INST_PROP(n, default_bottom) <= 255);                                          \
    static const struct scanner_config config_##n = {                                              \
        .sensor = DEVICE_DT_GET(DT_INST_PHANDLE(n, sensor)),                                       \
        .overrides = DT_INST_PROP_LEN_OR(n, released, 0),                                          \
        .released = (const uint16_t[])DT_INST_PROP_OR(n, released, {0}),                           \
        .bottom = (const uint16_t[])DT_INST_PROP_OR(n, bottom, {0}),                               \
        .defaults = {DT_INST_PROP(n, default_released), DT_INST_PROP(n, default_bottom)},          \
        .span = DT_INST_PROP(n, min_span),                                                         \
        .poll_ms = DT_INST_PROP_OR(n, wait_period_press, DT_INST_PROP(n, poll_ms)),                \
        .idle_ms = DT_INST_PROP_OR(                                                                \
            n, wait_period_idle, DT_INST_PROP_OR(n, wait_period_press, DT_INST_PROP(n, poll_ms))), \
        .stroke = DT_INST_PROP(n, switch_height),                                                  \
    };                                                                                             \
    static struct scanner_data data_##n;                                                           \
    DEVICE_DT_INST_DEFINE(n, init, NULL, &data_##n, &config_##n, POST_KERNEL, 90, &driver);
DT_INST_FOREACH_STATUS_OKAY(SCANNER_DEFINE)
