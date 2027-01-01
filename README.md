# zmk-driver-hall-scan

Use one standard ZMK key position per magnetic switch. Configure an optional
second behavior and individual actuation thresholds in the [web app](web/README.md).
Each half scans its own sensors. Standard keys use the normal ZMK input path.

## Add the module

Use a ZMK build with custom Studio RPC and split event relay support. The
module tests use the `main+custom-studio-protocol` branch of
[cormoran/zmk](https://github.com/cormoran/zmk), tested at `1e342d5`.
Add this entry to the `projects` list in your keyboard's West manifest and
update the dependencies.

```yaml
- name: zmk-driver-hall-scan
  url: https://github.com/cormoran/zmk-driver-hall-scan
  revision: main
  import: true
```

For reproducible builds, replace `main` with a tested commit. Use the same
revision for the firmware and web app. The current protocol uses a separate
request and response for each operation in a protobuf `oneof`. It is
incompatible with the earlier flat message format.

[hall.proto](proto/cormoran/hall/hall.proto) defines the wire format.
[hall.options](proto/cormoran/hall/hall.options) narrows bounded integers
in the generated firmware structs. Key IDs, percentages and timing fields
fit in 8 bits. Behavior IDs, stroke lengths and ADC spans use 16 bits.
Both behavior parameters and calibration tokens keep all 32 bits. These
storage widths do not change the encoding of valid messages.

### Configure a split keyboard

Either half can be the central. Add the following settings to your split
configuration and keep peripheral positions within the transport bitmap.
Choose a split transport that leaves the scanner pins free. For a standalone
keyboard, omit the split settings.

```ini
# Both halves
CONFIG_ZMK_HALL=y
CONFIG_ZMK_SPLIT_RELAY_EVENT=y
CONFIG_ZMK_KSCAN_EVENT_QUEUE_SIZE=80

# Central only
CONFIG_ZMK_STUDIO=y
CONFIG_ZMK_HALL_STUDIO_RPC=y
CONFIG_ZMK_STUDIO_RPC_RX_BUF_SIZE=128
CONFIG_ZMK_STUDIO_RPC_TX_BUF_SIZE=128
```

For USB, add the `studio-rpc-usb-uart` snippet to the central build. Bind
`&studio_unlock` to an accessible key so you can unlock Studio.

### Select the hardware and layout

Define the ADC channels, sensor wiring, layout and matrix transform in your
keyboard's shield. Reference a device implementing the Hall backend API
from the [scanner node](dts/bindings/cormoran,hall-kscan.yaml). For example,
given a backend with the label `my_sensor` and an existing physical layout
called `my_layout`, connect them in the shield overlay.

```dts
/ {
    my_scanner: hall-scanner {
        compatible = "cormoran,hall-kscan";
        sensor = <&my_sensor>;
    };
};

&my_layout {
    kscan = <&my_scanner>;
};
```

For a shared-clock shift register with active-low sleep lines, use the
[sleep-chain binding](dts/bindings/cormoran,sleep-chain.yaml). Set
`chain-bits` to the number of outputs. Each set bit in `slot-mask` selects
one sensor on ADC A. Set the corresponding bit in `second-mask` when
the same output also selects a sensor on ADC B. Columns follow increasing
slot order, A before B, skipping unused inputs.

For continuously powered sensors behind an analog switch, use the
[ADC multiplexer example](tests/zmk-config/snippets/hall-mux/hall.overlay).
List 1–8 address GPIOs least significant bit first. Set
`address-to-read-delay` in microseconds. Each child describes one 12-bit
single-ended ADC input and an inclusive address range. Columns follow
ascending addresses, then child order, skipping children outside their range.

On the scanner, `wait-period-press` overrides `poll-ms`. Set
`wait-period-idle` to increase the target scan period after one second
at rest. Longer idle intervals increase the first press latency.

## Tune travel and Rapid Trigger

Start with calibration. In Hall Studio, compare raw and filtered ADC while
the key rests, then while pressing it slowly. Calibration always uses raw
samples. A rail reading resets the filter and releases the key.

1. Choose a filter. Mode 0 passes samples through (module default), 1
   takes the median of three, and 2 or 3 adds exponential smoothing with
   weights of 1/2 or 1/4 for new samples. A median change of at least 64
   counts from the smoothed value bypasses smoothing. Set the build
   default with `CONFIG_ZMK_HALL_FILTER_DEFAULT`.
2. If measured travel is nonlinear, enter the actual travel percentages
   at 25%, 50% and 75% of the calibrated ADC span. Use increasing values
   from 1 to 99. The default curve is linear. Top and bottom dead zones
   each accept 0–30%. The remaining travel is rescaled to 0–100%.
3. Enable Rapid Trigger globally or on individual keys. The first press
   uses the primary threshold. Retracting by the release distance from
   the deepest point releases the key. Pressing again by the press
   distance from the shallowest point reactivates it. Returning to zero
   resets the cycle. Each distance accepts 1–15 percentage points.
   Set both to zero to disable it. Extra bindings retain fixed thresholds.

`GetTuning` and `SetTuning` use key 0 for the full global profile. For a
specific key, supply only the two Rapid Trigger distances or omit the
tuning message to restore inheritance. Threshold overrides are independent.
Budget 10 additional pool bytes for a custom profile and 2 per explicit
key override, including an explicit disable. Inherited keys cost nothing.

For local Zephyr input consumers, enable `CONFIG_ZMK_HALL_HE_EVENTS=y`
and set `switch-height` on the scanner in micrometers. A nonzero Studio
stroke (1000–10000 µm) overrides the device value. Without a stroke,
physical height is unknown. [HE events](include/cormoran/hall/he.h)
use vendor type `INPUT_EV_VENDOR_START + 0`, row 0 and the local sensor
column encoded as `(row << 8) | col`. The value is estimated remaining
height in µm before dead zones, from full stroke at rest to zero at bottom.
These change events stay on the scanning half.

## Assign behaviors

Map row 0 once per switch. The column is the local sensor index. Bind the
primary action in the ordinary ZMK keymap, including any layer overrides.
The optional extra binding is shared across layers and runs on the central
through ZMK's behavior API. It does not occupy a keymap or combo position.

For example, bind A in the keymap and set its primary threshold to 40%.
Add Left Shift at 20% to press Shift first. Set the extra threshold to 70%
to activate it after A instead. Both actions remain active at full travel.
Typing at the first threshold takes effect immediately in this default mode.

For a single action per stroke, enable **浅押しと深押しのどちらか一方だけ発動**
on a key with an extra binding. Set the decision window to 1–250 ms.
For example, with A at 25%, B at 75% and a 60 ms window, reaching 75%
within 60 ms of crossing 25% selects B alone. Otherwise A fires at the
deadline or on earlier release. Once selected, the action cannot switch
until travel returns below the shallow release point. The lower threshold
can belong to either binding. Rapid Trigger applies to a selected primary.
A measurement fault cancels a pending tap. Set `Extra.exclusive_ms` to 0
to restore independent contacts.

Upgrade both halves and the web app together. Remove the old second row
from the layout, transform and keymap. Reset any saved Studio keymap that
uses the previous position numbering. Old threshold pairs are ignored.

## Move a pointer with key travel

Include the behavior on both halves. On the central or a standalone board,
declare each output and attach a standard ZMK input listener. For example,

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

Use `&hall_move 3 HALL_X_POS` in a magnetic switch's ordinary keymap slot
to move right. Alternatively, choose **Hall Move** for the switch's extra
action in the web editor. The first parameter selects a unique device ID
(0–65535). The second selects a direction.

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

Wheel directions use `max-wheel-step` (default 1) for full travel.

Each device has its own `interval-ms` (1–1000 ms) and `max-step` (1–127
relative counts at full travel, default 16). While held, a switch contributes
its normalized travel times the maximum step on every tick. At 50% travel
the example sends +8 counts every 10 ms. Fractions carry over between ticks.
Simultaneous inputs on one device add or cancel on each axis. Up to eight
active bindings can drive the outputs at once. A missing or faulty sensor
contributes zero. Assign this behavior directly to a magnetic position.

The behavior enables `CONFIG_ZMK_HALL_INPUT` and central pointing support.
A split keyboard needs the split event relay on both halves. Update both
halves together. Only active remote bindings request travel updates. The
peripheral samples at the fastest requested interval, bounded to 8–50 ms.
Each output still uses its own timer and the most recent reading. Studio
and the web monitor can be disconnected.

## Switch layouts

On a board with multiple physical layouts, set the standard `kscan` phandle
on each `zmk,physical-layout` to the scanner or composite for that layout.
Each `cormoran,hall-kscan` references its own sensor backend. ZMK disables
the previous scanner before enabling the next. A single worker and ADC
workspace serve all layouts on the MCU.

## Set switch polarity

Flash both halves together. The split configuration now includes polarity
and uses a new relay identifier. In the [web app](web/README.md), open
**生 ADC・校正** and compare raw ADC readings at rest and during a press.
Under **磁気スイッチの極性**, choose automatic (the default), increasing
or decreasing. Apply to all switches or select an individual key. Each key
inherits the global direction unless you explicitly select a direction or
automatic for that key.

Automatic uses the order of the calibrated endpoints. A forced direction
keeps the released value at 0% and projects the span in the chosen direction,
limited to ADC codes 1–4094. The stored calibration and raw readings stay
unchanged. Recalibrate after changing polarity for accurate travel. Manual
calibration ignores peaks in the opposite direction. Keys, extra actions,
pointer motion and live travel all use the same direction.

## Calibrate each switch

Leave all switches released at boot and on every layout change. Each MCU
measures a stable zero for every active switch in 500 ms windows. A stable
mean becomes the live release point even if it differs substantially from
the saved release. The saved bottom stays fixed. Unstable, clipped or
too-narrow measurements are retried. A measurement that would reverse a
saved range is also rejected. A switch held partway down can look stable,
so release all switches and restart if travel appears shortened.

With `CONFIG_ZMK_HALL_REQUIRE_CALIBRATION=y`, each half also requires saved
endpoints for **every** active switch in the selected layout. This defaults
on with persistent settings. Provide a Studio unlock control independent of
magnetic input, or use an unlocked image for initial setup. Boards provisioned
only with fixed DT endpoints can set the option to `n`. They still wait for
stable zeros. Raw readings and travel remain available while input is muted.

The live ADC panel pauses magnetic input on each reporting half. After
saving, close the panel and release all switches. All channels must read
below 3% for 100 ms before primary, extra and pointer actions resume.
Resetting a key with required calibration pauses that half until the key
has saved endpoints again. A cancelled calibration keeps the last saved
profile.

1. Connect the [web app](web/README.md) to the central and unlock Studio.
   Open **生 ADC・校正**. Select a key to inspect its 12-bit sample, released
   value, bottom value and normalized travel.
2. With all keys released, select **校正開始** for one half. Wait for the
   500 ms release measurement to finish. Magnetic key events on that half
   pause during calibration. The firmware compares five 100 ms averages,
   so an isolated spike or small fluctuations do not invalidate a whole
   half. If the app reports an unstable release, check the indicated key
   with all switches released. A reading of 0 or 4095 indicates clipping
   or an ADC fault. Check wiring and settling time before retrying.
3. Press every switch on that half fully, one at a time. A green key means
   sufficient excursion was detected. You can press it further to refine
   its endpoint. Both increasing and decreasing signals work. A clipped
   sensor requires cancelling and restarting after fixing the issue.
4. Select **保存** after all keys register. Wait for **保存済み** on that
   half. Repeat on the other half. Each MCU stores one complete record per
   active layout via Zephyr settings. Storage must be enabled on each MCU.
   **キャンセル** and the three-minute timeout discard the draft.

The panel shows peak-to-peak release noise in raw ADC counts. This
includes isolated spikes that the stability check can tolerate. Check
the per-key status for drift, saturation, a suspected held switch, missing
samples or insufficient travel after quantization. After replacing a switch
with different endpoints, clear the old pair before recalibrating.

When only some keys have valid endpoints, **測定できたキーだけ保存**
commits those keys in one write and keeps the previous values of the others.
Required calibration still blocks the half until every key is ready.
Use **元に戻す** or **やり直す** for the last matching change on each half.
History is local to the browser session. The controls require fresh
readings with matching layout, operation token and stored values.

To recalibrate just one key, select it in **生 ADC・校正**, click
**このキーだけ再校正**, wait for release measurement, then bottom out that
key and click **保存**. Only that key needs to pass calibration. Magnetic
events still pause on the selected half during measurement.

For direct editing, compare the stored and applied endpoints. Enter ADC
values from 1 to 4094 or use the buttons to copy live samples. Check the
rounded values, then click **このキーを保存**. **このキーをリセット** clears
that key's saved pair and restores its board defaults after confirmation.
Both actions preserve other keys and their live corrections. Flash both
halves and use a matching [Web UI](web/README.md) for the new diagnostics
format and per-half JSON backup and restore.

At rest, after one second within 1% of the span, the release point can
follow drift by one ADC count every 250 ms. Drift and automatic startup
adjustments stay in RAM. Manual saves are the only calibration flash writes.

Each saved endpoint uses one byte. A code from 0 to 255 represents the
midpoint of a 16-count ADC bin, with at most eight counts of rounding.
The web monitor, drift correction and rail checks use the original 12-bit
samples. The firmware reads older 12-bit profiles and writes the compact
format on the next explicit save. When downgrading, recalibrate.

The scanner converts `(sample - released) / (bottom - released)` to an integer
percentage clamped to 0–100%. A calibration span below `min-span` (64 counts
by default), an ADC rail value (0 or 4095), or a failed reading releases the
affected key and reports a fault in the monitor. A failed frame releases all
keys on that half. Check for sensor saturation within the ADC range manually.

Measure the time for the sensor output to settle and for the bus to return
to high impedance. Adjust `settle-us` and `release-us` on the sleep-chain node.
The initial 10 µs and 3 µs values are provisional. The scanner targets
`poll-ms` (2 ms by default) between frame starts. It counts ADC and processing
time toward the period and yields for at least one tick on overrun.

## Adjust thresholds and monitor travel

[Start the web app](web/README.md) and connect to the central in Chrome or
Edge. **USB で接続** selects WebUSB on Android Chrome and prefers Web Serial
on desktop. Both use the existing Studio USB serial interface.

The default primary threshold is 25%. Each threshold accepts 3–100%.
The extra threshold must differ from the effective primary threshold. Fixed
actions release below their threshold minus the configured hysteresis
(1–10 percentage points, default 2). Zero travel always releases.

Hall Studio enables the custom-settings dependency. It stores only configured
keys in a shared pool. A primary or polarity override (or both) uses 2 bytes. An extra binding uses
13 bytes including both parameters and the optional primary override,
or 14 with an exclusive window. Clearing
a key frees its payload. The global setting uses one byte by default and two with explicit polarity. The
pool reserves a fixed RAM budget (`CONFIG_ZMK_HALL_POOL_SIZE`, default 320
bytes). Use 1292 for 80 exclusive bindings, 80 Rapid Trigger overrides and both global settings.
The sizes exclude descriptor, page and flash metadata. Calibration is separate.

The central saves changes when persistent storage is available. The peripheral
starts with defaults and applies the central's settings after synchronization.
Allow the split link to settle after editing. Tuning follows the threshold
packet by 350 ms to avoid exhausting the Bluetooth transmit queue.

When starting the monitor, choose a separate reporting threshold. While a key
meets or exceeds it, the firmware reports travel and current contact states (primary and extra).
Choose a period of 25–250 ms (default 50 ms). The split link has a 50 ms
minimum period. A tap shorter than one period may fall between reports. Set it to
0% to show all keys. When the last key drops below the threshold, the firmware
sends one clearing update. Monitoring expires within about 10 seconds of the
last renewal from the browser. The firmware does not store travel reports.

## Development and testing

For another circuit, implement [hall_backend_api](include/cormoran/hall/backend.h)
and reference the device in the scanner's `sensor` property. Return one frame
of 12-bit samples in local column order per scan. The supplied backend handles
SLEEP control in [sleep_chain.c](src/sleep_chain.c). See the
[design notes](DESIGN.md) and [test manifest](west/west-test-isolated.yml).

```sh
python3 -m unittest
west zmk-renode-test tests/renode --mode wired-split \
  --elf build/usb_wired_central/zephyr/zmk.elf \
  --peripheral-elf build/usb_wired_peripheral/zephyr/zmk.elf
west zmk-web-e2e --elf build/web_e2e/zephyr/zmk.elf -- npm --prefix web run e2e
```

Test firmware includes placeholder calibration and test-specific bindings.
Use your own shield, keymap and split transport settings on hardware.

## Acknowledgments and licensing

Thank you to **cr3eperall** for
[zmk-feature-hall-effect](https://github.com/cr3eperall/zmk-feature-hall-effect/tree/5ecb1253dc44dcf254bb6707093ebb24f1c6da24).
Its signal processing, adjustable actuation, Rapid Trigger, mouse forwarding,
and multiplexer design informed this module. The optional HE output follows
its vendor event type, row/column encoding and height convention.
Copyright (c) 2025 cr3eperall. The [original MIT license and copyright
notice](LICENSES/zmk-feature-hall-effect.txt) are included with this module.
Hall Scan is distributed under the [MIT license](LICENSE).

Thanks also to [pukuhei / LiTomNoa](https://github.com/pukuhei/LiTomNoa/tree/438f6e2b7b22017d96196a3da57372b386f3fc07/modules/zmk-driver-kscan-he)
for the calibration diagnostics, exclusive press timing and live monitoring
ideas, and to [gohanda11 / zmk-driver-kscan-he](https://github.com/gohanda11/zmk-driver-kscan-he/tree/b4a37e270e33d272c5d8da8598f7d8676a00eb1e)
for the underlying Hall scanner reference. See the original MIT notices
for [pukuhei](LICENSES/LiTomNoa.txt) and [gohanda11](LICENSES/zmk-driver-kscan-he.txt).
Hall Scan keeps its own single [Studio protocol](proto/cormoran/hall/hall.proto).
