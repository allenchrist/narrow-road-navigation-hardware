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

int main() {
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

  // Gauge, 3 cells in series, 3000 mAh
  BatteryGauge g;
  g.configure(3, 3000);
  g.update(3 * 3.79f, 0, 0);
  check(near(g.percent(), 50, 0.5f), "gauge: starts from the voltage (11.37 V is about 50%)");

  // 1 hour at 450 mA (heavy enough not to drift to the voltage) uses 15%
  BatteryGauge h;
  h.configure(3, 3000);
  h.update(3 * 3.79f, 450, 0);
  for (int i = 0; i < 3600; i++) h.update(3 * 3.79f, 450, 1000);
  check(near(h.percent(), 35, 0.5f), "gauge: 450 mA for an hour takes 15% of 3000 mAh");
  check(near(h.minutesLeft(450), 140, 3), "gauge: 35% of 3000 mAh at 450 mA lasts 140 min");
  check(h.minutesLeft(5) < 0, "gauge: no time left shown when not discharging");

  // Light load: drifts back to the voltage estimate
  BatteryGauge d;
  d.configure(3, 3000);
  d.update(3 * 3.79f, 0, 0);
  for (int i = 0; i < 1200; i++) d.update(3 * 4.0f, 50, 1000);
  check(near(d.percent(), 80, 3), "gauge: light load settles at the voltage's 80%");

  // Two cells in series reads the same per cell
  BatteryGauge two;
  two.configure(2, 6000);
  two.update(2 * 4.0f, 0, 0);
  check(near(two.percent(), 80, 0.5f), "gauge: 2 cells at 8.0 V is 80%");

  // No INA219: 0 mA, so it simply follows the voltage
  BatteryGauge v;
  v.configure(3, 3000);
  v.update(3 * 3.79f, 0, 0);
  for (int i = 0; i < 1200; i++) v.update(3 * 3.67f, 0, 1000);
  check(near(v.percent(), 20, 3), "gauge: with no current reading it settles at the voltage's 20%");
  check(v.minutesLeft(0) < 0, "gauge: no time left without a current reading");

  if (failures) {
    printf("\n%d health test(s) FAILED\n", failures);
    return 1;
  }
  printf("\nAll health tests passed\n");
  return 0;
}
