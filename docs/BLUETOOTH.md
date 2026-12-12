# Health unit → phone → server (Bluetooth)

```
Health unit (ESP32) ──BLE notify, 1 per second──▶ Android app ──HTTP POST every 5 s──▶ Node.js server
                                                       │                                     │
                                                       └──── shows it live ◀── GET every 3 s ┘ (when Bluetooth is off)
```

- The **health unit** advertises as `NarrowRoad-Health` and sends one 16-byte reading every second to the phone that's connected. It works with or without the hotspot; the car screen still gets its readings over Wi-Fi as before.
- The **Android app** (SmartVehicleDashboard) finds it, shows the reading live, and uploads one every 5 seconds.
- The **server** keeps the latest reading per vehicle. Any phone can read it, and so can this phone when it's away from the car.

## The GATT profile

| | UUID | Properties | Value |
|---|---|---|---|
| **Vehicle Health** service | `08f821dd-4b05-433a-b4ec-f73fd42c7b6b` | (advertised) | |
| ↳ Vehicle Status | `93a58b6e-b555-4e1f-a6b6-35ab39fa532e` | Read, Notify | the 16-byte packet below |
| **Battery** service (standard) | `0x180F` | | |
| ↳ Battery Level (standard) | `0x2A19` | Read, Notify | SOC, 0 to 100 % (one byte) |

Both characteristics have the usual `0x2902` descriptor for switching notifications on. The standard Battery Level means generic apps (nRF Connect, a phone's Bluetooth settings) can also show the battery %.

### The Vehicle Status packet (16 bytes, little-endian)

| Bytes | What | Scale | Unknown |
|---|---|---|---|
| 0 | Packet version | `1` | |
| 1 | Flags (below) | | |
| 2–3 | Fuel level % | × 10 | `FFFF` |
| 4–5 | Fuel in litres | × 100 | `FFFF` |
| 6–7 | Battery voltage, mV | | |
| 8–9 | Current, mA, **signed** (+ discharging, − charging) | | |
| 10–11 | State of charge % | × 10 | `FFFF` |
| 12 | State of health % | | `FF` |
| 13 | Cells in series | | |
| 14–15 | Minutes left, **signed** | | `-1` (`FFFF`) |

Flags: bit 0 fuel sensor answers · bit 1 tank calibrated · bit 2 battery connected · bit 3 current sensor answers · bit 4 SOH measured (not assumed) · bit 5 fuel low · bit 6 battery low.

**Example**, tested on both sides (`health-unit/host-tests/test_health_math.cpp` and the app's `HealthPacketTest.kt`):

```
01 1F 71 02 3E 00 54 2E A4 01 D4 02 60 03 4A 01
```
= fuel 62.5 % (0.62 L), 11.86 V, 0.42 A discharging, SOC 72.4 %, SOH 96 % measured, 3 cells, 330 minutes left.

If you ever change the packet, add 1 to the version (byte 0). The app ignores versions it doesn't know instead of showing wrong numbers.

## Trying it without the app

Install **nRF Connect** on a phone → Scan → `NarrowRoad-Health` → Connect → the unknown service `08f821dd…` → tap the triple-arrow (notify) on `93a58b6e…`. A new 16-byte value appears every second. The Battery Level under Battery Service shows the SOC.

## Notes

- One phone at a time. When it disconnects, the unit starts advertising again by itself.
- Bluetooth and Wi-Fi together need the bigger app partition (`board_build.partitions = huge_app.csv` in `health-unit/platformio.ini`). The first upload after this change erases nothing you need, but the board's flash layout changes, so upload normally (not OTA).
- The unit's serial status line ends with `Bluetooth: phone connected` or `Bluetooth: waiting for the phone`.
