# Hall Scan web app

Open the app over HTTPS or on localhost in Chrome or Edge. Connect to the
central over USB or Bluetooth and unlock Studio to load the global thresholds.
Use the same revision of the [firmware](../README.md) and the web app.

## Set thresholds

The keyboard view uses the active Studio physical layout, layer bindings
and each scanner's matrix transform. The two legends show shallow and deep
bindings. Select another layer to inspect it. Refresh the layout after
changing it in Studio or connecting a missing half. Key numbers remain
available when layout metadata is missing.

Select a key to override the global shallow and deep thresholds. Clear its
override to follow the global settings again. The app displays a warning
when settings are stored only in RAM.

Key IDs 1–40 belong to the central and 41–80 to the peripheral. On each half,
count populated slots in ascending order, A before B, skipping missing
inputs. Unused IDs in each range stay reserved. See the
[slot table](../dts/hall/README.md) to find a switch by its PCB label.

## Monitor travel

Set a reporting threshold and start the monitor. This threshold is independent
of the actuation thresholds. The monitor shows keys at or above the selected
value and flags calibration or measurement faults. Use 0% to see all keys.

Each key fills from the bottom in proportion to travel. Open **生 ADC・校正**
to see raw 12-bit readings instead of the second legend. Select a key to see
both endpoints and its travel. Follow the [calibration steps](../README.md#calibrate-each-switch)
to measure and save one half at a time.

Travel updates arrive about every 50 ms. The app renews the subscription
every four seconds. The firmware stops sending updates ten seconds after
the last renewal.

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
