# zmk-driver-hall-scan

Use two standard ZMK key positions for each magnetic switch. Assign a behavior
to a shallow press and another to a deep press, then adjust their actuation
thresholds in the [web app](web/README.md). On a split keyboard, each MCU
scans its own sensors and sends key events through ZMK's usual input path.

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

## Assign behaviors

Map two positions per magnetic switch in the keyboard's matrix transform.
Row 0 is shallow and row 1 is deep. Both rows use the same local column.
A deeper press keeps the shallow behavior active. Release events occur in
reverse order even when a single scan crosses both thresholds.

For example, bind the shallow position to `&kp LSHIFT` and its deep position
to `&kp A`. A shallow press holds Shift and a deep press sends Shift+A.
If the shallow binding types a character, that character is sent before the
deep action. To use only one stage, assign `&none` to the other position.

## Switch layouts

On a board with multiple physical layouts, set the standard `kscan` phandle
on each `zmk,physical-layout` to the scanner or composite for that layout.
Each `cormoran,hall-kscan` references its own sensor backend. ZMK disables
the previous scanner before enabling the next. A single worker and ADC
workspace serve all layouts on the MCU.

## Calibrate each switch

Leave all switches up for the first 500 ms after boot or a layout change.
The scanner averages stable readings for each switch. With a saved profile,
a shift exceeding 5% of the calibrated span or an unstable reading keeps the
previous release point. A key held on the first boot cannot reliably be
distinguished from a resting key. The DT defaults of 1000 and 3000 are
placeholders. Calibrate before relying on actuation.

1. Connect the [web app](web/README.md) to the central and unlock Studio.
   Open **生 ADC・校正**. Select a key to inspect its 12-bit sample, released
   value, bottom value and normalized travel.
2. With all keys released, select **校正開始** for one half. Wait for the
   500 ms release measurement to finish. Magnetic key events on that half
   pause during calibration.
3. Press every switch on that half fully, one at a time. A green key means
   sufficient excursion was detected. You can press it further to refine
   its endpoint. Both increasing and decreasing signals work. A clipped
   sensor requires cancelling and restarting after fixing the issue.
4. Select **保存** after all keys register. Wait for **保存済み** on that
   half. Repeat on the other half. Each MCU stores one complete record per
   active layout via Zephyr settings. Storage must be enabled on each MCU.
   **キャンセル** and the three-minute timeout discard the draft.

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
The initial 10 µs and 3 µs values are provisional. The scanner waits
`poll-ms` (2 ms by default) after each frame.

## Adjust thresholds and monitor travel

[Start the web app](web/README.md) and connect to the central in Chrome or
Edge. The default shallow and deep thresholds are 25% and 75%. Set the
shallow threshold to at least 3% and the deep threshold above it, up to 100%.
Each stage releases when travel falls below its threshold minus two percentage
points. Clear a per-key override to restore the global thresholds.

The central saves changes when persistent storage is available. The peripheral
starts with defaults and applies the central's settings after synchronization.

When starting the monitor, choose a separate reporting threshold. While a key
meets or exceeds it, the firmware reports travel about every 50 ms. Set it to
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
