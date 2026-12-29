// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define HALL_KEYS 40
#define HALL_FAULT 254

struct hall_pair {
    uint8_t shallow, deep;
};

struct hall_pair hall_get(uint8_t key);
bool hall_overridden(uint8_t key);
int hall_set(uint32_t key, uint32_t shallow, uint32_t deep, bool clear);
void hall_import(const struct hall_pair *pairs);
void hall_publish(const uint8_t *levels, uint8_t count);
void hall_stream(bool enabled, uint8_t floor);
void hall_sync(void);
void hall_notify(uint8_t first_key, const uint8_t *levels, uint8_t count);
