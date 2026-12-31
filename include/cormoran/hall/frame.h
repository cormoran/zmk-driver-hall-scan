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
enum hall_choice { HALL_IDLE, HALL_PENDING, HALL_PRIMARY, HALL_EXTRA, HALL_BLOCKED };
struct hall_trigger {
    uint32_t since;
    uint8_t extreme, rapid, start, extra, exclusive_ms;
    uint8_t choice;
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

// Defer only the shallower contact. Never switch bindings after committing
// one. An actual short tap generates both edges, but a fault cancels the tap.
static inline void hall_step_timed(uint8_t *state, uint8_t col, uint8_t level,
                                   struct hall_pair pair, hall_event_fn emit,
                                   struct hall_trigger *r, uint8_t hysteresis, uint8_t rapid,
                                   uint8_t exclusive_ms, uint32_t now) {
    if (!pair.extra)
        exclusive_ms = 0;
    bool edited = r->exclusive_ms != exclusive_ms || r->start != pair.primary ||
                  r->extra != pair.extra || r->rapid != rapid;
    if (level > 100) {
        hall_step_tuned(state, col, level, pair, emit, r, hysteresis, rapid);
        return;
    }
    if (edited && (r->choice != HALL_IDLE || (exclusive_ms && *state))) {
        // Cancel the old decision and wait for release before using new settings.
        hall_step_tuned(state, col, HALL_FAULT, pair, emit, r, hysteresis, rapid);
        r->choice = HALL_BLOCKED;
    }
    uint8_t shallow = pair.extra && pair.extra < pair.primary ? 1 : 0;
    uint8_t lower = shallow ? pair.extra : pair.primary;
    uint8_t higher = shallow ? pair.primary : pair.extra;
    if (r->choice == HALL_BLOCKED) {
        r->exclusive_ms = exclusive_ms;
        r->extra = pair.extra;
        if (!hall_contact(true, level, lower, hysteresis))
            *r = (struct hall_trigger){0};
        return;
    }
    if (!exclusive_ms) {
        hall_step_tuned(state, col, level, pair, emit, r, hysteresis, rapid);
        return;
    }
    if (r->choice == HALL_IDLE) {
        if (level < lower)
            return;
        *r = (struct hall_trigger){.since = now,
                                   .start = pair.primary,
                                   .extra = pair.extra,
                                   .exclusive_ms = exclusive_ms,
                                   .rapid = rapid,
                                   .choice = HALL_PENDING};
    }
    uint8_t next = 0;
    if (!hall_contact(true, level, lower, hysteresis)) {
        if (r->choice == HALL_PENDING) {
            emit(shallow, col, true);
            emit(shallow, col, false);
        }
        *r = (struct hall_trigger){0};
    } else if (r->choice == HALL_PENDING) {
        bool expired = now - r->since >= exclusive_ms;
        if (!expired && level < higher)
            return;
        uint8_t action = expired ? shallow : !shallow;
        r->choice = action ? HALL_EXTRA : HALL_PRIMARY;
        r->extreme = level;
        next = 1U << action;
    } else if (r->choice == HALL_PRIMARY) {
        next = hall_primary(r, *state & 1, level, pair.primary, hysteresis, rapid);
        if (!next && !rapid)
            r->choice = HALL_BLOCKED;
    } else if (hall_contact(true, level, pair.extra, hysteresis)) {
        next = 2;
    } else {
        r->choice = HALL_BLOCKED;
    }
    if (*state != next) {
        uint8_t contact = next ? next : *state;
        emit(contact == 2, col, next != 0);
        *state = next;
    }
}

static inline void hall_step(uint8_t *state, uint8_t col, uint8_t level, struct hall_pair pair,
                             hall_event_fn emit) {
    struct hall_trigger unused = {0};
    hall_step_tuned(state, col, level, pair, emit, &unused, 2, 0);
}
