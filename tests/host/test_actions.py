"""Check action ordering and hysteresis independently of Zephyr."""

import subprocess
import tempfile
import unittest
from pathlib import Path


class ActionTest(unittest.TestCase):
    def test_contacts(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "actions"
            subprocess.run(
                [
                    "cc",
                    "-std=c11",
                    "-Werror",
                    "-I",
                    Path(__file__).resolve().parents[2],
                    "-I",
                    Path(__file__).resolve().parents[2] / "include",
                    "-xc",
                    "-",
                    "-o",
                    exe,
                ],
                input=r"""
#include <assert.h>
#include <string.h>
#include <cormoran/hall/frame.h>
#include "src/edges.h"
static char events[64];
static int n;
static void emit(uint8_t action, uint8_t col, bool down) {
    assert(col == 7);
    events[n++] = (down ? "PX" : "px")[action];
}
int main(void) {
    struct hall_edges q={0};
    uint8_t col;
    bool down;
    edge_push(&q,39,true);
    edge_push(&q,0,true);
    edge_push(&q,39,false);
    assert(edge_pop(&q,&col,&down) && col==39 && down);
    assert(edge_pop(&q,&col,&down) && col==0 && down);
    assert(edge_pop(&q,&col,&down) && col==39 && !down);
    assert(!edge_pop(&q,&col,&down));
    for(int j=1;j<40;j++)edge_push(&q,j,true);
    for(int j=0;j<40;j++)edge_push(&q,j,false);
    while(edge_pop(&q,&col,&down)){}
    for(int j=0;j<5;j++)assert(!q.applied[j]);

    uint8_t state=0;
    struct hall_pair pair = {40,0,0};
#define SAMPLE(x) hall_step(&state,7,(x),pair,emit)
    SAMPLE(100); SAMPLE(38); SAMPLE(37);
    assert(!strcmp(events,"Pp"));
    pair.extra=20;
    SAMPLE(19); SAMPLE(20); SAMPLE(40); SAMPLE(38); SAMPLE(37); SAMPLE(18); SAMPLE(17);
    assert(!strcmp(events,"PpXPpx"));
    SAMPLE(100); SAMPLE(HALL_FAULT);
    assert(!strcmp(events,"PpXPpxXPpx"));
    pair.extra=70;
    SAMPLE(100); SAMPLE(0);
    assert(!strcmp(events,"PpXPpxXPpxPXxp"));
    SAMPLE(70); pair.extra=0; SAMPLE(70); SAMPLE(0);
    assert(!strcmp(events,"PpXPpxXPpxPXxpPXxp"));
    n=0;
    memset(events,0,sizeof(events));
    struct hall_trigger trigger={0};
    pair.extra=70;
#define RT(x) hall_step_tuned(&state,7,x,pair,emit,&trigger,5,0x43)
    RT(39); RT(40); RT(60); RT(80); RT(78);
    assert(!strcmp(events,"PX"));
    RT(77); RT(73); RT(70); RT(71); RT(73);
    assert(!strcmp(events,"PXp"));
    RT(74); RT(64); RT(62); RT(63); RT(66);
    assert(!strcmp(events,"PXpPxpP"));
    RT(0); RT(12); RT(17);
    assert(!strcmp(events,"PXpPxpPp"));
    RT(100); RT(HALL_FAULT); RT(16);
    assert(!strcmp(events,"PXpPxpPpPXxp"));
    pair.primary=3;
    pair.extra=0;
    hall_step_tuned(&state,7,3,pair,emit,&trigger,10,0);
    assert(state==1);
    hall_step_tuned(&state,7,0,pair,emit,&trigger,10,0);
    assert(state==0);
}
""",
                text=True,
                check=True,
            )
            subprocess.run([exe], check=True)


if __name__ == "__main__":
    unittest.main()
