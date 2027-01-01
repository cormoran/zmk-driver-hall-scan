"""Exercise the actual delayed report and relay callbacks with virtual time."""

import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

HARNESS = r"""
#include <assert.h>
#include <stdint.h>
#include <cormoran/hall/core.h>
#include <cormoran/hall/tuning.h>
#include <cormoran/hall/diagnostics.h>
int hall_command(enum hall_action action,uint32_t first,bool enabled){return 0;}

#define IS_ENABLED(flag) flag
#define CONFIG_ZMK_SPLIT_RELAY_EVENT 1
#define CONFIG_ZMK_LOG_LEVEL_DBG 1
#define CONFIG_ZMK_HALL_STUDIO_RPC CONFIG_ZMK_SPLIT_ROLE_CENTRAL
#define LOG_MODULE_DECLARE(...)
#define LOG_DBG(...)
#define SYS_INIT(...)
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define ZMK_EVENT_DECLARE(...)
#define ZMK_EVENT_IMPL(...)
#define ZMK_RELAY_EVENT_HANDLE(...)
#define ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(...)
#define ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(...)
#define ZMK_RELAY_EVENT_SOURCE_SELF 255
#define ZMK_EV_EVENT_BUBBLE 0
#define ZMK_EV_EVENT_HANDLED 1
#define ZMK_STUDIO_CORE_LOCK_STATE_LOCKED 0
#define K_NO_WAIT 0
#define K_SECONDS(x) ((x) * 1000)
#define K_MSEC(x) (x)
#define CLAMP(x, l, h) ((x) < (l) ? (l) : (x) > (h) ? (h) : (x))
#define K_WORK_DELAYABLE_DEFINE(name, callback) int name
#define k_work_schedule(task, delay) (*(task) = (delay))
#define k_work_reschedule k_work_schedule
struct k_work {};
struct k_spinlock {};
typedef int k_spinlock_key_t;
#define k_spin_lock(lock) 0
#define k_spin_unlock(lock, key) ((void)(key))
static int64_t now;
static int64_t k_uptime_get(void) { return now; }
typedef void zmk_event_t;
struct lock_event { int state; };
#define as_zmk_studio_core_lock_state_changed(e) ((const struct lock_event *)(e))
#define as_hall_tuning_update(e) ((const struct hall_tuning_update *)(e))
static struct hall_tuning tuning_bank;
void hall_tuning_import(const struct hall_tuning *in) { tuning_bank = *in; }
static int tuning_updates;
#define raise_hall_tuning_update(packet) do { \
    assert(packet.profile.rapid[39] == 0x8f); \
    assert(packet.profile.exclusive_ms[39] == 250); \
    assert(packet.profile.stroke_um == 3200); \
    tuning_updates++; \
} while (0)
#define as_hall_config(e) ((const struct hall_config *)(e))
#define as_hall_levels(e) ((const struct hall_levels *)(e))

static int sent;
static uint8_t mask;
static uint8_t first, values[HALL_KEYS];
static struct hall_pair bank[HALL_KEYS];
static int reads;
void hall_read_bank(enum hall_bank bank_id, struct hall_pair *pairs, struct hall_tuning *out) {
    assert(bank_id == (CONFIG_ZMK_SPLIT_ROLE_CENTRAL ? HALL_PEER : HALL_LOCAL));
    reads++;
    *out = tuning_bank;
    for (int i = 0; i < HALL_KEYS; ++i) pairs[i] = bank[i];
}
bool hall_import(const struct hall_pair *pairs) {
    for (int i = 0; i < HALL_KEYS; ++i) bank[i] = pairs[i];
    return true;
}
void hall_notify(uint8_t start, const uint8_t *levels, const uint8_t *contacts, uint8_t count) {
    mask=contacts[0];
    first = start;
    for (int i = 0; i < count; ++i) values[i] = levels[i];
    sent++;
}
#define raise_hall_levels(frame) hall_notify(41, frame.values, frame.contacts, frame.count)
#define raise_hall_config(config) do { \
    assert(config.remaining_ms == 9950); \
    assert(config.floor == 30); \
    assert(config.pairs[39].extra == 97); \
} while (0)
#include "src/stream.c"

int main(void) {
    hall_publish((uint8_t[]){29,30,100}, (uint8_t[]){3,1,2}, 3);
    report(NULL);
    assert(!sent);
#if HALL_CENTRAL
    tuning_bank.stroke_um = 3200;
    tuning_bank.exclusive_ms[39] = 250;
    tuning_bank.rapid[39] = 0x8f;
    bank[39].extra = 97;
    hall_stream(true, 30, 50);
    assert(sync_work == K_NO_WAIT);
    now = 50;
    sync_config(NULL);
    assert(!tuning_updates && tuning_work == 350);
    tuning_bank.stroke_um = 0;
    sync_tuning(NULL);
    assert(reads == 1);
    assert(tuning_updates == 1);
#else
    struct hall_tuning_update update = {.profile = HALL_TUNING_DEFAULT};
    update.profile.rapid[39] = 0x8f;
    update.profile.stroke_um = 3200;
    update.profile.exclusive_ms[39] = 250;
    receive_tuning(&update);
    assert(tuning_bank.exclusive_ms[39] == 250);
    assert(tuning_bank.rapid[39] == 0x8f && tuning_bank.stroke_um == 3200);
    struct hall_config config = {.floor = 30, .interval=50, .remaining_ms = 10000};
    config.pairs[0] = (struct hall_pair){31,82,HALL_DECREASING};
    receive_config(&config);
    assert(bank[0].extra == 82 && bank[0].polarity == HALL_DECREASING);
#endif
    assert(!sent);
    report(NULL);
    assert(sent == 1 && report_work == 50 && mask==36);
    assert(values[0] == 255 && values[1] == 30 && values[2] == 100);
    report(NULL);
    assert(sent == 2);
    hall_publish((uint8_t[]){29,0,0}, NULL, 3);
    report(NULL);
    assert(sent == 3 && values[1] == 255 && values[2] == 255);
    report(NULL);
    assert(sent == 3);
#if HALL_CENTRAL
    struct hall_levels frame = {.floor = 30, .count = 1, .values = {35}};
    receive_levels(&frame);
    report(NULL);
    assert(sent == 4 && first == 41 && values[0] == 35);
    now += 201;
    report(NULL);
    assert(sent == 5 && values[0] == 255);
    on_lock(&(struct lock_event){0});
    hall_publish((uint8_t[]){80}, NULL, 1);
    report(NULL);
    assert(sent == 5);
#endif
    hall_publish((uint8_t[]){0}, NULL, 1);
    hall_stream(true, 0, 50);
    sent = 0;
    now += 9999;
    report(NULL);
    assert(sent == 1 && values[0] == 0);
    now++;
    report(NULL);
    assert(sent == 1);
    hall_stream(true, 100, 250);
    hall_publish((uint8_t[]){HALL_FAULT,99,100}, NULL, 3);
    report(NULL);
    assert(report_work == 250 && sent == 2 && values[0] == HALL_FAULT && values[1] == 255 && values[2] == 100);
    hall_stream(false, 0, 50);
    report(NULL);
    assert(sent == 2);
}
"""


class StreamTest(unittest.TestCase):
    def test_roles(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for fake in (
                "zephyr/kernel.h",
                "zephyr/logging/log.h",
                "zmk/event_manager.h",
                "zmk/split/central.h",
                "zmk/split/peripheral.h",
                "zmk/studio/core.h",
            ):
                header = root / fake
                header.parent.mkdir(parents=True, exist_ok=True)
                header.touch()
            source = root / "test.c"
            source.write_text(HARNESS)
            for central in (0, 1):
                with self.subTest(central=central):
                    exe = root / "test"
                    subprocess.run(
                        [
                            "cc",
                            "-std=c11",
                            "-Werror",
                            f"-DCONFIG_ZMK_SPLIT_ROLE_CENTRAL={central}",
                            f"-I{root}",
                            f"-I{ROOT}",
                            f"-I{ROOT / 'include'}",
                            source,
                            "-o",
                            exe,
                        ],
                        check=True,
                    )
                    subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
