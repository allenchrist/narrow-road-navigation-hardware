#pragma once

// Everything you might need to change is in this file and secrets.h.

#include <Arduino.h>  // tells us which chip we are building for

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill it in"
#endif

// ── Server ──────────────────────────────────────────────────────────────────
// The hosted server. For a server on your laptop, set SERVER_USE_TLS to 0,
// SERVER_HOST to the laptop's address on the hotspot (such as
// "192.168.43.20") and SERVER_PORT to 5000.
#define SERVER_HOST "narrow-road-navigation-ckml.onrender.com"
#define SERVER_PORT 443
#define SERVER_USE_TLS 1
#define VEHICLE_WS_PATH "/vehicle"

// ── Wiring ──────────────────────────────────────────────────────────────────
// The pins are picked for whichever board you build for (the env chosen in
// the PlatformIO sidebar). See "Wiring" in the README.
#if CONFIG_IDF_TARGET_ESP32S3
// ESP32-S3 DevKitC-1 (env esp32-s3)
#define GPS_RX_PIN 18  // the GPS module's TX goes here
#define GPS_TX_PIN 17  // the GPS module's RX goes here
#define IMU_SDA_PIN 8
#define IMU_SCL_PIN 9
#else
// Ordinary ESP32 DevKit / WROOM-32 (env esp32dev)
#define GPS_RX_PIN 16  // the GPS module's TX goes here
#define GPS_TX_PIN 17  // the GPS module's RX goes here
#define IMU_SDA_PIN 21
#define IMU_SCL_PIN 22
#endif
#define GPS_BAUD 9600  // u-blox modules, NEO-6M included, start at 9600

// ── Heading sensor ──────────────────────────────────────────────────────────
// Which one is fitted. Exactly one line should be left without //
#define IMU_COMPASS  // GY-271 compass (QMC5883L, QMC5883P or HMC5883L)
// #define IMU_BNO085
// #define IMU_BNO055
#define BNO085_I2C_ADDRESS 0x4A  // some boards use 0x4B
#define BNO055_I2C_ADDRESS 0x28  // some boards use 0x29

// Starting heading corrections. The serial commands north and reverse
// replace these and save the new values on the board, so you don't need to
// edit them. See "Calibrating the heading" in the README.
#define HEADING_OFFSET_DEG 0.0f
#define HEADING_REVERSED 0

// Above this speed, the GPS direction of travel is used as the heading
// instead of the sensor. It is more accurate when moving, and a compass in
// a car is pulled off by the car's own steel.
#define GPS_COURSE_MIN_SPEED_MPS 2.0f  // 2 m/s is about 7 km/h

// ── Timing ──────────────────────────────────────────────────────────────────
#define TELEMETRY_INTERVAL_MS 1000   // the app sends about once a second
#define HEADING_MIN_INTERVAL_MS 150  // server accepts every 100 ms at most
#define HEADING_MIN_CHANGE_DEG 3.0f  // send a heading on its own after a turn
#define GPS_MAX_AGE_MS 3000          // older positions aren't sent

// ── Car screen link ─────────────────────────────────────────────────────────
// The main unit broadcasts its position and heading on the hotspot to this
// UDP port, for the car screen (5 times a second). This is only on the
// hotspot: what goes to the server doesn't change.
#define LOCAL_UDP_PORT 4210
#define POSITION_BROADCAST_MS 200
