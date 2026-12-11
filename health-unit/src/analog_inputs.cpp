#include "analog_inputs.h"

#include "health_math.h"

namespace {

constexpr uint32_t kWaterIntervalMs = 500;
constexpr uint32_t kWaterSettleMs = 10;  // after switching the sensor on
constexpr int kWaterSamples = 16;

// The average of several readings, in millivolts. analogReadMilliVolts uses
// the calibration stored in each ESP32 chip, so it's closer than analogRead.
float averageMillivolts(int pin, int samples) {
  uint32_t sum = 0;
  for (int i = 0; i < samples; i++) sum += analogReadMilliVolts(pin);
  return static_cast<float>(sum) / samples;
}

}  // namespace

// ── Water level sensor ──────────────────────────────────────────────────────

void WaterSensor::begin(int signalPin, int powerPin) {
  signal_ = signalPin;
  power_ = powerPin;
  pinMode(power_, OUTPUT);
  digitalWrite(power_, LOW);  // off between readings
  analogSetPinAttenuation(signal_, ADC_11db);  // full 0 to 3.3 V range
}

void WaterSensor::update() {
  uint32_t now = millis();
  if (count_ > 0 && now - lastReadMs_ < kWaterIntervalMs) return;
  lastReadMs_ = now;

  digitalWrite(power_, HIGH);
  delay(kWaterSettleMs);
  float mv = averageMillivolts(signal_, kWaterSamples);
  digitalWrite(power_, LOW);

  readings_[next_] = mv;
  next_ = (next_ + 1) % kKeep;
  if (count_ < kKeep) count_++;
}

float WaterSensor::millivolts() const { return medianOf(readings_, count_); }

// ── Other analog inputs ─────────────────────────────────────────────────────

void AnalogInput::begin(int pin, uint32_t intervalMs, int samples) {
  pin_ = pin;
  intervalMs_ = intervalMs;
  samples_ = samples < 1 ? 1 : samples;
  analogSetPinAttenuation(pin_, ADC_11db);
}

void AnalogInput::update() {
  uint32_t now = millis();
  if (count_ > 0 && now - lastReadMs_ < intervalMs_) return;
  lastReadMs_ = now;

  readings_[next_] = averageMillivolts(pin_, samples_);
  next_ = (next_ + 1) % kKeep;
  if (count_ < kKeep) count_++;
}

float AnalogInput::millivolts() const { return medianOf(readings_, count_); }
