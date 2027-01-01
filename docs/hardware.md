# Hardware integration

## Sensor backends

For a shared-clock shift register with active-low sleep lines, use the
[sleep-chain binding](../dts/bindings/cormoran,sleep-chain.yaml). Set
`chain-bits` to the number of outputs. Each set bit in `slot-mask` selects
one sensor on ADC A. Set the corresponding bit in `second-mask` when
the same output also selects a sensor on ADC B. Columns follow increasing
slot order, A before B, skipping unused inputs.

For continuously powered sensors behind an analog switch, use the
[ADC multiplexer example](../tests/zmk-config/snippets/hall-mux/hall.overlay).
List 1–8 address GPIOs least significant bit first. Set
`address-to-read-delay` in microseconds. Each child describes one 12-bit
single-ended ADC input and an inclusive address range. Columns follow
ascending addresses, then child order, skipping children outside their range.

For a new circuit, implement [hall_backend_api](../include/cormoran/hall/backend.h).
Return 12-bit samples in local column order. Return zero for a full frame,
the active count for a shorter layout, or a negative error for a failed frame.

## Timing and calibration

Measure settling and bus release on your board. The sleep chain starts
with provisional `settle-us` and `release-us` values of 10 and 3 µs.
Check both ADC rails and look for saturation within the usable range.

The [scanner](../dts/bindings/cormoran,hall-kscan.yaml) targets `poll-ms`
(default 2 ms) between frame starts and yields at least one tick on overrun.
`wait-period-press` overrides this period. A longer `wait-period-idle` saves
work after one second at rest but delays the first press.

Use 12-bit `released` and `bottom` arrays for per-switch defaults or 8-bit
`default-released` and `default-bottom` codes for shared defaults. Boards
with fixed endpoints can set `CONFIG_ZMK_HALL_REQUIRE_CALIBRATION=n`.
Startup zeroing still runs. Set `CONFIG_ZMK_HALL_FILTER_DEFAULT` to choose
the initial [filter mode](reference.md#signal-processing).

## Hall Move

Include the behavior on both halves. On the central or a standalone board,
declare each output and attach a standard ZMK input listener.

```dts
#include <behaviors/hall_move.dtsi>

/ {
    pointer: hall-pointer {
        compatible = "cormoran,hall-input";
        device-id = <3>;
        display-name = "Pointer";
        interval-ms = <10>;
        max-step = <16>;
    };

    pointer-listener {
        compatible = "zmk,input-listener";
        device = <&pointer>;
    };
};
```

Bind `&hall_move 3 HALL_X_POS` directly to a magnetic position.
At 50% travel this sends +8 counts every 10 ms. Device IDs must be
unique (0–65535). Studio shows each device by its `display-name`.

| Constant | Value | Direction |
| --- | ---: | --- |
| `HALL_X_POS` | 0 | Right |
| `HALL_X_NEG` | 1 | Left |
| `HALL_Y_POS` | 2 | Down |
| `HALL_Y_NEG` | 3 | Up |
| `HALL_WHEEL_UP` | 4 | Scroll up |
| `HALL_WHEEL_DOWN` | 5 | Scroll down |
| `HALL_WHEEL_RIGHT` | 6 | Scroll right |
| `HALL_WHEEL_LEFT` | 7 | Scroll left |

Each output has its own `interval-ms` (1–1000), `max-step` (1–127,
default 16) and `max-wheel-step` (default 1). The behavior enables
`CONFIG_ZMK_HALL_INPUT` and central pointing support. Both halves need
the split event relay. Motion works with Studio disconnected.

## Local height events

For local Zephyr input consumers, enable `CONFIG_ZMK_HALL_HE_EVENTS=y`
and set `switch-height` on the scanner in micrometers. A nonzero Studio
stroke (1000–10000 µm) overrides the device value. Without a stroke,
physical height is unknown. [HE events](../include/cormoran/hall/he.h)
use vendor type `INPUT_EV_VENDOR_START + 0`, row 0 and the local sensor
column encoded as `(row << 8) | col`. The value is estimated remaining
height in µm before dead zones, from full stroke at rest to zero at bottom.
These change events stay on the scanning half.
