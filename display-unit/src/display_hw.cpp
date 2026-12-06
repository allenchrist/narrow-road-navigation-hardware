#include "display_hw.h"

#include <Arduino.h>
#include <TAMC_GT911.h>
#include <TFT_eSPI.h>
#include <Wire.h>
#include <lvgl.h>

#include "board.h"

namespace {

// The display is driven by TFT_eSPI (its settings are the -D lines in
// platformio.ini). The touch panel is a GT911 on its own I2C pins.
TFT_eSPI tft;
TAMC_GT911 touch(TOUCH_SDA, TOUCH_SCL, TOUCH_INT, TOUCH_RST, LCD_WIDTH, LCD_HEIGHT);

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

void readTouch(lv_indev_drv_t *, lv_indev_data_t *data) {
  data->state = LV_INDEV_STATE_REL; return;
  touch.read();
  if (touch.isTouched && touch.touches > 0) {
    data->state = LV_INDEV_STATE_PR;
    data->point.x = touch.points[0].x;
    data->point.y = touch.points[0].y;
  } else {
    data->state = LV_INDEV_STATE_REL;
  }
}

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

//  touch.begin();
//  touch.setRotation(TOUCH_ROTATION);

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
  lv_indev_drv_register(&touchDriver);

  Serial.println("[Display] Ready");
  return true;
}

void displayLoop() { lv_timer_handler(); }
