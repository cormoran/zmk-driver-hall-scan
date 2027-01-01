# Dual-stage Hall scanner

A. Start from the custom Studio template. Use its ZMK fork with the current
response buffers and event relay. Build in an isolated shared West profile.

B. A backend presents a complete array of 12-bit samples in local slot order
(A then B, skip holes). A different ADC multiplexer can provide the same API.
DT owns wiring, fallback endpoints and timing. The kscan driver normalizes
either polarity, rejects clipped samples and narrow spans, and emits ordinary
row 0 transitions only. Each switch has one standard ZMK position.
Two state bits track the primary and optional extra action independently,
with configurable hysteresis (default two percentage points). Faults release both actions.
The scanner maps the active transform's row 0 to Studio positions.

C. Key 0 controls the global default (25%). Keys 1..40 are central and
41..80 peripheral. The central stores sparse pages in a private shared
custom-settings pool. A two-byte record contains a key ID and optional
primary threshold (zero inherits). The high bit of the primary byte flags an appended exclusive window.
A high bit on the ID adds an extra
threshold, a little-endian 16-bit ZMK behavior ID and two 32-bit parameters.
Absence of a record means full inheritance. IDs 1–80 retain their original
meaning. IDs above 80 encode an explicit polarity and a page-local key slot.
The global primary byte can be followed by a polarity byte. The Hc4 relay
packs two 7-bit thresholds and a 2-bit polarity per switch. Update both
halves together. The secured Hall RPC validates
bindings and rejects edits to held extra actions. The peripheral receives
effective thresholds, sends extra contact changes in a five-byte bitmap and
refreshes it every 100 ms while held. A 500 ms timeout releases stale contacts.
The central invokes extras independently of Studio and telemetry leases.
A FIFO preserves up to 32 extra transitions in arrival order. On overflow,
the worker reconciles the final contact states, so intermediate taps can
be lost. Primary actions are dispatched separately.

Studio Request.request_type and Response.response_type are protobuf oneofs.
Each get, set, clear or stream request has a matching response message.
Get, set and clear return effective Thresholds including inheritance and
persistence. Stream acknowledges enabled and floor for both halves.
Invalid or missing operations return ErrorResponse with a negative errno.
Require distinct thresholds in 3..100. STREAM uses an independent inclusive
0..100 floor and a renewable 10 s lease. Each notification is one half's
snapshot (0..100 percent, 254 fault, 255 below floor) every 25–250 ms when active (50 ms by default),
including packed two-bit contact states and one clearing snapshot on release. Bound packets to 40 keys and
require RX/TX >= 128. No devices means empty telemetry. Web UI edits one
key, restores inheritance and renders live bars.

At startup each channel needs a stable 500 ms measurement. Only failed
channels retry. Keep the saved bottom and accept large release offsets if
the signed span stays valid. Each half gates both contacts and Hall Move
until zeroing and any required profile are complete. An ADC diagnostics
lease suspends output, and resuming requires 100 ms of released samples.
Snapshot.pending_key identifies the first missing zero or required record.

D. Diagnostics uses a separate 10 s lease. The browser briefly requests
positions_only pages on connection, then subscribes to measurements only
while the ADC panel is open. Each side cycles through up to four sensors
per 60 ms page. Snapshot.sensors consists of little-endian 16-bit sample,
release and bottom codes, followed by one byte each for position,
saved flag, travel, fault and both stored 8-bit bins. Position 255 means unmapped. Snapshot.count
is the active sensor count on that side. Backends return zero for the full
frame or a positive active count for a shorter layout. A negative error
invalidates the frame.

SetCalibration writes a contiguous range of bin pairs for one layout and
half. A zero pair clears the override. A validated copy replaces the live
profile only after persistence succeeds. The half echoes the write token
and result on diagnostic pages. JSON conversion runs entirely in the browser.
A nonzero StartCalibration key limits measurement to that switch. Snapshot
target identifies it, and min_span gives the ADC validation threshold.

StartCalibration, SaveCalibration and CancelCalibration target first_key
1 or 41. Peripheral acknowledgements confirm dispatch. Observe phase
(0 idle, 1 startup, 2 release, 3 capture), saved and result on that side
for completion. Each MCU validates a complete draft before writing a single
versioned settings record. Startup and manual release measurements use five consecutive
100 ms averages. Each block needs a sample. Omit the window's highest
and lowest samples from blocks with at least five readings. The averages
must agree within 32 ADC counts. Their rounded mean is the release value.
Reject any rail sample and repeated excursions of at least the minimum
travel span from zero in either direction. On manual release failure,
idle snapshots identify the first affected key in target and return
-EAGAIN for instability or -ERANGE for clipping. Capture keeps the largest excursion
supported by two consecutive samples in the same direction. Recalibrate
after changing the switch order or reordering layout indices.

E. Test both sample polarities, stage ordering, invalid data, lease and
threshold boundaries, exact GPIO sequence, split and Studio paths, Web
loader stability and both build bases. Verify on hardware before deployment
by measuring bus release and settling, checking ADC rails and recording each
key's released and bottom codes. The provisional 10/3 us timings are tunable.

## Travel-driven pointer input

Hall Move resolves the originating switch from the active row-0 transform
or the extra action's virtual Hall ID. Each output has an independent work
timer, fractional remainders and a Zephyr input device. ZMK parameter
metadata exports the device IDs and display names and eight pointer and wheel directions.
A position release stops motion even if Studio has replaced its binding.
Disabling the scanner clears all contacts and fractional motion so a layout
change cannot carry movement into a new set of positions.

On a split, the central renews a subscription every 250 ms while any remote
binding is held. The generation changes when the requested slots change.
The peripheral samples only those positions, returns up to eight percentages
and stops after 750 ms without renewal. The central rejects late generations
and ignores readings older than 150 ms. This traffic is independent of Studio
monitoring and requires no persistent motion settings.

## Signal processing and interoperability

Keep the existing 12-bit hardware frame and the standard ZMK keymap.
Inspired by cr3eperall/zmk-feature-hall-effect (MIT), separate the signal
path from bindings. Check rails before filtering. Use the original samples
for calibration and diagnostics. Apply optional median and adaptive integer
smoothing before normalization, then a monotone piecewise linear curve,
then rescale between top and bottom dead zones. Use a common processed
travel for pointer, streaming and primary/extra contacts. Rapid Trigger
tracks peaks and troughs on the primary only, with separate sensitivities.
Disable all outputs on faults and while the calibration gate is closed.

GetTuning and SetTuning use the secured Hall RPC and a private pooled
global record. Store only explicit per-key Rapid Trigger overrides. Relay
a complete effective tuning bank on changes and periodic sync. Use a
separate bounded relay event to fit existing split buffers. Send tuning
350 ms after the last threshold sync so two six-fragment messages do
not compete for the ten default Bluetooth ATT buffers. No new
unbounded strings or arrays. Web exposes global tuning and per-key
inheritance, and compares raw and filtered ADC in the existing monitor.
Keep the physical stroke unspecified until the user supplies it. A
micrometer readout is an estimate unless the response is measured.
Optional vendor HE events use row/column codes and remaining height.
An address-line ADC multiplexer is a separate backend. Idle polling is
opt-in. Pointer output supports vertical and horizontal scrolling.
Test the public native scanner, host math, split, RPC, and web paths.

## Calibration feedback and exclusive presses

Keep one secured cormoran__hall subsystem and one hall.proto. Extend Extra
with exclusive_ms (0 keeps independent contacts, 1–250 ms enables a deferred
choice between two thresholds). Carry timing in the tuning relay, storing
it only for configured extra bindings. A short shallow tap still fires.
Faults and calibration cancel a pending decision. Keep percentages and
the one-position keymap. Expose release-window noise and per-key rejection
reasons on diagnostic pages. Allow explicit partial saves without replacing
bad keys or weakening the required calibration gate. Keep undo and redo in
the Web client, scoped to a verified half and layout. Measure the period
from frame start. Credit the LiTomNoa and gohanda11 reference drivers.

## Firmware message widths

Use explicit nanopb integer sizes for bounded fields of the single Hall
protocol. Keep the wire tags, units and Web types unchanged. Reject overflow
at decode before applying domain checks. Keep both behavior arguments,
the write token and the unmodified handler error code at 32 bits.

## Review follow-up

Decode each settings page once per frame for thresholds and exclusive
timing. Use the same bank expansion for the peripheral and preserve the
350 ms spacing of the two BLE packets. Keep tuning key limits in the
settings API. Determine calibration eligibility and errors in one pass.
Validate diagnostic pages before any Web state transition. Share freshness
rules while keeping fault and missing samples distinct. Explain contact
selection only in the extra binding editor.
