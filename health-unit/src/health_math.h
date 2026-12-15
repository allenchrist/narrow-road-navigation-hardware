#pragma once

// The health unit's arithmetic, in plain C++ so it can be tested on a laptop
// (host-tests/test_health_math.cpp). No Arduino code in here.

#include <stdint.h>

// The middle value of n readings (n at most 15): one bad reading can't move it
float medianOf(const float *values, int n);

// ── Fuel level ──────────────────────────────────────────────────────────────

// The water level sensor gives more millivolts the deeper it is in water, but
// not in a straight line. So it's calibrated at up to 5 levels: 0, 25, 50, 75
// and 100 %, saved by the "point" commands ("empty" and "full" are point 0
// and point 100). Between two saved levels the percent is a straight line.
struct FuelCurve {
  static constexpr int kPoints = 5;  // 0, 25, 50, 75, 100 %

  float mv[kPoints] = {-1, -1, -1, -1, -1};  // millivolts at each level; -1 = not saved
  float litres = 0;                          // capacity when full; 0 if not set

  // Needs 0 % and 100 %, full at least 100 mV above empty, and every saved
  // level higher than the one below it
  bool valid() const;
};

// The slot for 0, 25, 50, 75 or 100 percent, or -1 for any other number
int fuelPointIndex(int percent);

// 0 to 100 from the sensor's millivolts, or -1 if not calibrated
float fuelPercent(const FuelCurve &curve, float millivolts);

// Litres left, or -1 if the capacity isn't set
float fuelLitres(const FuelCurve &curve, float percent);

// ── Battery ─────────────────────────────────────────────────────────────────

// The battery's voltage from the voltage sensor: the millivolts on the
// ESP32 pin x the divider's ratio x a small trim (set by the vcal command
// against a multimeter; 1.0 until then)
float batteryVoltsFromPin(float pinMillivolts, float ratio, float trim);

// ── ACS712 current sensor ───────────────────────────────────────────────────

// How the ACS712's reading is turned into milliamps. Its OUT gives
// zeroRatio x its supply at 0 A (about half), and mvPerAmp x supply / 5 V
// more for each amp, so both follow the supply voltage.
struct CurrentCalibration {
  float zeroRatio = 0.5f;  // OUT / supply at 0 A, measured by the zero command
  float trim = 1.0f;       // sensitivity correction, set by the ical command
  float direction = 1.0f;  // -1 if the battery wires go through it backwards (iflip)
};

// The ACS712's supply in millivolts, from its divider's pin, or 5000 when
// the reading is outside 4.0 to 5.6 V (the divider isn't wired)
float acsSupplyMv(float vccPinMv, float vccRatio, bool *measured = nullptr);

// The ACS712's supply worked out from its 0 A reading (OUT, before the
// divider), for when the supply isn't measured: at 0 A it gives half its
// supply. 5000 if the reading makes no sense (not 2.0 to 2.8 V).
float acsSupplyFromZero(float zeroOutMv);

// Milliamps through the ACS712, positive while the battery discharges.
// outPinMv: the ESP32 pin after the OUT divider (outRatio, 0.5 for 10k/10k).
// Readings within deadbandMa of 0 count as 0.
float acsMilliamps(float outPinMv, float outRatio, float supplyMv, float mvPerAmp,
                   const CurrentCalibration &cal, float deadbandMa);

// Milliamps from a potentiometer standing in for the current sensor: pinMv
// at its middle leg, zeroMv the position that means 0 A, spanMv from there
// to the end of the knob, which means maxMa. cal's trim and direction apply
// as for the ACS712. Limited to maxMa either way; within deadbandMa of 0 is 0.
float potMilliamps(float pinMv, float zeroMv, float spanMv, float maxMa, const CurrentCalibration &cal,
                   float deadbandMa);

// The zero ratio to save when no current flows: OUT / supply
float acsZeroRatio(float outPinMv, float outRatio, float supplyMv);

// False when OUT reads nothing like a working ACS712 (more than 1 V from
// half its supply at the ESP32 pin side): unplugged or not powered
bool acsLooksConnected(float outPinMv, float outRatio, float supplyMv);

// ── Battery: SOC and SOH ────────────────────────────────────────────────────

// Charge of one 18650 cell from its voltage at rest, 0 to 100
float cellPercentFromVoltage(float cellVolts);

// The battery's state, worked out from its voltage and the current:
//
//   SOC (state of charge), 0 to 100 %: how full it is now, the battery
//   percentage. Starts from the resting voltage, then counts the charge
//   going out and in (coulomb counting), corrected by the voltage whenever
//   the battery rests. "Resting" means a light load, under a 20th of the
//   capacity (150 mA for 3000 mAh) for 2 minutes: the ESP32 alone draws
//   less, so the voltage (allowing for the internal resistance) still shows
//   the charge well.
//
//   SOH (state of health), 0 to 100 %: how much charge it holds when full
//   today, against when new (BATTERY_MAH). Cells lose capacity with age.
//   Learnt two ways:
//     - on its own: each time the battery rests at two quite different
//       charges, it compares the charge counted between them with the
//       change in SOC the resting voltage shows
//     - exactly, by a capacity test: from full, discharge to empty while
//       it counts the charge
//   Until one of those happens it assumes 100 % (sohMeasured() is false).
//
//   Internal resistance: learnt from how much the voltage dips when the
//   current jumps. Used to judge the resting voltage under load.
class BatteryModel {
 public:
  enum class TestState { Idle, Running, Done, Failed };

  static constexpr uint32_t kRestMs = 120000;  // a light load for 2 minutes = resting
  static constexpr float kMinSocStep = 25;     // SOC change needed to learn capacity

  void configure(int cellsInSeries, float designMah);
  // Values learnt before, from flash. 0 for "not learnt yet".
  void restore(float learntMah, float resistanceOhm);
  void forgetLearnt();  // back to an assumed SOH of 100 %
  // false: don't learn capacity (SOH) or resistance, for when the current
  // isn't measured from the battery itself (a potentiometer stands in)
  void allowLearning(bool allow) { learning_ = allow; }

  // volts: the whole pack. milliamps: positive while discharging.
  void update(float volts, float milliamps, uint32_t dtMs);

  bool started() const { return started_; }
  float soc() const { return soc_; }
  float soh() const;
  bool sohMeasured() const { return learntMah_ > 0; }
  float designMah() const { return designMah_; }
  float capacityMah() const { return learntMah_ > 0 ? learntMah_ : designMah_; }
  float remainingMah() const { return soc_ / 100.0f * capacityMah(); }
  float resistanceOhm() const { return resistance_; }  // 0 until learnt
  bool resting() const { return restMs_ >= kRestMs; }
  int cells() const { return cells_; }
  float cellVolts(float volts) const { return volts / cells_; }
  // Minutes until empty at this current, or -1 when not discharging
  float minutesLeft(float milliamps) const;

  // True once after a new capacity or resistance was learnt, so it can be
  // saved
  bool takeLearnt();

  // Capacity test: start with a full battery, then run it down to empty
  // (a cell at CELL_CUTOFF_V under load) without charging
  bool startCapacityTest(float cutoffCellVolts);  // false if the battery isn't full enough
  void cancelCapacityTest();
  TestState testState() const { return test_; }
  float testMah() const { return chargeMah_ - testStartMah_; }  // counted so far

 private:
  float restingVolts(float volts, float milliamps) const;
  float restMa() const;  // below this the battery counts as resting
  bool learnCapacity(float mah, float socChange, bool exact);

  int cells_ = 3;
  float designMah_ = 3000;
  float learntMah_ = 0;
  float resistance_ = 0;
  bool learnt_ = false;
  bool learning_ = true;

  bool started_ = false;
  float soc_ = 0;
  float chargeMah_ = 0;  // counted since start: + discharged, - charged
  uint32_t restMs_ = 0;
  float lastVolts_ = 0, lastMa_ = 0;

  bool haveAnchor_ = false;  // the last resting point, for learning capacity
  float anchorSoc_ = 0, anchorMah_ = 0;

  TestState test_ = TestState::Idle;
  float testStartMah_ = 0, testStartSoc_ = 0, testCutoff_ = 3.0f;
};

// ── Bluetooth: the Vehicle Status packet ────────────────────────────────────

// What the phone app receives over Bluetooth (the GATT characteristic
// "Vehicle Status"), 16 bytes, little-endian. Unknown values are sent as
// all ones (0xFFFF, 0xFF) or -1. The Android app's parser mirrors this, so
// change both together, and bump kStatusVersion.
//
//   byte  0      version (1)
//   byte  1      flags: bit 0 fuel sensor answers, 1 tank calibrated,
//                2 battery connected, 3 current sensor answers,
//                4 SOH measured (not assumed), 5 fuel low, 6 battery low
//   bytes 2-3    fuel %          x 10   (uint16, 0 to 1000)
//   bytes 4-5    fuel litres     x 100  (uint16)
//   bytes 6-7    battery volts   x 1000 (uint16, millivolts)
//   bytes 8-9    current, mA, + while discharging (int16)
//   bytes 10-11  SOC %           x 10   (uint16)
//   byte  12     SOH %                  (uint8)
//   byte  13     cells in series        (uint8)
//   bytes 14-15  minutes left           (int16, -1 if not discharging)
struct VehicleStatus {
  bool fuelOk = false, fuelCalibrated = false, batteryPresent = false, currentOk = false;
  bool sohMeasured = false, fuelLow = false, batteryLow = false;
  float fuelPercent = -1;   // -1 unknown
  float fuelLitres = -1;
  float batteryVolts = 0;
  float milliamps = 0;
  float soc = -1;
  float soh = -1;
  int cells = 3;
  float minutesLeft = -1;
};

constexpr uint8_t kStatusVersion = 1;
constexpr int kStatusBytes = 16;

// Packs a status into out (kStatusBytes long)
void encodeVehicleStatus(const VehicleStatus &s, uint8_t *out);
