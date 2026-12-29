// SPDX-License-Identifier: MIT
#pragma once

#include <cormoran/hall/core.h>

typedef void (*hall_event_fn)(uint8_t row, uint8_t col, bool pressed);

/* Return travel in percent or HALL_FAULT. Check rails before clamping. */
static inline uint8_t hall_level(int sample, int released, int bottom, int min_span) {
    int span = bottom - released;
    if (sample <= 0 || sample >= 4095 || released <= 0 || released >= 4095 || bottom <= 0 ||
        bottom >= 4095 || (span > -min_span && span < min_span)) {
        return HALL_FAULT;
    }
    int percent = (sample - released) * 100 / span;
    return percent < 0 ? 0 : percent > 100 ? 100 : percent;
}

/* Stage count is also the next row to press. A fast stroke may cross both. */
static inline void hall_step(uint8_t *stage, uint8_t col, uint8_t level, struct hall_pair pair,
                             hall_event_fn emit) {
    uint8_t target = 0;
    if (level <= 100) {
        if (level >= pair.shallow - (*stage >= 1 ? 2 : 0)) {
            target = 1;
        }
        if (level >= pair.deep - (*stage == 2 ? 2 : 0)) {
            target = 2;
        }
    }
    while (*stage > target) {
        emit(--*stage, col, false);
    }
    while (*stage < target) {
        emit((*stage)++, col, true);
    }
}
