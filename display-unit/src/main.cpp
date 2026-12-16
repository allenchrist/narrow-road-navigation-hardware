// Narrow Road Navigation: display unit (the car screen)
//
// Does what the website's dashboard does: logs in with the same account as
// the main unit, receives this car's alert and the vehicles nearby from the
// server, and shows them on the 3.5-inch screen.
//
// Settings: include/config.h, include/secrets.h, and include/board.h for pins.

#include <Arduino.h>

#include "config.h"
#include "display_hw.h"
#include "local_listener.h"
#include "server_session.h"
#include "ui.h"

namespace {

ServerSession session;
LocalListener local;
uint32_t lastStatusMs = 0;
String serialLine;

// Typed in the serial monitor:
//   touchcal          calibrate the touch screen again (restarts the screen)
//   touchz            show how hard the screen is pressed, for 10 seconds
//   touchsens <n>     a press counts from n (lower = more sensitive), saved;
//                     touchsens 0 goes back to the default
void readSerialCommand() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c != '\n' && c != '\r') {
      if (serialLine.length() < 32) serialLine += c;
      continue;
    }
    serialLine.trim();
    if (serialLine == "touchcal") {
      Serial.println("[Touch] Calibration forgotten: restarting to calibrate again");
      displayForgetTouchCalibration();
      delay(200);
      ESP.restart();
    } else if (serialLine == "touchz") {
      displayShowTouchPressure(10000);
    } else if (serialLine.startsWith("touchsens")) {
      String n = serialLine.substring(9);
      n.trim();
      if (n.length()) {
        displaySetTouchSensitivity(n.toInt());
      } else {
        Serial.println("Type touchsens and a number, for example: touchsens 200 (0 = default)");
      }
    } else if (serialLine.length()) {
      Serial.println("Commands: touchcal, touchz, touchsens <number>");
    }
    serialLine = "";
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nNarrow Road Navigation: display unit");
  // This board has no PSRAM: everything runs in the ESP32's internal RAM
  Serial.printf("Free heap %u, largest block %u\n", ESP.getFreeHeap(), ESP.getMaxAllocHeap());

  if (!displayBegin()) {
    Serial.println("Display failed to start");
  }
  uiBegin();
  session.begin();
}

void loop() {
  session.loop();
  local.update(LOCAL_UDP_PORT);

  Fleet fleet;
  if (session.takeFleet(fleet)) uiShowFleet(fleet);
  uiShowStatus(session.online(), session.problem());

  // Straight from the other units on the hotspot
  uint32_t now = millis();
  const PositionReading &p = local.position();
  bool positionFresh = p.receivedMs && now - p.receivedMs < LOCAL_HEADING_FRESH_MS;
  uiShowLocalHeading(positionFresh && p.hasHeading, p.heading);
  uiShowLocalSpeed(positionFresh && p.fix, p.speedMps);
  const FuelReading &f = local.fuel();
  uiShowFuel(f.receivedMs && now - f.receivedMs < HEALTH_FRESH_MS, f.ok, f.calibrated, f.percent,
             f.litres, f.low);
  const BatteryReading &b = local.battery();
  uiShowBattery(b.receivedMs && now - b.receivedMs < HEALTH_FRESH_MS, b.ok, b.volts, b.amps,
                b.percent, b.minutesLeft, b.low, b.soh, b.sohMeasured, b.capacityMah, b.cells,
                b.currentOk);
  const RearReading &r = local.rear();
  uiShowRear(r.receivedMs && now - r.receivedMs < REAR_FRESH_MS, r.cm);
  const NavReading &n = local.nav();
  uiShowNav(n.on && n.receivedMs && now - n.receivedMs < NAV_FRESH_MS, n.turn, n.distM, n.text,
            n.remainingM, n.minutes);

  readSerialCommand();

  uiTick();
  displayLoop();

  if (millis() - lastStatusMs > 10000) {
    lastStatusMs = millis();
    Serial.printf("[Status] %s | free heap %u, lowest %u, largest block %u\n",
                  session.problem().empty() ? "showing car" : session.problem().c_str(),
                  ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
  }

  delay(5);
}
