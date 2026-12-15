#pragma once

// Health unit: fuel level (water level sensor, in a demo tank) and battery
// readings (voltage sensor + ACS712 current sensor), broadcast on the
// hotspot for the car screen: fuel %, battery state of charge (SOC) and
// state of health (SOH).
//
// It doesn't talk to the server: the website stays exactly as it is.

#include <Arduino.h>

// ── Pins (ordinary ESP32 DevKit) ────────────────────────────────────────────
// Analog inputs must be ADC1 pins (GPIO32 to 39): ADC2 pins stop working
// while Wi-Fi is on. All the ADC1 pins are on the board's left side:
//   D32 D33 D34 D35 VP (36) VN (39). VN is free.
#define WATER_SIGNAL_PIN 34  // Water sensor S         -> D34 (left side)
#define WATER_POWER_PIN 33   // Water sensor +         -> D33 (left side): on only while reading
#define VSENSE_PIN 35        // Voltage sensor S       -> D35 (left side)
#define ACS_OUT_PIN 32       // ACS712 OUT, halved     -> D32 (left side), through 10k / 10k
// Optional: the ACS712's 5 V supply, a third, through 20k / 10k, so the
// current stays right when the supply changes (USB about 4.7 V, the buck
// converter 5.0 V). -1 = not wired: the supply is taken as 5.0 V, and the
// zero command (or unplugging the battery for 3 seconds) sets the 0 A point.
// Wired? Put 36 (VP) or 39 (VN) here.
#define ACS_VCC_PIN -1

// ── Current input: the ACS712, or a potentiometer in its place ─────────────
// 1: a potentiometer on VN gives the current: its outer legs on 3.3 V and
//    GND, its middle leg on VN (GPIO39). Middle position = 0 A, turned right
//    = discharging, up to POT_MAX_MA at the end; turned left = charging.
// 0: the ACS712 on D32 (above).
#define CURRENT_FROM_POT 1
#define POT_PIN 39             // potentiometer middle leg -> VN (left side)
#define POT_MAX_MA 2000        // the current at either end of the knob
#define POT_SPAN_MV 1500       // from the middle to the end, at the pin (the ESP32 reads up to about 3.1 V)

// ── Battery voltage sensor ──────────────────────────────────────────────────
#define VSENSE_RATIO 5.0f    // the voltage sensor's 30k + 7.5k divider: battery = pin x 5
// With this divider the ESP32 reads up to about 12.5 V well: enough for
// 3 cells in series (12.6 V full), not for 4 (16.8 V).

// ── ACS712 current sensor (5 A version: "ACS712ELCTR-05B") ─────────────────
// Its OUT gives half its supply at 0 A, and 185 mV more per amp (at a 5 V
// supply). Both scale with the supply, which is about 4.7 V on USB and
// 5.0 V from the buck converter, so the ESP32 measures the supply too.
#define ACS_MV_PER_AMP 185.0f  // 5 A: 185; 20 A version: 100; 30 A version: 66
#define ACS_OUT_RATIO 0.5f     // the 10k / 10k divider on OUT: the pin sees half
#define ACS_VCC_RATIO 3.0f     // the 20k / 10k divider on the 5 V rail: rail = pin x 3
#define ACS_DEADBAND_MA 40     // smaller than this counts as 0 A (the sensor's and the ESP32's noise)

// ── Battery defaults (change any time with the cells and mah commands) ──────
#define BATTERY_CELLS 3       // cells in series: 3 for 11.1 V
#define BATTERY_MAH 3000      // capacity of one series string when new, in mAh
#define CELL_CUTOFF_V 3.0f    // a cell this low under load is empty (ends the capacity test)

// ── Alerts shown on the screen ──────────────────────────────────────────────
#define FUEL_LOW_PERCENT 15
#define BATTERY_LOW_PERCENT 20

// ── Bluetooth (to the phone app) ────────────────────────────────────────────
#define BLE_DEVICE_NAME "NarrowRoad-Health"  // the name the phone app looks for

// ── Sending ─────────────────────────────────────────────────────────────────
#define UDP_PORT 4210          // the car screen listens on this port (LOCAL_UDP_PORT in its config.h)
#define SEND_INTERVAL_MS 1000
