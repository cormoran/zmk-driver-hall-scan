// SPDX-License-Identifier: MIT
#pragma once

#include <cormoran/hall/tuning.h>

// Everything before normalization is in 12-bit ADC units. Zero is an invalid
// sample and doubles as the unprimed flag. Keep four fractional EMA bits.
struct hall_filter {
    uint16_t a, b, average;
};

static inline uint16_t hall_filter_sample(struct hall_filter *f, uint16_t x, uint8_t mode) {
    if (!mode || !x || x >= 4095) {
        *f = (struct hall_filter){0};
        return x;
    }
    if (!f->a) {
        *f = (struct hall_filter){x, x, x * 16};
        return x;
    }
    int low = f->a < f->b ? f->a : f->b;
    int high = f->a > f->b ? f->a : f->b;
    int median = x < low ? low : x > high ? high : x;
    f->a = f->b;
    f->b = x;
    int delta = median * 16 - f->average;
    // A confirmed stroke should not incur the full smoothing delay.
    int divisor = mode == 1 || delta >= 64 * 16 || delta <= -64 * 16 ? 1 : mode == 2 ? 2 : 4;
    f->average += delta / divisor;
    return (f->average + 8) / 16;
}

// Travel in hundredths of a percent, before dead zones. Keep sub-percent
// precision for the optional micrometer interface. Invalid ADCs never clamp.
static inline int hall_curve(int x, int up, int down, int span, const struct hall_tuning *t) {
    int width = down - up;
    if (x <= 0 || x >= 4095 || up <= 0 || up >= 4095 || down <= 0 || down >= 4095 ||
        (width > -span && width < span))
        return -1;
    int depth = (x - up) * 10000 / width;
    if (depth <= 0 || depth >= 10000)
        return depth <= 0 ? 0 : 10000;
    const int y[] = {0, t->curve25, t->curve50, t->curve75, 100};
    int n = depth / 2500;
    return y[n] * 100 + (depth % 2500) * (y[n + 1] - y[n]) / 25;
}

static inline uint8_t hall_depth(int travel, const struct hall_tuning *t) {
    if (travel < 0)
        return HALL_FAULT;
    if (travel <= 100 * t->top)
        return 0;
    if (travel >= 100 * (100 - t->bottom))
        return 100;
    return (travel - 100 * t->top) / (100 - t->top - t->bottom);
}

static inline uint16_t hall_height(int travel, uint16_t stroke) {
    return travel < 0 ? stroke : (stroke * (10000 - travel) + 5000) / 10000;
}
