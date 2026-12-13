#pragma once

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
