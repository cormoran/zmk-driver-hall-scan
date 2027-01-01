# Hall Scan web app

Use Chrome or Edge over HTTPS or [localhost](../docs/development.md).
Match the app to your [firmware](../README.md). Connect the central with a
USB data cable, choose **USB で接続** and unlock Studio. Bluetooth also
works in supported browsers.

Desktop prefers Web Serial. Android Chrome uses WebUSB. If the port is
busy, close other Studio tabs and serial terminals before reconnecting.

## Calibrate

1. Release every switch. Open **生 ADC・校正**. This panel pauses magnetic
   keys and pointer movement. Select a key to compare raw and filtered ADC.
2. Leave **磁気スイッチの極性** on automatic unless you need to force
   rising or falling readings. Apply any change before measuring.
3. Choose **校正開始** for one half. Wait for the 500 ms release measurement,
   then press each switch fully, one at a time. Green indicates enough travel.
4. Choose **保存** and wait for **保存済み**. Repeat for the other half.
   Close the panel and release all switches for at least 100 ms.

**Keys still muted?** Check the flagged key below the keyboard. Release it
and retry. Readings of 0 or 4095 indicate clipping or an ADC fault. Check
[wiring and timing](../docs/hardware.md#timing-and-calibration) before retrying.
**測定できたキーだけ保存** keeps previous values for failed keys. If calibration
is required, every active key needs saved endpoints before that half can type.

## Edit or restore calibration

- Select a key to compare **保存値** (stored) and **適用中** (live).
  Choose **このキーだけ再校正** or enter released and bottom values
  (1–4094). You can copy live readings. Check rounding before **このキーを保存**.
- **このキーをリセット** restores board defaults. Clear old endpoints before
  measuring a replacement switch. After a timeout, check stored values first.
- Cancel or wait three minutes to discard a draft. Undo and redo cover one
  confirmed change per half in the current browser session.
- Export each half after all readings arrive. Restore only on the same board
  and layout. JSON replaces that half's saved endpoints, clearing entries
  marked `null`. It excludes live corrections, polarity and bindings.

## Set actions

Select a layer to inspect its bindings. Set the global threshold (3–100%)
or select a key to override it. Polarity can also be overridden per key.
Refresh after reconnecting a missing half.

For an extra action, choose a behavior and parameters. With A at 40%,
Shift at 20% fires first, while Shift at 70% fires second. Thresholds must
differ. By default both actions remain active at full travel.

Enable **浅押しと深押しのどちらか一方だけ発動** to choose one action.
Reaching the deeper threshold within the selected window (1–250 ms)
selects it. Otherwise the shallow action fires at the deadline or on earlier release.

For [Hall Move](../docs/hardware.md#hall-move), select an output and direction.
Press farther for faster motion. Set the primary to None if it should stay silent.

## Tune travel and Rapid Trigger

Open **入力補正・ラピッドトリガー** under **全キー共通**. Adjust filtering,
stroke, response curve and dead zones, then press **入力補正を反映**.
Use the [signal settings](../docs/reference.md#signal-processing) for ranges.

Rapid Trigger releases the primary after a rise from the deepest point
and reactivates it after a descent from the shallowest point. Full release
resets the cycle. Select a key to override or disable it. Clear the override
to inherit again. Apply with **ラピッドトリガーを反映**.

## Monitor travel

Choose a reporting threshold (0% shows all keys) and **通知間隔** (25–250 ms,
default 50 ms). Start monitoring to see travel fill each key from below.
This leaves typing enabled. **標準** and **追加** show active contacts.
Peripheral updates are at least 50 ms apart. Short taps may fall between samples.
