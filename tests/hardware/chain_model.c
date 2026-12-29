// SPDX-License-Identifier: MIT
// Exercise the production scan loop with a tied-clock register model.
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include "../../src/sleep_chain_frame.h"

struct chain_io {
    unsigned unused;
};

static struct hw_state {
    uint32_t shift, latch;
    unsigned edges, samples, enables;
    bool enabled, data, clock, settled, releasing;
    unsigned fail_adc, fail_edge;
} hw;

static int chain_enable(const struct chain_io *io, bool enabled) {
    if (enabled) {
        assert(!hw.enabled && !hw.releasing && !hw.clock);
        assert(__builtin_popcount(~hw.latch & 0xffffffu) == 1);
        hw.enables++;
        hw.settled = false;
    } else if (hw.enabled) {
        hw.releasing = true;
    }
    hw.enabled = enabled;
    return 0;
}

static int chain_data(const struct chain_io *io, bool value) {
    hw.data = value;
    return 0;
}

static int chain_clock(const struct chain_io *io, bool value) {
    assert(!hw.enabled && !hw.releasing);
    if (value) {
        assert(!hw.clock);
        if (++hw.edges == hw.fail_edge) {
            return -EIO;
        }
        assert(hw.data == (hw.edges != 25));
        hw.latch = hw.shift;
        hw.shift = (hw.shift << 1) | hw.data;
    }
    hw.clock = value;
    return 0;
}

static void chain_delay(unsigned us) {
    if (hw.enabled) {
        assert(us == 10);
        hw.settled = true;
    } else {
        assert(hw.releasing && us == 3);
        hw.releasing = false;
    }
}

static int chain_adc(const struct chain_io *io, unsigned bus, uint16_t *sample) {
    assert(hw.enabled && hw.settled && bus < 2);
    if (++hw.samples == hw.fail_adc) {
        return -EIO;
    }
    *sample = 2 * __builtin_ctz(~hw.latch) + bus;
    return 0;
}

static void check_idle(void) { assert(!hw.enabled && !hw.clock && !hw.data && !hw.releasing); }

int main(int argc, char **argv) {
    assert(argc == 3);
    struct chain_frame frame = {
        .slots = strtoul(argv[1], NULL, 0),
        .second = strtoul(argv[2], NULL, 0),
        .bits = 24,
        .settle_us = 10,
        .release_us = 3,
    };
    uint16_t samples[40];
    assert(chain_read(NULL, &frame, samples) == 0);
    check_idle();
    unsigned count = 0;
    for (unsigned i = 0; i < 24; ++i) {
        if (frame.slots & (1u << i)) {
            assert(samples[count++] == 2 * i);
            if (frame.second & (1u << i)) {
                assert(samples[count++] == 2 * i + 1);
            }
        }
    }
    assert(hw.samples == count);
    assert(hw.enables == (unsigned)__builtin_popcount(frame.slots));
    unsigned edges = 25 + 32 - __builtin_clz(frame.slots);
    assert(hw.edges == edges);

    // Interrupt at every possible conversion or rising edge.
    for (unsigned i = 1; i <= count + edges; ++i) {
        hw = (struct hw_state){.fail_adc = i <= count ? i : 0,
                               .fail_edge = i > count ? i - count : 0};
        assert(chain_read(NULL, &frame, samples) == -EIO);
        check_idle();
    }
}
