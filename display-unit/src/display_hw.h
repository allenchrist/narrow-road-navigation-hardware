#pragma once

#include <stdint.h>

// Starts the 3.5-inch ST7796 panel, its touch controller and LVGL.
// Pins come from include/board.h; the display library's settings come from
// the -D lines in platformio.ini.
//
// Resistive touch (the usual E32R35T board) is calibrated on the screen the
// first time, and the calibration is saved. To calibrate again: hold a finger
// on the screen while it starts, or type touchcal in the serial monitor.
bool displayBegin();

// Call often: lets LVGL redraw and read touches
void displayLoop();

// Forgets the saved touch calibration, so the next start asks for a new one
void displayForgetTouchCalibration();

// Prints how hard the screen is being pressed, every 0.1 s for `ms`, so the
// touch sensitivity can be set to suit the panel (serial command touchz)
void displayShowTouchPressure(uint32_t ms);

// Sets how hard a new press must be (lower = more sensitive) and saves it, so
// it's used from then on (serial command touchsens). 0 goes back to the default.
void displaySetTouchSensitivity(int pressure);
