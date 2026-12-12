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
// while Wi-Fi is on. All the ADC1 pins are on the board's left side.
#define WATER_SIGNAL_PIN 34  // Water sensor S         -> D34 (left side)
#define WATER_POWER_PIN 33   // Water sensor +         -> D33 (left side): on only while reading
#define VSENSE_PIN 35        // Voltage sensor S       -> D35 (left side)
#define ACS_OUT_PIN 32       // ACS712 OUT, halved     -> D32 (left side), through 10k / 10k
#define ACS_VCC_PIN 36       // the 5 V rail, a third  -> VP  (left side), through 20k / 10k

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
#define ACS_DEADBAND_MA 20     // smaller than this counts as 0 A (the sensor's own noise)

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
