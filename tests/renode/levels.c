// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <cormoran/hall/core.h>

static int inject(void) {
    const uint8_t levels[] = {24, 25, 99};
    hall_publish(levels, ARRAY_SIZE(levels));
    return 0;
}
SYS_INIT(inject, APPLICATION, 95);
