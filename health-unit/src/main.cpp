// Narrow Road Navigation: health unit
//
// A separate ESP32 that measures:
//   - the fuel level of a demo tank, with a water level sensor standing in
//     the tank (analog input)
//   - the battery's voltage, with a voltage sensor (analog input), and its
//     current, with an ACS712 (analog input), and works out its state of
//     charge (SOC, the battery %), state of health (SOH) and time left
// and broadcasts them on the hotspot once a second (UDP port 4210), where
// the car screen hears them, and over Bluetooth (GATT) to the phone app,
// which uploads them to the server.
//
// It never talks to the server: the website stays exactly as it is.
//
// Settings: include/config.h and include/secrets.h
// Type help in the serial monitor for the tank and battery commands.

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiUdp.h>

#include "analog_inputs.h"
#include "ble_link.h"
#include "config.h"
#include "health_math.h"
#include "secrets.h"

namespace {

WaterSensor water;
AnalogInput vsense;   // battery voltage sensor
AnalogInput acsOut;   // ACS712 OUT, halved
AnalogInput acsVcc;   // the ACS712's 5 V supply, a third
BatteryModel battery;
FuelCurve curve;
CurrentCalibration currentCal;
CurrentCalibration activeCal;  // currentCal as used now (its zero follows the worked-out supply)
WiFiUDP udp;
BleLink ble;
Preferences prefs;

const int kLevels[FuelCurve::kPoints] = {0, 25, 50, 75, 100};
const char *kPointKeys[FuelCurve::kPoints] = {"p0", "p25", "p50", "p75", "p100"};

constexpr uint32_t kSaveLearntEveryMs = 600000;  // flash wears out: save learnt values at most every 10 minutes

float vTrim = 1.0f;       // voltage sensor correction, set by the vcal command
float batteryVolts = 0;   // from the voltage sensor
float batteryMa = 0;      // from the ACS712; 0 without it
float supplyMv = 5000;    // the ACS712's supply
bool supplyMeasured = false;
bool currentOk = false;   // the ACS712 answers sensibly
bool zeroSaved = false;   // its 0 A point was measured (zero command, or with no battery)
float zeroOutMv = 0;      // ACS712 OUT at 0 A, in mV: also shows its supply (twice this)
float potZeroMv = 1650;   // with the potentiometer: its position (mV at the pin) that means 0 A
float rawMa = 0;          // the ACS712's reading before checking it can be trusted
float outMv = 0;          // ACS712 OUT at the pin, steadied
// The last few OUT readings: the middle one is used, so a single noisy
// reading can't swing the current (and SOC) about
constexpr int kOutKeep = 5;
float outReadings[kOutKeep];
int outCount = 0, outNext = 0;
uint32_t noBatteryMs = 0;      // how long no battery has been connected
uint32_t lastAutoZeroSaveMs = 0;
uint32_t negativeMs = 0;       // how long the current has read as charging
bool negativeHinted = false;
bool learntPending = false;
uint32_t lastSaveMs = 0;
uint32_t lastBatteryMs = 0;
uint32_t lastSendMs = 0;
uint32_t lastStatusMs = 0;
uint32_t lastWatchMs = 0;
BatteryModel::TestState lastTest = BatteryModel::TestState::Idle;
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
  zeroSaved = prefs.isKey("izero");
  currentCal.zeroRatio = prefs.getFloat("izero", 0.5f);
  zeroOutMv = prefs.getFloat("izmv", 0);
  potZeroMv = prefs.getFloat("pzero", 1650);
  currentCal.trim = prefs.getFloat("itrim", 1.0f);
  currentCal.direction = prefs.getFloat("idir", 1.0f) < 0 ? -1.0f : 1.0f;
  int cells = prefs.getInt("cells", BATTERY_CELLS);
  float mah = prefs.getFloat("mah", BATTERY_MAH);
  battery.configure(cells, mah);
  battery.restore(prefs.getFloat("capmah", 0), prefs.getFloat("rint", 0));
  // The knob's current isn't the battery's own: SOH and resistance aren't learnt from it
  battery.allowLearning(!CURRENT_FROM_POT);
}

void saveLearnt() {
  prefs.putFloat("capmah", battery.sohMeasured() ? battery.capacityMah() : 0);
  prefs.putFloat("rint", battery.resistanceOhm());
  learntPending = false;
  lastSaveMs = millis();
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
  Serial.printf("[Battery] %d cells in series, %.0f mAh when new, voltage trim %.3f\n", battery.cells(),
                battery.designMah(), vTrim);
  Serial.printf("[Current] ACS712 zero %.4f of its supply, sensitivity trim %.3f%s\n", currentCal.zeroRatio,
                currentCal.trim, currentCal.direction < 0 ? ", direction flipped" : "");
}

void printHealth() {
  if (!battery.started()) {
    Serial.println("[Health] No battery yet");
    return;
  }
  Serial.printf("[Health] SOC %.0f%% (%.0f of %.0f mAh left)\n", battery.soc(), battery.remainingMah(),
                battery.capacityMah());
  if (battery.sohMeasured()) {
    Serial.printf("[Health] SOH %.0f%%: holds %.0f mAh, against %.0f mAh when new\n", battery.soh(),
                  battery.capacityMah(), battery.designMah());
  } else {
    Serial.println("[Health] SOH not measured yet: assumed 100%. It learns it when the battery rests");
    Serial.println("         at two quite different charges, or type captest with a full battery");
  }
  if (battery.resistanceOhm() > 0) {
    Serial.printf("[Health] Internal resistance %.0f milliohms (%.0f per cell)\n",
                  battery.resistanceOhm() * 1000, battery.resistanceOhm() * 1000 / battery.cells());
  } else {
    Serial.println("[Health] Internal resistance not measured yet (needs a sudden load change of 0.4 A or more)");
  }
  if (battery.testState() == BatteryModel::TestState::Running) {
    Serial.printf("[Health] Capacity test running: %.0f mAh used so far\n", battery.testMah());
  }
}

// ── Readings ────────────────────────────────────────────────────────────────

void updateBattery() {
  uint32_t now = millis();
  if (now - lastBatteryMs < 250) return;
  uint32_t dt = lastBatteryMs ? now - lastBatteryMs : 0;
  lastBatteryMs = now;

  batteryVolts = vsense.ok() ? batteryVoltsFromPin(vsense.millivolts(), VSENSE_RATIO, vTrim) : 0;

  if (acsOut.ok()) {
    outReadings[outNext] = acsOut.millivolts();
    outNext = (outNext + 1) % kOutKeep;
    if (outCount < kOutKeep) outCount++;
    outMv = medianOf(outReadings, outCount);
  }
#if CURRENT_FROM_POT
  // The potentiometer gives the current: middle = 0 A
  rawMa = acsOut.ok() ? potMilliamps(outMv, potZeroMv, POT_SPAN_MV, POT_MAX_MA, currentCal, ACS_DEADBAND_MA) : 0;
  currentOk = acsOut.ok();
  zeroSaved = true;
  batteryMa = currentOk ? rawMa : 0;
#else
  supplyMv = acsSupplyMv(ACS_VCC_PIN >= 0 && acsVcc.ok() ? acsVcc.millivolts() : 0, ACS_VCC_RATIO,
                         &supplyMeasured);
  // Supply not measured: the 0 A reading shows it (the ACS712 gives half its
  // supply at 0 A), so the amps-per-millivolt stays right on USB (4.7 V) too
  activeCal = currentCal;
  if (!supplyMeasured && zeroOutMv > 0) {
    supplyMv = acsSupplyFromZero(zeroOutMv);
    activeCal.zeroRatio = zeroOutMv / supplyMv;
  }
  bool answers = acsOut.ok() && acsLooksConnected(outMv, ACS_OUT_RATIO, supplyMv);
  rawMa = answers ? acsMilliamps(outMv, ACS_OUT_RATIO, supplyMv, ACS_MV_PER_AMP, activeCal, ACS_DEADBAND_MA)
                  : 0;

  // No battery connected: nothing can flow through the ACS712, so whatever
  // it reads now is its 0 A point. Learnt after 3 seconds, and saved.
  if (batteryVolts < 1.0f && answers) {
    noBatteryMs += dt;
    if (noBatteryMs >= 3000) {
      float ratio = acsZeroRatio(outMv, ACS_OUT_RATIO, supplyMv);
      if (ratio > 0.4f && ratio < 0.6f) {
        float out = outMv / ACS_OUT_RATIO;
        currentCal.zeroRatio = zeroSaved ? currentCal.zeroRatio * 0.9f + ratio * 0.1f : ratio;
        zeroOutMv = zeroSaved && zeroOutMv > 0 ? zeroOutMv * 0.9f + out * 0.1f : out;
        if (!zeroSaved || now - lastAutoZeroSaveMs > 60000) {
          prefs.putFloat("izero", currentCal.zeroRatio);
          prefs.putFloat("izmv", zeroOutMv);
          if (!zeroSaved) Serial.println("[Current] No battery connected: the ACS712's 0 A point is set");
          zeroSaved = true;
          lastAutoZeroSaveMs = now;
        }
      }
    }
  } else {
    noBatteryMs = 0;
  }

  // The current only counts once the 0 A point is known: measured, or
  // the supply measured so half of it is close enough. Until then SOC comes
  // from the voltage alone, so a wrong current can't push it up or down.
  currentOk = answers && (zeroSaved || supplyMeasured);
  batteryMa = currentOk ? rawMa : 0;

  // Charging for a while? Fine if a charger is connected; if not, say how to fix it
  if (currentOk && batteryMa < -100) {
    negativeMs += dt;
    if (negativeMs > 10000 && !negativeHinted) {
      negativeHinted = true;
      Serial.println("[Current] It reads as charging (negative). If no charger is connected:");
      Serial.println("          - type zero with no current flowing (battery off IP+ / IP-), or");
      Serial.println("          - type iflip if the battery's wire goes through the ACS712 backwards");
    }
  } else {
    negativeMs = 0;
  }
#endif

  // Below a volt there's no battery connected: don't invent a charge
  if (batteryVolts > 1.0f) battery.update(batteryVolts, batteryMa, dt);

  if (battery.takeLearnt()) learntPending = true;
  if (learntPending && now - lastSaveMs > kSaveLearntEveryMs) saveLearnt();

  // Say when the capacity test ends
  BatteryModel::TestState t = battery.testState();
  if (t != lastTest) {
    if (t == BatteryModel::TestState::Done) {
      saveLearnt();
      Serial.printf("[Health] Capacity test done: the battery holds %.0f mAh, SOH %.0f%%\n",
                    battery.capacityMah(), battery.soh());
    } else if (t == BatteryModel::TestState::Failed) {
      Serial.println("[Health] Capacity test stopped: it was charged during the test, or the result");
      Serial.println("         was impossible (under 50% or over 115% of new). Try again from full");
    }
    lastTest = t;
  }
}

bool batteryPresent() { return batteryVolts > 1.0f && battery.started(); }

float currentFuelPercent() { return water.ok() ? fuelPercent(curve, water.millivolts()) : -1; }

// Everything the phone app gets over Bluetooth
VehicleStatus currentStatus() {
  VehicleStatus s;
  float fuel = currentFuelPercent();
  bool present = batteryPresent();
  s.fuelOk = water.ok();
  s.fuelCalibrated = curve.valid();
  s.fuelPercent = fuel;
  s.fuelLitres = fuelLitres(curve, fuel);
  s.fuelLow = fuel >= 0 && fuel < FUEL_LOW_PERCENT;
  s.batteryPresent = present;
  s.batteryVolts = batteryVolts;
  s.currentOk = currentOk;
  s.milliamps = batteryMa;
  s.soc = present ? battery.soc() : -1;
  s.soh = present ? battery.soh() : -1;
  s.sohMeasured = battery.sohMeasured();
  s.batteryLow = present && battery.soc() < BATTERY_LOW_PERCENT;
  s.cells = battery.cells();
  s.minutesLeft = present && currentOk ? battery.minutesLeft(batteryMa) : -1;
  return s;
}

// ── Sending to the screen ───────────────────────────────────────────────────

void sendPacket(const char *json) {
  udp.beginPacket(WiFi.broadcastIP(), UDP_PORT);
  udp.write(reinterpret_cast<const uint8_t *>(json), strlen(json));
  udp.endPacket();
}

void sendReadings() {
  char msg[320];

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
  float soc = present ? battery.soc() : -1.0f;
  float minutes = present && currentOk ? battery.minutesLeft(batteryMa) : -1;
  snprintf(msg, sizeof(msg),
           "{\"type\":\"battery\",\"ok\":%s,\"volts\":%.2f,\"amps\":%.3f,\"watts\":%.2f,"
           "\"percent\":%.0f,\"soc\":%.1f,\"soh\":%.0f,\"sohMeasured\":%s,\"capacityMah\":%.0f,"
           "\"minutesLeft\":%.0f,\"cells\":%d,\"current\":%s,\"low\":%s}",
           present ? "true" : "false", batteryVolts, batteryMa / 1000.0f,
           batteryVolts * batteryMa / 1000.0f, soc, soc, present ? battery.soh() : -1.0f,
           battery.sohMeasured() ? "true" : "false", battery.capacityMah(), minutes, battery.cells(),
           currentOk ? "true" : "false", present && soc < BATTERY_LOW_PERCENT ? "true" : "false");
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
    Serial.printf("%.2f V (%.2f V/cell), SOC %.0f%%, SOH %s%.0f%%", batteryVolts,
                  battery.cellVolts(batteryVolts), battery.soc(), battery.sohMeasured() ? "" : "~",
                  battery.soh());
  }

  if (currentOk) {
    Serial.printf(" | current: %.0f mA%s, %.2f W", batteryMa, batteryMa < 0 ? " (charging)" : "",
                  batteryVolts * batteryMa / 1000.0f);
    float m = batteryPresent() ? battery.minutesLeft(batteryMa) : -1;
    if (m >= 0) Serial.printf(", %.0f min left", m);
  } else if (acsOut.ok() && acsLooksConnected(outMv, ACS_OUT_RATIO, supplyMv)) {
    Serial.printf(" | current: not zeroed yet (reads %.0f mA): type zero with no current flowing", rawMa);
  } else {
    Serial.print(" | current: ACS712 missing");
  }
#if CURRENT_FROM_POT
  if (strcmp(tag, "Watch") == 0) Serial.printf(" | knob %.0f mV, 0 A at %.0f mV", outMv, potZeroMv);
#else
  if (strcmp(tag, "Watch") == 0) {
    // What the ACS712 gives, against its 0 A point: shows a zero that's off
    Serial.printf(" | OUT %.0f mV, 0 A at %.0f mV", outMv / ACS_OUT_RATIO, activeCal.zeroRatio * supplyMv);
  }
  Serial.printf(" | 5V rail %.2f V%s", supplyMv / 1000.0f,
                supplyMeasured ? "" : zeroOutMv > 0 ? " (from the 0 A reading)" : " (taken as 5.0)");
#endif

  if (strcmp(tag, "Status") == 0) {
    Serial.printf(" | Wi-Fi: %s", WiFi.status() == WL_CONNECTED ? "connected" : "not connected");
    Serial.printf(" | Bluetooth: %s", ble.connected() ? "phone connected" : "waiting for the phone");
  }
  Serial.println();
}

void printHelp() {
  Serial.println("Commands (type one, then press Enter):");
  Serial.println("  Tank");
  Serial.println("    point 0     the tank is at 0% now: remember the sensor's reading");
  Serial.println("    point 25    ... at 25% (also point 50, point 75, point 100)");
  Serial.println("    empty/full  the same as point 0 / point 100");
  Serial.println("    litres 1    the tank holds 1 litre when full (to show litres)");
  Serial.println("  Battery");
  Serial.println("    cells 3     the battery has 3 cells in series (1 to 3)");
  Serial.println("    mah 3000    each cell's capacity when new, in mAh");
  Serial.println("    vcal 12.43  the battery measures 12.43 V on a multimeter: correct the voltage sensor");
  Serial.println("  Current (ACS712)");
  Serial.println("    zero        no current is flowing through the ACS712 now: remember its zero");
  Serial.println("                (also set by itself when the battery is unplugged for 3 seconds)");
  Serial.println("                with the potentiometer (CURRENT_FROM_POT 1): the knob's position now is 0 A");
  Serial.println("    ical 0.50   a multimeter in series shows 0.50 A: correct the ACS712");
  Serial.println("    iflip       discharging shows as negative: swap the direction");
  Serial.println("  Health");
  Serial.println("    soh         show SOC, SOH, capacity and internal resistance");
  Serial.println("    captest     with a full battery: measure its capacity by running it down");
  Serial.println("    captest stop  cancel the capacity test");
  Serial.println("    sohreset    forget the learnt capacity (for new cells)");
  Serial.println("  Other");
  Serial.println("    watch       show the readings 5 times a second; press Enter to stop");
  Serial.println("    reset       forget all the settings");
  Serial.println("    help        this list");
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
  float real = arg.toFloat();
  if (real < 3.0f) {
    Serial.println("[Battery] Type the voltage the multimeter shows, such as: vcal 12.43");
    return;
  }
  float trim = real / raw;
  if (trim < 0.8f || trim > 1.2f) {
    Serial.printf("[Battery] %.2f V against %.2f V is too far off (more than 20%%).\n", real, raw);
    Serial.println("          Check the voltage sensor's wires and the number you typed");
    return;
  }
  vTrim = trim;
  prefs.putFloat("vtrim", trim);
  battery.configure(battery.cells(), battery.designMah());  // start the SOC again from the corrected voltage
  Serial.printf("[Battery] Saved: the voltage sensor now reads %.2f V\n", real);
}

void zeroCurrent() {
#if CURRENT_FROM_POT
  if (!acsOut.ok()) {
    Serial.println("[Current] No reading from the potentiometer yet: check its middle leg is on VN");
    return;
  }
  if (outMv < 500 || outMv > 2800) {
    Serial.printf("[Current] The knob is at %.0f mV, near an end: turn it to the middle, then type zero\n", outMv);
    return;
  }
  potZeroMv = outMv;
  prefs.putFloat("pzero", potZeroMv);
  Serial.printf("[Current] Saved: the knob's position now (%.0f mV) is 0 A\n", potZeroMv);
  return;
#endif
  if (!acsOut.ok() || !acsLooksConnected(outMv, ACS_OUT_RATIO, supplyMv)) {
    Serial.println("[Current] The ACS712 doesn't answer: check its VCC (5V rail), GND and the");
    Serial.println("          two 10k resistors on OUT, then try again");
    return;
  }
  float ratio = acsZeroRatio(outMv, ACS_OUT_RATIO, supplyMv);
  if (ratio < 0.4f || ratio > 0.6f) {
    Serial.printf("[Current] OUT is %.0f%% of its supply, not about 50%%: is current flowing?\n", ratio * 100);
    Serial.println("          Disconnect the battery from IP+ / IP-, then type zero again");
    return;
  }
  currentCal.zeroRatio = ratio;
  prefs.putFloat("izero", ratio);
  zeroOutMv = outMv / ACS_OUT_RATIO;
  prefs.putFloat("izmv", zeroOutMv);
  zeroSaved = true;
  negativeHinted = false;
  Serial.printf("[Current] Saved: 0 A is %.4f of the supply (%.2f V on the 5V rail)\n", ratio,
                supplyMv / 1000.0f);
  if (!supplyMeasured) {
    Serial.printf("[Current] The ACS712's supply is %.2f V (twice its 0 A reading).\n",
                  acsSupplyFromZero(zeroOutMv) / 1000.0f);
    Serial.println("          Power the ESP32 the same way it will run (USB or the buck converter):");
    Serial.println("          switching between them moves the zero, so type zero again after");
  }
}

void calibrateCurrent(const String &arg) {
  float real = fabsf(arg.toFloat()) * 1000.0f;
  if (!currentOk) {
    Serial.println("[Current] The ACS712 doesn't answer; check its wiring first");
    return;
  }
  if (real < 200) {
    Serial.println("[Current] Type the current the multimeter shows, at least 0.2 A, such as: ical 0.50");
    return;
  }
  float shown = fabsf(batteryMa);
  if (shown < 100) {
    Serial.println("[Current] Almost no current shows: is the battery's + wire going through IP+ / IP-?");
    return;
  }
  float trim = currentCal.trim * shown / real;
  if (trim < 0.7f || trim > 1.3f) {
    Serial.printf("[Current] %.0f mA against %.0f mA is too far off (more than 30%%).\n", real, shown);
    Serial.println("          Type zero first with no current, and check the number you typed");
    return;
  }
  currentCal.trim = trim;
  prefs.putFloat("itrim", trim);
  Serial.printf("[Current] Saved: the ACS712 now reads %.0f mA\n", real);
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
    battery.configure(n, battery.designMah());
    prefs.putInt("cells", n);
    printSettings();
  } else if (word == "mah") {
    float mah = arg.toFloat();
    if (mah < 100) {
      Serial.println("[Battery] Type the capacity in mAh, such as: mah 3000");
      return;
    }
    battery.configure(battery.cells(), mah);
    battery.forgetLearnt();  // SOH is measured against this, so start again
    prefs.putFloat("mah", mah);
    saveLearnt();
    printSettings();
  } else if (word == "vcal") {
    calibrateVoltage(arg);
  } else if (word == "zero") {
    zeroCurrent();
  } else if (word == "ical") {
    calibrateCurrent(arg);
  } else if (word == "iflip") {
    currentCal.direction = -currentCal.direction;
    prefs.putFloat("idir", currentCal.direction);
    Serial.printf("[Current] Direction %s: discharging now shows as positive\n",
                  currentCal.direction < 0 ? "flipped" : "back to normal");
  } else if (word == "soh") {
    printHealth();
  } else if (word == "captest") {
    if (arg == "stop") {
      battery.cancelCapacityTest();
      lastTest = BatteryModel::TestState::Idle;
      Serial.println("[Health] Capacity test cancelled");
    } else if (CURRENT_FROM_POT) {
      Serial.println("[Health] The capacity test needs the battery's real current: set CURRENT_FROM_POT");
      Serial.println("         to 0 in config.h and use the ACS712");
    } else if (!currentOk) {
      Serial.println("[Health] The capacity test needs the ACS712 working");
    } else if (!battery.startCapacityTest(CELL_CUTOFF_V)) {
      Serial.println("[Health] Charge the battery full first (SOC 90% or more), let it rest a few");
      Serial.println("         minutes, then type captest again");
    } else {
      Serial.printf("[Health] Capacity test started at SOC %.0f%%. Leave the load running, don't\n",
                    battery.soc());
      Serial.printf("         charge, and wait until a cell reaches %.1f V. Type soh to see progress\n",
                    CELL_CUTOFF_V);
    }
  } else if (word == "sohreset") {
    battery.forgetLearnt();
    saveLearnt();
    Serial.println("[Health] Forgot the learnt capacity and resistance: SOH assumed 100% again");
  } else if (word == "watch") {
    watching = true;
    Serial.println("[Watch] Press Enter to stop");
  } else if (word == "reset") {
    prefs.clear();
    curve = FuelCurve();
    vTrim = 1.0f;
    currentCal = CurrentCalibration();
    zeroSaved = false;
    zeroOutMv = 0;
    potZeroMv = 1650;
    battery.configure(BATTERY_CELLS, BATTERY_MAH);
    battery.forgetLearnt();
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
  vsense.begin(VSENSE_PIN, 250, 16);
  // The current: the ACS712 on D32, or the potentiometer on VN in its place
  acsOut.begin(CURRENT_FROM_POT ? POT_PIN : ACS_OUT_PIN, 100, 64);  // average more, more often
#if CURRENT_FROM_POT
  Serial.printf("[Current] From the potentiometer on VN: middle = 0 A, right = discharging up to %.1f A,\n",
                POT_MAX_MA / 1000.0f);
  Serial.println("          left = charging. Type zero to make the knob's position now 0 A");
#endif
  if (!CURRENT_FROM_POT && ACS_VCC_PIN >= 0) acsVcc.begin(ACS_VCC_PIN, 500, 16);
  if (!CURRENT_FROM_POT && !zeroSaved && ACS_VCC_PIN < 0) {
    Serial.println("[Current] The ACS712's 0 A point isn't set yet: type zero with no current flowing,");
    Serial.println("          or unplug the battery for 3 seconds. Until then SOC uses the voltage only");
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

  ble.begin(BLE_DEVICE_NAME);
  Serial.printf("[Bluetooth] Advertising as %s for the phone app\n", BLE_DEVICE_NAME);
  Serial.println("Type help for the tank and battery commands");
}

void loop() {
  uint32_t now = millis();

  readSerialCommands();
  water.update();
  vsense.update();
  acsOut.update();
  if (!CURRENT_FROM_POT && ACS_VCC_PIN >= 0) acsVcc.update();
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

  if (now - lastSendMs >= SEND_INTERVAL_MS) {
    lastSendMs = now;
    if (wifiUp) sendReadings();     // to the car screen
    ble.publish(currentStatus());   // to the phone app
  }

  // Say when the phone connects or leaves
  static bool phoneWas = false;
  if (ble.connected() != phoneWas) {
    phoneWas = ble.connected();
    Serial.println(phoneWas ? "[Bluetooth] Phone connected" : "[Bluetooth] Phone disconnected; advertising again");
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
