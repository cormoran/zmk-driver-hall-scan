// SPDX-License-Identifier: MIT
#pragma once
#include <cormoran/hall/frame.h>
#include <stdlib.h>
#include <string.h>

enum hall_phase { IDLE, STARTUP, RELEASE, CAPTURE };
// Ordered wire values in Snapshot.status, one byte per sensor.
enum hall_cal_status {
    CAL_UNKNOWN,
    CAL_STABLE,
    CAL_UNSTABLE,
    CAL_RAIL,
    CAL_RANGE,
    CAL_NO_SAMPLES,
    CAL_NO_SPAN,
};
struct endpoints {
    uint16_t up, down;
};
enum { RELEASE_BLOCKS = 5, BLOCK_MS = 100 };
struct measurement {
    uint32_t sums[RELEASE_BLOCKS];
    uint16_t low, high, next_low, next_high;
    uint8_t low_block, high_block;
    uint32_t quiet;
    uint16_t previous;
    bool clipped, observed;
};
struct calibration {
    struct endpoints live[HALL_KEYS], draft[HALL_KEYS];
    struct measurement keys[HALL_KEYS];
    uint32_t started;
    uint16_t frames[RELEASE_BLOCKS];
    bool failed_rail;
    uint8_t failed; // First unstable local column plus one, for diagnostics.
    enum hall_phase phase;
    uint16_t span;
    uint8_t count;
    uint8_t target; // Local column plus one, or zero for all.
    bool saved[HALL_KEYS], zeroed[HALL_KEYS];
    uint8_t polarity[HALL_KEYS];
    uint16_t noise[HALL_KEYS];
    uint8_t status[HALL_KEYS];
};

static inline void begin_window(struct calibration *c, enum hall_phase phase, uint32_t now) {
    if (phase == STARTUP || phase == IDLE)
        c->target = 0;
    if (phase == STARTUP)
        memset(c->zeroed, 0, sizeof(c->zeroed));
    if (phase == STARTUP || phase == RELEASE)
        for (int i = 0; i < c->count; i++)
            if (!c->target || c->target == i + 1)
                c->noise[i] = c->status[i] = 0;
    c->phase = phase;
    c->started = now;
    memset(c->frames, 0, sizeof(c->frames));
    c->failed = 0;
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

// Keep the most extreme sample on each side out of both the zero and the
// drift test. A second excursion large enough to look like a bottom is unsafe.
static inline void observe_release(struct measurement *m, unsigned block, uint16_t x) {
    m->sums[block] += x;
    if (!x || x >= 4095)
        m->clipped = true;
    if (!m->observed || x <= m->low) {
        m->next_low = m->low;
        m->low = x;
        m->low_block = block;
    } else if (!m->next_low || x < m->next_low) {
        m->next_low = x;
    }
    m->observed = true;
    if (x >= m->high) {
        m->next_high = m->high;
        m->high = x;
        m->high_block = block;
    } else if (x > m->next_high) {
        m->next_high = x;
    }
}

static inline int release_zero(const struct calibration *c, const struct measurement *m) {
    if (m->clipped)
        return 0;
    int low = 4095, high = 0, total = 0;
    for (int b = 0; b < RELEASE_BLOCKS; b++) {
        int n = c->frames[b];
        if (!n)
            return 0;
        uint32_t sum = m->sums[b];
        // Tiny windows cannot spare samples. Check their untrimmed means.
        if (n >= 5) {
            if (m->low_block == b) {
                sum -= m->low;
                n--;
            }
            if (m->high_block == b) {
                sum -= m->high;
                n--;
            }
        }
        int mean = (sum + n / 2) / n;
        total += mean;
        if (mean < low)
            low = mean;
        if (mean > high)
            high = mean;
    }
    int zero = (total + RELEASE_BLOCKS / 2) / RELEASE_BLOCKS;
    if (high - low > 32 || zero - m->next_low >= c->span || m->next_high - zero >= c->span)
        return 0;
    return zero;
}

// Retry failed startup measurements in the background so manual calibration
// remains available even when one channel never settles.
static inline bool calibrate(struct calibration *c, const uint16_t *samples, const uint8_t *stages,
                             uint32_t now) {
    bool retry = c->phase == IDLE && pending_key(c, false);
    bool window = retry || c->phase == STARTUP || c->phase == RELEASE;
    unsigned block = (now - c->started) / BLOCK_MS;
    bool finish = window && block >= RELEASE_BLOCKS;
    if (window) {
        if (finish)
            block = RELEASE_BLOCKS - 1;
        c->frames[block]++;
    }
    bool any = false;
    for (int i = 0; i < c->count; i++) {
        if (c->phase >= RELEASE && c->target && c->target != i + 1)
            continue;
        struct measurement *m = &c->keys[i];
        struct endpoints *live = &c->live[i], *draft = &c->draft[i];
        int x = samples[i], span = abs(live->down - live->up);
        if (window && (!retry || !c->zeroed[i])) {
            observe_release(m, block, x);
            if (!finish)
                continue;
            int up = release_zero(c, m);
            c->noise[i] = m->high - m->low;
            c->status[i] = up ? CAL_STABLE : m->clipped ? CAL_RAIL : CAL_UNSTABLE;
            if (!up && !m->clipped)
                for (int b = 0; b < RELEASE_BLOCKS; b++)
                    if (!c->frames[b])
                        c->status[i] = CAL_NO_SAMPLES;
            // A held key near or past its saved bottom cannot establish a new
            // zero. Manual capture without a saved profile can replace the
            // hardware defaults even if the direction or span is different.
            bool same_direction = (live->down > live->up) == (live->down > up);
            bool enough_span = valid_range((struct endpoints){up, live->down}, c->span);
            if (up && ((c->saved[i] && !same_direction) ||
                       (!enough_span && (c->saved[i] || c->phase != RELEASE)))) {
                c->status[i] = CAL_RANGE;
                up = 0;
            }
            if (c->phase == STARTUP || retry) {
                if (up) {
                    live->up = up;
                    c->zeroed[i] = true;
                }
                *m = (struct measurement){0};
            } else {
                if (!up && !c->failed) {
                    c->failed_rail = m->clipped;
                    c->failed = i + 1;
                }
                draft->up = up;
                any |= up != 0;
            }
        } else if (c->phase == CAPTURE) {
            if (!draft->up || m->clipped)
                continue;
            if (!x || x >= 4095) {
                m->clipped = true;
                c->status[i] = CAL_RAIL;
                draft->down = 0;
                continue;
            }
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
    if (finish) {
        memset(c->frames, 0, sizeof(c->frames));
        c->started = now;
        if (c->phase == RELEASE && any) {
            c->failed = 0; // Mixed batches report failures in the per-key status.
            c->phase = CAPTURE;
        } else {
            bool failed_release = c->phase == RELEASE;
            c->phase = IDLE;
            c->target = 0;
            // Failed manual measurements must not leak into a startup retry.
            if (failed_release) {
                memset(c->keys, 0, sizeof(c->keys));
                return false;
            }
        }
    }
    return true;
}
