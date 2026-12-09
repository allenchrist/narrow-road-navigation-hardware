// Narrow Road Navigation: health unit
//
// A separate ESP32 that measures:
//   - the fuel level of a demo tank, with a water level sensor standing in
//     the tank (analog input 1)
//   - the battery's voltage, with a voltage sensor (analog input 2), and its
//     current with an INA219, and works out its charge and time left
// and broadcasts both on the hotspot once a second (UDP port 4210), where
// the car screen hears them.
//
// It never talks to the server: the website stays exactly as it is.
//
// Settings: include/config.h and include/secrets.h
// Type help in the serial monitor for the tank and battery commands.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>

#include "analog_inputs.h"
#include "config.h"
#include "health_math.h"
#include "ina219.h"
#include "secrets.h"

namespace {

WaterSensor water;
VoltageSensor vsense;
Ina219 ina;
BatteryGauge gauge;
FuelCurve curve;
WiFiUDP udp;
Preferences prefs;

const int kLevels[FuelCurve::kPoints] = {0, 25, 50, 75, 100};
const char *kPointKeys[FuelCurve::kPoints] = {"p0", "p25", "p50", "p75", "p100"};

float vTrim = 1.0f;     // voltage sensor correction, set by the vcal command
float batteryVolts = 0; // from the voltage sensor
float inaVolts = 0;     // from the INA219, for checking
float batteryMa = 0;    // from the INA219; 0 without it
uint32_t lastBatteryMs = 0;
uint32_t lastInaRetryMs = 0;
uint32_t lastSendMs = 0;
uint32_t lastStatusMs = 0;
uint32_t lastWatchMs = 0;
bool watching = false;
bool wifiWasUp = false;
String commandLine;

// ── Saved settings ──────────────────────────────────────────────────────────

void loadSettings() {
  prefs.begin("health", false);
  // The old ultrasonic calibration (in cm) means nothing to the new sensor
  if (prefs.isKey("empty")) prefs.remove("empty");
  if (prefs.isKey("full")) prefs.remove("full");

  for (int i = 0; i < FuelCurve::kPoints; i++) curve.mv[i] = prefs.getFloat(kPointKeys[i], -1);
  curve.litres = prefs.getFloat("litres", 0);
  vTrim = prefs.getFloat("vtrim", 1.0f);
  int cells = prefs.getInt("cells", BATTERY_CELLS);
  float mah = prefs.getFloat("mah", BATTERY_MAH);
  gauge.configure(cells, mah);
}

void printSettings() {
  Serial.print("[Tank] levels:");
  for (int i = 0; i < FuelCurve::kPoints; i++) {
    if (curve.mv[i] < 0) {
      Serial.printf(" %d%% -", kLevels[i]);
    } else {
      Serial.printf(" %d%% %.0f mV", kLevels[i], curve.mv[i]);
    }
    if (i < FuelCurve::kPoints - 1) Serial.print(",");
  }
  if (curve.litres > 0) Serial.printf(" | capacity %.2f litres", curve.litres);
  Serial.println(curve.valid() ? "" : " | not calibrated: type point 0 ... point 100");
  Serial.printf("[Battery] %d cells in series, %.0f mAh, voltage trim %.3f\n", gauge.cells(),
                gauge.capacityMah(), vTrim);
}

// ── Readings ────────────────────────────────────────────────────────────────

void updateBattery() {
  uint32_t now = millis();

  if (!ina.ok() && now - lastInaRetryMs > 5000) {
    lastInaRetryMs = now;
    if (ina.begin(Wire, INA219_ADDRESS, INA219_SHUNT_OHMS)) {
      Serial.println("[Battery] INA219 found");
    }
  }

  if (now - lastBatteryMs < 250) return;
  uint32_t dt = lastBatteryMs ? now - lastBatteryMs : 0;
  lastBatteryMs = now;

  batteryVolts = vsense.ok() ? batteryVoltsFromPin(vsense.millivolts(), VSENSE_RATIO, vTrim) : 0;

  batteryMa = 0;
  inaVolts = 0;
  if (ina.ok()) {
    float v, ma;
    if (ina.read(v, ma)) {
      inaVolts = v;
      batteryMa = ma;
    } else {
      Serial.println("[Battery] INA219 stopped answering; check SDA, SCL, VCC and GND");
    }
  }

  // Below a volt there's no battery connected: don't invent a charge
  if (batteryVolts > 1.0f) gauge.update(batteryVolts, batteryMa, dt);
}

bool batteryPresent() { return batteryVolts > 1.0f && gauge.started(); }

float currentFuelPercent() { return water.ok() ? fuelPercent(curve, water.millivolts()) : -1; }

// ── Sending to the screen ───────────────────────────────────────────────────

void sendPacket(const char *json) {
  udp.beginPacket(WiFi.broadcastIP(), UDP_PORT);
  udp.write(reinterpret_cast<const uint8_t *>(json), strlen(json));
  udp.endPacket();
}

void sendReadings() {
  char msg[256];

  float percent = currentFuelPercent();
  float litres = fuelLitres(curve, percent);
  snprintf(msg, sizeof(msg),
           "{\"type\":\"fuel\",\"ok\":%s,\"calibrated\":%s,\"percent\":%.1f,\"litres\":%.2f,"
           "\"mv\":%.0f,\"low\":%s}",
           water.ok() ? "true" : "false", curve.valid() ? "true" : "false", percent, litres,
           water.ok() ? water.millivolts() : -1.0f,
           percent >= 0 && percent < FUEL_LOW_PERCENT ? "true" : "false");
  sendPacket(msg);

  bool present = batteryPresent();
  float minutes = present && ina.ok() ? gauge.minutesLeft(batteryMa) : -1;
  snprintf(msg, sizeof(msg),
           "{\"type\":\"battery\",\"ok\":%s,\"volts\":%.2f,\"amps\":%.3f,\"watts\":%.2f,"
           "\"percent\":%.0f,\"minutesLeft\":%.0f,\"cells\":%d,\"current\":%s,\"low\":%s}",
           present ? "true" : "false", batteryVolts, batteryMa / 1000.0f,
           batteryVolts * batteryMa / 1000.0f, present ? gauge.percent() : -1.0f, minutes,
           gauge.cells(), ina.ok() ? "true" : "false",
           present && gauge.percent() < BATTERY_LOW_PERCENT ? "true" : "false");
  sendPacket(msg);
}

// ── Serial monitor ──────────────────────────────────────────────────────────

void printReadings(const char *tag) {
  Serial.printf("[%s] fuel: ", tag);
  if (!water.ok()) {
    Serial.print("no reading yet");
  } else {
    float p = currentFuelPercent();
    Serial.printf("%.0f mV", water.millivolts());
    if (p >= 0) Serial.printf(", %.0f%%", p);
    float l = fuelLitres(curve, p);
    if (l >= 0) Serial.printf(", %.2f L", l);
  }
  Serial.print(" | battery: ");
  if (!batteryPresent()) {
    Serial.printf("no battery (%.2f V)", batteryVolts);
  } else {
    Serial.printf("%.2f V (%.2f V/cell), %.0f%%", batteryVolts, gauge.cellVolts(batteryVolts),
                  gauge.percent());
    if (ina.ok()) {
      Serial.printf(", %.0f mA, %.2f W", batteryMa, batteryVolts * batteryMa / 1000.0f);
      float m = gauge.minutesLeft(batteryMa);
      if (m >= 0) Serial.printf(", %.0f min left", m);
    }
  }
  if (ina.ok()) {
    Serial.printf(" | INA219 %.2f V", inaVolts);
  } else {
    Serial.print(" | INA219 missing (no current)");
  }
  if (strcmp(tag, "Status") == 0) {
    Serial.printf(" | Wi-Fi: %s", WiFi.status() == WL_CONNECTED ? "connected" : "not connected");
  }
  Serial.println();
}

void printHelp() {
  Serial.println("Commands (type one, then press Enter):");
  Serial.println("  point 0    the tank is at 0% now: remember the sensor's reading");
  Serial.println("  point 25   ... at 25% (also point 50, point 75, point 100)");
  Serial.println("  empty      the same as point 0");
  Serial.println("  full       the same as point 100");
  Serial.println("  litres 1   the tank holds 1 litre when full (to show litres)");
  Serial.println("  cells 3    the battery has 3 cells in series (2 for 7.4 V, 1 for 3.7 V)");
  Serial.println("  mah 3000   the battery's capacity in mAh");
  Serial.println("  vcal 12.43 the battery measures 12.43 V on a multimeter: correct the voltage sensor");
  Serial.println("  vcal ina   correct the voltage sensor to the INA219's voltage");
  Serial.println("  watch      show the readings 5 times a second; press Enter to stop");
  Serial.println("  reset      forget the tank and battery settings");
  Serial.println("  help       this list");
}

void savePoint(int index) {
  if (!water.ok()) {
    Serial.println("[Tank] No reading from the water sensor yet; check its wiring first");
    return;
  }
  float mv = water.millivolts();
  curve.mv[index] = mv;
  prefs.putFloat(kPointKeys[index], mv);
  Serial.printf("[Tank] Saved: %d%% reads %.0f mV\n", kLevels[index], mv);
  if (curve.mv[0] >= 0 && curve.mv[FuelCurve::kPoints - 1] >= 0 && !curve.valid()) {
    Serial.println("[Tank] Each level must read higher than the one below, and full at least");
    Serial.println("       100 mV above empty. Check the sensor stands upright, then save again");
  }
  printSettings();
}

void calibrateVoltage(const String &arg) {
  if (!vsense.ok()) {
    Serial.println("[Battery] No reading from the voltage sensor yet");
    return;
  }
  float raw = batteryVoltsFromPin(vsense.millivolts(), VSENSE_RATIO, 1.0f);
  if (raw < 3.0f) {
    Serial.printf("[Battery] The voltage sensor reads only %.2f V: connect the battery first\n", raw);
    return;
  }

  float real;
  if (arg == "ina") {
    if (!ina.ok() || inaVolts < 3.0f) {
      Serial.println("[Battery] The INA219 isn't reading the battery; use vcal with a multimeter");
      return;
    }
    real = inaVolts;
  } else {
    real = arg.toFloat();
    if (real < 3.0f) {
      Serial.println("[Battery] Type the voltage the multimeter shows, such as: vcal 12.43");
      return;
    }
  }

  float trim = real / raw;
  if (trim < 0.8f || trim > 1.2f) {
    Serial.printf("[Battery] %.2f V against %.2f V is too far off (more than 20%%).\n", real, raw);
    Serial.println("          Check the voltage sensor's wires and the number you typed");
    return;
  }
  vTrim = trim;
  prefs.putFloat("vtrim", trim);
  gauge.configure(gauge.cells(), gauge.capacityMah());  // start the charge again from the corrected voltage
  Serial.printf("[Battery] Saved: the voltage sensor now reads %.2f V\n", real);
  printSettings();
}

void runCommand(String cmd) {
  cmd.trim();
  cmd.toLowerCase();
  if (watching) {
    watching = false;
    Serial.println("[Watch] Stopped");
    if (cmd.isEmpty() || cmd == "watch") return;
  }
  if (cmd.isEmpty()) return;

  int space = cmd.indexOf(' ');
  String word = space < 0 ? cmd : cmd.substring(0, space);
  String arg = space < 0 ? "" : cmd.substring(space + 1);
  arg.trim();

  if (word == "empty") {
    savePoint(0);
  } else if (word == "full") {
    savePoint(FuelCurve::kPoints - 1);
  } else if (word == "point") {
    int index = arg.isEmpty() ? -1 : fuelPointIndex(arg.toInt());
    if (index < 0) {
      Serial.println("[Tank] Type the level: point 0, point 25, point 50, point 75 or point 100");
      return;
    }
    savePoint(index);
  } else if (word == "litres") {
    float l = arg.toFloat();
    if (l <= 0) {
      Serial.println("[Tank] Type the capacity, such as: litres 1");
      return;
    }
    curve.litres = l;
    prefs.putFloat("litres", l);
    printSettings();
  } else if (word == "cells") {
    int n = arg.toInt();
    if (n < 1 || n > 3) {
      Serial.println("[Battery] Type the number of cells in series, 1 to 3, such as: cells 3");
      Serial.println("          (the voltage sensor can't read 4 or more on the ESP32)");
      return;
    }
    gauge.configure(n, gauge.capacityMah());
    prefs.putInt("cells", n);
    printSettings();
  } else if (word == "mah") {
    float mah = arg.toFloat();
    if (mah < 100) {
      Serial.println("[Battery] Type the capacity in mAh, such as: mah 3000");
      return;
    }
    gauge.configure(gauge.cells(), mah);
    prefs.putFloat("mah", mah);
    printSettings();
  } else if (word == "vcal") {
    calibrateVoltage(arg);
  } else if (word == "watch") {
    watching = true;
    Serial.println("[Watch] Press Enter to stop");
  } else if (word == "reset") {
    prefs.clear();
    curve = FuelCurve();
    vTrim = 1.0f;
    gauge.configure(BATTERY_CELLS, BATTERY_MAH);
    Serial.println("[Settings] Cleared");
    printSettings();
  } else if (word == "help") {
    printHelp();
  } else {
    Serial.printf("Unknown command: %s\n", cmd.c_str());
    printHelp();
  }
}

void readSerialCommands() {
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    if (c == '\n' || c == '\r') {
      runCommand(commandLine);
      commandLine = "";
    } else if (c == '\b' || c == 127) {  // Backspace
      if (commandLine.length() > 0) commandLine.remove(commandLine.length() - 1);
    } else if (commandLine.length() < 32) {
      commandLine += c;
    }
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\nNarrow Road Navigation: health unit");

  loadSettings();
  printSettings();

  water.begin(WATER_SIGNAL_PIN, WATER_POWER_PIN);
  vsense.begin(VSENSE_PIN);

  Wire.begin(INA_SDA_PIN, INA_SCL_PIN);
  if (ina.begin(Wire, INA219_ADDRESS, INA219_SHUNT_OHMS)) {
    Serial.println("[Battery] INA219 ready");
  } else {
    Serial.println("[Battery] INA219 not found at 0x40: check SDA, SCL, VCC and GND");
    Serial.println("          (fuel and battery voltage still work without it)");
  }
  lastInaRetryMs = millis();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.println("Type help for the tank and battery commands");
}

void loop() {
  uint32_t now = millis();

  readSerialCommands();
  water.update();
  vsense.update();
  updateBattery();

  bool wifiUp = WiFi.status() == WL_CONNECTED;
  if (wifiUp != wifiWasUp) {
    wifiWasUp = wifiUp;
    if (wifiUp) {
      Serial.printf("[Wi-Fi] Connected, address %s; sending to the screen on port %d\n",
                    WiFi.localIP().toString().c_str(), UDP_PORT);
    } else {
      Serial.println("[Wi-Fi] Not connected; trying again");
    }
  }

  if (wifiUp && now - lastSendMs >= SEND_INTERVAL_MS) {
    lastSendMs = now;
    sendReadings();
  }

  if (watching) {
    if (now - lastWatchMs >= 200) {
      lastWatchMs = now;
      printReadings("Watch");
    }
  } else if (now - lastStatusMs >= 5000) {
    lastStatusMs = now;
    printReadings("Status");
  }

  delay(2);
}
