"""Exercise the movement math and the actual peripheral subscription with virtual time."""

import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]

SOURCE = r"""
#include <assert.h>
#include <cormoran/hall/core.h>
#define IS_ENABLED(x) x
#define CONFIG_ZMK_SPLIT 1
#define CONFIG_ZMK_SPLIT_ROLE_CENTRAL 0
#define CONFIG_ZMK_SPLIT_RELAY_EVENT 1
#define LOG_MODULE_DECLARE(...)
#define BIT(i) (1u<<(i))
#define ZMK_EVENT_DECLARE(...)
#define ZMK_EVENT_IMPL(...)
#define ZMK_RELAY_EVENT_HANDLE(...)
#define ZMK_RELAY_EVENT_CENTRAL_TO_PERIPHERAL(...)
#define ZMK_RELAY_EVENT_PERIPHERAL_TO_CENTRAL(...)
#define ZMK_RELAY_EVENT_SOURCE_SELF 255
#define ZMK_LISTENER(...)
#define ZMK_SUBSCRIPTION(...)
#define ZMK_EV_EVENT_HANDLED 1
#define K_NO_WAIT 0
#define K_MSEC(x) (x)
#define K_WORK_DELAYABLE_DEFINE(name, callback) int name
#define k_work_schedule(task, delay) (*(task)=(delay))
#define k_work_reschedule k_work_schedule
struct k_work {};
struct k_spinlock {};
typedef int k_spinlock_key_t;
#define k_spin_lock(lock) 0
#define k_spin_unlock(lock, k) ((void)(k))
static int64_t now;
#define k_uptime_get() now
typedef void zmk_event_t;
#define as_hall_watch(e) ((const struct hall_watch *)(e))
static int replies;
#define raise_hall_values(r) do {assert(r.generation==5 && r.levels[0]==30 && r.levels[1]==0 && r.levels[3]==75); replies++;} while(0)
uint8_t hall_travel(uint32_t pos){
    assert(pos==11 || pos==HALL_EXTRA_POSITION+41);
    return pos==11 ? 30 : 75;
}
#include "src/move.c"
int main(void){
    struct motion m={0};
    motion_add(&m,HALL_X_POS,75,16);
    motion_add(&m,HALL_X_NEG,25,16);
    motion_add(&m,HALL_Y_NEG,50,16);
    motion_add(&m,HALL_Y_POS,HALL_FAULT,16);
    assert(m.axis[0]==800 && m.axis[1]==-800);
    motion_add(&m,HALL_Y_POS,50,16);
    assert(!m.axis[1]);
    motion_add(&m,HALL_WHEEL_UP,90,1);
    motion_add(&m,HALL_WHEEL_DOWN,20,1);
    motion_add(&m,HALL_WHEEL_LEFT,75,2);
    motion_add(&m,HALL_WHEEL_RIGHT,25,2);
    motion_add(&m,8,75,2);
    assert(m.axis[2]==70 && m.axis[3]==-100);
    int32_t remainder=0;
    assert(motion_tick(50,&remainder)==0 && motion_tick(50,&remainder)==1);
    assert(motion_tick(90,&remainder)==0 && motion_tick(-20,&remainder)==0);
    assert(motion_tick(-80,&remainder)==-1);
    struct hall_watch req={.generation=5,.mask=9,.positions={11,0,0,HALL_EXTRA_POSITION+41},.period=10};
    watch(&req);
    sample(0);
    assert(replies==1 && sampling==10);
    now=250;
    watch(&req);
    now=751;
    sample(0);
    assert(replies==2);
    now=1000;
    sample(0);
    assert(replies==2);
    watch(&req);
    sample(0);
    req.mask=0;
    watch(&req);
    sample(0);
    assert(replies==3);
}
"""


class MotionTest(unittest.TestCase):
    def test_movement_and_lease(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for path in (
                "zephyr/kernel.h",
                "zephyr/logging/log.h",
                "zmk/event_manager.h",
                "zmk/split/peripheral.h",
            ):
                header = root / path
                header.parent.mkdir(parents=True, exist_ok=True)
                header.touch()
            exe = root / "motion"
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-Werror",
                    f"-I{root}",
                    f"-I{ROOT}",
                    f"-I{ROOT / 'include'}",
                    "-xc",
                    "-",
                    "-o",
                    exe,
                ],
                input=SOURCE,
                text=True,
                check=True,
            )
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
