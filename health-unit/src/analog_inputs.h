#pragma once

#include <Arduino.h>

// The health unit's analog inputs. All must be on ADC1 pins (GPIO32 to 39),
// because ADC2 can't be read while Wi-Fi is on.

// Water level sensor (the red "Water Sensor" strip), standing in the demo
// tank. Its + pin is fed from an ESP32 pin, switched on for 10 ms only while
// it's read: kept powered in water, its stripes corrode within weeks.
// Reads twice a second and keeps the last 5 readings; millivolts() is their
// middle value, so a ripple doesn't make the level jump.
class WaterSensor {
 public:
  void begin(int signalPin, int powerPin);
  void update();  // call every loop

  bool ok() const { return count_ > 0; }
  float millivolts() const;

 private:
  static constexpr int kKeep = 5;

  int signal_ = -1, power_ = -1;
  uint32_t lastReadMs_ = 0;
  float readings_[kKeep] = {};
  int count_ = 0, next_ = 0;
};

// Any other analog input: every intervalMs it averages `samples` quick
// readings, and millivolts() is the middle of the last 5 averages, at the
// ESP32 pin. Used for the voltage sensor, the ACS712 and its 5 V supply.
class AnalogInput {
 public:
  void begin(int pin, uint32_t intervalMs, int samples);
  void update();  // call every loop

  bool ok() const { return count_ > 0; }
  float millivolts() const;

 private:
  static constexpr int kKeep = 5;

  int pin_ = -1;
  uint32_t intervalMs_ = 250;
  int samples_ = 16;
  uint32_t lastReadMs_ = 0;
  float readings_[kKeep] = {};
  int count_ = 0, next_ = 0;
};
