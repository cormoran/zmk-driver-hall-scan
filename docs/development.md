# Development

## Run the web app locally

Install Node.js 24, Git and `protoc`. From `web/` run

```sh
NPM_CONFIG_ALLOW_GIT=all npm ci
npm run generate
npm run dev
```

Open the URL printed by Vite. Regenerate TypeScript types after changing
[the schema](../proto/cormoran/hall/hall.proto). Verify both deployment paths.

```sh
npm run lint
npm test -- --runInBand
VITE_BASE=/ npm run build
VITE_BASE=/zmk-driver-hall-scan/ npm run build
```

## Firmware and integration tests

Use a West workspace matching the [test manifest](../west/west-test-isolated.yml).
Run from the module root. The unit test suite builds the firmware fixtures.

```sh
python3 -m unittest
west zmk-renode-test tests/renode --mode wired-split \
  --elf build/usb_wired_central/zephyr/zmk.elf \
  --peripheral-elf build/usb_wired_peripheral/zephyr/zmk.elf
west zmk-web-e2e --elf build/web_e2e/zephyr/zmk.elf -- npm --prefix web run e2e
```

With BabbleSim installed and `BSIM_OUT_PATH` set, run
`west zmk-ble-test tests/ble -m .` to exercise BLE separately.
Test fixtures use placeholder calibration and bindings. Use your own
shield and keymap for [hardware checks](hardware.md#timing-and-calibration).
