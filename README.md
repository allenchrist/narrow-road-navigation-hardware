# Narrow Road Navigation: hardware

The car's own hardware for [Narrow Road Navigation](https://github.com/allenchrist/narrow-road-navigation). It replaces the two stand-ins the project uses today:

| Today | In hardware | Folder |
|---|---|---|
| Android app ([VehicleSensorModule](https://github.com/allenchrist/VehicleSensorModule)) | **Main unit**: ESP32, GPS, compass | `main-unit/` |
| Web dashboard | **Display unit**: 3.5-inch ESP32 touch screen | `display-unit/` |
| (new) | **Health unit**: fuel level (water level sensor in a demo tank) and battery readings, for the car screen only | `health-unit/` |

It talks to the **same server, unchanged**. To the server, the main unit is just another phone, and the screen is just another dashboard. The app and website keep working alongside it.

```
                         In the car
  ┌──────────────────────────────────────────────────────────┐
  │                                         Main unit         │
  │                                   ESP32, GPS, compass     │
  │  Display unit (3.5-inch screen)               │           │
  └──────────────┬────────────────────────────────┼───────────┘
                 │            Wi-Fi: phone hotspot │
                 └──────────────┬─────────────────┘
                                ▼
                 Server (Render): same as today
```

No wires between the units: they all join the same phone hotspot, and each needs only power.

![The car screen at an entrance, told to wait](docs/screens/entry_wait.png)

## How the parts talk

| From → to | How | What |
|---|---|---|
| Main unit → server | `POST /api/auth/login`, `POST /api/auth/device` | Logs in, links this device to the account (as the app does) |
| Main unit → server | WebSocket `/vehicle`, with `Authorization: Bearer` | `register`, then telemetry about once a second and `heading` on turns: the app's exact messages |
| Display → server | `POST /api/auth/login`, then Socket.IO | `session:identify`, then `session:assigned` and `vehicles:update`: what the website receives |
| Main unit → display | UDP broadcast, port 4210, 5 times a second | `{"type":"position","fix":true,"lat":..,"lon":..,"speed":..,"heading":186,"hasHeading":true,"sats":8}` |
| Health unit → display | UDP broadcast, port 4210, once a second | `{"type":"fuel","ok":true,"calibrated":true,"percent":62.0,"litres":0.62,"mv":1840,...}` and `{"type":"battery","ok":true,"volts":11.84,"amps":0.420,"percent":77,"soc":77.2,"soh":96,"sohMeasured":true,...}` |

The UDP broadcasts stay on the hotspot. Each unit reads only the `type`s it knows and ignores the rest. **Nothing new goes to the server**: fuel and battery show on the car screen, not the website.

The main unit and display log in with **the same account**, made in the Android app. Linking the main unit moves that account off any phone that was using it, just as logging in on a new phone does.

## Parts

| Part | What's used | Status | Used for |
|---|---|---|---|
| Main controller | Ordinary **ESP32 DevKit** (ESP32-WROOM-32). An ESP32-S3 DevKitC-1 also works | Have it | Runs the main unit |
| GPS | **NEO-6M** module (any NMEA GPS works) | Have it | Position, speed, direction of travel |
| Heading sensor | **GY-271 compass** (QMC5883L). A BNO085 or BNO055 also works, chosen in `config.h` | Have it | Heading |
| Breadboard, jumper wires | | Have them | Joining it all up without soldering |
| Battery | 4 × 3.7 V Li-ion cells | Have them, but see [Power](#power) | Later: power away from USB |
| Display | 3.5-inch 320×480 ESP32 board (ESP32-WROOM-32E, ST7796 display, XPT2046 resistive touch) | Bought | The car screen |
| Health unit controller | A second ordinary **ESP32 DevKit** | Have it | Runs the health unit |
| Fuel sensor | **Water level sensor** (red "Water Sensor" strip, pins S + −) | Have it | Fuel level of a demo tank: analog input 1 |
| Battery voltage sensor | **Voltage sensor** board (0–25 V, 30 kΩ + 7.5 kΩ divider, pins − + S) | Have it | Battery voltage: analog input 2 |
| Battery current sensor | **ACS712** 5 A board (pins VCC OUT GND, screws IP+ IP−), plus 5 × 10 kΩ resistors | Have it | Battery current: charge used, time left, SOC and SOH |
| Buck converter | Adjustable step-down | Have it | Battery down to 5 V for the health unit's ESP32 |

A compass measures only direction, not acceleration or rotation, so those are sent to the server as 0. The server and dashboard don't need them.

## Wiring

**Main unit (ordinary ESP32 DevKit).** Plug the ESP32 into the breadboard across the middle gap. It is so wide that only one side's pins get a free hole beside them, so put the side with **3V3, GND, D15 ... D23** on the side with the free holes. Every wire below goes to that side. Run 3V3 to the breadboard's **+** rail and GND to its **−** rail, and power both modules from the rails. Pins are set in `main-unit/include/config.h`.

| Part | Pin on the part | ESP32 pin |
|---|---|---|
| NEO-6M GPS | VCC | 3V3, through the + rail (VIN, 5 V, also works if you can reach it) |
| NEO-6M GPS | GND | GND, through the − rail |
| NEO-6M GPS | TX | GPIO 16 (may be printed RX2) |
| NEO-6M GPS | RX | GPIO 17 (may be printed TX2) |
| GY-271 compass | VCC | 3V3, through the + rail |
| GY-271 compass | GND | GND, through the − rail |
| GY-271 compass | SDA | GPIO 21 |
| GY-271 compass | SCL | GPIO 22 |
| GY-271 compass | DRDY | not used, leave it empty |

TX goes to the other side's RX: the GPS *talks* on its TX, and the ESP32 *listens* on GPIO 16. If the status line says `No data from the GPS`, swap the two wires on GPIO 16 and 17 first.

Keep the compass a hand's width or more from the GPS module and its antenna, the USB cable and anything steel: they all bend the magnetic field it measures.

**Main unit (ESP32-S3 DevKitC-1)**, if you use one instead: pick the `esp32-s3` env in PlatformIO. GPS TX → GPIO 18, GPS RX → GPIO 17, sensor SDA → GPIO 8, SCL → GPIO 9, power from 3V3 and GND as above.

**Display unit.** Nothing to wire: power it through its USB-C port. The board's pins are in `display-unit/include/board.h`. The display and the touch controller share one SPI bus. Upload works at 460800 baud; if it fails, hold the **BOOT** button until uploading starts. The screen is a resistive one, so press with a fingertip or a pen, not a light touch.

## Power

**For now, power the ESP32 from USB only**: the laptop, a phone charger, or a USB power bank (a power bank is the easy way to take it into the car or outdoors). USB also powers the GPS and compass, through the ESP32's 3V3 pin. Nothing else is needed.

**The four Li-ion cells: don't connect them yet.** Without a charger and protection board they are not safe to use:

- **Never** join a cell straight to 3V3 (a full cell is 4.2 V; that pin takes at most 3.6 V) or to VIN (3.7 V is too little for the ESP32's regulator, so it resets at random).
- **Never** wire the four in series (up to 16.8 V). It can burn out the ESP32's regulator.
- Don't short a cell's ends, and don't charge them on anything not made for Li-ion.

**The safe one-cell setup, later.** Buy two cheap modules (together about ₹100 to ₹150):

```
one cell ── TP4056 charger board ── MT3608 boost board ── ESP32 VIN and GND
            (with protection,       (set to 5.0 V)
             USB-C)
```

1. **TP4056 with protection** (it has a second small chip, DW01, and pins marked B+ B− OUT+ OUT−). The cell goes on B+ and B−, with red to B+. It charges the cell from USB and cuts off before the cell is run too flat.
2. **MT3608 boost** from OUT+ and OUT−. **Before** joining it to the ESP32, turn its little screw while measuring its output with a multimeter until it reads **5.0 V**. New boards often come set much higher.
3. Its output goes to the ESP32's **VIN** and **GND**.
4. Don't plug in USB while the battery is connected. Unplug the battery to upload code.

Use one cell, in a proper 18650 holder, rather than loose cells held with tape. Keep the other three for spares.

**In the car, later.** 12 V socket → fuse → buck converter → 5 V to each unit. A car's "12 V" swings from 9 to 16 V with spikes when the engine starts, so use an automotive-rated converter. A USB car charger is the simplest version of this.

## Setting up

**New to hardware?** Follow [docs/BUILD_GUIDE.md](docs/BUILD_GUIDE.md): every step from wiring the breadboard to the car on the live map.

You need [VS Code](https://code.visualstudio.com) with the **PlatformIO** extension, and the phone hotspot on.

For **each** of `main-unit` and `display-unit`:

1. Copy `include/secrets.example.h` to `include/secrets.h` and fill in the hotspot name and password (and, for the main unit and display, the account's username and password). `secrets.h` is never uploaded to GitHub.
2. Open the folder in VS Code (File > Open Folder). PlatformIO downloads everything it needs the first time.
3. Connect the board by USB, then **Upload** and **Monitor** in the PlatformIO sidebar.

The first build downloads the ESP32 tools and takes several minutes.

For the main unit, the PlatformIO sidebar shows two boards: **esp32dev** is the ordinary ESP32 (the default), **esp32-s3** the S3. Use Upload under the one you have.

If Upload says it can't find the board: try another USB cable (many are charge-only), install the USB driver for the chip printed next to the ESP32's USB port (CP2102 or CH340), and if it still waits at `Connecting...`, hold the **BOOT** button until uploading starts.

Everything you might change is in each unit's `include/config.h`: the server address, pins, which heading sensor, timings, and timings. To use a server on your laptop instead of Render, set `SERVER_USE_TLS 0`, `SERVER_HOST` to the laptop's address on the hotspot, and `SERVER_PORT 5000`.

### What you should see

**Main unit**, in the serial monitor every 5 seconds:

```
[Server] Logged in as allen
[Server] Device esp32-a1b2c3d4e5f6 linked to allen
[Server] Registered as VEHICLE_004
[Status] server: connected VEHICLE_004 | GPS: fix, 9 sats, 51234 chars | IMU: QMC5883L ok, heading 87 (raw 124)
```

The car appears on the admin page's Live map, like a phone. The NEO-6M needs open sky (outdoors, not by a window) the first time, and can take 2 to 5 minutes to get a fix. Its small LED starts blinking once it has one. `chars` going up means the ESP32 is hearing the GPS, fix or not.

**Display**: the first time it starts, it asks for **touch calibration**: an arrow appears in each corner in turn; touch each arrow's tip with a fingertip or pen. The calibration is saved on the board and kept through power-offs and new uploads. To calibrate again, hold a finger on the screen while it starts, or type `touchcal` in the serial monitor.

Then the **Cluster page** shows only speed, fuel % and battery %. **Tap the battery gauge** to open the **Battery page** (state of charge, state of health, depth of discharge, voltage, current, power, time left, cells and capacity); **Back** returns. At a narrow road, or whenever there's an alert, the **Narrow Road page** opens by itself over both.

### Calibrating the heading

You do this by typing commands in PlatformIO's serial monitor (click in it, type, press Enter). What you set is saved on the ESP32 and kept through power-offs and new uploads.

| Command | What it does |
|---|---|
| `cal` | Calibrates the compass. Turn it slowly round, flat, for 30 seconds |
| `north` | Says "the car is pointing north right now" |
| `reverse` | Flips the direction, if the heading goes down when turning right |
| `reset` | Forgets everything saved |
| `watch` | Shows the heading 5 times a second as you turn it; press Enter to stop |
| `help` | Lists these |

1. **`cal`.** Mount the compass where it will stay, on the breadboard, flat. Type `cal`, then slowly turn the whole breadboard round two or three full circles, keeping it flat, away from laptops, phones and metal tables. It prints the X and Y ranges as you go. When the 30 seconds are up it says `Done and saved`, or tells you to try again if it wasn't turned all the way round. Do this again if you move the compass, or once it is in the car.
2. **`north`.** Point the car (or the arrow printed on the GY-271) north, using a phone compass app, and type `north`. The status line should now say `heading 0`.
3. **Check with a right turn.** Turn right a quarter circle: it should say about 90 (east). If it goes down instead (about 270), type `reverse`.

Why calibrate: magnets and steel near the sensor (the GPS, the car body, wires) shift its readings. `cal` measures that shift and takes it out.

**When moving faster than 7 km/h** (2 m/s, set by `GPS_COURSE_MIN_SPEED_MPS`), the main unit uses the GPS's direction of travel instead, and the status line says `using GPS course`. That is more accurate while driving, because a car's own steel pulls a compass off. The compass covers when the car is stopped or slow, such as waiting at a narrow road's entrance. Without any sensor, it uses only the GPS direction.

## The health unit (fuel and battery)

A separate ESP32 that measures a **demo tank's** fuel level and the **battery's** voltage, current, **state of charge (SOC, the battery %)** and **state of health (SOH)**, and broadcasts them on the hotspot for the car screen. It also sends them over **Bluetooth (BLE GATT)** to the SmartVehicleDashboard Android app, which shows them live and uploads them to the server: see [docs/BLUETOOTH.md](docs/BLUETOOTH.md). The unit itself never talks to the server. Each reading is an **analog input**, as in a real car: a water level sensor for the fuel, a voltage sensor for the battery voltage, and an ACS712 Hall-effect sensor for the current.

**Step-by-step beginner guide:** open [docs/health-guide.html](docs/health-guide.html) in a browser (wiring diagrams, tick-boxes, the tank, battery, SOC and SOH). The main unit's is [docs/build-guide.html](docs/build-guide.html).

> **Never put the water level sensor in a real petrol tank.** Its stripes carry current in the open and aren't sealed. Petrol doesn't conduct anyway, so it wouldn't read. Use a glass or bottle of **water** as the demo tank.

### Wiring

Analog inputs must be **ADC1** pins (GPIO32 to 39), because ADC2 pins stop working while Wi-Fi is on. On the ESP32 DevKit all of those are on the **left-hand side**.

The breadboard has **two pairs of rails**: the right-hand ones are **3.3 V** (from `3V3`) for the water and voltage sensors, and the left-hand ones are **5 V** (from `VIN`) for the ACS712, which needs 5 V. **Never join the two + rails.**

| From | To |
|---|---|
| ESP32 **3V3** / **GND** (right side) | right + rail / right − rail |
| Water sensor **−** | right − rail |
| Water sensor **+** | **D33** (the ESP32 switches it on for 10 ms per reading, so the stripes don't corrode) |
| Water sensor **S** | **D34** |
| Voltage sensor **−** / **S** | right − rail / **D35** (its **+** pin stays empty) |
| ESP32 **VIN** / **GND** (left side) | left + rail (**5 V**) / left − rail |
| ACS712 **VCC** / **GND** | left + rail (5 V) / left − rail |
| ACS712 **OUT** | 10 kΩ → **row A**; row A → 10 kΩ → left − rail; row A → **D32** |
| Left + rail (5 V) | 20 kΩ (two 10 kΩ) → **row B**; row B → 10 kΩ → left − rail; row B → **VP** (GPIO36) |

Why the resistors: the ACS712's output sits at **half its supply at 0 A** (about 2.5 V) and moves 185 mV per amp. 2.5 V is above what the ESP32 reads accurately, so two 10 kΩ halve it. Its supply is about 4.7 V on USB and 5.0 V on the buck converter, and both its zero and its 185 mV/A follow the supply. So the ESP32 also measures the 5 V rail (a third of it, on VP) and corrects for it: the readings stay right when you change from USB to the battery.

Stand the water sensor upright in the tank, stripes down, with its small parts at the top **above** the water. Only the striped part (about 4 cm) measures.

**The battery side** (when you're ready to connect a battery). Use **3 cells in series** (9.0 V empty, 12.6 V full):

```
 Battery +  ──►  ACS712 IP+  ── (inside the chip) ──  ACS712 IP-  ──►  Buck converter IN+
     │
     └──►  Voltage sensor VCC (screw)
 Battery −  ──►  Voltage sensor GND (screw)
 Battery −  ──────────────────────────────────────────────────────►  Buck converter IN−
                                                                └─►  − rails (ESP32 GND): one shared ground
 Buck converter OUT+ (set to 5.0 V first!) ──► left + rail (ESP32 VIN),   OUT− ──► left − rail
```

- **Type `zero` before any current flows through IP+ / IP−** (ESP32 on USB, battery not wired yet), so the ACS712's zero is right.
- **Not 4 cells in series.** The voltage sensor divides by 5, and the ESP32 reads up to about 2.5 V well, so about 12.5 V is its limit here.
- **Set the buck converter to 5.0 V with a multimeter before connecting it to the ESP32.**
- **Don't connect the buck output while the ESP32's USB is plugged in.**
- **Use a battery holder**, never wires soldered or taped to cells, and charge with a proper Li-ion charger.

### Setting up

1. Copy `health-unit/include/secrets.example.h` to `secrets.h` and put in the **same hotspot** as the other units.
2. Plug the health unit's ESP32 into the laptop. PlatformIO sidebar → **health-unit** → **esp32dev** → **Upload**, then **Monitor**.
3. It prints:
   ```
   [Tank] levels: 0% -, 25% -, 50% -, 75% -, 100% - | not calibrated: type point 0 ... point 100
   [Battery] 3 cells in series, 3000 mAh when new, voltage trim 1.000
   [Current] ACS712 zero 0.5000 of its supply, sensitivity trim 1.000
   [Status] fuel: 142 mV | battery: no battery (0.71 V) | current: 0 mA, 0.00 W | 5V rail 4.72 V | Wi-Fi: connected
   ```
4. **Calibrate the tank** at 5 levels: with the tank **empty**, `point 0`; water at ¼, ½ and ¾ of the stripes, `point 25`, `point 50`, `point 75`; at the top of the stripes, `point 100`. Optionally `litres 1`.
5. **Set the current sensor**: with nothing through IP+ / IP−, type `zero`.
6. **Set the battery**: it starts at `cells 3`, `mah 3000`. Measure the battery with a multimeter and type what it shows, such as `vcal 12.43`. Optionally, with a multimeter in series on the battery wire, `ical 0.32` (the amps it shows).

| Command | What it does |
|---|---|
| `point 0` … `point 100` | Remember the sensor's reading with the tank at 0, 25, 50, 75 or 100 % |
| `empty` / `full` | The same as `point 0` / `point 100` |
| `litres 1` | The tank holds 1 litre when full |
| `cells 3` | Cells in series (1 to 3) |
| `mah 3000` | Each cell's capacity when new (SOH compares against it) |
| `vcal 12.43` | Correct the voltage sensor to a multimeter |
| `zero` | No current flowing: remember the ACS712's zero |
| `ical 0.32` | Correct the ACS712 to a multimeter in series |
| `iflip` | Discharging shows negative: swap the current's direction |
| `soh` | Show SOC, SOH, capacity and internal resistance |
| `captest` / `captest stop` | From full, measure the capacity by running it down to 3.0 V per cell / cancel |
| `sohreset` | Forget the learnt capacity (after fitting new cells) |
| `watch` | Readings 5 times a second; Enter stops |
| `reset` | Forget all of these |

Everything is saved in the ESP32, including what it learns about the battery.

### How it works it out

- **Fuel**: twice a second the ESP32 switches the water sensor on for 10 ms, averages 16 readings, and switches it off. It uses the middle of the last 5 readings. **Percent** comes from the saved levels, with a straight line between the two nearest.
- **Current**: 10 times a second it averages 64 readings of the ACS712 and of its 5 V supply. Current = (OUT − zero × supply) ÷ (185 mV × supply ÷ 5 V). Under 20 mA counts as 0, the sensor's own noise.
- **SOC** (battery %): starts from the voltage per cell (an 18650 is 4.2 V full, 3.0 V empty), then counts the charge going out and in (coulomb counting). Whenever the battery **rests**, meaning a light load under a 20th of its capacity (150 mA for 3000 mAh) for 2 minutes, it settles on the resting voltage's figure, allowing for the voltage dip from the internal resistance.
- **SOH**: today's full capacity ÷ the capacity when new. It learns it **on its own**: each time the SOC at a resting point has moved by 25 % or more since the last one, capacity = charge counted in between ÷ that change. Or **exactly** with `captest`: from full, run it down to 3.0 V per cell while counting. Until then it assumes 100 % and the screen shows `SOH ~100%`.
- **Internal resistance**: from the voltage dip when the current jumps by 0.4 A or more.
- **Time left** = charge left ÷ current.
- **Alerts**: fuel below 15% and battery below 20% turn red and say LOW on the screen (`FUEL_LOW_PERCENT`, `BATTERY_LOW_PERCENT` in `config.h`).

On the screen they appear under **Fuel • Battery** in the side panel. The main unit's heading now also reaches the screen straight over the hotspot, so the compass there turns instantly and works without internet.

## Testing without the hardware

| What | How | Needs |
|---|---|---|
| Your server accepts the hardware's messages | `python tools/protocol_check.py --server https://YOUR-SERVER --username you --password ...` | `pip install websocket-client`. Moves that account to a test device |
| Compass calibration and heading corrections (main unit) | `g++ -std=c++17 -Imain-unit/src main-unit/host-tests/test_heading_math.cpp main-unit/src/heading_math.cpp -o h && ./h` | g++ |
| Fuel and battery arithmetic (health unit) | `g++ -std=c++17 -Ihealth-unit/src health-unit/host-tests/test_health_math.cpp health-unit/src/health_math.cpp -o hm && ./hm` | g++ |
| The screen reads the server's messages, worded like the website | See the top of `display-unit/host-tests/test_display_logic.cpp` | g++, ArduinoJson (PlatformIO downloads it) |
| Preview the screen on your laptop | `display-unit/host-tests/preview/preview.sh` | g++, after one PlatformIO build of the display |

GitHub runs the firmware builds and these tests on every push (`.github/workflows/checks.yml`).

## What was checked, and what wasn't

Checked before this was handed over:

- The firmwares **compile** for their boards (Arduino core 3.0.7): the main unit for the ordinary ESP32 and the ESP32-S3, with each heading sensor choice.
- The compass calibration and the `north` and `reverse` corrections were tested on simulated compass readings (a shifted, squashed circle comes back within a degree; part turns are rejected).
- `tools/protocol_check.py` passed all of its checks against the real server code with a temporary database and `REQUIRE_VEHICLE_TOKEN` on: login, device link, register, telemetry, headings, the Socket.IO session, the road outline reaching the screen, and both refusal messages the firmware looks for.
- The screen's reading of `vehicles:update` was tested on **real messages recorded from the server** while its own simulators drove through 14 of the 15 alerts. Its wording matched what the website's `NarrowRoadAlert` component shows for the same messages, word for word.
- The screen layouts in `docs/screens/` were drawn by the real screen code from those recorded messages.
- The health unit **compiles**, and its fuel, current, SOC and SOH arithmetic and its Bluetooth packet pass 77 laptop tests. The screen's new Fuel • Battery section was drawn by the preview tool and fits on every alert screen, including Mountain Mode. It hasn't run on the real ACS712 yet.

Not checked, because it needs the physical parts:

- **The display on the real 3.5-inch board.** The pins in `board.h` come from the seller's pin table for this board, and the screen layout was drawn by the real screen code at 480×320. If the screen stays dark or shows noise, compare `board.h` and the `-DTFT_...` lines in `platformio.ini` with the seller's demo code. If the picture is upside down, change `LCD_ROTATION` between 1 and 3 and calibrate the touch again.
- The main unit **has run on the real parts** (ESP32 DevKit, NEO-6M, GY-271 with a QMC5883L): Wi-Fi, login, GPS fix, compass calibration and live headings all worked. The QMC5883P and HMC5883L paths of the compass driver follow their datasheets but haven't met a real chip.
- **The heading's direction** depends on how the sensor is mounted, which is why `north` and `reverse` are setup steps.

## Limits

- **The phone hotspot must stay on** while driving. Some phones turn the hotspot off when nothing is using it; turn that setting off.
- **Same limits as the app**: GPS error, only vehicles using the system count, alerts are advice only. See the main project's README.
- **The screen's map** draws roads and vehicles on a plain background. There are no street tiles.
- **No sound**: danger alerts flash their border instead.

## Folders

```
main-unit/                 ESP32 / ESP32-S3 firmware (PlatformIO)
  include/config.h         server, pins, heading sensor, timings
  src/compass.cpp          GY-271 driver (QMC5883L, QMC5883P, HMC5883L)
  src/imu_reader.cpp       heading from the chosen sensor; saved corrections
  src/heading_math.cpp     compass calibration and north/reverse arithmetic
  src/server_link.cpp      login, device link, /vehicle WebSocket
  host-tests/              tests that run on a laptop
display-unit/              3.5-inch screen firmware (PlatformIO, LVGL, TFT_eSPI)
  include/board.h          the board's pins and touch type (resistive XPT2046 or capacitive GT911)
  src/display_hw.cpp       the panel, the touch controller and LVGL
  src/local_listener.cpp   position, fuel and battery broadcasts from the other units
  src/server_session.cpp   login and Socket.IO, as the website does
  src/alert_text.cpp       each alert's words, ported from the website
  src/ui.cpp               the screen: map, alert card, side panel
  lib/WebSockets/          arduinoWebSockets with its message limit raised
  host-tests/              tests on recorded server messages; screen preview
health-unit/               fuel and battery firmware (PlatformIO)
  include/config.h         pins, battery defaults, alert levels
  src/analog_inputs.cpp    water level sensor and the other analog inputs (voltage, ACS712, its 5 V)
  src/health_math.cpp      fuel %, battery charge and time left
  host-tests/              tests that run on a laptop
tools/protocol_check.py    checks a server accepts the hardware's messages
docs/screens/              the screen, drawn from recorded server messages
```

**Libraries**: ArduinoJson, arduinoWebSockets (LGPL 2.1, local copy in `display-unit/lib`), TinyGPSPlus, Adafruit BNO08x and BNO055, LVGL, TFT_eSPI.
