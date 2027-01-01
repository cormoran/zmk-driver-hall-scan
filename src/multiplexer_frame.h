// SPDX-License-Identifier: MIT
#pragma once

#include <stdbool.h>
#include <stdint.h>

struct mux_range {
    uint8_t first, last;
};

struct mux_frame {
    const struct mux_range *ranges;
    uint8_t channels, bits;
    unsigned settle_us;
};

struct mux_io;
static int mux_bit(const struct mux_io *io, unsigned bit, bool high);
static int mux_adc(const struct mux_io *io, unsigned channel, uint16_t *sample);
static void mux_delay(unsigned us);

static int mux_read(const struct mux_io *io, const struct mux_frame *frame, uint16_t *samples) {
    int rc = 0;
    for (unsigned address = 0; !rc && address < (1U << frame->bits); address++) {
        bool selected = false;
        for (unsigned i = 0; !rc && i < frame->channels; i++) {
            const struct mux_range *range = &frame->ranges[i];
            if (address < range->first || address > range->last)
                continue;
            if (!selected) {
                for (unsigned bit = 0; !rc && bit < frame->bits; bit++)
                    rc = mux_bit(io, bit, address & (1U << bit));
                if (rc)
                    break;
                mux_delay(frame->settle_us);
                selected = true;
            }
            rc = mux_adc(io, i, samples++);
        }
    }
    // Park at address zero even after partial GPIO or ADC failure.
    for (unsigned bit = 0; bit < frame->bits; bit++) {
        int reset = mux_bit(io, bit, false);
        if (!rc)
            rc = reset;
    }
    return rc;
}
