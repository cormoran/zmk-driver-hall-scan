// SPDX-License-Identifier: MIT
#pragma once

#include <cormoran/hall/core.h>

typedef void (*hall_event_fn)(uint8_t action, uint8_t col, bool pressed);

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

/* Independent contacts. Cross both in travel order on a fast stroke. */
static inline void hall_step(uint8_t *state, uint8_t col, uint8_t level, struct hall_pair pair,
                             hall_event_fn emit) {
    uint8_t limits[] = {pair.primary, pair.extra};
    uint8_t next = 0;
    for (int i = 0; i < 2; i++) {
        if (level <= 100 && limits[i] && level >= limits[i] - ((*state & (1 << i)) ? 2 : 0))
            next |= 1 << i;
    }
    int first = pair.extra < pair.primary;
    for (int i = 0; i < 2; i++) {
        int action = first ^ 1 ^ i;
        if ((*state & ~next) & (1 << action))
            emit(action, col, false);
    }
    for (int i = 0; i < 2; i++) {
        int action = first ^ i;
        if ((next & ~*state) & (1 << action))
            emit(action, col, true);
    }
    *state = next;
}
