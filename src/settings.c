// SPDX-License-Identifier: MIT
#include <string.h>
#include <cormoran/hall/core.h>
#include <zephyr/kernel.h>
#include <zephyr/settings/settings.h>
#include <stdlib.h>

static struct hall_pair bank[2 * HALL_KEYS + 1] = {{25, 75}};
static struct k_spinlock lock;

static bool valid(uint32_t shallow, uint32_t deep) {
    return shallow >= 3 && shallow < deep && deep <= 100;
}

struct hall_pair hall_get(uint8_t key) {
    k_spinlock_key_t state = k_spin_lock(&lock);
    struct hall_pair pair = bank[key <= 2 * HALL_KEYS ? key : 0];
    if (!pair.shallow) {
        pair = bank[0];
    }
    k_spin_unlock(&lock, state);
    return pair;
}

bool hall_overridden(uint8_t key) {
    k_spinlock_key_t state = k_spin_lock(&lock);
    bool overridden = key && key <= 2 * HALL_KEYS && bank[key].shallow;
    k_spin_unlock(&lock, state);
    return overridden;
}

static void assign(uint8_t key, struct hall_pair pair) {
    k_spinlock_key_t state = k_spin_lock(&lock);
    bank[key] = pair;
    k_spin_unlock(&lock, state);
}

void hall_import(const struct hall_pair *pairs) {
    for (int i = 0; i < HALL_KEYS; i++) {
        if (!valid(pairs[i].shallow, pairs[i].deep)) {
            return;
        }
    }
    k_spinlock_key_t state = k_spin_lock(&lock);
    memcpy(&bank[HALL_KEYS + 1], pairs, HALL_KEYS * sizeof(*pairs));
    k_spin_unlock(&lock, state);
}

#if IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE)
static int load(const char *name, size_t len, settings_read_cb read_cb, void *arg) {
    char *end;
    unsigned long key = strtoul(name, &end, 10);
    struct hall_pair pair;
    if (end == name || *end || key > 2 * HALL_KEYS || len != sizeof(pair) ||
        read_cb(arg, &pair, len) != sizeof(pair) || !valid(pair.shallow, pair.deep)) {
        return -EINVAL;
    }
    assign(key, pair);
    return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(hall, "hall", NULL, load, NULL, NULL);
#endif

int hall_set(uint32_t key, uint32_t shallow, uint32_t deep, bool clear) {
    if (key > 2 * HALL_KEYS || (clear ? !key : !valid(shallow, deep))) {
        return -EINVAL;
    }
    struct hall_pair pair = clear ? (struct hall_pair){0} : (struct hall_pair){shallow, deep};
#if IS_ENABLED(CONFIG_SETTINGS) && !IS_ENABLED(CONFIG_SETTINGS_NONE)
    char path[12];
    snprintk(path, sizeof(path), "hall/%u", (unsigned)key);
    int rc = clear ? settings_delete(path) : settings_save_one(path, &pair, sizeof(pair));
    if (rc) {
        return rc;
    }
#endif
    assign(key, pair);
    hall_sync();
    return 0;
}

#if IS_ENABLED(CONFIG_ARCH_POSIX) && IS_ENABLED(CONFIG_SETTINGS_NONE) && IS_ENABLED(CONFIG_ZMK_BLE)
// The simulated BLE controller has no BT_SETTINGS backend. Initialize the
// empty registry before ZMK registers dynamic advertising and split handlers,
// otherwise settings_load in main discards those handlers on this ZMK branch.
SYS_INIT(settings_subsys_init, APPLICATION, 40);
#endif
