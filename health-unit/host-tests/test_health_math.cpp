// Tests for the fuel and battery arithmetic, on a laptop:
//   g++ -std=c++17 -Wall -Ihealth-unit/src health-unit/host-tests/test_health_math.cpp health-unit/src/health_math.cpp -o health && ./health

#include <math.h>
#include <stdio.h>

#include "health_math.h"

namespace {

int failures = 0;

void check(bool ok, const char *what) {
  printf("%s  %s\n", ok ? "pass" : "FAIL", what);
  if (!ok) failures++;
}

bool near(float a, float b, float tolerance) { return fabsf(a - b) <= tolerance; }

}  // namespace

// The resting voltage of a cell at a given charge: the same table read the
// other way round, for simulating a battery
float cellVoltsAt(float percent) {
  float lo = 3.0f, hi = 4.2f;
  for (int i = 0; i < 40; i++) {
    float mid = (lo + hi) / 2;
    if (cellPercentFromVoltage(mid) < percent) lo = mid; else hi = mid;
  }
  return (lo + hi) / 2;
}

void testSupplyFromZero() {
  check(near(acsSupplyFromZero(2350), 4700, 0.5f), "acs: 2.35 V at 0 A means a 4.7 V supply");
  check(near(acsSupplyFromZero(1000), 5000, 0.5f), "acs: a nonsense zero falls back to 5.0 V");
  // On 4.7 V USB, zeroed: a real 0.8 A reads 0.8 A, not 6 % low
  CurrentCalibration cal;
  float supply = acsSupplyFromZero(2350);
  float outPin = (2350 + 0.8f * 185 * 4700 / 5000) / 2;
  check(near(acsMilliamps(outPin, 0.5f, supply, 185, cal, 40), 800, 2), "acs: 0.8 A reads right on a 4.7 V supply");
}

void testPotCurrent() {
  CurrentCalibration cal;
  check(near(potMilliamps(1650, 1650, 1500, 2000, cal, 40), 0, 0.1f), "pot: middle is 0 A");
  check(near(potMilliamps(3150, 1650, 1500, 2000, cal, 40), 2000, 1), "pot: right end is 2 A discharging");
  check(near(potMilliamps(900, 1650, 1500, 2000, cal, 40), -1000, 1), "pot: half left is 1 A charging");
  check(near(potMilliamps(3300, 1650, 1500, 2000, cal, 40), 2000, 1), "pot: past the end stays at 2 A");
  check(near(potMilliamps(1670, 1650, 1500, 2000, cal, 40), 0, 0.1f), "pot: a wobble near the middle is 0 A");
  cal.direction = -1;
  check(near(potMilliamps(2400, 1650, 1500, 2000, cal, 40), -1000, 1), "pot: iflip turns it round");

  // With learning off, a knob current that doesn't match the voltage can't change SOH
  BatteryModel b;
  b.configure(3, 3000);
  b.allowLearning(false);
  float v = 3 * cellVoltsAt(80);
  for (int i = 0; i < 4 * 600; i++) b.update(v, 50, 250);           // rest at 80 %
  for (int i = 0; i < 4 * 1800; i++) b.update(v - 0.0002f * i, 1500, 250);  // "1.5 A" for 30 min
  for (int i = 0; i < 4 * 600; i++) b.update(3 * cellVoltsAt(50), 50, 250);  // rest at 50 %
  check(!b.sohMeasured() && near(b.soh(), 100, 0.01f), "pot: SOH isn't learnt from the knob");
}

int main() {
  testSupplyFromZero();
  testPotCurrent();
  // Median ignores wild readings
  float readings[] = {1201, 1203, 3100, 1202, 40};
  check(near(medianOf(readings, 5), 1202, 0.001f), "median: ignores the two wild readings");
  float pair[] = {10, 20};
  check(near(medianOf(pair, 2), 15, 0.001f), "median: even count averages the middle two");

  // Fuel levels: only 0, 25, 50, 75 and 100 have a slot
  check(fuelPointIndex(0) == 0 && fuelPointIndex(50) == 2 && fuelPointIndex(100) == 4,
        "levels: 0, 50 and 100 have slots 0, 2 and 4");
  check(fuelPointIndex(30) < 0 && fuelPointIndex(-25) < 0, "levels: 30 and -25 are rejected");

  // Empty and full only: a straight line between them
  FuelCurve curve;
  check(!curve.valid() && fuelPercent(curve, 1000) < 0, "curve: not calibrated gives -1");
  curve.mv[0] = 100;
  check(!curve.valid(), "curve: empty alone isn't enough");
  curve.mv[4] = 2100;
  check(curve.valid(), "curve: empty and full is enough");
  check(near(fuelPercent(curve, 100), 0, 0.01f), "curve: at the empty reading is 0%");
  check(near(fuelPercent(curve, 2100), 100, 0.01f), "curve: at the full reading is 100%");
  check(near(fuelPercent(curve, 1100), 50, 0.01f), "curve: halfway between is 50%");
  check(near(fuelPercent(curve, 20), 0, 0.01f), "curve: below empty stays 0%");
  check(near(fuelPercent(curve, 2900), 100, 0.01f), "curve: above full stays 100%");

  // All 5 levels: the sensor rises fast at first, then slowly
  FuelCurve bent;
  const float levels[] = {50, 1200, 1700, 1950, 2100};
  for (int i = 0; i < 5; i++) bent.mv[i] = levels[i];
  check(bent.valid(), "bent curve: 5 rising levels are valid");
  check(near(fuelPercent(bent, 1200), 25, 0.01f), "bent curve: 1200 mV is the saved 25%");
  check(near(fuelPercent(bent, 1450), 37.5f, 0.01f), "bent curve: halfway 25%-50% is 37.5%");
  check(near(fuelPercent(bent, 2025), 87.5f, 0.01f), "bent curve: halfway 75%-100% is 87.5%");

  // A level missing in the middle is skipped
  bent.mv[2] = -1;
  check(bent.valid(), "bent curve: a missing 50% is skipped");
  check(near(fuelPercent(bent, 1575), 50, 0.01f), "bent curve: halfway 25%-75% is 50%");

  // Levels that don't rise are rejected
  FuelCurve wrong;
  wrong.mv[0] = 2100;
  wrong.mv[4] = 100;
  check(!wrong.valid(), "curve: full reading lower than empty is rejected");
  FuelCurve flat;
  flat.mv[0] = 100;
  flat.mv[2] = 1500;
  flat.mv[3] = 1400;
  flat.mv[4] = 2100;
  check(!flat.valid(), "curve: 75% lower than 50% is rejected");
  FuelCurve tiny;
  tiny.mv[0] = 100;
  tiny.mv[4] = 150;
  check(!tiny.valid(), "curve: full only 50 mV above empty is rejected");

  check(fuelLitres(curve, 50) < 0, "curve: litres unknown without a capacity");
  curve.litres = 1;
  check(near(fuelLitres(curve, 50), 0.5f, 0.001f), "curve: half of 1 litre is 0.5");

  // Voltage sensor: the pin sees a fifth of the battery
  check(near(batteryVoltsFromPin(2520, 5.0f, 1.0f), 12.6f, 0.001f), "vsense: 2520 mV on the pin is 12.6 V");
  check(near(batteryVoltsFromPin(2400, 5.0f, 1.02f), 12.24f, 0.001f), "vsense: trim 1.02 adds 2%");
  check(near(batteryVoltsFromPin(0, 5.0f, 1.0f), 0, 0.001f), "vsense: nothing connected is 0 V");

  // One cell's charge from its voltage
  check(near(cellPercentFromVoltage(4.2f), 100, 0.01f), "cell: 4.20 V is full");
  check(near(cellPercentFromVoltage(3.0f), 0, 0.01f), "cell: 3.00 V is empty");
  check(near(cellPercentFromVoltage(3.79f), 50, 0.01f), "cell: 3.79 V is about half");
  check(near(cellPercentFromVoltage(4.5f), 100, 0.01f), "cell: above 4.2 V stays 100");
  check(near(cellPercentFromVoltage(2.5f), 0, 0.01f), "cell: below 3.0 V stays 0");

  // ACS712, 5 A version: 185 mV per amp at 5 V, OUT halved by 10k / 10k
  CurrentCalibration cal;
  bool measured = false;
  check(near(acsSupplyMv(1667, 3.0f, &measured), 5001, 0.5f) && measured, "acs: 1667 mV on VP is a 5.0 V rail");
  check(near(acsSupplyMv(0, 3.0f, &measured), 5000, 0.5f) && !measured, "acs: nothing on VP assumes 5.0 V");
  check(near(acsMilliamps(1250, 0.5f, 5000, 185, cal, 20), 0, 0.5f), "acs: half the supply is 0 A");
  check(near(acsMilliamps(1342.5f, 0.5f, 5000, 185, cal, 20), 1000, 0.5f), "acs: 185 mV above half is 1 A");
  check(near(acsMilliamps(1157.5f, 0.5f, 5000, 185, cal, 20), -1000, 0.5f), "acs: 185 mV below is -1 A (charging)");
  check(near(acsMilliamps(1175, 0.5f, 4700, 185, cal, 20), 0, 0.5f), "acs: on a 4.7 V supply, 0 A moves to 2.35 V");
  check(near(acsMilliamps(1175 + 173.9f / 2, 0.5f, 4700, 185, cal, 20), 1000, 1), "acs: and 1 A is 174 mV, not 185");
  check(near(acsMilliamps(1251, 0.5f, 5000, 185, cal, 20), 0, 0.001f), "acs: 11 mA of noise counts as 0");
  CurrentCalibration flipped;
  flipped.direction = -1;
  check(near(acsMilliamps(1342.5f, 0.5f, 5000, 185, flipped, 20), -1000, 0.5f), "acs: iflip swaps the sign");
  CurrentCalibration trimmed;
  trimmed.trim = 1.25f;
  check(near(acsMilliamps(1342.5f, 0.5f, 5000, 185, trimmed, 20), 800, 0.5f), "acs: trim 1.25 reads 25% less");
  CurrentCalibration offset;
  offset.zeroRatio = acsZeroRatio(1260, 0.5f, 5000);
  check(near(offset.zeroRatio, 0.504f, 0.0001f), "acs: zero saved as a share of the supply");
  check(near(acsMilliamps(1260, 0.5f, 5000, 185, offset, 20), 0, 0.5f), "acs: after zero, that reading is 0 A");
  check(!acsLooksConnected(0, 0.5f, 5000) && acsLooksConnected(1250, 0.5f, 5000),
        "acs: a dead OUT pin is noticed");

  // SOC: starts from the resting voltage, 3 cells, 3000 mAh
  BatteryModel g;
  g.configure(3, 3000);
  g.update(3 * 3.79f, 0, 0);
  check(near(g.soc(), 50, 0.5f), "soc: starts from the voltage (11.37 V is about 50%)");
  check(!g.sohMeasured() && near(g.soh(), 100, 0.01f), "soh: assumed 100% until measured");

  // Coulomb counting: 1 hour at 450 mA (too heavy to lean on the voltage) uses 15%
  BatteryModel h;
  h.configure(3, 3000);
  h.update(3 * 3.79f, 0, 0);
  for (int i = 0; i < 3600; i++) h.update(3 * 3.79f, 450, 1000);
  check(near(h.soc(), 35, 0.5f), "soc: 450 mA for an hour takes 15% of 3000 mAh");
  check(near(h.minutesLeft(450), 140, 3), "soc: 35% of 3000 mAh at 450 mA lasts 140 min");
  check(h.minutesLeft(5) < 0, "soc: no time left shown when not discharging");
  check(!h.resting(), "soc: not resting while 450 mA flows");

  // Resting: settles on the voltage's figure
  for (int i = 0; i < 300; i++) h.update(3 * 3.67f, 0, 1000);
  check(h.resting(), "soc: resting after 2 minutes at 0 A");
  check(near(h.soc(), 20, 2), "soc: after resting it follows the voltage's 20%");
  for (int i = 0; i < 300; i++) h.update(3 * 3.67f - 0.1f * 0.18f, 100, 1000);
  check(h.resting() && near(h.soc(), 20, 2), "soc: 100 mA (the ESP32 alone) still counts as resting");

  // Charging counts back up
  BatteryModel c;
  c.configure(3, 3000);
  c.update(3 * 3.79f, 0, 0);
  for (int i = 0; i < 1800; i++) c.update(3 * 3.79f, -600, 1000);
  check(near(c.soc(), 60, 0.5f), "soc: charging at 600 mA for 30 min adds 10%");

  // SOH learnt on its own: cells that hold only 2700 mAh (90%).
  // Rest when full, discharge 1350 mAh at 900 mA, rest at half.
  BatteryModel a;
  a.configure(3, 3000);
  for (int i = 0; i < 150; i++) a.update(3 * 4.2f, 0, 1000);
  check(a.resting() && near(a.soc(), 100, 0.5f), "soh: full and resting");
  float loaded = 3 * 4.2f - 0.9f * 0.18f;  // the voltage dips 0.18 ohm x 0.9 A
  for (int i = 0; i < 5400; i++) a.update(loaded, 900, 1000);
  check(near(a.resistanceOhm(), 0.18f, 0.005f), "soh: resistance from the dip when 0.9 A starts");
  for (int i = 0; i < 150; i++) a.update(3 * 3.79f, 0, 1000);
  check(a.sohMeasured(), "soh: learnt after resting at full and at half");
  check(near(a.capacityMah(), 2700, 15), "soh: 1350 mAh for half the charge is 2700 mAh");
  check(near(a.soh(), 90, 0.5f), "soh: 2700 of 3000 mAh is 90%");
  check(a.takeLearnt() && !a.takeLearnt(), "soh: reports something new to save, once");

  // Learnt during normal use too: the ESP32 alone draws 100 mA all along,
  // from cells that hold 2700 mAh, while the voltage follows their charge
  BatteryModel u;
  u.configure(3, 3000);
  float trueMah = 2700, used = 0;
  for (int i = 0; i < 48600; i++) {  // 13.5 hours at 100 mA: 1350 mAh, half
    float trueSoc = 100 - used / trueMah * 100;
    u.update(3 * cellVoltsAt(trueSoc) - 0.1f * 0.18f, 100, 1000);
    used += 100 / 3600.0f;
  }
  check(u.sohMeasured() && near(u.soh(), 90, 3), "soh: learnt at a steady 100 mA as the charge falls");
  check(near(u.soc(), 50, 3), "soc: follows the charge at a steady 100 mA");

  // Rests close together teach nothing
  BatteryModel n;
  n.configure(3, 3000);
  for (int i = 0; i < 150; i++) n.update(3 * 4.2f, 0, 1000);
  for (int i = 0; i < 600; i++) n.update(3 * 4.1f, 900, 1000);
  for (int i = 0; i < 150; i++) n.update(3 * 4.1f, 0, 1000);
  check(!n.sohMeasured(), "soh: two rests under 25% apart teach nothing");

  // An impossible capacity is ignored: 300 mAh for half the charge
  BatteryModel w;
  w.configure(3, 3000);
  for (int i = 0; i < 150; i++) w.update(3 * 4.2f, 0, 1000);
  for (int i = 0; i < 1200; i++) w.update(3 * 4.0f, 900, 1000);
  for (int i = 0; i < 150; i++) w.update(3 * 3.79f, 0, 1000);
  check(!w.sohMeasured(), "soh: 600 mAh for half the charge (40% of new) is ignored");

  // Capacity test: from full, 1 A until a cell reaches 3.0 V after 2.5 hours
  BatteryModel t;
  t.configure(3, 3000);
  for (int i = 0; i < 150; i++) t.update(3 * 4.2f, 0, 1000);
  check(t.startCapacityTest(3.0f), "test: starts from full");
  for (int i = 0; i < 9000; i++) t.update(3 * 3.6f, 1000, 1000);
  check(t.testState() == BatteryModel::TestState::Running, "test: still running before the cut-off");
  t.update(3 * 2.98f, 1000, 1000);
  check(t.testState() == BatteryModel::TestState::Done, "test: done when a cell reaches 3.0 V");
  check(near(t.capacityMah(), 2500, 5), "test: 2500 mAh counted from full to empty");
  check(near(t.soh(), 83.3f, 0.3f), "test: 2500 of 3000 mAh is SOH 83%");

  BatteryModel half;
  half.configure(3, 3000);
  half.update(3 * 3.79f, 0, 0);
  check(!half.startCapacityTest(3.0f), "test: refuses to start at 50%");

  BatteryModel ch;
  ch.configure(3, 3000);
  for (int i = 0; i < 150; i++) ch.update(3 * 4.2f, 0, 1000);
  ch.startCapacityTest(3.0f);
  ch.update(3 * 4.2f, -500, 1000);
  check(ch.testState() == BatteryModel::TestState::Failed, "test: charging during the test stops it");

  // Learnt values come back from flash, and can be forgotten
  BatteryModel r;
  r.configure(3, 3000);
  r.restore(2850, 0.2f);
  check(r.sohMeasured() && near(r.soh(), 95, 0.01f) && near(r.resistanceOhm(), 0.2f, 0.0001f),
        "soh: 2850 mAh from flash is 95%");
  r.forgetLearnt();
  check(!r.sohMeasured() && near(r.soh(), 100, 0.01f), "soh: sohreset goes back to an assumed 100%");

  // Bluetooth packet: the example the Android app's parser is checked against
  VehicleStatus vs;
  vs.fuelOk = vs.fuelCalibrated = vs.batteryPresent = vs.currentOk = vs.sohMeasured = true;
  vs.fuelPercent = 62.5f;
  vs.fuelLitres = 0.62f;
  vs.batteryVolts = 11.86f;
  vs.milliamps = 420;
  vs.soc = 72.4f;
  vs.soh = 96;
  vs.cells = 3;
  vs.minutesLeft = 330;
  uint8_t pkt[kStatusBytes];
  encodeVehicleStatus(vs, pkt);
  const uint8_t expected[kStatusBytes] = {0x01, 0x1F, 0x71, 0x02, 0x3E, 0x00, 0x54, 0x2E,
                                          0xA4, 0x01, 0xD4, 0x02, 0x60, 0x03, 0x4A, 0x01};
  bool same = true;
  for (int i = 0; i < kStatusBytes; i++) same = same && pkt[i] == expected[i];
  check(same, "ble: the example status packs to 01 1F 71 02 3E 00 54 2E A4 01 D4 02 60 03 4A 01");

  VehicleStatus unknown;
  encodeVehicleStatus(unknown, pkt);
  const uint8_t blank[kStatusBytes] = {0x01, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00,
                                       0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x03, 0xFF, 0xFF};
  same = true;
  for (int i = 0; i < kStatusBytes; i++) same = same && pkt[i] == blank[i];
  check(same, "ble: nothing known yet packs as all-ones");

  VehicleStatus charging;
  charging.milliamps = -600;
  charging.fuelLow = charging.batteryLow = true;
  encodeVehicleStatus(charging, pkt);
  check(pkt[8] == 0xA8 && pkt[9] == 0xFD, "ble: -600 mA (charging) packs as A8 FD");
  check(pkt[1] == 0x60, "ble: fuel low and battery low set flags 5 and 6");

  if (failures) {
    printf("\n%d health test(s) FAILED\n", failures);
    return 1;
  }
  printf("\nAll health tests passed\n");
  return 0;
}
