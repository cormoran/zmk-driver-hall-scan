# Dual-stage Hall scanner

A. Start from the custom Studio template. Use its ZMK fork with the current
response buffers and event relay. Build in an isolated shared West profile.

B. A backend presents a complete array of 12-bit samples in local slot order
(A then B, skip holes). A different ADC multiplexer can provide the same API.
DT owns wiring, fallback endpoints and timing. The kscan driver normalizes
either polarity, rejects clipped samples and narrow spans, and emits ordinary
row 0 (shallow) and row 1 (deep) changes. Local column is the dense key index.
Deep retains shallow. Release in reverse order with 2 percentage points of
hysteresis. Invalid data releases both positions. The keyboard owns its wiring,
layout and transform. The scanner queries the active ZMK transform to map
both stages to Studio positions.

C. Central owns global and per-key threshold pairs in percent, 25/75 by
default. Keys 1..40 are central and 41..80 peripheral, 0 means global.
Persist explicit edits with Zephyr settings when enabled. Use one atomic pair
per record and a dedicated secured RPC for cross-field validation. Sync a
complete peripheral bank by split relay periodically for reconnects. No raw
scan traffic across the link when monitoring is off.

Studio Request.request_type and Response.response_type are protobuf oneofs.
Each get, set, clear or stream request has a matching response message.
Get, set and clear return effective Thresholds including inheritance and
persistence. Stream acknowledges enabled and floor for both halves.
Invalid or missing operations return ErrorResponse with a negative errno.
Require 3 <= shallow < deep <= 100. STREAM uses an independent inclusive
0..100 floor and a renewable 10 s lease. Each notification is one half's
snapshot (0..100 percent, 254 fault, 255 below floor) at 20 Hz when active,
including one clearing snapshot on release. Bound packets to 40 keys and
require RX/TX >= 128. No devices means empty telemetry. Web UI edits one
pair, resets inheritance and renders live bars. Keep the codec stable.

D. Diagnostics uses a separate 10 s lease. The browser briefly requests
positions_only pages on connection, then subscribes to measurements only
while the ADC panel is open. Each side cycles through up to eight sensors
per 60 ms page. Snapshot.sensors consists of little-endian 16-bit sample,
release and bottom codes, followed by one byte each for shallow position,
deep position, travel and fault. Position 255 means unmapped. Snapshot.count
is the active sensor count on that side. Backends return zero for the full
frame or a positive active count for a shorter layout. A negative error
invalidates the frame.

StartCalibration, SaveCalibration and CancelCalibration target first_key
1 or 41. Peripheral acknowledgements confirm dispatch. Observe phase
(0 idle, 1 startup, 2 release, 3 capture), saved and result on that side
for completion. Each MCU validates a complete draft before writing a single
versioned settings record. Release sampling requires at least five frames
with a spread of at most 32 counts. Capture keeps the largest excursion
supported by two consecutive samples in the same direction. Recalibrate
after changing the switch order or reordering layout indices.

E. Test both sample polarities, stage ordering, invalid data, lease and
threshold boundaries, exact GPIO sequence, split and Studio paths, Web
loader stability and both build bases. Verify on hardware before deployment
by measuring bus release and settling, checking ADC rails and recording each
key's released and bottom codes. The provisional 10/3 us timings are tunable.
