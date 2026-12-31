# Hall Scan web app

Open the app over HTTPS or on localhost in Chrome or Edge. Connect to the
central over USB or Bluetooth and unlock Studio to load the global thresholds.
Use the same revision of the [firmware](../README.md) and the web app.

## Connect over USB

Use a data cable to connect the central, then press **USB で接続** and
select the keyboard. Android Chrome uses WebUSB when available. Desktop
browsers prefer Web Serial and use WebUSB when Web Serial is unavailable.
Only Web Serial attempts to reconnect to a previously paired port on load.
Bluetooth is still available in compatible browsers.

WebUSB communicates with the existing Studio USB CDC ACM port. No additional
firmware transport is required. If the port is busy, disconnect DYA Studio,
serial terminals and other tabs before retrying. If the keyboard exposes
two unnamed ACM ports, Hall Scan uses the second one for Studio.

## Set thresholds

The keyboard view uses the active Studio physical layout, layer bindings
and each scanner's matrix transform. Each key shows its standard binding. Select another layer to inspect it. Studio keymap notifications
refresh the layout and clear the selected key and live readings. Refresh
manually after connecting a missing half. Key numbers remain
available when layout metadata is missing.

Set the global primary threshold or select a key and enable its primary
override. Independently enable an extra behavior, choose it from Studio's
list and supply its parameters. For key presses, use the key selector or
enter a full encoded HID usage as parameter 1. An extra threshold below the
primary fires first. A higher one fires second. The extra applies across
layers. Clearing a key removes its threshold, polarity and extra behavior
and frees its pool space.

Use **磁気スイッチの極性** to select whether ADC values rise or fall as you
press. Check the raw readings in **生 ADC・校正** before choosing. Automatic
follows the calibration endpoints. A key can inherit the global setting or
use its own direction, including automatic. Apply the setting before starting
calibration. Only peaks in the selected direction count during capture.

Key IDs 1–40 belong to the central and 41–80 to the peripheral. Within each
range, IDs follow the backend's local column order. The keyboard's active
ZMK layout supplies the corresponding key positions and legends. Unused
IDs in each range stay reserved.

## Tune the signal and Rapid Trigger

Open **入力補正・ラピッドトリガー** with **全キー共通** selected. Changes take
effect when you press **入力補正を反映**. Apply changes before switching keys
or closing the panel.

- Compare raw ADC and filtered ADC on the selected key in **生 ADC・校正**.
  The median filter removes isolated spikes. The two smoothing modes reduce
  smaller fluctuations at the cost of some delay. Calibration always uses
  the raw samples.
- Enter the full stroke in micrometers, or leave it at zero if unknown.
  A 3.5 mm switch uses 3500 µm. Distance labels are estimates and depend on
  your switch and the response curve.
- At 25%, 50% and 75% of the calibrated ADC span, set the corresponding
  percentage of physical travel. The graph joins these points with straight
  lines. Keep the values strictly increasing. Use **直線に戻す** for a
  linear response when measurements are unavailable.
- Set the release and bottom dead zones to ignore travel near each end.
  The remaining stroke maps to 0–100%. Fixed thresholds use hysteresis to
  prevent repeated switching near one point.
- Rapid Trigger acts on the primary binding. After the initial threshold
  crossing, the release slider sets how far the switch must rise from its
  deepest point. The re-press slider sets the distance back down from its
  shallowest point. Both use 1–15% of the active stroke. Fully releasing
  the switch resets the initial threshold.

Select an individual key to override Rapid Trigger, including turning it
off on just that key. Check **キー … だけ上書きする** and apply with
**ラピッドトリガーを反映**. Uncheck the override and apply to inherit again.
These overrides are independent of the primary threshold and extra binding.

## Assign pointer movement

Select a magnetic switch, enable the extra action and choose **Hall Move**.
Pick an output by its Device Tree display name. Choose +X, -X, +Y, -Y,
or one of the four vertical or horizontal scroll directions offered by
the firmware.
Set the extra threshold and apply. To move without also typing, use a
standard Hall Move binding in Studio or assign None to the primary action.
Speed grows with travel. The output interval is set in the
[device definition](../README.md#move-a-pointer-with-key-travel).

For exclusive shallow and deep actions, enable **浅押しと深押しのどちらか一方だけ発動**
on a key with an extra behavior. The shallow action waits up to the selected
1–250 ms. An early release taps it. Reaching the deeper threshold before
the deadline selects only the deeper action. Disable the option to allow both.

## Monitor travel

Set a reporting threshold and start the monitor. This threshold is independent
of the actuation thresholds. The monitor shows keys at or above the selected
value and flags calibration or measurement faults. Use 0% to see all keys.

Each key fills from the bottom in proportion to travel. Open **生 ADC・校正**
to see raw 12-bit readings instead of the second legend. Select a key to see
both endpoints and its travel. Follow the [calibration steps](../README.md#calibrate-each-switch)
to measure and save one half at a time.

Select **通知間隔** before starting. The default is 50 ms, with options
from 25 to 250 ms. Peripheral samples refresh at most every 50 ms.
The labels show the scanner contact state at sampling time. **未発動** means
neither contact has fired, **標準** is the primary and **追加** is the extra.
A short tap can occur entirely between samples. The app renews the subscription
every four seconds. The firmware stops sending updates ten seconds after
the last renewal.

## Edit and back up calibration

The live ADC panel mutes magnetic key and pointer output during its
diagnostics lease. Position discovery and the normal travel stream do not
mute input. If the browser disconnects, the lease expires within ten seconds.
When the panel reports a pending key, check its saved endpoints and release
the switch for a stable zero. Complete the profile for each half, close the
panel and release all keys for at least 100 ms.

Select a key in **生 ADC・校正** to see the peak-to-peak ADC variation
during the last release measurement. The list below the keyboard identifies
unstable, saturated, potentially held or undersampled keys and insufficient
travel. Select a key from the list to inspect it. During a whole-half
capture, **測定できたキーだけ保存** saves valid readings while keeping
previous values for the remaining keys. A half that still requires
calibration stays muted.

After a confirmed change, **校正を元に戻す** restores the preceding stored
values on that half. **校正をやり直す** reapplies the change. Each half
has one step of history in the current browser session. The controls
appear only when fresh readings confirm the expected layout, key count,
write token and saved values. Keep a file backup for longer-term recovery.

With **生 ADC・校正** open, select a key. Compare **保存値** (stored) with
**適用中** (currently applied, including polarity and drift). Type released
and bottom readings or copy the latest raw reading while holding the switch
at the desired point. Check the preview of the rounded endpoints. Save,
reset to board defaults, or measure that key alone. A timeout means the
write could not be confirmed. Check the saved values before retrying.

Export each half separately after all its pages arrive. The JSON file
contains saved calibration for the active layout in sensor order. An unset
key is represented by null. Live corrections, polarity and behavior settings
are excluded. Use the same board and layout when restoring. The browser
checks the file format, side, layout index, count and spans before enabling
confirmation. Restoring replaces that half's calibration in a single write,
including clearing any keys marked null. For example, when changing switches
on the left half, keep a backup of its previous profile before editing it.

## Run locally

Install Node.js 24, Git and `protoc`. From the `web` directory, run the
following commands and open the local URL printed by Vite.

```sh
NPM_CONFIG_ALLOW_GIT=all npm ci
npm run generate
npm run dev
```

## Verify changes

The TypeScript types are generated from [the protobuf definitions](../proto).
Run these checks from the `web` directory.

```sh
npm run lint
npm test -- --runInBand
VITE_BASE=/ npm run build
VITE_BASE=/zmk-driver-hall-scan/ npm run build
```

Run the Renode end-to-end test from the module root after building the
`web_e2e` firmware.

```sh
west zmk-web-e2e --elf build/web_e2e/zephyr/zmk.elf -- npm --prefix web run e2e
```
