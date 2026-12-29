# Shared SLEEP chain on XIAO Plus

In your shield overlay, include one controller file and one side/layout file
before the keymap. Example for the left JIS half on nRF52840 Plus

```dts
#include <hall/xiao_ble.dtsi>
#include <hall/left-jis.dtsi>

&hall_sensor {
    settle-us = <10>;
    release-us = <3>;
};
```

The other controller file is `xiao_rp2040.dtsi`. The other side/layout
files are `right-jis.dtsi`, `left-us.dtsi` and `right-us.dtsi`. Use the
same layout on both sides. The controller files reserve D2/D3 for the two
12-bit ADC buses, D4 for active-low OE, D6 for DATA and D7 for CLK.
This disables I2C1 and UART0. Do not route split communication through
those peripherals on these pins. RP2040 Plus also drives GPIO24 low.

The backend reports the switch count for each scanner. Calibrate from the
web app or set `default-released` and `default-bottom` on the scanner to
8-bit fallback codes (62 and 187 by default). For existing boards the
optional `released` and `bottom` arrays still accept 12-bit factory readings.
Supply both in the exact order below, A then B. Skip absent cells and slots
from the other layout. Verify the provisional delays on the SC4823S6-TR
circuit with 22 kΩ SLEEP pull-ups by observing VOUT at each enable and
release. Only one pair may drive the buses at a time.

| Slot | Left | Right |
| --- | --- | --- |
| 00 | SWL31 SWL25 | SWR1 SWR19 |
| 01 | SWL32 SWL13 | SWR2 SWR23 |
| 02 | SWL1 SWL27 | SWR3 SWR24 |
| 03 | SWL2 SWL21 | SWR4 SWR18 |
| 04 | SWL3 SWL22 | SWR5 SWR36 |
| 05 | SWL4 SWL23 | SWR6 SWR39 |
| 06 | SWL5 SWL24 | SWR31 SWR40 |
| 07 | SWL6 SWL18 | SWR7 SWR26 |
| 08 | SWL33 SWL26 | SWR8 SWR22 |
| 09 | SWL7 SWL20 | SWR9 SWR17 |
| 10 | SWL8 SWL14 | SWR10 SWR28 |
| 11 | SWL9 SWL15 | SWR11 SWR38 |
| 12 | SWL10 SWL16 | SWR12 SWR29 |
| 13 | SWL11 SWL17 | SWR34 SWR30 |
| 14 | SWL12 SWL30 | SWR13 SWR25 |
| 15 | SWL34 SWL19 | SWR14 SWR20 |
| 16 | SWL28 SWL29 (JIS) | SWR15 SWR21 |
| 17 | SWDL1 (US) | SWR16 SWR27 |
| 18 | | SWR32 SWDR3 (JIS) |
| 19 | | SWR33 SWDR2 (JIS) |
| 20 | | SWDR1 (US) |
| 21 | | SWR35 SWR37 (US) |

Use the **left as the central** with these maps. ZMK's BLE peripheral
position bitmap only holds positions 0 to 127. Placing the right deep
stage before the left deep stage keeps all peripheral positions in range. Zero-based keymap positions are as follows.

| Layout | Left shallow | Right shallow | Right deep | Left deep |
| --- | --- | --- | --- | --- |
| JIS | 0–33 | 34–73 | 74–113 | 114–147 |
| US | 0–32 | 33–71 | 72–110 | 111–143 |

For example SWDR1 uses positions 69 and 108 in the US map. Its local
column is 36. With the left as central its Web key ID is 41 + 36 = 77.
The Web addresses remain tied to scan order even if you customize the
matrix transform.
