// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_hall_kscan
#include <zephyr/drivers/kscan.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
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
    uint32_t poll_ms;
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
static uint16_t samples[HALL_KEYS];
static uint8_t layout, cursor;
static int result;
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

static void select_profile(const struct scanner_config *cfg, uint8_t count, uint32_t now) {
    const struct zmk_physical_layout *const *layouts;
    size_t n = zmk_physical_layouts_get_list(&layouts);
    int selected = zmk_physical_layouts_get_selected();
    if (selected < 0 || selected >= n || selected >= ARRAY_SIZE(profiles))
        selected = 0;
    if (cal.count == count && selected == layout)
        return;
    layout = selected;
    transform = n ? layouts[layout]->matrix_transform : NULL;
    cal.count = count;
    cal.span = cfg->span;
    cal.saved = profiles[layout].count == count;
    for (int i = 0; cal.saved && i < count; i++)
        cal.saved = valid_range(decode_codes(profiles[layout].keys[i]), cal.span);
    for (int i = 0; i < count; i++) {
        if (cal.saved)
            cal.live[i] = decode_codes(profiles[layout].keys[i]);
        else if (cfg->overrides)
            cal.live[i] = (struct endpoints){cfg->released[i], cfg->bottom[i]};
        else
            cal.live[i] = decode_codes(cfg->defaults);
    }
    result = 0;
    cursor = 0;
    begin_window(&cal, STARTUP, now);
}

static int save_profile(void) {
    if (!ready_to_save(&cal))
        return -EAGAIN;
#if PERSIST
    struct hall_profile record = {.version = 2, .count = cal.count};
    for (int i = 0; i < cal.count; i++) {
        record.keys[i] = encode_codes(cal.draft[i]);
        if (!valid_range(decode_codes(record.keys[i]), cal.span))
            return -ERANGE;
    }
    char path[20];
    snprintk(path, sizeof(path), "hall_cal/%u", layout);
    int rc = settings_save_one(path, &record, profile_size(record.count));
    if (rc)
        return rc;
    profiles[layout] = record;
    cal.saved = true;
    for (int i = 0; i < cal.count; i++)
        cal.live[i] = decode_codes(record.keys[i]);
    begin_window(&cal, IDLE, 0);
    return 0;
#else
    return -ENOTSUP;
#endif
}

int hall_local_action(enum hall_action action) {
    k_mutex_lock(&lock, K_FOREVER);
    if (!active_scanner || !cal.count || cal.phase == STARTUP)
        result = -EBUSY;
    else if (action == START) {
        begin_window(&cal, RELEASE, k_uptime_get_32());
        result = 0;
    } else if (action == SAVE)
        result = save_profile();
    else {
        begin_window(&cal, IDLE, 0);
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
    if (active_scanner && cal.phase == IDLE) {
        for (int i = 0; i < cal.count; i++) {
            if (pos != HALL_EXTRA_POSITION + (PERIPHERAL ? HALL_KEYS : 0) + i + 1 &&
                (pos >= 255 || position(0, i) != pos))
                continue;
            struct endpoints p = effective_range(&cal, i);
            level = hall_level(samples[i], p.up, p.down, cal.span);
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
    page->saved = cal.saved;
    page->result = result;
    page->size = MIN(ARRAY_SIZE(page->records), cal.count - cursor);
    for (int j = 0; j < page->size; j++, cursor++) {
        int i = cursor;
        struct endpoints p = cal.phase == CAPTURE ? cal.draft[i] : effective_range(&cal, i);
        uint8_t level = hall_level(samples[i], p.up, p.down, cal.span);
        bool fault = !samples[i] || samples[i] >= 4095 ||
                     (cal.phase == CAPTURE ? cal.keys[i].clipped : level == HALL_FAULT);
        page->records[j] =
            (struct hall_record){samples[i], p.up, p.down, position(0, i), 0, level, fault};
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
    uint8_t levels[HALL_KEYS];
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
            hall_thresholds(limits);
            for (int i = 0; i < cal.count; i++)
                cal.polarity[i] = limits[i].polarity;
            if (!calibrate(&cal, samples, stages, now))
                result = -EINVAL;
            for (int i = 0; i < api->count; i++) {
                struct endpoints p = effective_range(&cal, i);
                levels[i] = i >= cal.count ? 0 : hall_level(samples[i], p.up, p.down, cal.span);
                hall_step(&stages[i], i, cal.phase == IDLE ? levels[i] : HALL_FAULT, limits[i],
                          emit);
            }
            hall_publish(levels, cal.count);
            k_mutex_unlock(&lock);
            k_msleep(cfg->poll_ms);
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
    hall_thresholds(limits);
    for (int i = 0; i < api->count; i++) {
        hall_step(&stages[i], i, HALL_FAULT, limits[i], emit);
    }
    active_scanner = NULL;
    uint8_t clear[HALL_KEYS] = {0};
    hall_publish(clear, api->count);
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
    BUILD_ASSERT(DT_INST_PROP(n, default_released) <= 255 &&                                       \
                 DT_INST_PROP(n, default_bottom) <= 255);                                          \
    static const struct scanner_config config_##n = {                                              \
        .sensor = DEVICE_DT_GET(DT_INST_PHANDLE(n, sensor)),                                       \
        .overrides = DT_INST_PROP_LEN_OR(n, released, 0),                                          \
        .released = (const uint16_t[])DT_INST_PROP_OR(n, released, {0}),                           \
        .bottom = (const uint16_t[])DT_INST_PROP_OR(n, bottom, {0}),                               \
        .defaults = {DT_INST_PROP(n, default_released), DT_INST_PROP(n, default_bottom)},          \
        .span = DT_INST_PROP(n, min_span),                                                         \
        .poll_ms = DT_INST_PROP(n, poll_ms),                                                       \
    };                                                                                             \
    static struct scanner_data data_##n;                                                           \
    DEVICE_DT_INST_DEFINE(n, init, NULL, &data_##n, &config_##n, POST_KERNEL, 90, &driver);
DT_INST_FOREACH_STATUS_OKAY(SCANNER_DEFINE)
