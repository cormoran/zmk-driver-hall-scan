# Hall Scan reference

## Signal processing

| Setting | Range and behavior |
| --- | --- |
| Filter | 0 passes through, 1 takes the median of three, 2 and 3 smooth the median with weights of 1/2 and 1/4. Changes of 64 counts or more bypass smoothing. |
| Response curve | Set increasing travel values (1–99%) at 25%, 50% and 75% of ADC span. Default linear. |
| Dead zones | 0–30% at each end. |
| Fixed release | Threshold minus hysteresis (1–10 percentage points, default 2). Zero always releases. |
| Rapid Trigger | Press and release distances of 1–15 percentage points. Both zero disables it. Primary only. |
| Stroke | 1000–10000 µm overrides the board setting. Zero uses the board value. |

Travel is `(sample - released) / (bottom - released)` clamped to 0–100%.
Automatic polarity follows endpoint order. Forced polarity projects the
span from release in the chosen direction within ADC codes 1–4094.
It leaves saved endpoints unchanged.

## Calibration

- Release uses five 100 ms averages. Each block needs samples. The firmware
  trims extremes in sufficiently populated blocks. Averages must agree
  within 32 counts. Clipping or repeated large excursions invalidate the window.
- Capture uses the largest excursion supported by two consecutive samples
  in the same direction. Both raw and rounded spans must meet `min-span`
  (default 64 counts). Incomplete raw capture takes precedence over rounding
  loss when reporting a failed full save.
- Each endpoint occupies one byte representing the midpoint of a 16-count
  bin. Rounding changes a reading by at most eight counts. After one second
  within 1% of rest, release can drift one count every 250 ms.

## Storage

The central shares one `CONFIG_ZMK_HALL_POOL_SIZE` budget across Hall
settings (default 320 bytes). Sizes exclude metadata and calibration.

| Record | Bytes |
| --- | ---: |
| Inherited key | 0 |
| Global threshold, optionally with polarity | 1–2 |
| Key threshold or polarity or both | 2 |
| Extra binding including overrides | 13 |
| Extra binding with exclusive timing | 14 |
| Global tuning | 10 |
| Explicit Rapid Trigger override, including off | 2 |

All 80 keys with exclusive bindings and Rapid Trigger overrides plus both
global records need 1292 bytes. Clearing an override frees its payload.

## Studio RPC

The secured `cormoran__hall` subsystem uses one [schema](../proto/cormoran/hall/hall.proto)
with request and response `oneof` fields. Errors carry negative errno values.
[Nanopb options](../proto/cormoran/hall/hall.options) bound firmware storage.
Behavior parameters and write tokens retain 32 bits.

Key 0 addresses global settings. Keys 1–40 identify central sensors and
41–80 peripheral sensors in local column order. Unused IDs stay reserved.
For per-key `SetTuning`, omit tuning to restore inheritance.

| Channel | Format and lifetime |
| --- | --- |
| Travel | Up to 40 percentages per half, 254 for fault, 255 below the inclusive reporting floor. Two contact bits per key. One clearing update after release. |
| Diagnostics | Up to four 12-byte records per page every 60 ms per half. Both browser subscriptions expire after 10 seconds without renewal. |
| Extra contacts | Five-byte bitmap refreshed every 100 ms while held. Timeout 500 ms. Transition queue capacity 32. |
| Remote motion | Up to eight active bindings. Sample every 8–50 ms. Renew every 250 ms, expire after 750 ms. Ignore old generations and samples older than 150 ms. |

Each diagnostic record starts with little-endian 16-bit sample, release and
bottom values. Six bytes follow for position (255 unmapped), saved flag,
travel, fault and two stored bins. `count` covers the whole half.

Calibration targets `first_key` 1 or 41. A peripheral acknowledgment confirms
dispatch. Check that half's phase (0 idle, 1 startup, 2 release, 3 capture),
result and saved state for completion. `pending_key` identifies the first
missing zero or required calibration. `SetCalibration` writes consecutive
bin pairs for one layout. A zero pair clears a key. The browser verifies
the echoed token and handles JSON conversion locally.
