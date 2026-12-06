#pragma once

// Starts the 3.5-inch ST7796 panel, its GT911 touch controller and LVGL.
// Pins come from include/board.h; the display library's settings come from
// the -D lines in platformio.ini.
bool displayBegin();

// Call often: lets LVGL redraw and read touches
void displayLoop();
