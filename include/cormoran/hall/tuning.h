// SPDX-License-Identifier: MIT
#pragma once
#include <cormoran/hall/core.h>
struct hall_tuning {
    uint16_t stroke_um;
    uint8_t filter, top, bottom, hysteresis, curve25, curve50, curve75;
    uint8_t rapid[HALL_KEYS];        // high nibble press, low nibble release. Zero disables.
    uint8_t exclusive_ms[HALL_KEYS]; // Extra binding decision window, 0 for independent contacts.
};
#ifdef CONFIG_ZMK_HALL_FILTER_DEFAULT
#define HALL_DEFAULT_FILTER CONFIG_ZMK_HALL_FILTER_DEFAULT
#else
#define HALL_DEFAULT_FILTER 0
#endif
#define HALL_TUNING_DEFAULT                                                                        \
    {.filter = HALL_DEFAULT_FILTER, .hysteresis = 2, .curve25 = 25, .curve50 = 50, .curve75 = 75}
enum hall_bank { HALL_LOCAL, HALL_PEER };
void hall_read_bank(enum hall_bank bank, struct hall_pair *pairs, struct hall_tuning *out);

// Studio requests use rapid[0] for the requested key. A NULL per-key setting inherits.
int hall_tuning_get(uint8_t key, struct hall_tuning *out, bool *overridden);
int hall_tuning_set(uint8_t key, const struct hall_tuning *profile);
void hall_tuning_import(const struct hall_tuning *profile);
