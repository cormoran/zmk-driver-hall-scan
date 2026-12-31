// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include <dt-bindings/zmk/hall_move.h>

// Sum all contributors before rounding, so equal opposing keys cancel.
// Carry hundredths of a count between ticks for small motions.
struct motion {
    int32_t axis[4];
};

static inline void motion_add(struct motion *m, uint8_t direction, uint8_t level, uint8_t step) {
    if (direction > HALL_WHEEL_LEFT || level > 100)
        return;
    m->axis[direction / 2] += (direction & 1 ? -1 : 1) * level * step;
}

static inline int motion_tick(int32_t amount, int32_t *remainder) {
    if (!amount || (amount < 0) != (*remainder < 0))
        *remainder = 0;
    amount += *remainder;
    *remainder = amount % 100;
    return amount / 100;
}
