# Dual-stage Hall scanner

A. Start from the custom Studio template. Use its ZMK fork with the current
response buffers and event relay. Build in an isolated shared West profile.

B. A backend presents a complete array of 12-bit samples in local slot order
(A then B, skip holes). A different ADC multiplexer can provide the same API.
DT owns wiring, calibration endpoints and timing. The kscan driver normalizes
either polarity, rejects clipped samples and narrow spans, and emits ordinary
row 0 (shallow) and row 1 (deep) changes. Local column is the dense key index.
Deep retains shallow. Release in reverse order with 2 percentage points of
hysteresis. Invalid data releases both positions. Use transform offsets for
the right half. No custom keymap behavior or automatic calibration.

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

D. Test both sample polarities, stage ordering, invalid data, lease and
threshold boundaries, exact GPIO sequence, split and Studio paths, Web
loader stability and both build bases. Verify on hardware before deployment
by measuring bus release and settling, checking ADC rails and recording each
key's released and bottom codes. The provisional 10/3 us timings are tunable.
