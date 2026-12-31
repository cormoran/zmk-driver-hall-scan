// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define HALL_KEYS 40
#define HALL_FAULT 254
#define HALL_EXTRA_POSITION 0x40000000u
void hall_motion_reset(void);
uint8_t hall_travel(uint32_t position);

enum hall_polarity { HALL_DEFAULT, HALL_INCREASING, HALL_DECREASING, HALL_AUTOMATIC };

// Both halves use the same little-endian ABI. Keep the split bank at 80 bytes.
struct hall_pair {
    uint16_t primary : 7, extra : 7, polarity : 2;
};

struct hall_pair hall_get(uint8_t key);
struct hall_setting {
    uint32_t primary, extra, behavior_id, param1, param2, polarity;
};
struct hall_setting hall_read(uint8_t key);
int hall_set(uint32_t key, struct hall_setting setting);
void hall_extra(uint8_t column, bool pressed);
void hall_invoke(uint8_t key, uint8_t source, bool pressed);
void hall_thresholds(struct hall_pair *out);
void hall_import(const struct hall_pair *pairs);
void hall_publish(const uint8_t *levels, uint8_t count);
void hall_stream(bool enabled, uint8_t floor);
void hall_sync(void);
void hall_notify(uint8_t first_key, const uint8_t *levels, uint8_t count);
