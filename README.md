# zmk-driver-hall-scan

A dual-stage Hall sensor kscan module for ZMK with a custom Studio Web UI.
See [DESIGN.md](DESIGN.md) for the scanner interface, split protocol and
validation plan.

## Module User Guide

Import this repository's west.yml and use cormoran/zmk on
`main+custom-studio-protocol`. Enable CONFIG_ZMK_HALL on both halves,
CONFIG_ZMK_SPLIT_RELAY_EVENT on split builds and CONFIG_ZMK_HALL_STUDIO_RPC
on the Studio central. Open the UI with `cd web && npm ci && npm run dev`.
