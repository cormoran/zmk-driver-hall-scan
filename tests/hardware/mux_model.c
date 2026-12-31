// SPDX-License-Identifier: MIT
#include <assert.h>
#include <errno.h>
#include <stddef.h>
#include "../../src/multiplexer_frame.h"

static struct model {
    unsigned address, delays, reads, writes;
    unsigned fail_write, fail_read;
    bool settled;
} hw;

static int mux_bit(const struct mux_io *io, unsigned bit, bool high) {
    hw.settled = false;
    if (++hw.writes == hw.fail_write)
        return -EIO;
    if (high)
        hw.address |= 1U << bit;
    else
        hw.address &= ~(1U << bit);
    return 0;
}

static void mux_delay(unsigned us) {
    assert(!hw.settled && us == 7);
    hw.settled = true;
    hw.delays++;
}

static int mux_adc(const struct mux_io *io, unsigned channel, uint16_t *sample) {
    assert(hw.settled);
    if (++hw.reads == hw.fail_read)
        return -ETIMEDOUT;
    *sample = channel * 256 + hw.address;
    return 0;
}

int main(void) {
    const struct mux_range ranges[] = {{2, 3}, {1, 2}, {255, 255}};
    const struct mux_frame frame = {.ranges = ranges, .channels = 3, .bits = 8, .settle_us = 7};
    uint16_t samples[6] = {0, 0, 0, 0, 0, 4095};
    assert(!mux_read(NULL, &frame, samples));
    // Address 2 drives channels 0 and 1 with a single settle delay.
    assert(hw.delays == 4 && hw.reads == 5 && hw.address == 0);
    assert(samples[0] == 257 && samples[1] == 2 && samples[2] == 258);
    assert(samples[3] == 3 && samples[4] == 767 && samples[5] == 4095);

    for (unsigned i = 1; i <= 5; i++) {
        hw = (struct model){.fail_read = i};
        assert(mux_read(NULL, &frame, samples) == -ETIMEDOUT);
        assert(hw.reads == i && hw.address == 0);
    }
    for (unsigned i = 1; i <= 32; i++) {
        hw = (struct model){.fail_write = i};
        assert(mux_read(NULL, &frame, samples) == -EIO);
        assert(hw.writes == i + frame.bits && hw.address == 0);
    }
    // Reset attempts every line and preserves the original conversion error.
    hw = (struct model){.fail_write = 9, .fail_read = 1};
    assert(mux_read(NULL, &frame, samples) == -ETIMEDOUT && hw.writes == 16);
    hw = (struct model){.fail_write = 33};
    assert(mux_read(NULL, &frame, samples) == -EIO && hw.writes == 40);
}
