// SPDX-License-Identifier: MIT
#pragma once
#include <cormoran/hall/frame.h>
#include <stdlib.h>
#include <string.h>

#define HALL_MAX_RELEASE_SPREAD 256

enum hall_phase { IDLE, STARTUP, RELEASE, CAPTURE };
struct endpoints {
    uint16_t up, down;
};
struct measurement {
    uint32_t sum, quiet;
    uint16_t low, high, previous;
    bool clipped;
};
struct calibration {
    struct endpoints live[HALL_KEYS], draft[HALL_KEYS];
    struct measurement keys[HALL_KEYS];
    uint32_t started, frames;
    enum hall_phase phase;
    uint16_t span;
    uint8_t count;
    uint8_t target; // Local column plus one, or zero for all.
    bool saved[HALL_KEYS], zeroed[HALL_KEYS];
    uint8_t polarity[HALL_KEYS];
};

static inline void begin_window(struct calibration *c, enum hall_phase phase, uint32_t now) {
    if (phase == STARTUP || phase == IDLE)
        c->target = 0;
    if (phase == STARTUP)
        memset(c->zeroed, 0, sizeof(c->zeroed));
    c->phase = phase;
    c->started = now;
    c->frames = 0;
    memset(c->keys, 0, sizeof(c->keys));
    memset(c->draft, 0, sizeof(c->draft));
}

static inline bool valid_range(struct endpoints p, int span) {
    return hall_level(p.up, p.up, p.down, span) == 0;
}

static inline bool matches_polarity(uint8_t mode, int delta) {
    return mode == HALL_INCREASING ? delta > 0 : mode == HALL_DECREASING ? delta < 0 : true;
}

// Keep the measured release and span. Only the direction changes. Never
// turn a bad calibration into a valid one by reflecting a clipped endpoint.
static inline struct endpoints effective_range(const struct calibration *c, int i) {
    struct endpoints p = c->live[i];
    if (!matches_polarity(c->polarity[i], p.down - p.up) && valid_range(p, c->span)) {
        int bottom = 2 * p.up - p.down;
        p.down = bottom < 1 ? 1 : bottom > 4094 ? 4094 : bottom;
    }
    return p;
}

static inline bool ready_to_save(const struct calibration *c) {
    if (c->phase != CAPTURE)
        return false;
    for (int i = 0; i < c->count; i++) {
        if (c->target && c->target != i + 1)
            continue;
        if (c->keys[i].clipped || !valid_range(c->draft[i], c->span) ||
            !matches_polarity(c->polarity[i], c->draft[i].down - c->draft[i].up))
            return false;
    }
    return true;
}

// A missing profile and an unstable zero are separate conditions. Report
// the first affected switch so diagnostics remain useful while muted.
static inline int pending_key(const struct calibration *c, bool require_saved) {
    for (int i = 0; i < c->count; i++)
        if (!c->zeroed[i] || (require_saved && !c->saved[i]))
            return i + 1;
    return 0;
}

struct hall_gate {
    bool enabled, timing;
    uint32_t since;
};

// Never deliver the tail of a stroke held across a save or monitor exit.
static inline void gate_update(struct hall_gate *g, bool allowed, bool released, uint32_t now) {
    if (!allowed) {
        *g = (struct hall_gate){0};
    } else if (!g->enabled) {
        if (!released) {
            g->timing = false;
        } else if (!g->timing) {
            g->since = now;
            g->timing = true;
        } else if (now - g->since >= 100) {
            g->enabled = true;
        }
    }
}

// Retry failed startup measurements in the background so manual calibration
// remains available even when one channel never settles.
static inline bool calibrate(struct calibration *c, const uint16_t *samples, const uint8_t *stages,
                             uint32_t now) {
    bool retry = c->phase == IDLE && pending_key(c, false);
    bool window = retry || c->phase == STARTUP || c->phase == RELEASE;
    bool finish = window && now - c->started >= 500;
    bool ok = true;
    for (int i = 0; i < c->count; i++) {
        if (c->phase >= RELEASE && c->target && c->target != i + 1)
            continue;
        struct measurement *m = &c->keys[i];
        struct endpoints *live = &c->live[i], *draft = &c->draft[i];
        int x = samples[i], span = abs(live->down - live->up);
        if (window && (!retry || !c->zeroed[i])) {
            if (!c->frames || x < m->low)
                m->low = x;
            if (x > m->high)
                m->high = x;
            m->sum += x;
            if (!finish)
                continue;
            int up = m->sum / (c->frames + 1);
            bool stable = c->frames >= 4 && m->low > 0 && m->high < 4095 &&
                          m->high - m->low <= HALL_MAX_RELEASE_SPREAD;
            if (c->phase == STARTUP || retry) {
                // Never reverse a saved direction by mistaking a held key
                // near or beyond its bottom endpoint for a released switch.
                bool same_direction = (live->down > live->up) == (live->down > up);
                if (stable && (!c->saved[i] || same_direction) &&
                    valid_range((struct endpoints){up, live->down}, c->span)) {
                    live->up = up;
                    c->zeroed[i] = true;
                }
                *m = (struct measurement){0};
            } else {
                ok &= stable;
                draft->up = up;
            }
        } else if (c->phase == CAPTURE) {
            if (!x || x >= 4095)
                m->clipped = true;
            // Invalidate a peak if the user switched direction during capture.
            if (draft->down && !matches_polarity(c->polarity[i], draft->down - draft->up))
                draft->down = 0;
            // Take the smaller excursion of two successive readings.
            int a = x - draft->up, b = m->previous - draft->up;
            if (m->previous && a * b > 0 && matches_polarity(c->polarity[i], a)) {
                int peak = abs(a) < abs(b) ? a : b;
                if (abs(peak) >= c->span &&
                    (!draft->down || abs(peak) > abs(draft->down - draft->up)))
                    draft->down = draft->up + peak;
            }
            m->previous = x;
        } else {
            // Only follow a small residual after one second at rest.
            if (stages[i] || !x || x >= 4095 || abs(x - live->up) * 100 > span || !m->quiet) {
                m->quiet = now;
            } else if (now - m->quiet >= 1000) {
                int next = live->up + (x > live->up) - (x < live->up);
                if (valid_range((struct endpoints){next, live->down}, c->span))
                    live->up = next;
                m->quiet = now - 750;
            }
        }
    }
    if (window)
        c->frames++;
    if (finish) {
        c->frames = 0;
        c->started = now;
        c->phase = c->phase == RELEASE && ok ? CAPTURE : IDLE;
        if (c->phase == IDLE)
            c->target = 0;
    }
    return ok;
}
