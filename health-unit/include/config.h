#pragma once

// Health unit: fuel level (water level sensor, in a demo tank) and battery
// readings (voltage sensor + INA219), broadcast on the hotspot for the car
// screen.
//
// It doesn't talk to the server: the website stays exactly as it is.

#include <Arduino.h>

// ── Pins (ordinary ESP32 DevKit) ────────────────────────────────────────────
// The two analog inputs must be ADC1 pins (GPIO32 to 39): ADC2 pins stop
// working while Wi-Fi is on. All the ADC1 pins are on the board's left side.
#define WATER_SIGNAL_PIN 34  // Water sensor S    -> D34 (left side)
#define WATER_POWER_PIN 33   // Water sensor +    -> D33 (left side): on only while reading
#define VSENSE_PIN 35        // Voltage sensor S  -> D35 (left side)
#define INA_SDA_PIN 21       // INA219 SDA        -> D21 (right side)
#define INA_SCL_PIN 22       // INA219 SCL        -> D22 (right side)

// ── Sensors ─────────────────────────────────────────────────────────────────
#define INA219_ADDRESS 0x40    // the board's default (A0 and A1 not bridged)
#define INA219_SHUNT_OHMS 0.1f // the R100 resistor on the board
#define VSENSE_RATIO 5.0f      // the voltage sensor's 30k + 7.5k divider: battery = pin x 5
// With this divider the ESP32 reads up to about 12.5 V well: enough for
// 3 cells in series (12.6 V full), not for 4 (16.8 V).

// ── Battery defaults (change any time with the cells and mah commands) ──────
#define BATTERY_CELLS 3       // cells in series: 3 for 11.1 V
#define BATTERY_MAH 3000      // capacity of one series string, in mAh

// ── Alerts shown on the screen ──────────────────────────────────────────────
#define FUEL_LOW_PERCENT 15
#define BATTERY_LOW_PERCENT 20

// ── Sending ─────────────────────────────────────────────────────────────────
#define UDP_PORT 4210          // the car screen listens on this port (LOCAL_UDP_PORT in its config.h)
#define SEND_INTERVAL_MS 1000
