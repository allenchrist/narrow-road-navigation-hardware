#include "analog_inputs.h"

#include "health_math.h"

namespace {

constexpr uint32_t kWaterIntervalMs = 500;
constexpr uint32_t kWaterSettleMs = 10;   // after switching the sensor on
constexpr uint32_t kVoltageIntervalMs = 250;
constexpr int kSamples = 16;              // averaged per reading: the ESP32's ADC is noisy

// The average of several readings, in millivolts. analogReadMilliVolts uses
// the calibration stored in each ESP32 chip, so it's closer than analogRead.
float averageMillivolts(int pin) {
  uint32_t sum = 0;
  for (int i = 0; i < kSamples; i++) sum += analogReadMilliVolts(pin);
  return static_cast<float>(sum) / kSamples;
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
  float mv = averageMillivolts(signal_);
  digitalWrite(power_, LOW);

  readings_[next_] = mv;
  next_ = (next_ + 1) % kKeep;
  if (count_ < kKeep) count_++;
}

float WaterSensor::millivolts() const { return medianOf(readings_, count_); }

// ── Voltage sensor ──────────────────────────────────────────────────────────

void VoltageSensor::begin(int signalPin) {
  signal_ = signalPin;
  analogSetPinAttenuation(signal_, ADC_11db);
}

void VoltageSensor::update() {
  uint32_t now = millis();
  if (count_ > 0 && now - lastReadMs_ < kVoltageIntervalMs) return;
  lastReadMs_ = now;

  readings_[next_] = averageMillivolts(signal_);
  next_ = (next_ + 1) % kKeep;
  if (count_ < kKeep) count_++;
}

float VoltageSensor::millivolts() const { return medianOf(readings_, count_); }
