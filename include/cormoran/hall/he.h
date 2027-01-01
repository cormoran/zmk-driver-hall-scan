// SPDX-License-Identifier: MIT
// Event convention adapted from cr3eperall/zmk-feature-hall-effect,
// Copyright (c) 2025 cr3eperall. See LICENSES/zmk-feature-hall-effect.txt.
#pragma once

#include <zephyr/dt-bindings/input/input-event-codes.h>

// Prefixed so applications can also include <he/input-event-codes.h>.
#define HALL_EV_HE (INPUT_EV_VENDOR_START + 0)
#define HALL_HE_RC(row, col) (((row) << 8) | (col))
