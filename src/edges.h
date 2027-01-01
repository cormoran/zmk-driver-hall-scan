// SPDX-License-Identifier: MIT
#pragma once
#include <cormoran/hall/core.h>

// One byte per transition. Preserve short taps and cross-key ordering even
// when the work queue hasn't run since the previous scan. On overload keep
// the latest desired bitmap and reconcile it after the queued edges.
struct hall_edges {
    uint8_t queue[32], head, count;
    uint8_t desired[HALL_KEYS / 8], applied[HALL_KEYS / 8];
    bool overflow;
};

static inline void edge_push(struct hall_edges *q, uint8_t column, bool down) {
    uint8_t bit = 1u << (column % 8);
    uint8_t *byte = &q->desired[column / 8];
    if (!!(*byte & bit) == down)
        return;
    *byte ^= bit;
    if (q->overflow || q->count == sizeof(q->queue)) {
        q->overflow = true;
        return;
    }
    q->queue[(q->head + q->count) % sizeof(q->queue)] = column;
    q->count++;
}

static inline bool edge_pop(struct hall_edges *q, uint8_t *column, bool *down) {
    if (q->count) {
        *column = q->queue[q->head];
        q->head = (q->head + 1) % sizeof(q->queue);
        q->count--;
    } else if (q->overflow) {
        for (*column = 0; *column < HALL_KEYS; (*column)++) {
            if ((q->desired[*column / 8] ^ q->applied[*column / 8]) & (1u << (*column % 8)))
                break;
        }
        if (*column == HALL_KEYS) {
            q->overflow = false;
            return false;
        }
    } else
        return false;
    uint8_t bit = 1u << (*column % 8);
    q->applied[*column / 8] ^= bit;
    *down = (q->applied[*column / 8] & bit) != 0;
    return true;
}
