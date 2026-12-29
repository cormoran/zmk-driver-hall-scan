// SPDX-License-Identifier: MIT
#pragma once

#include <zephyr/device.h>

/* One complete frame of unsigned 12-bit samples in local column order.
 * Return zero for a full frame or a positive active column count for a shorter layout.
 * On failure, leave hardware idle and return a negative errno.
 */
struct hall_backend_api {
    int (*scan)(const struct device *dev, uint16_t *samples);
    uint8_t count;
};
