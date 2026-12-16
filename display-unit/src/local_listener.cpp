#include "local_listener.h"

#include <ArduinoJson.h>
#include <WiFi.h>

void LocalListener::update(uint16_t port) {
  bool wifiUp = WiFi.status() == WL_CONNECTED;

  if (!wifiUp) {
    if (listening_) udp_.stop();
    listening_ = false;
    return;
  }

  if (!listening_) {
    listening_ = udp_.begin(port);
    if (listening_) Serial.printf("[Local] Listening for the other units on UDP %u\n", port);
  }

  int size;
  while ((size = udp_.parsePacket()) > 0) {
    char buffer[256];
    int n = udp_.read(buffer, sizeof(buffer) - 1);
    if (n <= 0) continue;
    buffer[n] = '\0';

    JsonDocument doc;
    if (deserializeJson(doc, buffer) != DeserializationError::Ok) continue;
    uint32_t now = millis();
    if (doc["type"] == "position") {
      PositionReading p;
      p.fix = doc["fix"] | false;
      p.lat = doc["lat"] | 0.0;
      p.lon = doc["lon"] | 0.0;
      p.speedMps = doc["speed"] | 0.0f;
      p.hasHeading = doc["hasHeading"] | false;
      p.heading = doc["heading"] | 0.0f;
      p.receivedMs = now;
      position_ = p;
    } else if (doc["type"] == "fuel") {
      FuelReading f;
      f.ok = doc["ok"] | false;
      f.calibrated = doc["calibrated"] | false;
      f.percent = doc["percent"] | -1.0f;
      f.litres = doc["litres"] | -1.0f;
      f.low = doc["low"] | false;
      f.receivedMs = now;
      fuel_ = f;
    } else if (doc["type"] == "battery") {
      BatteryReading b;
      b.ok = doc["ok"] | false;
      b.volts = doc["volts"] | 0.0f;
      b.amps = doc["amps"] | 0.0f;
      b.watts = doc["watts"] | 0.0f;
      b.percent = doc["soc"] | (doc["percent"] | -1.0f);  // soc has the decimal
      b.soh = doc["soh"] | -1.0f;
      b.sohMeasured = doc["sohMeasured"] | false;
      b.minutesLeft = doc["minutesLeft"] | -1.0f;
      b.capacityMah = doc["capacityMah"] | -1.0f;
      b.cells = doc["cells"] | 0;
      b.currentOk = doc["current"] | false;
      b.low = doc["low"] | false;
      b.receivedMs = now;
      battery_ = b;
    } else if (doc["type"] == "rear") {
      RearReading r;
      r.cm = doc["cm"] | -1.0f;
      r.receivedMs = now;
      rear_ = r;
    } else if (doc["type"] == "nav") {
      NavReading v;
      v.on = doc["on"] | false;
      strlcpy(v.turn, doc["turn"] | "straight", sizeof(v.turn));
      v.distM = doc["dist"] | -1;
      strlcpy(v.text, doc["text"] | "", sizeof(v.text));
      v.remainingM = doc["left"] | -1;
      v.minutes = doc["min"] | -1;
      v.receivedMs = now;
      nav_ = v;
    }
    // anything else is not for this screen
  }
}
