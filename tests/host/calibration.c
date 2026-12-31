// SPDX-License-Identifier: MIT
#include <assert.h>
#include <cormoran/hall/profile.h>

static void test_release_noise(void) {
    struct calibration c = {.count = 40, .span = 64};
    uint16_t samples[40];
    uint8_t stages[40] = {0};
    for (int i = 0; i < 40; i++)
        c.live[i] = (struct endpoints){2000, i % 2 ? 1000 : 3000};

    // Simulate independent jitter and one isolated spike on every channel.
    for (int phase = STARTUP; phase <= RELEASE; phase++) {
        begin_window(&c, phase, 0);
        for (int t = 0; t <= 500; t += 5) {
            for (int i = 0; i < 40; i++)
                samples[i] = 2000 + ((t + i) % 2 ? 41 : -41);
            if (t < 200)
                samples[t / 5] = t % 2 ? 900 : 3100;
            assert(calibrate(&c, samples, stages, t));
        }
        assert(!pending_key(&c, false) && !c.failed);
        for (int i = 0; i < 40; i++)
            assert(abs((phase == STARTUP ? c.live[i].up : c.draft[i].up) - 2000) <= 2);
    }
    assert(c.phase == CAPTURE && !ready_to_save(&c));
    for (int i = 0; i < 40; i++)
        samples[i] = 2000;
    calibrate(&c, samples, stages, 505);
    calibrate(&c, samples, stages, 510);
    for (int i = 0; i < 40; i++)
        assert(!c.draft[i].down);

    // Guard drift, alternating excursions as large as a valid stroke, and both rails.
    for (int mode = 0; mode < 5; mode++) {
        begin_window(&c, RELEASE, 0);
        for (int t = 0; t <= 500; t += 5) {
            samples[29] = mode == 0   ? 2000 + t / 2
                          : mode == 1 ? 2000 + (t % 2 ? 90 : -90)
                          : mode == 2 ? (t == 80 ? 4095 : 2000)
                          : mode == 3 ? (t == 80 ? 0 : 2000)
                                      : 2000 + (t >= 400 ? 50 : 0);
            assert(calibrate(&c, samples, stages, t) == (t < 500 || mode == 4));
        }
        if (mode == 4) {
            assert(c.phase == CAPTURE && !c.failed);
        } else {
            assert(c.phase == IDLE && c.failed == 30 && c.failed_rail == (mode >= 2));
        }
    }
}

static void test_release_spread(void) {
    // Isolate the block-mean limit from the independent stroke guard.
    struct calibration c = {.count = 2, .span = 512, .live = {{1000, 3000}, {3000, 1000}}};
    uint8_t stages[] = {0, 0};
    uint16_t samples[] = {1000, 3000};
    for (int phase = STARTUP; phase <= RELEASE; phase++) {
        for (int spread = 256; spread <= 257; spread++) {
            begin_window(&c, phase, 0);
            for (int t = 0; t <= 500; t += 5) {
                samples[1] = t < 400 ? 3000 : 3000 - spread;
                bool ok = calibrate(&c, samples, stages, t);
                assert(ok == (phase == STARTUP || t < 500 || spread == 256));
            }
            if (phase == STARTUP)
                assert(c.zeroed[0] && c.zeroed[1] == (spread == 256));
            else
                assert(spread == 256 ? c.phase == CAPTURE : c.phase == IDLE && c.failed == 2);
        }
    }
    c.target = 1;
    begin_window(&c, RELEASE, 0);
    for (int t = 0; t <= 500; t += 5) {
        samples[0] = t < 400 ? 1000 : 1256;
        assert(calibrate(&c, samples, stages, t));
    }
    assert(c.phase == CAPTURE && c.draft[0].up == 1051);
}

int main(void) {
    test_release_spread();
    test_release_noise();
    assert(sizeof(struct hall_codes) == 2 && profile_size(40) == 82);
    for (int x = 1; x < 4095; x++) {
        struct endpoints input = {x, 4095 - x};
        struct endpoints decoded = decode_codes(encode_codes(input));
        assert(abs(x - decoded.up) <= 8 && abs(input.down - decoded.down) <= 8);
        if (x <= 4030)
            assert(valid_range(decode_codes(encode_codes((struct endpoints){x, x + 64})), 64));
    }
    struct hall_profile record = {0};
    uint8_t old[] = {1, 1, 0xe8, 3, 0xb8, 11, 0, 0, 0, 0};
    assert(decode_profile(&record, old, sizeof(old)) && record.keys[0].up == 62 &&
           record.keys[0].down == 187);
    assert(!decode_profile(&record, old, 5));
    uint8_t current[] = {2, 1, 187, 62};
    assert(decode_profile(&record, current, 4) && decode_codes(record.keys[0]).down == 1000);
    assert(!decode_profile(&record, current, 3));
    struct calibration c = {
        .count = 2, .span = 64, .saved = {true, true}, .live = {{1000, 3000}, {3000, 1000}}};
    uint16_t x[] = {1010, 1800};
    uint8_t stages[] = {0, 0};
    begin_window(&c, STARTUP, 0);
    for (int i = 0; i <= 500; i += 10)
        assert(calibrate(&c, x, stages, i));
    assert(c.phase == IDLE && c.live[0].up == 1010 && c.live[1].up == 1800);
    assert(!pending_key(&c, true) && hall_level(1800, c.live[1].up, c.live[1].down, 64) == 0);
    x[0] = 1018;
    calibrate(&c, x, stages, 600);
    calibrate(&c, x, stages, 1599);
    assert(c.live[0].up == 1010);
    calibrate(&c, x, stages, 1600);
    assert(c.live[0].up == 1011 && c.live[1].up == 1800);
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
    c.polarity[0] = HALL_DECREASING;
    c.polarity[1] = HALL_INCREASING;
    assert(!ready_to_save(&c));
    calibrate(&c, x, stages, 3531);
    assert(!c.draft[0].down && !c.draft[1].down);
    x[0] = 500;
    x[1] = 3500;
    calibrate(&c, x, stages, 3532);
    calibrate(&c, x, stages, 3533);
    assert(ready_to_save(&c));
    assert(effective_range(&c, 0).down == 1 && effective_range(&c, 1).down == 2600);
    assert(c.live[0].down == 3000 && c.live[1].down == 1000);
    x[1] = 4095;
    calibrate(&c, x, stages, 3540);
    assert(!ready_to_save(&c));
    begin_window(&c, IDLE, 3550);
    assert(c.live[0].down == 3000 && c.live[1].down == 1000);
    begin_window(&c, RELEASE, 4000);
    for (int i = 4000; i < 4500; i += 10)
        calibrate(&c, x, stages, i);
    assert(!calibrate(&c, x, stages, 4500) && c.phase == IDLE);
    c.target = 2;
    begin_window(&c, RELEASE, 5000);
    x[0] = 0;
    x[1] = 2000;
    for (int i = 5000; i <= 5500; i += 10)
        assert(calibrate(&c, x, stages, i));
    x[1] = 2700;
    calibrate(&c, x, stages, 5510);
    calibrate(&c, x, stages, 5520);
    assert(ready_to_save(&c) && !c.draft[0].down && c.draft[1].down == 2700);
    assert(update_profile(&record, 2, 0, (uint8_t[]){20, 150, 0, 0}, 4, 64));
    assert(!update_profile(&record, 2, 0, (uint8_t[]){50, 180, 10, 11}, 4, 64));
    assert(record.keys[0].up == 20 && !has_codes(record.keys[1]));
    assert(!update_profile(&record, 2, 2, (uint8_t[]){10, 90}, 2, 64));

    begin_window(&c, STARTUP, 6000);
    x[0] = 1350;
    for (int i = 6000; i <= 6500; i += 10) {
        x[1] = i >= 6250 ? 2400 : 2600;
        calibrate(&c, x, stages, i);
    }
    assert(c.phase == IDLE && pending_key(&c, true) == 2 && c.live[0].up == 1350);
    x[0] = 1700;
    x[1] = 2600;
    for (int i = 6510; i <= 7000; i += 10)
        calibrate(&c, x, stages, i);
    assert(!pending_key(&c, true) && c.live[0].up == 1350 && c.live[1].up == 2600);
    c.saved[0] = false;
    assert(!pending_key(&c, false) && pending_key(&c, true) == 1);
    begin_window(&c, STARTUP, 7100);
    x[0] = 0;
    x[1] = 900;
    for (int i = 7100; i <= 7600; i += 10)
        calibrate(&c, x, stages, i);
    assert(!c.zeroed[0] && !c.zeroed[1] && c.live[1].up == 2600);

    struct hall_gate g = {0};
    gate_update(&g, true, true, 0);
    gate_update(&g, true, false, 99);
    gate_update(&g, true, true, 100);
    gate_update(&g, true, true, 199);
    assert(!g.enabled);
    gate_update(&g, true, true, 200);
    assert(g.enabled);
    gate_update(&g, false, true, 201);
    assert(!g.enabled);
    gate_update(&g, true, false, 999);
    assert(!g.enabled);
}
