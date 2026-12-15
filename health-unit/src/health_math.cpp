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

// ── ACS712 ──────────────────────────────────────────────────────────────────

float acsSupplyMv(float vccPinMv, float vccRatio, bool *measured) {
  float mv = vccPinMv * vccRatio;
  bool ok = mv >= 4000 && mv <= 5600;
  if (measured) *measured = ok;
  return ok ? mv : 5000;
}

float acsSupplyFromZero(float zeroOutMv) {
  float mv = zeroOutMv * 2;
  return mv >= 4000 && mv <= 5600 ? mv : 5000;
}

float acsMilliamps(float outPinMv, float outRatio, float supplyMv, float mvPerAmp,
                   const CurrentCalibration &cal, float deadbandMa) {
  float out = outPinMv / outRatio;
  float zero = cal.zeroRatio * supplyMv;
  float perAmp = mvPerAmp * supplyMv / 5000.0f * cal.trim;
  float ma = (out - zero) / perAmp * 1000.0f * cal.direction;
  return fabsf(ma) < deadbandMa ? 0 : ma;
}

float potMilliamps(float pinMv, float zeroMv, float spanMv, float maxMa, const CurrentCalibration &cal,
                   float deadbandMa) {
  if (spanMv <= 0) return 0;
  float ma = (pinMv - zeroMv) / spanMv * maxMa / cal.trim * cal.direction;
  if (ma > maxMa) ma = maxMa;
  if (ma < -maxMa) ma = -maxMa;
  return fabsf(ma) < deadbandMa ? 0 : ma;
}

float acsZeroRatio(float outPinMv, float outRatio, float supplyMv) {
  return outPinMv / outRatio / supplyMv;
}

bool acsLooksConnected(float outPinMv, float outRatio, float supplyMv) {
  return fabsf(outPinMv / outRatio - supplyMv / 2) < 1000;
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

// ── Battery model ───────────────────────────────────────────────────────────

namespace {

constexpr float kMinStepMa = 400;      // a current jump this big measures the resistance
constexpr float kDefaultCellOhm = 0.06f;
constexpr float kMinCapacity = 0.5f;   // learnt capacity must be 50 % ...
constexpr float kMaxCapacity = 1.15f;  // ... to 115 % of new, or it's ignored

}  // namespace

void BatteryModel::configure(int cellsInSeries, float designMah) {
  cells_ = cellsInSeries < 1 ? 1 : cellsInSeries;
  designMah_ = designMah < 100 ? 100 : designMah;
  started_ = false;
  haveAnchor_ = false;
  restMs_ = 0;
  test_ = TestState::Idle;
}

void BatteryModel::restore(float learntMah, float resistanceOhm) {
  learntMah_ = learntMah > 0 ? learntMah : 0;
  resistance_ = resistanceOhm > 0 ? resistanceOhm : 0;
}

void BatteryModel::forgetLearnt() {
  learntMah_ = 0;
  resistance_ = 0;
  haveAnchor_ = false;
}

float BatteryModel::soh() const {
  if (learntMah_ <= 0) return 100;
  float s = learntMah_ / designMah_ * 100.0f;
  return s > 100 ? 100 : s;
}

float BatteryModel::restMa() const {
  float ma = capacityMah() / 20.0f;  // a 20th of the capacity: 150 mA for 3000 mAh
  return ma < 30 ? 30 : ma;
}

float BatteryModel::restingVolts(float volts, float milliamps) const {
  float r = resistance_ > 0 ? resistance_ : kDefaultCellOhm * cells_;
  return volts + milliamps / 1000.0f * r;  // put back the dip the load causes
}

bool BatteryModel::learnCapacity(float mah, float socChange, bool exact) {
  if (!learning_ || socChange <= 0) return false;
  float cap = mah / (socChange / 100.0f);
  if (cap < designMah_ * kMinCapacity || cap > designMah_ * kMaxCapacity) return false;
  // A test measures it exactly; the automatic way is averaged in gently
  learntMah_ = exact || learntMah_ <= 0 ? cap : learntMah_ * 0.7f + cap * 0.3f;
  learnt_ = true;
  return true;
}

void BatteryModel::update(float volts, float milliamps, uint32_t dtMs) {
  float fromVoltage = cellPercentFromVoltage(restingVolts(volts, milliamps) / cells_);
  if (!started_) {
    soc_ = fromVoltage;
    started_ = true;
    lastVolts_ = volts;
    lastMa_ = milliamps;
    return;
  }

  // Internal resistance, from the dip when the current jumps suddenly
  float stepMa = milliamps - lastMa_;
  if (learning_ && fabsf(stepMa) >= kMinStepMa && dtMs <= 1000) {
    float r = -(volts - lastVolts_) / (stepMa / 1000.0f);
    if (r > 0.005f && r < 2.0f) {
      resistance_ = resistance_ > 0 ? resistance_ * 0.8f + r * 0.2f : r;
      learnt_ = true;
    }
  }
  lastVolts_ = volts;
  lastMa_ = milliamps;

  // Count the charge that went out (or in, if milliamps is negative)
  float mah = milliamps * dtMs / 3600000.0f;
  chargeMah_ += mah;
  soc_ -= mah / capacityMah() * 100.0f;

  // Resting: the voltage now shows the true charge
  if (fabsf(milliamps) < restMa()) {
    restMs_ = restMs_ + dtMs > kRestMs * 2 ? kRestMs * 2 : restMs_ + dtMs;
  } else {
    restMs_ = 0;
  }
  if (resting()) {
    // Settle on the voltage's figure over about 30 seconds
    float k = dtMs / 30000.0f;
    soc_ += (fromVoltage - soc_) * (k > 1 ? 1 : k);

    // Learn the capacity between two resting points far enough apart
    if (!haveAnchor_) {
      haveAnchor_ = true;
      anchorSoc_ = fromVoltage;
      anchorMah_ = chargeMah_;
    } else if (fabsf(fromVoltage - anchorSoc_) >= kMinSocStep) {
      float counted = chargeMah_ - anchorMah_;
      float change = anchorSoc_ - fromVoltage;  // + when it went down
      if (counted * change > 0) learnCapacity(fabsf(counted), fabsf(change), false);
      anchorSoc_ = fromVoltage;
      anchorMah_ = chargeMah_;
    }
  } else if (fabsf(milliamps) < capacityMah() / 10.0f) {
    // A light load: lean towards the voltage slowly (over about 10 minutes)
    float k = dtMs / 600000.0f;
    soc_ += (fromVoltage - soc_) * (k > 1 ? 1 : k);
  }

  if (soc_ < 0) soc_ = 0;
  if (soc_ > 100) soc_ = 100;

  // Capacity test: empty when a cell reaches the cut-off under load
  if (test_ == TestState::Running) {
    if (milliamps < -restMa()) {
      test_ = TestState::Failed;  // charged during the test
    } else if (volts / cells_ <= testCutoff_) {
      float used = chargeMah_ - testStartMah_;
      test_ = learnCapacity(used, testStartSoc_, true) ? TestState::Done : TestState::Failed;
      soc_ = 0;
    }
  }
}

bool BatteryModel::startCapacityTest(float cutoffCellVolts) {
  if (!started_ || soc_ < 90) return false;
  test_ = TestState::Running;
  testStartMah_ = chargeMah_;
  testStartSoc_ = soc_;
  testCutoff_ = cutoffCellVolts;
  return true;
}

void BatteryModel::cancelCapacityTest() { test_ = TestState::Idle; }

bool BatteryModel::takeLearnt() {
  bool l = learnt_;
  learnt_ = false;
  return l;
}

float BatteryModel::minutesLeft(float milliamps) const {
  if (!started_ || milliamps < 20) return -1;
  return remainingMah() / milliamps * 60.0f;
}

// ── Bluetooth packet ────────────────────────────────────────────────────────

namespace {

void putU16(uint8_t *p, uint16_t v) {
  p[0] = v & 0xFF;
  p[1] = v >> 8;
}

// value x scale, rounded, or 0xFFFF when unknown (below 0) or too big
uint16_t scaledU16(float value, float scale) {
  if (value < 0) return 0xFFFF;
  float v = value * scale + 0.5f;
  return v >= 65535 ? 0xFFFE : static_cast<uint16_t>(v);
}

int16_t clampI16(float value) {
  if (value > 32767) return 32767;
  if (value < -32768) return -32768;
  return static_cast<int16_t>(value < 0 ? value - 0.5f : value + 0.5f);
}

}  // namespace

void encodeVehicleStatus(const VehicleStatus &s, uint8_t *out) {
  out[0] = kStatusVersion;
  out[1] = (s.fuelOk ? 1 : 0) | (s.fuelCalibrated ? 2 : 0) | (s.batteryPresent ? 4 : 0) |
           (s.currentOk ? 8 : 0) | (s.sohMeasured ? 16 : 0) | (s.fuelLow ? 32 : 0) |
           (s.batteryLow ? 64 : 0);
  putU16(out + 2, scaledU16(s.fuelPercent, 10));
  putU16(out + 4, scaledU16(s.fuelLitres, 100));
  putU16(out + 6, scaledU16(s.batteryVolts, 1000));
  putU16(out + 8, static_cast<uint16_t>(clampI16(s.milliamps)));
  putU16(out + 10, scaledU16(s.soc, 10));
  out[12] = s.soh < 0 ? 0xFF : static_cast<uint8_t>(s.soh > 100 ? 100 : s.soh + 0.5f);
  out[13] = static_cast<uint8_t>(s.cells);
  int16_t minutes = s.minutesLeft < 0 ? -1 : clampI16(s.minutesLeft);
  putU16(out + 14, static_cast<uint16_t>(minutes));
}
