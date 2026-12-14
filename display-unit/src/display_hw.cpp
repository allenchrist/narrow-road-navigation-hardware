#include "display_hw.h"

#include <Arduino.h>
#include <Preferences.h>

#include <algorithm>
#include <TFT_eSPI.h>
#include <lvgl.h>

#include "board.h"

#if TOUCH_GT911
#include <TAMC_GT911.h>
#include <Wire.h>
#endif

namespace {

// The display is driven by TFT_eSPI (its settings are the -D lines in
// platformio.ini).
TFT_eSPI tft;

#if TOUCH_GT911
// Capacitive version of the board: GT911 on its own I2C pins
TAMC_GT911 touch(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, LCD_WIDTH, LCD_HEIGHT);
#else
// Resistive version (E32R35T): the XPT2046 shares the display's SPI bus and
// has its own chip select (TOUCH_CS in platformio.ini). TFT_eSPI reads it.
// Resistive touch needs calibrating once: the four corners' raw readings are
// saved in the ESP32's flash and used from then on.
Preferences touchPrefs;
uint16_t touchCal[5] = {0, 0, 0, 0, 0};
bool touchReady = false;
// How hard a press must be to start, and to stay pressed: from board.h, or
// the value saved with the touchsens command
int pressStart = TOUCH_PRESSURE;
int pressHold = TOUCH_PRESSURE_HOLD;
#endif

lv_disp_draw_buf_t drawBuffer;
lv_disp_drv_t displayDriver;
lv_indev_drv_t touchDriver;

// LVGL draws into this strip, then it's sent to the panel. The board has no
// PSRAM, so the strip is kept small: 480 x 20 pixels is 19 KB. It's static,
// so it can't fail to allocate while Wi-Fi is also using memory.
constexpr int kBufferLines = 20;
lv_color_t strip[LCD_WIDTH * kBufferLines];

void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *pixels) {
  uint32_t w = area->x2 - area->x1 + 1;
  uint32_t h = area->y2 - area->y1 + 1;
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  // true: swap the bytes of each pixel, as LVGL's RGB565 needs for this panel
  tft.pushColors(reinterpret_cast<uint16_t *>(&pixels->full), w * h, true);
  tft.endWrite();
  lv_disp_flush_ready(driver);
}

#if !TOUCH_GT911
// One steady reading from the resistive panel: several quick samples, only
// those pressed firmly enough, and the middle one of them. A resistive panel
// gives noisy readings, especially as a finger lands or lifts, so single
// samples would make the point jump around. pressure: the least that counts.
bool sampleTouch(uint16_t &x, uint16_t &y, int pressure) {
  constexpr int kSamples = 7;
  uint16_t xs[kSamples], ys[kSamples];
  int n = 0;
  for (int i = 0; i < kSamples; i++) {
    if (tft.getTouchRawZ() < pressure) continue;
    uint16_t rx, ry;
    tft.getTouchRaw(&rx, &ry);
    if (tft.getTouchRawZ() < pressure) continue;  // lifted while reading: don't trust it
    xs[n] = rx;
    ys[n] = ry;
    n++;
  }
  // 3 good samples of 7 are enough for a light touch; the middle one of them
  // still throws away a stray reading
  if (n < 3) return false;
  std::sort(xs, xs + n);
  std::sort(ys, ys + n);
  int rx = xs[n / 2], ry = ys[n / 2];

  // Raw reading to screen position, from the saved calibration (the same sums
  // as TFT_eSPI's, but signed and clamped to the screen). A press near an edge
  // can be just outside the calibrated corners; TFT_eSPI's unsigned sums turn
  // that into a huge number and the touch is lost. Clamped, it still lands on
  // the button at the edge.
  int x0 = touchCal[0] ? touchCal[0] : 1, xr = touchCal[1] ? touchCal[1] : 1;
  int y0 = touchCal[2] ? touchCal[2] : 1, yr = touchCal[3] ? touchCal[3] : 1;
  bool rotate = touchCal[4] & 0x01, invertX = touchCal[4] & 0x02, invertY = touchCal[4] & 0x04;
  int sx, sy;
  if (!rotate) {
    sx = (rx - x0) * LCD_WIDTH / xr;
    sy = (ry - y0) * LCD_HEIGHT / yr;
  } else {
    sx = (ry - x0) * LCD_WIDTH / xr;
    sy = (rx - y0) * LCD_HEIGHT / yr;
  }
  if (invertX) sx = LCD_WIDTH - sx;
  if (invertY) sy = LCD_HEIGHT - sy;
  x = static_cast<uint16_t>(std::min(std::max(sx, 0), LCD_WIDTH - 1));
  y = static_cast<uint16_t>(std::min(std::max(sy, 0), LCD_HEIGHT - 1));
  return true;
}
#endif

void readTouch(lv_indev_drv_t *, lv_indev_data_t *data) {
  data->state = LV_INDEV_STATE_REL;
#if TOUCH_GT911
  touch.read();
  if (touch.isTouched && touch.touches > 0) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = touch.points[0].x;
    data->point.y = touch.points[0].y;
  }
#else
  // Pressed after 2 good readings in a row (30 ms), released after 3 empty
  // ones (45 ms), so a brief flicker neither starts nor ends a press. Once
  // pressed, a lighter touch keeps it pressed. The point is smoothed, and a
  // sudden jump while pressed is ignored as noise.
  static int pressedCount = 0, releasedCount = 0;
  static bool down = false;
  static float fx = 0, fy = 0;
  if (!touchReady) return;
  uint16_t x, y;
  if (sampleTouch(x, y, down ? pressHold : pressStart)) {
    releasedCount = 0;
    if (!down) {
      if (++pressedCount >= 2) {
        down = true;
        fx = x;
        fy = y;
        Serial.printf("[Touch] pressed at %u, %u\n", x, y);  // where the screen thinks you touched
      }
    } else if (fabsf(x - fx) < 60 && fabsf(y - fy) < 60) {
      fx = 0.5f * fx + 0.5f * x;
      fy = 0.5f * fy + 0.5f * y;
    }
  } else {
    pressedCount = 0;
    if (down && ++releasedCount >= 3) down = false;
  }
  if (down) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = static_cast<lv_coord_t>(fx);
    data->point.y = static_cast<lv_coord_t>(fy);
  } else {
    data->point.x = static_cast<lv_coord_t>(fx);  // LVGL wants the last point on release too
    data->point.y = static_cast<lv_coord_t>(fy);
  }
#endif
}

#if !TOUCH_GT911
// Four arrows, one in each corner: touch each with a fingertip or pen.
// TFT_eSPI works out the calibration from them.
void runTouchCalibration() {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("Touch calibration", LCD_WIDTH / 2, LCD_HEIGHT / 2 - 20, 2);
  tft.drawString("Touch the tip of each arrow, in turn", LCD_WIDTH / 2, LCD_HEIGHT / 2 + 10, 2);
  tft.calibrateTouch(touchCal, TFT_YELLOW, TFT_BLACK, 18);
  touchPrefs.putBytes("cal", touchCal, sizeof(touchCal));
  Serial.printf("[Touch] Calibrated and saved: %u, %u, %u, %u, %u\n", touchCal[0], touchCal[1],
                touchCal[2], touchCal[3], touchCal[4]);
  tft.fillScreen(TFT_BLACK);
  tft.drawString("Saved", LCD_WIDTH / 2, LCD_HEIGHT / 2, 2);
  delay(600);
  tft.fillScreen(TFT_BLACK);
}

// A finger held on the screen while it starts asks for a new calibration
bool heldAtStart() {
  uint32_t start = millis();
  while (millis() - start < 1500) {
    if (tft.getTouchRawZ() < TOUCH_PRESSURE) return false;
    delay(50);
  }
  return true;
}

void touchBegin() {
  touchPrefs.begin("touch", false);
  bool saved = touchPrefs.getBytesLength("cal") == sizeof(touchCal) &&
               touchPrefs.getBytes("cal", touchCal, sizeof(touchCal)) == sizeof(touchCal);
#if TOUCH_CALIBRATE
  saved = false;  // asked for in platformio.ini
#endif
  if (saved && heldAtStart()) {
    Serial.println("[Touch] Finger held at start: calibrating again");
    saved = false;
  }
  if (!saved) runTouchCalibration();
  tft.setTouch(touchCal);

  // A sensitivity saved with the touchsens command
  int savedPressure = touchPrefs.getInt("press", 0);
  if (savedPressure > 0) {
    pressStart = savedPressure;
    pressHold = savedPressure * 6 / 10;
  }
  Serial.printf("[Touch] A press counts from %d (stays pressed down to %d)\n", pressStart, pressHold);
  touchReady = true;
  Serial.printf("[Touch] XPT2046 ready (calibration %u, %u, %u, %u, %u)\n", touchCal[0], touchCal[1],
                touchCal[2], touchCal[3], touchCal[4]);
}
#endif

}  // namespace

bool displayBegin() {
  tft.init();
  tft.setRotation(LCD_ROTATION);
  if (tft.width() != LCD_WIDTH || tft.height() != LCD_HEIGHT) {
    Serial.printf("[Display] The picture is %d x %d, not %d x %d; check board.h and the TFT_ lines in platformio.ini\n",
                  tft.width(), tft.height(), LCD_WIDTH, LCD_HEIGHT);
    return false;
  }
  tft.fillScreen(TFT_BLACK);

  pinMode(LCD_BACKLIGHT, OUTPUT);
  digitalWrite(LCD_BACKLIGHT, HIGH);

#if TOUCH_GT911
  touch.begin();
  touch.setRotation(TOUCH_ROTATION);
  Serial.println("[Touch] GT911 started");
#else
  touchBegin();
#endif

  lv_init();
  lv_disp_draw_buf_init(&drawBuffer, strip, nullptr, LCD_WIDTH * kBufferLines);

  lv_disp_drv_init(&displayDriver);
  displayDriver.hor_res = LCD_WIDTH;
  displayDriver.ver_res = LCD_HEIGHT;
  displayDriver.flush_cb = flush;
  displayDriver.draw_buf = &drawBuffer;
  lv_disp_drv_register(&displayDriver);

  lv_indev_drv_init(&touchDriver);
  touchDriver.type = LV_INDEV_TYPE_POINTER;
  touchDriver.read_cb = readTouch;
  // A finger wobbles a little on a resistive panel: don't take that for a drag
  touchDriver.scroll_limit = 25;
  lv_indev_t *touchInput = lv_indev_drv_register(&touchDriver);
  // Read the touch more often than LVGL's default, so taps feel immediate
  lv_timer_set_period(touchInput->driver->read_timer, TOUCH_READ_MS);

  Serial.println("[Display] Ready");
  return true;
}

void displayLoop() { lv_timer_handler(); }

void displayShowTouchPressure(uint32_t ms) {
#if !TOUCH_GT911
  Serial.printf("[Touch] Press the screen: a press counts from %d. Showing pressure for %u s...\n",
                pressStart, ms / 1000);
  uint32_t start = millis();
  int strongest = 0;
  while (millis() - start < ms) {
    int z = 0;
    for (int i = 0; i < 10; i++) {
      z = std::max(z, static_cast<int>(tft.getTouchRawZ()));
      delay(10);
    }
    strongest = std::max(strongest, z);
    if (z > 20) Serial.printf("  pressure %4d %s\n", z, z >= pressStart ? "(counts)" : "(too light)");
  }
  Serial.printf("[Touch] Strongest %d. A light tap that shows (too light)? Set a number a little\n"
                "        below it, for example: touchsens %d\n",
                strongest, std::max(100, strongest * 7 / 10));
#else
  (void)ms;
  Serial.println("[Touch] Only for the resistive (XPT2046) screen");
#endif
}

void displaySetTouchSensitivity(int pressure) {
#if !TOUCH_GT911
  Preferences p;
  p.begin("touch", false);
  if (pressure <= 0) {
    p.remove("press");
    pressStart = TOUCH_PRESSURE;
    pressHold = TOUCH_PRESSURE_HOLD;
  } else {
    pressure = std::min(std::max(pressure, 80), 1500);  // too low and noise counts as touches
    p.putInt("press", pressure);
    pressStart = pressure;
    pressHold = pressure * 6 / 10;
  }
  p.end();
  Serial.printf("[Touch] Saved: a press counts from %d (stays pressed down to %d)\n", pressStart, pressHold);
#else
  (void)pressure;
#endif
}

void displayForgetTouchCalibration() {
#if !TOUCH_GT911
  Preferences p;
  p.begin("touch", false);
  p.remove("cal");
  p.end();
#endif
}
