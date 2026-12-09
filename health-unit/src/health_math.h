#pragma once

// The health unit's arithmetic, in plain C++ so it can be tested on a laptop
// (host-tests/test_health_math.cpp). No Arduino code in here.

#include <stdint.h>

// The middle value of n readings (n at most 15): one bad reading can't move it
float medianOf(const float *values, int n);

// ── Fuel level ──────────────────────────────────────────────────────────────

// The water level sensor gives more millivolts the deeper it is in water, but
// not in a straight line. So it's calibrated at up to 5 levels: 0, 25, 50, 75
// and 100 %, saved by the "point" commands ("empty" and "full" are point 0
// and point 100). Between two saved levels the percent is a straight line.
struct FuelCurve {
  static constexpr int kPoints = 5;  // 0, 25, 50, 75, 100 %

  float mv[kPoints] = {-1, -1, -1, -1, -1};  // millivolts at each level; -1 = not saved
  float litres = 0;                          // capacity when full; 0 if not set

  // Needs 0 % and 100 %, full at least 100 mV above empty, and every saved
  // level higher than the one below it
  bool valid() const;
};

// The slot for 0, 25, 50, 75 or 100 percent, or -1 for any other number
int fuelPointIndex(int percent);

// 0 to 100 from the sensor's millivolts, or -1 if not calibrated
float fuelPercent(const FuelCurve &curve, float millivolts);

// Litres left, or -1 if the capacity isn't set
float fuelLitres(const FuelCurve &curve, float percent);

// ── Battery ─────────────────────────────────────────────────────────────────

// The battery's voltage from the voltage sensor: the millivolts on the
// ESP32 pin x the divider's ratio x a small trim (set by the vcal command
// against a multimeter or the INA219; 1.0 until then)
float batteryVoltsFromPin(float pinMillivolts, float ratio, float trim);

// Charge of one 18650 cell from its voltage at rest, 0 to 100
float cellPercentFromVoltage(float cellVolts);

// Keeps the battery's charge: starts from the voltage, then counts the
// current going out (the way phones do), and drifts back towards the
// voltage estimate while the load is light, so it doesn't wander. With no
// current reading (INA219 missing) pass 0 mA: it then follows the voltage.
class BatteryGauge {
 public:
  void configure(int cellsInSeries, float capacityMah);
  // volts: the whole pack. milliamps: positive while discharging.
  void update(float volts, float milliamps, uint32_t dtMs);

  bool started() const { return started_; }
  float percent() const { return percent_; }
  // Minutes until empty at this current, or -1 when not discharging
  float minutesLeft(float milliamps) const;
  float cellVolts(float volts) const { return volts / cells_; }
  int cells() const { return cells_; }
  float capacityMah() const { return capacityMah_; }

 private:
  int cells_ = 3;
  float capacityMah_ = 3000;
  bool started_ = false;
  float percent_ = 0;
};
