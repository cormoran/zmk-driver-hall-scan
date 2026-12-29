// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define HALL_KEYS 40
#define HALL_FAULT 254
#define HALL_EXTRA_POSITION 0x40000000u
void hall_motion_reset(void);
uint8_t hall_travel(uint32_t position);

struct hall_pair {
    uint8_t primary, extra;
};

struct hall_pair hall_get(uint8_t key);
struct hall_setting {
    uint32_t primary, extra, behavior_id, param1, param2;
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
