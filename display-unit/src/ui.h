#pragma once

#include <string>

#include "fleet.h"

// The car screen: pages on the 3.5-inch 480x320 screen (landscape).
//
// Cluster page, on ordinary roads, like a car's instrument cluster: only the
// three things a driver glances at
//   top        clock, server and GPS status
//   middle     a big speed dial, fuel % on the left and battery % on the right
//   bottom     the gear: D (Drive), N (Neutral), R (Reverse), as three big buttons
// Touching the battery percentage (anywhere on its gauge) opens the Battery page: state of charge, state
// of health, depth of discharge, voltage, current, power, time left. Back
// returns to the Cluster page.
//
// Rear view page, only while R is selected, over every other page: the
// distance behind from the Rear-View Sensor, a car with zone arcs that light
// up as the gap closes, the zone (SAFE, CAUTION, WARNING, DANGER, STOP) and
// what to do. The D N R buttons stay at the bottom: D or N goes back. On the
// Narrow Road page a small R button, bottom right, opens it too, for when an
// alert says to reverse.
//
// Narrow Road page, at a narrow road's entrance, inside one, or whenever
// there's an alert. It opens by itself, over the Cluster and Battery pages,
// so an alert is never hidden:
//   top bar    Narrow Road logo and name; server and GPS status; clock
//   map        the whole width: your car (a car icon, turned to the heading),
//              narrow road outlines glowing in the alert's colour, the road
//              ahead at an entrance, other cars with queue numbers, hairpins
//   panel      floating top left: heading, road (amber inside a narrow road),
//              vehicles in this road, Mountain Mode
//   alert card floating top right, filled with the alert's colour: icon,
//              title, detail, note, and the give-way picture and steps
//   speed      a big number, bottom left
void uiBegin();

void uiShowFleet(const Fleet &fleet);

// online: connected to the server. problem: why there's no car to show yet,
// such as "Waiting for the main unit to connect", or empty.
void uiShowStatus(bool online, const std::string &problem);

// The heading straight from the main unit on the hotspot (faster than the
// server, and works without internet). fresh is false when it's gone quiet,
// and the panel goes back to the server's direction.
void uiShowLocalHeading(bool fresh, float heading);

// The speed straight from the main unit on the hotspot, in metres per
// second. fresh is false when it's gone quiet or has no GPS fix, and the
// speed comes from the server instead.
void uiShowLocalSpeed(bool fresh, float speedMps);

// From the health unit, shown on the Cluster page. fresh is false when it's
// gone quiet.
// percent and litres are -1 when unknown.
void uiShowFuel(bool fresh, bool ok, bool calibrated, float percent, float litres, bool low);
// Battery: percent is the state of charge (SOC); soh the state of health,
// -1 if unknown, with sohMeasured false while it's only assumed.
// capacityMah is today's full capacity, -1 if unknown; cells the cells in
// series, 0 if unknown; currentOk false when the current sensor isn't answering.
void uiShowBattery(bool fresh, bool ok, float volts, float amps, float percent,
                   float minutesLeft, bool low, float soh = -1, bool sohMeasured = false,
                   float capacityMah = -1, int cells = 0, bool currentOk = true);

// From the Rear-View Sensor: the distance behind in cm, -1 when nothing is in
// range. fresh is false when the sensor has gone quiet.
void uiShowRear(bool fresh, float cm);

// Turn-by-turn from the Drive Pulse app: a banner across the top of the
// Cluster page, over the clock, with the turn's arrow, the distance to it,
// what to do, and the distance and minutes left. fresh is false when the app
// has gone quiet or said it stopped, and the banner hides.
// turn: straight, slight_left, left, sharp_left, slight_right, right,
// sharp_right, uturn, roundabout or arrive. distM, remainingM, minutes: -1
// when unknown.
void uiShowNav(bool fresh, const char *turn, int distM, const char *text, int remainingM, int minutes);

// The Battery page, as if its gauge or Back were tapped
void uiOpenBatteryDetails();
void uiCloseBatteryDetails();

// Call often: clock, flashing danger alerts
void uiTick();
