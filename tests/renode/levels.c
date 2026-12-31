// SPDX-License-Identifier: MIT
#include <zephyr/kernel.h>
#include <cormoran/hall/core.h>

static int inject(void) {
    const uint8_t levels[] = {24, 25, 99};
    hall_publish(levels, (uint8_t[]){1, 1, 2}, ARRAY_SIZE(levels));
    return 0;
}
SYS_INIT(inject, APPLICATION, 95);

#include <cormoran/hall/diagnostics.h>
static uint8_t phase, target, up, down;
static uint32_t token;
int hall_local_edit(const struct hall_edit *edit) {
    token = edit->token;
    up = edit->endpoints[0];
    down = edit->endpoints[1];
    return 0;
}
int hall_local_action(enum hall_action action, uint8_t key, uint8_t layout) {
    target = key;
    phase = action == START ? 3 : 0;
    return 0;
}
bool hall_read_page(struct hall_page *page) {
    page->first = IS_ENABLED(CONFIG_ZMK_SPLIT) ? 41 : 1;
    page->count = page->size = 1;
    page->phase = phase;
    page->target = target;
    page->token = token;
    page->min_span = 64;
    page->noise[0] = 300;
    page->status[0] = 1;
    page->filtered[0] = 1475;
    page->records[0] = (struct hall_record){1480,
                                            up || down ? up * 16 + 8 : 1000,
                                            up || down ? down * 16 + 8 : 3000,
                                            0,
                                            !!(up || down),
                                            24,
                                            0,
                                            up,
                                            down};
    return true;
}
