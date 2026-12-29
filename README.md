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

The supplied maps use the **left half as central** and the right half as
peripheral. Add the following settings to your existing split configuration.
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

Remove conflicting scanner and layout definitions. Include one controller
file and one side/layout file in each shield overlay. For example, the left
JIS half on a XIAO nRF52840 Plus uses these files.

```dts
#include <hall/xiao_ble.dtsi>
#include <hall/left-jis.dtsi>
```

Use `right-jis.dtsi` on the other half. For US, use `left-us.dtsi` and
`right-us.dtsi`. For a XIAO RP2040 Plus, select `xiao_rp2040.dtsi`.
See the [wiring, slot table and position numbers](dts/hall/README.md).
The Studio grid follows scan order, with shallow positions above deep ones.

## Assign behaviors

Each layer needs 148 bindings for JIS or 144 for US. A shallow press activates
row 0. A deeper press also activates row 1 while keeping row 0 pressed. Release
events occur in reverse order. This ordering also applies when a single scan
crosses both thresholds.

For example, on JIS, bind SWL31 to `&kp LSHIFT` at position 0 and `&kp A` at
position 114. A shallow press holds Shift and a deep press sends Shift+A.
If the shallow binding types a character, that character is sent before the
deep action. To use only one stage, assign `&none` to the other position.

## Calibrate each switch

**Calibrate before use.** The supplied ADC values of 1000 and 3000 are
placeholders. Measure the 12-bit ADC reading for each switch at rest and at
full travel. On each half, replace the `released` and `bottom` arrays on
`&hall_kscan` in local scan order. Both rising and falling ADC values work.

The scanner converts `(sample - released) / (bottom - released)` to an integer
percentage clamped to 0–100%. A calibration span below `min-span` (64 counts
by default), an ADC rail value (0 or 4095), or a failed reading releases the
affected key and reports a fault in the monitor. A failed frame releases all
keys on that half. Check for sensor saturation within the ADC range manually.

Measure the time for the sensor output to settle and for the bus to return
to high impedance. Adjust `settle-us` and `release-us` on `&hall_sensor`.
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
