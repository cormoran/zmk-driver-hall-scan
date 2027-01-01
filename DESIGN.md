# Hall Scan design

## One position per switch

A [sensor backend](docs/hardware.md) owns wiring, timing and ADC conversion.
The scanner consumes a frame in local column order. The active physical
layout maps row 0 to ZMK positions. Switching layouts disables the previous
scanner, so all layouts on one MCU can share a worker and ADC workspace.

The primary contact follows ZMK's normal keymap path. The central invokes
an optional extra behavior directly through ZMK's behavior API. This keeps
layer and combo positions stable even when a user adds a second action.
The extra binding applies across layers. Edits to a held extra are rejected.

Independent contacts track their own transitions. Exclusive mode defers
the shallower action so a deeper press can win without sending a key that
would need to be retracted. Either binding can be the shallow one. The
choice holds until travel drops below the shallow release point. A fault
or calibration cancels a pending tap.

## From samples to motion

Calibration and diagnostics use raw ADC values. The scanner checks for
clipping before filtering to avoid masking a fault. A bad sample releases
the affected switch and resets its filter. A failed frame releases the half.

The scanner normalizes filtered samples against calibrated endpoints,
applies the response curve and rescales the range between dead zones.
Contacts, the monitor and Hall Move share this travel value. Local height
events use travel before dead zones to preserve physical distance.

Hall Move resolves the source through the matrix transform or the extra
action's Hall ID. Each output has its own timer. Inputs on each axis add
or cancel, with fractional counts carried into the next tick. Physical
release stops motion even if Studio replaced the binding. Disabling the
scanner clears motion and fractional remainders.

## Calibration belongs to the scanning half

Each MCU stores endpoints per layout in sensor order. Startup measures
a fresh release point and keeps the saved bottom. Only unstable or invalid
channels retry. Startup corrections and slow drift stay in RAM to avoid
flash wear.

Each half gates key and pointer events until zeroing and required
calibration are complete. Live ADC inspection also closes this gate so
test presses cannot type into the editor. Position discovery and ordinary
travel monitoring leave it open. Resuming requires all keys below 3%
for 100 ms.

A save validates both the measured range and the rounded representation.
An explicit partial save preserves other keys. The MCU applies the new
profile only after a successful write. The web client verifies the layout,
token and stored values before offering undo or redo.

## Settings and split traffic

The central owns bindings and [sparse settings](docs/reference.md#storage).
Unmodified keys inherit defaults without a per-key record. A scan reads
each settings page once for thresholds, polarity and exclusive timing.

The peripheral starts with defaults. It receives effective thresholds and
tuning from one snapshot. Sending tuning 350 ms later gives the Bluetooth
queue time to drain. Each event can require six writes at the default MTU,
and the default queue holds ten.

Primary events use the standard split transport. Extra contacts use a
separate bitmap with periodic refresh so the central can release stale
actions after a lost connection. If the transition queue overflows, the
worker reconciles final states. Intermediate taps may be lost.

Pointer movement, travel monitoring and ADC diagnostics use independent
subscriptions. Each expires without renewal. A dropped browser connection
therefore cannot keep diagnostics active indefinitely, and Hall Move works
without a connected browser.
