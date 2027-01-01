# zmk-driver-hall-scan

Hall Scan gives each magnetic switch one standard ZMK keymap position.
Set a global threshold, override individual keys, or add a second action
at a shallower or deeper point. Each half scans its own sensors.

**Already flashed?** [Connect and calibrate](web/README.md) before typing.
Keep all switches released at startup and after changing layouts.

| Goal | Guide |
| --- | --- |
| Build a keyboard | [Firmware setup](#add-the-module) · [Wiring and timing](docs/hardware.md) |
| Adjust keys or inspect ADC readings | [Web controls](web/README.md) |
| Move or scroll with key travel | [Hall Move](docs/hardware.md#hall-move) |
| Extend the module | [Design](DESIGN.md) · [Protocol and storage](docs/reference.md) · [Tests](docs/development.md) |

## Add the module

Use a ZMK build with custom Studio RPC and split event relay support.
See the [test manifest](west/west-test-isolated.yml) for compatible dependencies.
Add this project to your West manifest, then update your dependencies.

```yaml
- name: zmk-driver-hall-scan
  url: https://github.com/cormoran/zmk-driver-hall-scan
  revision: main
  import: true
```

Pin a tested revision for reproducible builds. Keep both halves and the
web app on matching versions.

## Configure the firmware

Either half can be the central. Choose a split transport that leaves the
scanner pins free. For standalone builds, omit the split relay and apply
the central settings locally.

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

For USB, add the `studio-rpc-usb-uart` snippet on the central.
Enable persistent settings on each half to save calibration.

**Plan how to unlock Studio before flashing.** With persistent settings,
`CONFIG_ZMK_HALL_REQUIRE_CALIBRATION` defaults to enabled. Magnetic keys
stay muted until every active switch on that half has saved endpoints
and a stable zero. Put `&studio_unlock` on a nonmagnetic control or use
an unlocked build for initial setup.

## Connect the scanner

Define the ADC channels and a [sensor backend](docs/hardware.md) in the
shield. Point each physical layout at its scanner or composite. For an
existing backend named `my_sensor` and layout named `my_layout`, use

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

Map row 0 in local sensor order, one column per switch. Keep peripheral
positions within the split transport bitmap. Bind the primary action in
the normal keymap. A web-configured extra action applies across layers
without taking another position.

## First use

1. Flash the firmware. Leave all keys released while the scanner finds zero.
2. [Calibrate each half](web/README.md#calibrate) for the active layout.
3. Try the default 25% actuation point, then [adjust individual keys](web/README.md#set-actions).

**Upgrading from the two-row layout?** Remove the extra row from the
layout, transform and keymap. Reset any saved Studio keymap that uses the
old numbering. Recalibrate after reordering switches or layout indices.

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
