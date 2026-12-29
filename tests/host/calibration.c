// SPDX-License-Identifier: MIT
#include <assert.h>
#include <cormoran/hall/calibration.h>

int main(void) {
    struct calibration c = {
        .count = 2, .span = 64, .saved = true, .live = {{1000, 3000}, {3000, 1000}}};
    uint16_t x[] = {1010, 1800};
    uint8_t stages[] = {0, 0};
    begin_window(&c, STARTUP, 0);
    for (int i = 0; i <= 500; i += 10)
        assert(calibrate(&c, x, stages, i));
    assert(c.phase == IDLE && c.live[0].up == 1010 && c.live[1].up == 3000);
    x[0] = 1018;
    calibrate(&c, x, stages, 600);
    calibrate(&c, x, stages, 1599);
    assert(c.live[0].up == 1010);
    calibrate(&c, x, stages, 1600);
    assert(c.live[0].up == 1011 && c.live[1].up == 3000);
    stages[0] = 1;
    calibrate(&c, x, stages, 3000);
    assert(c.live[0].up == 1011);
    begin_window(&c, RELEASE, 3000);
    x[1] = 2980;
    for (int i = 3000; i <= 3500; i += 10)
        assert(calibrate(&c, x, stages, i));
    assert(c.phase == CAPTURE && !ready_to_save(&c));
    x[0] = 3100;
    calibrate(&c, x, stages, 3510);
    assert(!c.draft[0].down);
    x[0] = 3080;
    x[1] = 1200;
    calibrate(&c, x, stages, 3520);
    assert(!ready_to_save(&c));
    calibrate(&c, x, stages, 3530);
    assert(ready_to_save(&c) && c.draft[0].down == 3080 && c.draft[1].down == 1200);
    x[1] = 4095;
    calibrate(&c, x, stages, 3540);
    assert(!ready_to_save(&c));
    begin_window(&c, IDLE, 3550);
    assert(c.live[0].down == 3000 && c.live[1].down == 1000);
    begin_window(&c, RELEASE, 4000);
    for (int i = 4000; i < 4500; i += 10)
        calibrate(&c, x, stages, i);
    assert(!calibrate(&c, x, stages, 4500) && c.phase == IDLE);
}
