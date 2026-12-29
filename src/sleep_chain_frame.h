// SPDX-License-Identifier: MIT
#pragma once

#include <stdbool.h>
#include <stdint.h>

struct chain_frame {
    uint32_t slots;
    uint32_t second;
    unsigned bits;
    unsigned settle_us;
    unsigned release_us;
};

// Implemented by the GPIO/ADC adapter or the host electrical model.
struct chain_io;
static int chain_enable(const struct chain_io *io, bool enabled);
static int chain_data(const struct chain_io *io, bool value);
static int chain_clock(const struct chain_io *io, bool value);
static int chain_adc(const struct chain_io *io, unsigned bus, uint16_t *sample);
static void chain_delay(unsigned us);

static int shift(const struct chain_io *io, bool bit, unsigned count) {
    int rc = chain_data(io, bit);
    while (!rc && count--) {
        rc = chain_clock(io, true);
        if (!rc) {
            rc = chain_clock(io, false);
        }
    }
    return rc;
}

// Always attempt to park all three outputs, preserving the first error.
static int park(const struct chain_io *io, int rc) {
    int oe = chain_enable(io, false);
    int data = chain_data(io, false);
    int clk = chain_clock(io, false);
    return rc ? rc : (oe ? oe : (data ? data : clk));
}

static int chain_read(const struct chain_io *io, const struct chain_frame *frame,
                      uint16_t *samples) {
    int rc = park(io, 0);
    if (!rc) {
        rc = shift(io, true, frame->bits);
    }
    if (!rc) {
        rc = shift(io, false, 1);
    }

    // SHCP and STCP are tied. The rising edge latches the PREVIOUS
    // shift register, so advance once even for slot zero and for gaps.
    for (uint32_t mask = frame->slots, second = frame->second; !rc && mask;
         mask >>= 1, second >>= 1) {
        rc = shift(io, true, 1);
        if (rc || !(mask & 1U)) {
            continue;
        }
        rc = chain_enable(io, true);
        if (!rc) {
            chain_delay(frame->settle_us);
            rc = chain_adc(io, 0, samples++);
            if (!rc && (second & 1U)) {
                rc = chain_adc(io, 1, samples++);
            }
        }
        int disable_rc = chain_enable(io, false);
        chain_delay(frame->release_us);
        if (!rc) {
            rc = disable_rc;
        }
    }
    return park(io, rc);
}
