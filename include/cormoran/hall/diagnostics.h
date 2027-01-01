// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stdbool.h>
enum hall_action { WATCH, POSITIONS, START, SAVE, CANCEL, SAVE_PARTIAL };
struct hall_edit {
    uint32_t token;
    uint8_t source, key, layout, count, size;
    uint8_t endpoints[80];
};
int hall_edit_range(struct hall_edit *edit);
int hall_local_edit(const struct hall_edit *edit);
int hall_start(uint32_t first, uint32_t key, uint32_t layout);
struct hall_record {
    uint16_t raw, up, down;
    uint8_t position, saved, level, fault, stored_up, stored_down;
};
struct hall_page {
    uint8_t source, first, count, phase, layout;
    uint8_t saved : 1, pending_key : 7;
    uint8_t size;
    uint8_t target;
    int16_t result;
    uint16_t min_span;
    uint32_t token;
    struct hall_record records[4];
    uint16_t filtered[4], noise[4];
    uint8_t status[4];
};
int hall_command(enum hall_action action, uint32_t first, bool enabled);
void hall_send_page(const struct hall_page *page);
int hall_local_action(enum hall_action action, uint8_t key, uint8_t layout);
bool hall_adc_monitoring(void);
bool hall_read_page(struct hall_page *page);
