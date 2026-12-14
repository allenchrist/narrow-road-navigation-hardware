#pragma once

// Pins for the 3.5-inch 320x480 ESP32 touch screen board: "ESP32-32E" with an
// ST7796 display driver and an XPT2046 resistive touch controller
// (Elecrow CrowPanel 3.5" / LCDwiki E32R35T / sold as "Electrobot").
//
// The display and the touch controller share one SPI bus (SCK, MOSI, MISO)
// and have a chip select each. The display's reset is tied to the ESP32's
// reset line, so there's no reset pin to drive.
//
// A different board? Copy its pins from the seller's demo code into here.
// Only this file (and the matching -D lines in platformio.ini) changes.

// The panel is 320 wide and 480 tall as it comes. The screen is used
// sideways, so the program sees 480 wide and 320 tall.
#define LCD_WIDTH 480
#define LCD_HEIGHT 320

// TFT_eSPI rotation for the sideways picture: 1 or 3. If the picture comes
// out upside down, change one to the other, then calibrate the touch again.
#define LCD_ROTATION 1

// ── Display (ST7796, SPI) ───────────────────────────────────────────────────
#define LCD_BACKLIGHT 27  // high = on
#define LCD_SPI_MISO 12
#define LCD_SPI_MOSI 13
#define LCD_SPI_SCLK 14
#define LCD_CS 15
#define LCD_DC 2

// ── Touch ──────────────────────────────────────────────────────────────────
// This board (E32R35T) has RESISTIVE touch: an XPT2046 on the display's SPI
// bus, chip select GPIO 33 (TOUCH_CS in platformio.ini), interrupt GPIO 36.
// It's calibrated on the screen the first time and the result is saved.
// How hard a press must be to count (TFT_eSPI's units): lower = lighter touch.
// A new press must reach TOUCH_PRESSURE; once pressed, it stays pressed down
// to TOUCH_PRESSURE_HOLD, so a finger easing off a little doesn't let go.
// These are the defaults: type touchz in the serial monitor to see how hard
// your presses are, and touchsens <number> to change it without rebuilding.
#define TOUCH_PRESSURE 250
#define TOUCH_PRESSURE_HOLD 150
// How often the touch is read, in ms (LVGL's default is 30)
#define TOUCH_READ_MS 15

// The CAPACITIVE version of the board uses a GT911 instead. Only for that
// board: set TOUCH_GT911 to 1 here and remove -DTOUCH_CS=33 from platformio.ini.
#define TOUCH_GT911 0
#define TOUCH_SDA 33
#define TOUCH_SCL 32
#define TOUCH_INT -1  // not used: the touch is polled
#define TOUCH_RST 25
// How the GT911's axes are turned to match LCD_ROTATION
#define TOUCH_ROTATION ROTATION_LEFT
