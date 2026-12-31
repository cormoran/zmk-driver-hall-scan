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

// Dynamic actuation follows the running peak while pressed and the trough
// after release. A complete return to zero disarms the next stroke.
struct hall_trigger {
    uint8_t extreme, rapid, start;
};

static inline bool hall_contact(bool held, uint8_t level, uint8_t limit, uint8_t hysteresis) {
    if (!limit || level > 100 || !level)
        return false;
    return level + (held ? hysteresis : 0) >= limit;
}

static inline bool hall_primary(struct hall_trigger *r, bool held, uint8_t level, uint8_t start,
                                uint8_t hysteresis, uint8_t rapid) {
    if (r->rapid != rapid || r->start != start || !level || level > 100)
        *r = (struct hall_trigger){.rapid = rapid, .start = start};
    if (!rapid || !level || level > 100 || !start)
        return hall_contact(held, level, start, hysteresis);
    if (!r->extreme) {
        if (level < start)
            return false;
        r->extreme = level;
        return true;
    }
    if (held) {
        if (level > r->extreme)
            r->extreme = level;
        if (r->extreme - level < (rapid & 15))
            return true;
    } else {
        if (level < r->extreme)
            r->extreme = level;
        if (level - r->extreme < (rapid >> 4) && level != 100)
            return false;
    }
    r->extreme = level;
    return !held;
}

/* Independent contacts. Cross both in travel order on a fast stroke. */
static inline void hall_step_tuned(uint8_t *state, uint8_t col, uint8_t level,
                                   struct hall_pair pair, hall_event_fn emit,
                                   struct hall_trigger *r, uint8_t hysteresis, uint8_t rapid) {
    uint8_t next = hall_primary(r, *state & 1, level, pair.primary, hysteresis, rapid);
    if (hall_contact(*state & 2, level, pair.extra, hysteresis))
        next |= 2;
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

static inline void hall_step(uint8_t *state, uint8_t col, uint8_t level, struct hall_pair pair,
                             hall_event_fn emit) {
    struct hall_trigger unused = {0};
    hall_step_tuned(state, col, level, pair, emit, &unused, 2, 0);
}
