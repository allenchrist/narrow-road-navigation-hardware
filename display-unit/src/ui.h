#pragma once

#include <string>

#include "fleet.h"

// The car screen: two pages on the 3.5-inch 480x320 screen (landscape),
// which switch by themselves.
//
// Cluster page, on ordinary roads, like a car's instrument cluster:
//   top        clock, server and GPS status
//   middle     a big speed dial, with fuel on the left and battery on the right
//   bottom     heading and the kind of road
//
// Narrow Road page, at a narrow road's entrance, inside one, or whenever
// there's an alert, laid out like the website's dashboard:
//   top bar    name, server status, clock
//   map        your car in the middle, narrow road outlines, the road ahead
//              at an entrance, other cars with queue numbers, hairpins
//   alert card over the top of the map: icon, title, detail, note, the
//              give-way road picture and steps
//   side panel heading, road, vehicles in this road, Mountain Mode, and
//              speed at the bottom. It scrolls up and down when there is
//              more than fits.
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
void uiShowBattery(bool fresh, bool ok, float volts, float amps, float percent,
                   float minutesLeft, bool low, float soh = -1, bool sohMeasured = false);

// Call often: clock, flashing danger alerts
void uiTick();
