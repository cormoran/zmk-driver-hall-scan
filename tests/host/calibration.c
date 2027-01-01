// SPDX-License-Identifier: MIT
#include <assert.h>
#include <cormoran/hall/profile.h>
#include <cormoran/hall/diagnostics.h>
#include <cormoran/hall/signal.h>

static int stage_full(const struct calibration *c) {
    struct hall_profile record = {0};
    uint64_t mask;
    return stage_capture(c, false, &record, &mask);
}

static void test_signal(void) {
    struct hall_filter f = {0};
    assert(hall_filter_sample(&f, 2000, 0) == 2000);
    assert(hall_filter_sample(&f, 1000, 2) == 1000);
    assert(hall_filter_sample(&f, 1800, 2) == 1000);
    assert(hall_filter_sample(&f, 1000, 2) == 1000);
    assert(hall_filter_sample(&f, 1040, 2) == 1020);
    assert(hall_filter_sample(&f, 1040, 2) == 1030);
    assert(hall_filter_sample(&f, 2300, 2) == 1035);
    assert(hall_filter_sample(&f, 2300, 2) == 2300);
    assert(hall_filter_sample(&f, 4095, 2) == 4095);
    assert(hall_filter_sample(&f, 1020, 3) == 1020);
    assert(hall_filter_sample(&f, 980, 3) == 1020);
    assert(hall_filter_sample(&f, 980, 3) == 1010);
    assert(hall_filter_sample(&f, 0, 3) == 0);
    assert(hall_filter_sample(&f, 2000, 1) == 2000);
    assert(hall_filter_sample(&f, 1980, 1) == 2000);
    assert(hall_filter_sample(&f, 1980, 1) == 1980);

    struct hall_tuning t = HALL_TUNING_DEFAULT;
    for (int x = 0; x <= 4095; x++) {
        for (int direction = -1; direction <= 1; direction += 2) {
            int down = 2000 + 1800 * direction;
            int depth = hall_curve(x, 2000, down, 64, &t);
            assert(hall_depth(depth, &t) == hall_level(x, 2000, down, 64));
        }
    }
    t.curve25 = 10;
    t.curve50 = 40;
    t.curve75 = 90;
    t.top = 10;
    t.bottom = 10;
    assert(hall_curve(1250, 1000, 2000, 64, &t) == 1000);
    assert(hall_curve(1625, 1000, 2000, 64, &t) == 6500);
    assert(hall_curve(1500, 2000, 1000, 64, &t) == 4000);
    assert(hall_depth(1000, &t) == 0 && hall_depth(9000, &t) == 100);
    assert(hall_depth(5000, &t) == 50 && hall_depth(-1, &t) == HALL_FAULT);
    assert(hall_height(6500, 4000) == 1400 && hall_height(-1, 4000) == 4000);
    assert(hall_curve(2000, 2000, 2063, 64, &t) < 0);
}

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
    assert(c.phase == CAPTURE && stage_full(&c) == -EAGAIN);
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
            samples[29] = mode == 0   ? 2000 + t / 10
                          : mode == 1 ? 2000 + (t % 2 ? 90 : -90)
                          : mode == 2 ? (t == 80 ? 4095 : 2000)
                          : mode == 3 ? (t == 80 ? 0 : 2000)
                                      : 2000 + (t >= 400 ? 32 : 0);
            assert(calibrate(&c, samples, stages, t));
        }
        assert(c.phase == CAPTURE && !c.failed && !c.target);
        assert(c.status[29] == (mode == 4 ? CAL_STABLE : mode >= 2 ? CAL_RAIL : CAL_UNSTABLE));
        assert((c.noise[29] == (uint16_t[]){50, 180, 2095, 2000, 32}[mode]));
    }
}

static void test_capture_errors(void) {
    struct calibration c = {.phase = CAPTURE,
                            .count = 2,
                            .span = 65,
                            .status = {CAL_STABLE, CAL_STABLE},
                            .draft = {{2000, 2065}, {2000, 2200}}};
    // The first key loses one count when binned. A raw failure wins in either order.
    assert(stage_full(&c) == -ERANGE);
    c.draft[1].down = 2001;
    assert(stage_full(&c) == -EAGAIN);
    c.draft[0].down = 2001;
    c.draft[1].down = 2065;
    assert(stage_full(&c) == -EAGAIN);
    c.draft[0].down = 2065;
    assert(stage_full(&c) == -ERANGE);
    struct hall_profile record = {0};
    uint64_t mask;
    assert(stage_capture(&c, true, &record, &mask) == -EAGAIN && !mask && !record.count);
}

static void test_partial(void) {
    assert(sizeof(struct hall_page) <= 128);
    struct calibration c = {.count = 40, .span = 65};
    uint64_t mask;
    struct hall_profile profile = {.version = 2, .count = 40};
    for (int i = 0; i < 40; i++)
        profile.keys[i] = (struct hall_codes){160, 100};
    uint16_t samples[40];
    uint8_t stages[40] = {0};
    c.saved[5] = c.saved[6] = true;
    c.live[5] = (struct endpoints){1000, 2064};
    c.live[6] = (struct endpoints){3000, 2100};
    begin_window(&c, RELEASE, 0);
    for (int t = 0; t <= 500; t += 5) {
        for (int i = 0; i < 40; i++)
            samples[i] = 2000;
        samples[1] = t == 150 ? 0 : 2000;
        samples[2] = t / 10 + 2000;
        assert(calibrate(&c, samples, stages, t));
    }
    assert(c.phase == CAPTURE && calibration_status(&c, 0) == CAL_NO_SPAN);
    assert(stage_capture(&c, true, &profile, &mask) == -EAGAIN);
    samples[0] = 2400;
    samples[1] = samples[2] = 2600;
    samples[3] = 4095;
    samples[4] = 2065; // span is only 64 after encoding
    samples[39] = 1500;
    for (int i = 0; i < 2; i++)
        assert(calibrate(&c, samples, stages, 510 + i));
    assert(calibration_status(&c, 0) == CAL_STABLE && calibration_status(&c, 39) == CAL_STABLE);
    assert(calibration_status(&c, 1) == CAL_RAIL && !c.draft[1].down);
    assert(calibration_status(&c, 2) == CAL_UNSTABLE && !c.draft[2].down);
    assert(calibration_status(&c, 3) == CAL_RAIL);
    assert(calibration_status(&c, 4) == CAL_NO_SPAN);
    assert(c.status[5] == CAL_RANGE && c.status[6] == CAL_RANGE);
    assert(!c.draft[5].up && !c.draft[6].up);
    assert(stage_capture(&c, false, &profile, &mask) == -EAGAIN && profile.keys[0].up == 160);
    assert(stage_capture(&c, true, &profile, &mask) == 0 && mask == (UINT64_C(1) << 39 | 1));
    assert(profile.keys[0].down == 150 && profile.keys[39].down == 93);
    for (int i = 1; i < 39; i++)
        assert(profile.keys[i].up == 160 && profile.keys[i].down == 100);
    assert(pending_key(&c, true)); // Staging alone cannot open the input gate.
    c.target = 1;
    assert(stage_capture(&c, true, &profile, &mask) == -EAGAIN &&
           stage_capture(&c, false, &profile, &mask) == 0 && mask == 1);

    begin_window(&c, RELEASE, 600);
    assert(!c.draft[0].down && !c.noise[0] && !c.status[0]);
    assert(calibrate(&c, samples, stages, 600));
    assert(!calibrate(&c, samples, stages, 1100));
    assert(c.phase == IDLE && c.failed == 1 && c.status[0] == CAL_NO_SAMPLES);
    assert(stage_capture(&c, true, &profile, &mask) == -EAGAIN);
    begin_window(&c, RELEASE, 1200);
    memset(samples, 0, sizeof(samples));
    for (int t = 1200; t < 1700; t += 10)
        assert(calibrate(&c, samples, stages, t));
    assert(!calibrate(&c, samples, stages, 1700));
    assert(c.phase == IDLE && c.failed == 1 && c.failed_rail);
    assert(stage_capture(&c, true, &profile, &mask) == -EAGAIN);

    // A canceled batch must not leak drafts or partial samples into retries.
    begin_window(&c, RELEASE, 2000);
    samples[5] = 1800;
    for (int t = 2000; t <= 2500; t += 10)
        assert(calibrate(&c, samples, stages, t));
    assert(c.phase == CAPTURE && c.draft[5].up == 1800);
    begin_window(&c, IDLE, 2510);
    assert(!c.draft[5].up && stage_capture(&c, true, &profile, &mask) == -EAGAIN && !c.zeroed[5]);
    for (int t = 2510; t <= 3010; t += 10)
        assert(calibrate(&c, samples, stages, t));
    assert(c.zeroed[5] && pending_key(&c, true) == 1);
    assert(c.live[5].down == 2064 && c.live[6].down == 2100);
}

int main(void) {
    test_capture_errors();
    test_partial();
    test_signal();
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
    assert(c.phase == CAPTURE && stage_full(&c) == -EAGAIN);
    x[0] = 3100;
    calibrate(&c, x, stages, 3510);
    assert(!c.draft[0].down);
    x[0] = 3080;
    x[1] = 1200;
    calibrate(&c, x, stages, 3520);
    assert(stage_full(&c) == -EAGAIN);
    calibrate(&c, x, stages, 3530);
    assert(stage_full(&c) == 0 && c.draft[0].down == 3080 && c.draft[1].down == 1200);
    c.polarity[0] = HALL_DECREASING;
    c.polarity[1] = HALL_INCREASING;
    assert(stage_full(&c) == -EAGAIN);
    calibrate(&c, x, stages, 3531);
    assert(!c.draft[0].down && !c.draft[1].down);
    x[0] = 500;
    x[1] = 3500;
    calibrate(&c, x, stages, 3532);
    calibrate(&c, x, stages, 3533);
    assert(stage_full(&c) == 0);
    assert(effective_range(&c, 0).down == 1 && effective_range(&c, 1).down == 2600);
    assert(c.live[0].down == 3000 && c.live[1].down == 1000);
    x[1] = 4095;
    calibrate(&c, x, stages, 3540);
    assert(stage_full(&c) == -EAGAIN);
    begin_window(&c, IDLE, 3550);
    assert(c.live[0].down == 3000 && c.live[1].down == 1000);
    begin_window(&c, RELEASE, 4000);
    for (int i = 4000; i < 4500; i += 10)
        calibrate(&c, x, stages, i);
    assert(calibrate(&c, x, stages, 4500) && c.phase == CAPTURE);
    assert(c.status[1] == CAL_RAIL && !c.draft[1].up);
    begin_window(&c, IDLE, 4501);
    c.target = 2;
    begin_window(&c, RELEASE, 5000);
    x[0] = 0;
    x[1] = 2000;
    for (int i = 5000; i <= 5500; i += 10)
        assert(calibrate(&c, x, stages, i));
    x[1] = 2700;
    calibrate(&c, x, stages, 5510);
    calibrate(&c, x, stages, 5520);
    assert(stage_full(&c) == 0 && !c.draft[0].down && c.draft[1].down == 2700);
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
    assert(c.status[0] == CAL_RAIL && c.status[1] == CAL_RANGE);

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
