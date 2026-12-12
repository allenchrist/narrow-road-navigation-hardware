#pragma once

// Bluetooth Low Energy (BLE) link to the phone app. The health unit is a
// GATT server (peripheral) with two services:
//
//   Vehicle Health   08f821dd-4b05-433a-b4ec-f73fd42c7b6b
//     Vehicle Status 93a58b6e-b555-4e1f-a6b6-35ab39fa532e   read, notify
//       16 bytes: fuel, battery volts, current, SOC, SOH... (see
//       VehicleStatus in health_math.h)
//
//   Battery Service  0x180F (the standard one)
//     Battery Level  0x2A19   read, notify: SOC, 0 to 100 %
//       Any BLE app (such as nRF Connect) shows it without extra code.
//
// It advertises as BLE_DEVICE_NAME with the Vehicle Health service, so the
// app can find it, and starts advertising again whenever the phone
// disconnects. It runs alongside Wi-Fi, which still feeds the car screen.

#include <Arduino.h>

#include "health_math.h"

class BleLink {
 public:
  void begin(const char *deviceName);
  // Updates both characteristics and notifies a connected phone
  void publish(const VehicleStatus &status);

  bool connected() const;
  uint32_t connections() const;  // phones connected since start
};
