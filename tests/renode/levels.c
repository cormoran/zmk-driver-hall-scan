// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <cormoran/hall/core.h>

static int inject(void) {
    const uint8_t levels[] = {24, 25, 99};
    hall_publish(levels, ARRAY_SIZE(levels));
    return 0;
}
SYS_INIT(inject, APPLICATION, 95);

#include <cormoran/hall/diagnostics.h>
static uint8_t phase;
int hall_local_action(enum hall_action action) {
    phase = action == START ? 3 : 0;
    return 0;
}
bool hall_read_page(struct hall_page *page) {
    page->first = 41;
    page->count = page->size = 1;
    page->phase = phase;
    page->records[0] = (struct hall_record){1480, 1000, 3000, 0, 0, 24, 0};
    return true;
}
