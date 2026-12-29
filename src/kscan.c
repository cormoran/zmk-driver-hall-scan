// SPDX-License-Identifier: MIT
#define DT_DRV_COMPAT cormoran_hall_kscan
#include <zephyr/drivers/kscan.h>
#include <zephyr/kernel.h>
#include <cormoran/hall/backend.h>
#include <cormoran/hall/calibration.h>
#include <cormoran/hall/diagnostics.h>
#include <zephyr/settings/settings.h>
#include <zmk/physical_layouts.h>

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
static K_THREAD_STACK_DEFINE(stack, 2048);

#define PERSIST (IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE))
#define PERIPHERAL (IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL))
struct stored {
    uint8_t version, count;
    struct endpoints keys[COUNT];
};
static struct stored profiles[DT_NUM_INST_STATUS_OKAY(zmk_physical_layout) + 1];
static struct calibration cal;
static uint16_t samples[COUNT];
static uint8_t layout, cursor;
static int result;
static zmk_matrix_transform_t transform;

#if PERSIST
static int load_profile(const char *name, size_t len, settings_read_cb read_cb, void *arg) {
    char *end;
    unsigned long index = strtoul(name, &end, 10);
    struct stored record;
    if (name == end || *end || index >= ARRAY_SIZE(profiles) || len != sizeof(record) ||
        read_cb(arg, &record, len) != len || record.version != 1 || !record.count ||
        record.count > COUNT)
        return -EINVAL;
    for (int i = 0; i < record.count; i++)
        if (!valid_range(record.keys[i], PROP(min_span)))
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

static void select_profile(uint8_t count, uint32_t now) {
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
    cal.span = PROP(min_span);
    cal.saved = profiles[layout].count == count;
    for (int i = 0; i < count; i++) {
        cal.live[i] =
            cal.saved ? profiles[layout].keys[i] : (struct endpoints){released[i], bottom[i]};
    }
    result = 0;
    cursor = 0;
    begin_window(&cal, STARTUP, now);
}

static int save_profile(void) {
    if (!ready_to_save(&cal))
        return -EAGAIN;
#if PERSIST
    struct stored record = {.version = 1, .count = cal.count};
    memcpy(record.keys, cal.draft, sizeof(record.keys));
    char path[20];
    snprintk(path, sizeof(path), "hall_cal/%u", layout);
    int rc = settings_save_one(path, &record, sizeof(record));
    if (rc)
        return rc;
    profiles[layout] = record;
    cal.saved = true;
    memcpy(cal.live, cal.draft, sizeof(cal.live));
    begin_window(&cal, IDLE, 0);
    return 0;
#else
    return -ENOTSUP;
#endif
}

int hall_local_action(enum hall_action action) {
    k_mutex_lock(&lock, K_FOREVER);
    if (!enabled || !cal.count || cal.phase == STARTUP)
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

bool hall_read_page(struct hall_page *page) {
    if (k_mutex_lock(&lock, K_NO_WAIT))
        return false;
    if (!enabled || !cal.count) {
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
        struct endpoints p = cal.phase == CAPTURE ? cal.draft[i] : cal.live[i];
        uint8_t level = hall_level(samples[i], p.up, p.down, cal.span);
        bool fault = !samples[i] || samples[i] >= 4095 ||
                     (cal.phase == CAPTURE ? cal.keys[i].clipped : level == HALL_FAULT);
        page->records[j] = (struct hall_record){samples[i],     p.up,  p.down, position(0, i),
                                                position(1, i), level, fault};
    }
    if (cursor == cal.count)
        cursor = 0;
    k_mutex_unlock(&lock);
    return true;
}

static void emit(uint8_t row, uint8_t col, bool pressed) {
    listener(DEVICE_DT_GET(SCANNER), row, col, pressed);
}

static void run(void *arg, void *unused1, void *unused2) {
    const struct hall_backend_api *api = sensor->api;
    const int first = IS_ENABLED(CONFIG_ZMK_SPLIT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
                          ? HALL_KEYS + 1
                          : 1;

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
            uint32_t now = k_uptime_get_32();
            if (rc < 0 || rc > COUNT)
                memset(samples, 0, sizeof(samples));
            else
                select_profile(rc ? rc : COUNT, now);
            if (cal.phase >= RELEASE && now - cal.started >= 180000) {
                begin_window(&cal, IDLE, now);
                result = -ETIMEDOUT;
            }
            if (!calibrate(&cal, samples, stages, now))
                result = -EINVAL;
            for (int i = 0; i < COUNT; i++) {
                levels[i] = i >= cal.count ? 0
                                           : hall_level(samples[i], cal.live[i].up,
                                                        cal.live[i].down, cal.span);
                hall_step(&stages[i], i, cal.phase == IDLE ? levels[i] : HALL_FAULT,
                          hall_get(first + i), emit);
            }
            hall_publish(levels, cal.count);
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
    cal.count = 0;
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
