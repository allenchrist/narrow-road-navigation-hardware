#pragma once

#include <Arduino.h>
#include <WiFiUdp.h>

// Small JSON packets broadcast on the hotspot (UDP port 4210) by the other
// units, which this screen listens for:
//   main unit:    {"type":"position","fix":true,"lat":..,"lon":..,"speed":..,"heading":..}
//   health unit:  {"type":"fuel","ok":true,"calibrated":true,"percent":62.0,"litres":3.1,...}
//                 {"type":"battery","ok":true,"volts":15.2,"amps":0.42,"percent":71,...}
//   rear-view sensor: {"type":"rear","cm":85.4}   (cm is -1 when nothing is in range)
//   Drive Pulse app, while navigating on its Navigate screen:
//                 {"type":"nav","on":true,"turn":"right","dist":350,
//                  "text":"Turn right onto MG Road","left":4200,"min":8}
//                 {"type":"nav","on":false}   when it stops
// Any other "type" is ignored.
struct PositionReading {
  bool fix = false;
  double lat = 0, lon = 0;
  float speedMps = 0;
  bool hasHeading = false;
  float heading = 0;
  uint32_t receivedMs = 0;
};

struct FuelReading {
  bool ok = false;          // the sensor is getting echoes
  bool calibrated = false;  // empty and full have been set
  float percent = -1;
  float litres = -1;        // -1 if the capacity isn't set
  bool low = false;
  uint32_t receivedMs = 0;
};

struct BatteryReading {
  bool ok = false;  // a battery is connected and measured
  float volts = 0;
  float amps = 0;
  float watts = 0;
  float percent = -1;      // state of charge (SOC)
  float soh = -1;          // state of health, -1 if not sent
  bool sohMeasured = false;  // false: assumed 100% until the health unit learns it
  float minutesLeft = -1;
  float capacityMah = -1;  // today's full capacity, as the health unit has learnt it
  int cells = 0;           // cells in series
  bool currentOk = false;  // the current sensor is answering
  bool low = false;
  uint32_t receivedMs = 0;
};

struct RearReading {
  float cm = -1;  // distance to the object behind, -1 when nothing is in range
  uint32_t receivedMs = 0;
};

// The next turn from the phone. turn is one of straight, slight_left, left,
// sharp_left, slight_right, right, sharp_right, uturn, roundabout, arrive.
struct NavReading {
  bool on = false;
  char turn[16] = "straight";
  int distM = -1;       // to the turn, metres
  char text[96] = "";   // what to do, such as "Turn right onto MG Road"
  int remainingM = -1;  // to the destination
  int minutes = -1;     // to the destination
  uint32_t receivedMs = 0;
};

class LocalListener {
 public:
  // Starts listening once Wi-Fi is up; safe to call every loop
  void update(uint16_t port);

  // The other units' latest readings; receivedMs is 0 until one arrives
  const PositionReading &position() const { return position_; }
  const FuelReading &fuel() const { return fuel_; }
  const BatteryReading &battery() const { return battery_; }
  const RearReading &rear() const { return rear_; }
  const NavReading &nav() const { return nav_; }

 private:
  WiFiUDP udp_;
  bool listening_ = false;
  PositionReading position_;
  FuelReading fuel_;
  BatteryReading battery_;
  RearReading rear_;
  NavReading nav_;
};
