#include "health_math.h"

#include <math.h>

float medianOf(const float *values, int n) {
  if (n <= 0) return 0;
  if (n > 15) n = 15;
  float v[15];
  for (int i = 0; i < n; i++) v[i] = values[i];
  // Insertion sort: n is tiny
  for (int i = 1; i < n; i++) {
    float x = v[i];
    int j = i - 1;
    while (j >= 0 && v[j] > x) {
      v[j + 1] = v[j];
      j--;
    }
    v[j + 1] = x;
  }
  return n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0f;
}

namespace {

constexpr float kLevelPercent[FuelCurve::kPoints] = {0, 25, 50, 75, 100};
constexpr float kMinSpanMv = 100;  // full must read at least this much above empty
constexpr float kMinStepMv = 5;    // each saved level must read above the one below

}  // namespace

bool FuelCurve::valid() const {
  if (mv[0] < 0 || mv[kPoints - 1] < 0) return false;
  if (mv[kPoints - 1] - mv[0] < kMinSpanMv) return false;
  float below = mv[0];
  for (int i = 1; i < kPoints; i++) {
    if (mv[i] < 0) continue;  // a level that wasn't saved is skipped
    if (mv[i] - below < kMinStepMv) return false;
    below = mv[i];
  }
  return true;
}

int fuelPointIndex(int percent) {
  for (int i = 0; i < FuelCurve::kPoints; i++) {
    if (percent == static_cast<int>(kLevelPercent[i])) return i;
  }
  return -1;
}

float fuelPercent(const FuelCurve &curve, float millivolts) {
  if (!curve.valid()) return -1;
  if (millivolts <= curve.mv[0]) return 0;
  // Walk up the saved levels and draw a straight line between two of them
  int below = 0;
  for (int i = 1; i < FuelCurve::kPoints; i++) {
    if (curve.mv[i] < 0) continue;
    if (millivolts <= curve.mv[i]) {
      float a = curve.mv[below], b = curve.mv[i];
      float pa = kLevelPercent[below], pb = kLevelPercent[i];
      return pa + (millivolts - a) / (b - a) * (pb - pa);
    }
    below = i;
  }
  return 100;
}

float fuelLitres(const FuelCurve &curve, float percent) {
  if (curve.litres <= 0 || percent < 0) return -1;
  return curve.litres * percent / 100.0f;
}

float batteryVoltsFromPin(float pinMillivolts, float ratio, float trim) {
  return pinMillivolts / 1000.0f * ratio * trim;
}

namespace {

// A typical 18650 at rest: volts, percent
struct Point {
  float volts, percent;
};
const Point kCurve[] = {
    {3.00f, 0},  {3.30f, 2},  {3.50f, 5},  {3.61f, 10}, {3.67f, 20}, {3.71f, 30}, {3.75f, 40},
    {3.79f, 50}, {3.85f, 60}, {3.92f, 70}, {4.00f, 80}, {4.10f, 90}, {4.20f, 100},
};
constexpr int kPoints = sizeof(kCurve) / sizeof(kCurve[0]);

}  // namespace

float cellPercentFromVoltage(float v) {
  if (v <= kCurve[0].volts) return 0;
  if (v >= kCurve[kPoints - 1].volts) return 100;
  for (int i = 1; i < kPoints; i++) {
    if (v <= kCurve[i].volts) {
      const Point &a = kCurve[i - 1], &b = kCurve[i];
      return a.percent + (v - a.volts) / (b.volts - a.volts) * (b.percent - a.percent);
    }
  }
  return 100;
}

void BatteryGauge::configure(int cellsInSeries, float capacityMah) {
  cells_ = cellsInSeries < 1 ? 1 : cellsInSeries;
  capacityMah_ = capacityMah < 100 ? 100 : capacityMah;
  started_ = false;
}

void BatteryGauge::update(float volts, float milliamps, uint32_t dtMs) {
  float fromVoltage = cellPercentFromVoltage(volts / cells_);
  if (!started_) {
    percent_ = fromVoltage;
    started_ = true;
    return;
  }

  // Count the charge that went out (or in, if milliamps is negative)
  float hours = dtMs / 3600000.0f;
  percent_ -= milliamps * hours / capacityMah_ * 100.0f;

  // Under a light load the voltage is close to the resting voltage, so
  // lean towards it slowly (over about 5 minutes)
  if (fabsf(milliamps) < capacityMah_ / 10.0f) {
    float k = dtMs / 300000.0f;
    if (k > 1) k = 1;
    percent_ += (fromVoltage - percent_) * k;
  }

  if (percent_ < 0) percent_ = 0;
  if (percent_ > 100) percent_ = 100;
}

float BatteryGauge::minutesLeft(float milliamps) const {
  if (!started_ || milliamps < 20) return -1;
  float remainingMah = percent_ / 100.0f * capacityMah_;
  return remainingMah / milliamps * 60.0f;
}
