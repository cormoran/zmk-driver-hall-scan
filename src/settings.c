// SPDX-License-Identifier: MIT
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/byteorder.h>
#include <cormoran/hall/core.h>
#include <cormoran/hall/tuning.h>

#define DEFAULT_PRIMARY 25

// Rapid Trigger is either off in both directions or enabled in both.
static inline bool valid_rapid(uint8_t rapid) { return !rapid || ((rapid >> 4) && (rapid & 15)); }

static inline bool valid_tuning(const struct hall_tuning *t) {
    return t->filter <= 3 && (!t->stroke_um || (t->stroke_um >= 1000 && t->stroke_um <= 10000)) &&
           t->top <= 30 && t->bottom <= 30 && t->hysteresis >= 1 && t->hysteresis <= 10 &&
           t->curve25 && t->curve25 < t->curve50 && t->curve50 < t->curve75 && t->curve75 < 100;
}

#if IS_ENABLED(CONFIG_ZMK_HALL_STUDIO_RPC)
#include <cormoran/zmk/custom_settings.h>
#include <drivers/behavior.h>
#include <zmk/behavior.h>
#include <zmk/keymap.h>

/* Pages share one pool. The page limit bounds stack usage and the size of
 * an individual settings write, not the amount reserved for a key. */
#if CONFIG_ZMK_CUSTOM_SETTINGS_LARGE_VALUE_MAX_SIZE >= 140
#define PAGE_KEYS 10
#define PAGES 8
#else
#define PAGE_KEYS 4
#define PAGES 20
#endif
#define PAGE_BYTES (14 * PAGE_KEYS)
#define HALL_EMPTY ((struct zmk_custom_setting_value){.type = ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES})
ZMK_CUSTOM_SETTING_LARGE_POOL_DEFINE(hall_pool, CONFIG_ZMK_HALL_POOL_SIZE);
#define HALL_PAGE(n, _)                                                                            \
    ZMK_CUSTOM_SETTING_DEFINE_POOLED(                                                              \
        hall_page_##n, PAGE_BYTES, hall_pool, "cormoran__hall", "keys" #n,                         \
        ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES, HALL_EMPTY,                                           \
        ZMK_CUSTOM_SETTING_CONFIDENTIALITY_DEVICE_PRIVATE, ZMK_CUSTOM_SETTING_PERMISSION_SECURE,   \
        ZMK_CUSTOM_SETTING_PERMISSION_SECURE, ZMK_CUSTOM_SETTING_NO_CONSTRAINT);
LISTIFY(PAGES, HALL_PAGE, ())
#define REF(n, _) &hall_page_##n
static const struct zmk_custom_setting *const pages[] = {LISTIFY(PAGES, REF, (, ))};
ZMK_CUSTOM_SETTING_DEFINE_POOLED(hall_default, 2, hall_pool, "cormoran__hall", "primary",
                                 ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES, HALL_EMPTY,
                                 ZMK_CUSTOM_SETTING_CONFIDENTIALITY_DEVICE_PRIVATE,
                                 ZMK_CUSTOM_SETTING_PERMISSION_SECURE,
                                 ZMK_CUSTOM_SETTING_PERMISSION_SECURE,
                                 ZMK_CUSTOM_SETTING_NO_CONSTRAINT);

#if IS_ENABLED(CONFIG_ZMK_HALL_TEST)
size_t hall_test_used(void) { return zmk_custom_setting_large_pool_used(&hall_pool); }
#endif

static K_MUTEX_DEFINE(edit_lock);
static uint8_t held[2 * HALL_KEYS / 8];

static bool valid(uint32_t n) { return n >= 3 && n <= 100; }
static struct hall_setting defaults(void) {
    uint8_t data[2] = {0};
    if (zmk_custom_setting_read_into(&hall_default, data, sizeof(data), NULL, NULL) ||
        !valid(data[0]) || data[1] > HALL_AUTOMATIC)
        return (struct hall_setting){.primary = DEFAULT_PRIMARY};
    return (struct hall_setting){.primary = data[0], .polarity = data[1]};
}

// Preserve existing key IDs 1..80. For an explicit polarity use a page-local
// slot in one of three spare ID ranges. Bit 7 still marks an extra binding.
#define LAST_KEY (2 * HALL_KEYS)
BUILD_ASSERT(LAST_KEY + HALL_AUTOMATIC * PAGE_KEYS <= 127);
static uint8_t polarity(uint8_t id) {
    id &= 127;
    return id <= LAST_KEY ? 0 : 1 + (id - LAST_KEY - 1) / PAGE_KEYS;
}
static int key_index(int page, uint8_t id) {
    id &= 127;
    return id <= LAST_KEY ? (int)id - 1 : page * PAGE_KEYS + (id - LAST_KEY - 1) % PAGE_KEYS;
}

struct page {
    uint8_t bytes[PAGE_BYTES];
    size_t len;
};
// A normal extra uses 13 bytes. Bit 7 of the primary threshold signals
// one trailing decision-window byte only for an exclusive binding.
static bool has_extra(const uint8_t *p) { return p[0] & 128; }
static uint8_t primary(const uint8_t *p) { return p[1] & 127; }
static int width(const uint8_t *p) { return has_extra(p) ? (p[1] & 128 ? 14 : 13) : 2; }
static int load_page(int index, struct page *page) {
    int rc = zmk_custom_setting_read_into(pages[index], page->bytes, sizeof(page->bytes),
                                          &page->len, NULL);
    if (rc)
        return rc;
    unsigned seen = 0;
    for (size_t i = 0; i < page->len;) {
        uint8_t *p = page->bytes + i;
        int key = key_index(index, p[0]);
        if (polarity(p[0]) > HALL_AUTOMATIC || key < 0 || key / PAGE_KEYS != index ||
            i + 2 > page->len || i + width(p) > page->len || (seen & BIT(key % PAGE_KEYS)) ||
            (primary(p) && !valid(primary(p))) ||
            (has_extra(p) ? !valid(p[2]) || p[2] == primary(p) : !p[1] && !polarity(p[0])) ||
            ((p[1] & 128) && (!has_extra(p) || !p[13] || p[13] > 250)))
            return -EINVAL;
        seen |= BIT(key % PAGE_KEYS);
        i += width(p);
    }
    return 0;
}

static size_t find_key(const struct page *page, uint8_t key) {
    size_t i = 0;
    while (i < page->len && key_index((key - 1) / PAGE_KEYS, page->bytes[i]) != key - 1)
        i += width(page->bytes + i);
    return i;
}

struct hall_setting hall_read(uint8_t key) {
    if (!key)
        return defaults();
    struct page page;
    struct hall_setting s = {0};
    if (key > 2 * HALL_KEYS || load_page((key - 1) / PAGE_KEYS, &page))
        return s;
    size_t i = find_key(&page, key);
    if (i == page.len)
        return s;
    const uint8_t *p = page.bytes + i;
    s.primary = primary(p);
    s.polarity = polarity(p[0]);
    if (has_extra(p)) {
        s.exclusive_ms = width(p) == 14 ? p[13] : 0;
        s.extra = p[2];
        s.behavior_id = sys_get_le16(p + 3);
        s.param1 = sys_get_le32(p + 5);
        s.param2 = sys_get_le32(p + 9);
    }
    return s;
}

static struct zmk_behavior_binding binding(struct hall_setting s) {
    return (struct zmk_behavior_binding){
        .behavior_dev = zmk_behavior_find_behavior_name_from_local_id(s.behavior_id),
        .param1 = s.param1,
        .param2 = s.param2,
    };
}

#define MODE                                                                                       \
    (IS_ENABLED(CONFIG_SETTINGS_NONE) ? ZMK_CUSTOM_SETTING_WRITE_MODE_MEMORY                       \
                                      : ZMK_CUSTOM_SETTING_WRITE_MODE_PERSIST)
// A failed flash save may have already updated the custom-settings RAM value.
// Restore the previous payload before reporting the failure to Studio.
static int store(const struct zmk_custom_setting *setting, const uint8_t *data, size_t size) {
    struct page old;
    int rc = zmk_custom_setting_read_into(setting, old.bytes, sizeof(old.bytes), &old.len, NULL);
    if (rc)
        return rc;
    rc = zmk_custom_setting_write_bytes(setting, data, size, MODE);
    if (rc) {
        zmk_custom_setting_write_bytes(setting, old.bytes, old.len,
                                       ZMK_CUSTOM_SETTING_WRITE_MODE_MEMORY);
    }
    return rc;
}

// The global record is the first ten bytes through rapid[0]. Use little-endian
// for the only multi-byte field. The same pool also holds key bindings.
#define TUNING_BYTES 10
BUILD_ASSERT(offsetof(struct hall_tuning, rapid) == TUNING_BYTES - 1);
#define TUNING_SETTING(symbol, bytes, name)                                                        \
    ZMK_CUSTOM_SETTING_DEFINE_POOLED(                                                              \
        symbol, bytes, hall_pool, "cormoran__hall", name, ZMK_CUSTOM_SETTING_VALUE_TYPE_BYTES,     \
        HALL_EMPTY, ZMK_CUSTOM_SETTING_CONFIDENTIALITY_DEVICE_PRIVATE,                             \
        ZMK_CUSTOM_SETTING_PERMISSION_SECURE, ZMK_CUSTOM_SETTING_PERMISSION_SECURE,                \
        ZMK_CUSTOM_SETTING_NO_CONSTRAINT)
TUNING_SETTING(global_tuning, TUNING_BYTES, "tuning");

// Two sparse pages per bank fit even the smaller 64-byte settings limit.
// Store a key and packed sensitivities so an explicit off differs from absence.
#define RAPID_KEYS (HALL_KEYS / 2)
BUILD_ASSERT(PAGE_BYTES >= 2 * RAPID_KEYS);
#define RAPID_PAGE(n, _) TUNING_SETTING(rapid_##n, 2 * RAPID_KEYS, "rapid" #n);
LISTIFY(4, RAPID_PAGE, ())
#define RAPID_REF(n, _) &rapid_##n
static const struct zmk_custom_setting *const rapid_pages[] = {LISTIFY(4, RAPID_REF, (, ))};

static int load_tuning(struct hall_tuning *out) {
    size_t len;
    *out = (struct hall_tuning)HALL_TUNING_DEFAULT;
    int rc = zmk_custom_setting_read_into(&global_tuning, out, TUNING_BYTES, &len, NULL);
    if (rc || !len)
        return rc;
    out->stroke_um = sys_le16_to_cpu(out->stroke_um);
    return len == TUNING_BYTES && valid_tuning(out) && valid_rapid(out->rapid[0]) ? 0 : -EINVAL;
}

static int load_rapid(int index, struct page *page) {
    int rc = zmk_custom_setting_read_into(rapid_pages[index], page->bytes, 2 * RAPID_KEYS,
                                          &page->len, NULL);
    if (rc)
        return rc;
    if (page->len % 2)
        return -EINVAL;
    uint32_t seen = 0;
    for (size_t i = 0; i < page->len; i += 2) {
        int slot = page->bytes[i] - 1 - index * RAPID_KEYS;
        if (slot < 0 || slot >= RAPID_KEYS || (seen & BIT(slot)) ||
            !valid_rapid(page->bytes[i + 1]))
            return -EINVAL;
        seen |= BIT(slot);
    }
    return 0;
}

static size_t rapid_offset(const struct page *page, uint8_t key) {
    size_t i = 0;
    while (i < page->len && page->bytes[i] != key)
        i += 2;
    return i;
}

int hall_tuning_get(uint8_t key, struct hall_tuning *out, bool *overridden) {
    if (key > LAST_KEY)
        return -EINVAL;
    *overridden = false;
    int rc = load_tuning(out);
    if (!key || rc)
        return rc;
    struct page page;
    rc = load_rapid((key - 1) / RAPID_KEYS, &page);
    if (rc)
        return rc;
    size_t i = rapid_offset(&page, key);
    if (i < page.len) {
        *overridden = true;
        out->rapid[0] = page.bytes[i + 1];
    }
    return 0;
}

static int update_tuning(uint8_t key, const struct hall_tuning *profile) {
    if (key > LAST_KEY || (profile && !valid_rapid(profile->rapid[0])))
        return -EINVAL;
    if (!key) {
        if (!profile || !valid_tuning(profile))
            return -EINVAL;
        struct hall_tuning defaults = HALL_TUNING_DEFAULT;
        uint8_t data[TUNING_BYTES];
        memcpy(data, profile, sizeof(data));
        sys_put_le16(profile->stroke_um, data);
        return store(&global_tuning, data,
                     memcmp(data, &defaults, sizeof(data)) ? sizeof(data) : 0);
    }
    struct page page;
    int index = (key - 1) / RAPID_KEYS;
    int rc = load_rapid(index, &page);
    if (rc)
        return rc;
    size_t i = rapid_offset(&page, key);
    if (profile) {
        page.bytes[i] = key;
        page.bytes[i + 1] = profile->rapid[0];
        if (i == page.len)
            page.len += 2;
    } else if (i < page.len) {
        page.len -= 2;
        memmove(page.bytes + i, page.bytes + i + 2, page.len - i);
    } else {
        return 0;
    }
    return store(rapid_pages[index], page.bytes, page.len);
}

int hall_tuning_set(uint8_t key, const struct hall_tuning *profile) {
    k_mutex_lock(&edit_lock, K_FOREVER);
    int rc = update_tuning(key, profile);
    k_mutex_unlock(&edit_lock);
    if (!rc)
        hall_sync();
    return rc;
}

static void tuning_bank(struct hall_tuning *out, int bank) {
    if (load_tuning(out))
        *out = (struct hall_tuning)HALL_TUNING_DEFAULT;
    memset(out->rapid, out->rapid[0], HALL_KEYS);
    struct page page;
    for (int j = 0; j < 2; j++) {
        if (load_rapid(2 * bank + j, &page))
            continue;
        for (size_t i = 0; i < page.len; i += 2)
            out->rapid[page.bytes[i] - 1 - bank * HALL_KEYS] = page.bytes[i + 1];
    }
    for (int j = 0; j < HALL_KEYS / PAGE_KEYS; j++) {
        int index = bank * (HALL_KEYS / PAGE_KEYS) + j;
        if (load_page(index, &page))
            continue;
        for (size_t i = 0; i < page.len;) {
            const uint8_t *p = page.bytes + i;
            if (width(p) == 14)
                out->exclusive_ms[key_index(index, *p) - bank * HALL_KEYS] = p[13];
            i += width(p);
        }
    }
}

void hall_tuning_read(struct hall_tuning *out) { tuning_bank(out, 0); }
void hall_tuning_export(struct hall_tuning *out) { tuning_bank(out, 1); }

static int update(uint32_t key, struct hall_setting s) {
    if (s.exclusive_ms > 250 || (s.exclusive_ms && !s.extra) || s.polarity > HALL_AUTOMATIC ||
        key > 2 * HALL_KEYS || (s.primary && !valid(s.primary)))
        return -EINVAL;
    struct page page;
    if (!key) {
        if (!s.primary || s.extra)
            return -EINVAL;
        for (int j = 0; j < PAGES; j++) {
            int rc = load_page(j, &page);
            if (rc)
                return rc;
            for (size_t i = 0; i < page.len;) {
                const uint8_t *p = page.bytes + i;
                if (has_extra(p) && !primary(p) && p[2] == s.primary)
                    return -EEXIST;
                i += width(p);
            }
        }
        uint8_t value[] = {s.primary, s.polarity};
        return store(&hall_default, value, s.polarity ? 2 : 1);
    }
    if (held[(key - 1) / 8] & BIT((key - 1) % 8))
        return -EBUSY;
    if (s.extra) {
        if (!valid(s.extra) || s.extra == (s.primary ? s.primary : defaults().primary) ||
            s.behavior_id >= UINT16_MAX)
            return -EINVAL;
        struct zmk_behavior_binding b = binding(s);
        if (!b.behavior_dev || zmk_behavior_validate_binding(&b) < 0)
            return -EINVAL;
    }
    int index = (key - 1) / PAGE_KEYS;
    int rc = load_page(index, &page);
    if (rc)
        return rc;
    size_t i = find_key(&page, key);
    uint8_t *p = page.bytes + i;
    if (i < page.len) {
        int n = width(p);
        page.len -= n;
        memmove(p, p + n, page.len - i);
    }
    if (s.primary || s.extra || s.polarity) {
        p = page.bytes + page.len;
        uint8_t id =
            s.polarity ? LAST_KEY + 1 + (s.polarity - 1) * PAGE_KEYS + (key - 1) % PAGE_KEYS : key;
        p[0] = id | (s.extra ? 128 : 0);
        p[1] = s.primary | (s.exclusive_ms ? 128 : 0);
        if (s.exclusive_ms)
            p[13] = s.exclusive_ms;
        if (s.extra) {
            p[2] = s.extra;
            sys_put_le16(s.behavior_id, p + 3);
            sys_put_le32(s.param1, p + 5);
            sys_put_le32(s.param2, p + 9);
        }
        page.len += width(p);
    }
    return store(pages[index], page.bytes, page.len);
}

int hall_set(uint32_t key, struct hall_setting s) {
    k_mutex_lock(&edit_lock, K_FOREVER);
    int rc = update(key, s);
    k_mutex_unlock(&edit_lock);
    if (!rc)
        hall_sync();
    return rc;
}

void hall_invoke(uint8_t key, uint8_t source, bool pressed) {
    uint8_t *byte = &held[(key - 1) / 8], bit = BIT((key - 1) % 8);
    k_mutex_lock(&edit_lock, K_FOREVER);
    struct hall_setting s = hall_read(key);
    bool changed = s.extra && !!(*byte & bit) != pressed;
    if (changed)
        *byte ^= bit;
    k_mutex_unlock(&edit_lock);
    if (!changed)
        return;
    struct zmk_behavior_binding b = binding(s);
    struct zmk_behavior_binding_event event = {
        .position = HALL_EXTRA_POSITION + key,
        .timestamp = k_uptime_get(),
        .layer = zmk_keymap_highest_layer_active(),
#if IS_ENABLED(CONFIG_ZMK_SPLIT)
        .source = source,
#endif
    };
    if (b.behavior_dev)
        zmk_behavior_invoke_binding(&b, event, pressed);
}

struct hall_pair hall_get(uint8_t key) {
    struct hall_setting s = hall_read(key);
    struct hall_setting d = defaults();
    return (struct hall_pair){s.primary ? s.primary : d.primary, s.extra,
                              s.polarity ? s.polarity : d.polarity};
}

void hall_thresholds(struct hall_pair *out) {
    struct hall_setting d = defaults();
    for (int i = 0; i < HALL_KEYS; i++)
        out[i] = (struct hall_pair){d.primary, 0, d.polarity};
    for (int j = 0; j < HALL_KEYS / PAGE_KEYS; j++) {
        struct page page;
        if (load_page(j, &page))
            continue;
        for (size_t i = 0; i < page.len;) {
            uint8_t *p = page.bytes + i;
            uint8_t mode = polarity(p[0]);
            out[key_index(j, p[0])] =
                (struct hall_pair){primary(p) ? primary(p) : d.primary, has_extra(p) ? p[2] : 0,
                                   mode ? mode : d.polarity};
            i += width(p);
        }
    }
}
#elif IS_ENABLED(CONFIG_ZMK_SPLIT_RELAY_EVENT) && !IS_ENABLED(CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
// Volatile scan thresholds only. Bindings never leave the central.
static struct hall_pair remote[HALL_KEYS];
static struct k_spinlock lock;
static struct hall_tuning remote_tuning = HALL_TUNING_DEFAULT;
void hall_tuning_import(const struct hall_tuning *profile) {
    if (!valid_tuning(profile))
        return;
    for (int i = 0; i < HALL_KEYS; i++)
        if (!valid_rapid(profile->rapid[i]) || profile->exclusive_ms[i] > 250)
            return;
    k_spinlock_key_t k = k_spin_lock(&lock);
    remote_tuning = *profile;
    k_spin_unlock(&lock, k);
}
void hall_tuning_read(struct hall_tuning *out) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    *out = remote_tuning;
    k_spin_unlock(&lock, k);
}

void hall_import(const struct hall_pair *pairs) {
    for (int i = 0; i < HALL_KEYS; i++) {
        struct hall_pair p = pairs[i];
        if (p.primary < 3 || p.primary > 100 ||
            (p.extra && (p.extra < 3 || p.extra > 100 || p.extra == p.primary)))
            return;
    }
    k_spinlock_key_t k = k_spin_lock(&lock);
    memcpy(remote, pairs, sizeof(remote));
    k_spin_unlock(&lock, k);
}
void hall_thresholds(struct hall_pair *out) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    memcpy(out, remote, sizeof(remote));
    k_spin_unlock(&lock, k);
    if (!out[0].primary)
        for (int i = 0; i < HALL_KEYS; i++)
            out[i].primary = DEFAULT_PRIMARY;
}
struct hall_pair hall_get(uint8_t key) {
    k_spinlock_key_t k = k_spin_lock(&lock);
    struct hall_pair p = remote[key - HALL_KEYS - 1];
    k_spin_unlock(&lock, k);
    if (!p.primary)
        p.primary = DEFAULT_PRIMARY;
    return p;
}
#else
void hall_tuning_read(struct hall_tuning *out) { *out = (struct hall_tuning)HALL_TUNING_DEFAULT; }
void hall_tuning_export(struct hall_tuning *out) { hall_tuning_read(out); }
struct hall_pair hall_get(uint8_t key) { return (struct hall_pair){DEFAULT_PRIMARY, 0, 0}; }
void hall_thresholds(struct hall_pair *out) {
    for (int i = 0; i < HALL_KEYS; i++)
        out[i] = hall_get(0);
}
#endif
