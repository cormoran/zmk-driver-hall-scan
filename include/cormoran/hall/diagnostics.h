// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>
enum hall_action { WATCH, POSITIONS, START, SAVE, CANCEL };
struct hall_record {
    uint16_t raw, up, down;
    uint8_t position, reserved, level, fault;
};
struct hall_page {
    uint8_t source, first, count, phase, layout, saved, size;
    int16_t result;
    struct hall_record records[8];
};
int hall_command(enum hall_action action, uint32_t first, bool enabled);
void hall_send_page(const struct hall_page *page);
int hall_local_action(enum hall_action action);
bool hall_read_page(struct hall_page *page);
