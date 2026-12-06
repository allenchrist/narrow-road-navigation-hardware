#include "ui.h"

#include <Arduino.h>
#include <Preferences.h>
#include <lvgl.h>
#include <math.h>
#include <string.h>
#include <time.h>

#include <algorithm>

#include "alert_text.h"
#include "board.h"
#include "config.h"

namespace {

// ── Layout ──────────────────────────────────────────────────────────────────
// 3.5-inch screen, landscape: 480 x 320
constexpr int kTopBarH = 36;
constexpr int kPanelW = 150;
constexpr int kMapW = LCD_WIDTH - kPanelW;
constexpr int kMapH = LCD_HEIGHT - kTopBarH;
constexpr int kCardMargin = 6;
constexpr int kCardW = kMapW - 2 * kCardMargin;
constexpr int kCardPad = 8;
constexpr int kCardIconSize = 48;
constexpr int kStatusGroupW = LCD_WIDTH - 12 - 150 - 6;  // top bar, minus padding and the title

// ── Colours ─────────────────────────────────────────────────────────────────
struct Palette {
  uint32_t background, surface, border, text, muted, mapBackground, mapGrid, road;
};

const Palette kDark = {0x0b0f14, 0x151b23, 0x2a3440, 0xe8edf2, 0x93a1b0, 0x0e141b, 0x18212b, 0x3a4552};
const Palette kLight = {0xf4f6f8, 0xffffff, 0xd5dbe1, 0x1b2430, 0x5b6878, 0xe9edf1, 0xdde3e8, 0xb9c2cc};

constexpr uint32_t kOwnColour = 0x3b82f6;
constexpr uint32_t kGhatColour = 0xa78bfa;
constexpr uint32_t kGhatZoneColour = 0x6d5bb8;  // the hairpin on the map
constexpr uint32_t kGreen = 0x43d17a;
constexpr uint32_t kAmber = 0xf2b84b;
constexpr uint32_t kRed = 0xff5c63;

const Palette *pal = &kDark;
bool lightMode = false;

lv_color_t col(uint32_t hex) { return lv_color_hex(hex); }

// LVGL's built-in fonts have no middle dot (·), but do have a bullet (•)
std::string screenText(std::string s) {
  const std::string dot = "\xC2\xB7", bullet = "\xE2\x80\xA2";
  for (size_t i = s.find(dot); i != std::string::npos; i = s.find(dot, i + bullet.size())) {
    s.replace(i, dot.size(), bullet);
  }
  return s;
}

uint32_t typeColour(const std::string &type) {
  if (type == "bus") return 0xe0b84a;
  if (type == "lorry") return 0xc0773a;
  if (type == "truck") return 0xc58b4a;
  if (type == "auto") return 0x4cc38a;
  if (type == "priority") return 0xff6b6b;
  return 0x9aa7b4;  // car
}

const char *typeInitial(const std::string &type) {
  if (type == "bus") return "B";
  if (type == "lorry") return "L";
  if (type == "truck") return "T";
  if (type == "auto") return "A";
  if (type == "priority") return "P";
  return "C";
}

// ── State shown on screen ───────────────────────────────────────────────────
Fleet fleet;
AlertView view;
bool haveFleet = false;
bool serverOnline = false;
std::string problem = "Starting";

bool localHeadingFresh = false;
float localHeading = 0;
bool flashOn = true;
uint32_t lastFlashMs = 0;
uint32_t lastClockMs = 0;

// ── Widgets ─────────────────────────────────────────────────────────────────
lv_obj_t *screen, *topBar, *titleLabel, *statusGroup, *serverLabel, *gpsLabel, *clockLabel;
lv_obj_t *mapObj, *overlay, *overlayLabel;
lv_obj_t *card, *cardIcon, *cardTitle, *cardDetail, *cardNote, *cardScene, *cardSteps;
lv_obj_t *stepLabels[3];
lv_obj_t *panel, *compassObj, *headingLabel, *roadLabel, *inRoadTitle, *inRoadLabel,
    *mountainBox, *mountainTitle, *mountainRoad, *mountainBend, *fuelLabel, *batteryLabel,
    *batteryDetail;
std::vector<lv_obj_t *> panelTitles;

// ── Drawing helpers ─────────────────────────────────────────────────────────
lv_coord_t clampCoord(double v) {
  return static_cast<lv_coord_t>(std::max(-3000.0, std::min(3000.0, v)));
}

void drawLine(lv_draw_ctx_t *ctx, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2,
              uint32_t colour, lv_coord_t width, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = col(colour);
  d.width = width;
  d.opa = opa;
  d.round_start = 1;
  d.round_end = 1;
  lv_point_t a = {x1, y1}, b = {x2, y2};
  lv_draw_line(ctx, &d, &a, &b);
}

void drawCircle(lv_draw_ctx_t *ctx, lv_coord_t cx, lv_coord_t cy, lv_coord_t r, uint32_t fill,
                uint32_t border = 0, lv_coord_t borderW = 0, lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.radius = LV_RADIUS_CIRCLE;
  d.bg_color = col(fill);
  d.bg_opa = opa;
  d.border_color = col(border);
  d.border_width = borderW;
  d.border_opa = borderW ? opa : LV_OPA_TRANSP;
  lv_area_t a = {static_cast<lv_coord_t>(cx - r), static_cast<lv_coord_t>(cy - r),
                 static_cast<lv_coord_t>(cx + r), static_cast<lv_coord_t>(cy + r)};
  lv_draw_rect(ctx, &d, &a);
}

void drawRect(lv_draw_ctx_t *ctx, lv_coord_t x1, lv_coord_t y1, lv_coord_t x2, lv_coord_t y2,
              uint32_t fill, lv_coord_t radius, uint32_t border = 0, lv_coord_t borderW = 0,
              lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.radius = radius;
  d.bg_color = col(fill);
  d.bg_opa = opa;
  d.border_color = col(border);
  d.border_width = borderW;
  d.border_opa = borderW ? LV_OPA_COVER : LV_OPA_TRANSP;
  lv_area_t a = {x1, y1, x2, y2};
  lv_draw_rect(ctx, &d, &a);
}

// Only convex shapes: triangles and the like
void drawPolygon(lv_draw_ctx_t *ctx, const lv_point_t *pts, uint16_t n, uint32_t fill,
                 lv_opa_t opa = LV_OPA_COVER) {
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.bg_color = col(fill);
  d.bg_opa = opa;
  lv_draw_polygon(ctx, &d, pts, n);
}

void drawText(lv_draw_ctx_t *ctx, lv_coord_t x, lv_coord_t y, lv_coord_t w, const char *text,
              uint32_t colour, const lv_font_t *font, lv_text_align_t align = LV_TEXT_ALIGN_CENTER) {
  lv_draw_label_dsc_t d;
  lv_draw_label_dsc_init(&d);
  d.color = col(colour);
  d.font = font;
  d.align = align;
  lv_area_t a = {x, y, static_cast<lv_coord_t>(x + w), static_cast<lv_coord_t>(y + font->line_height)};
  lv_draw_label(ctx, &d, &a, text, nullptr);
}

// An arrow pointing in compass direction `deg`, centred on (cx, cy)
void drawArrow(lv_draw_ctx_t *ctx, lv_coord_t cx, lv_coord_t cy, float deg, float size,
               uint32_t colour, lv_opa_t opa = LV_OPA_COVER) {
  float r = deg * static_cast<float>(M_PI) / 180.0f;
  float s = sinf(r), c = cosf(r);
  // Tip, back-right, notch, back-left; drawn as two convex triangles
  auto pt = [&](float fwd, float side) {
    lv_point_t p;
    p.x = clampCoord(cx + fwd * s + side * c);
    p.y = clampCoord(cy - fwd * c + side * s);
    return p;
  };
  lv_point_t tip = pt(size, 0), right = pt(-size * 0.7f, size * 0.7f),
             notch = pt(-size * 0.3f, 0), left = pt(-size * 0.7f, -size * 0.7f);
  lv_point_t a[3] = {tip, right, notch};
  lv_point_t b[3] = {tip, notch, left};
  drawPolygon(ctx, a, 3, colour, opa);
  drawPolygon(ctx, b, 3, colour, opa);
}

// ── The map ─────────────────────────────────────────────────────────────────
struct MapView {
  double lat0, lon0, mPerDegLon;
  float scale;
  lv_coord_t cx, cy;

  lv_point_t toScreen(double lat, double lon) const {
    double x = (lon - lon0) * mPerDegLon;
    double y = (lat - lat0) * 110540.0;
    lv_point_t p;
    p.x = clampCoord(cx + x * scale);
    p.y = clampCoord(cy - y * scale);
    return p;
  }
};

void drawPath(lv_draw_ctx_t *ctx, const MapView &mv, const Path &path, bool closed,
              uint32_t colour, lv_coord_t width, lv_opa_t opa = LV_OPA_COVER) {
  if (path.size() < 2) return;
  lv_draw_line_dsc_t d;
  lv_draw_line_dsc_init(&d);
  d.color = col(colour);
  d.width = width;
  d.opa = opa;
  d.round_start = 1;
  d.round_end = 1;
  size_t n = path.size();
  for (size_t i = 0; i + 1 < n + (closed ? 1 : 0); i++) {
    lv_point_t a = mv.toScreen(path[i].lat, path[i].lon);
    lv_point_t b = mv.toScreen(path[(i + 1) % n].lat, path[(i + 1) % n].lon);
    lv_draw_line(ctx, &d, &a, &b);
  }
}

void drawBadge(lv_draw_ctx_t *ctx, lv_coord_t x, lv_coord_t y, int number, uint32_t colour) {
  drawCircle(ctx, x, y, 10, colour, 0xffffff, 2);
  char text[8];
  snprintf(text, sizeof(text), "%d", number);
  drawText(ctx, x - 10, y - 7, 20, text, 0xffffff, &lv_font_montserrat_12);
}

void drawVehicle(lv_draw_ctx_t *ctx, lv_coord_t x, lv_coord_t y, const Vehicle &v, bool own) {
  uint32_t colour = own ? kOwnColour : typeColour(v.vehicleType);
  lv_opa_t opa = v.active ? LV_OPA_COVER : LV_OPA_40;
  float size = own ? 15 : 12;
  if (!own && v.inSameRoad) drawCircle(ctx, x, y, 17, colour, colour, 2, LV_OPA_20);
  drawArrow(ctx, x, y, travelDirection(v), size, colour, opa);
  if (!own) {
    drawText(ctx, x + 11, y + 5, 16, typeInitial(v.vehicleType), pal->text, &lv_font_montserrat_12,
             LV_TEXT_ALIGN_LEFT);
  }
}

void drawMap(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t area;
  lv_obj_get_coords(mapObj, &area);

  if (!haveFleet || !fleet.own.hasPosition) return;

  const OwnVehicle &own = fleet.own;
  const std::string &kind = own.alert.kind;
  // Close in at narrow roads; wider on ghat roads, so the next hairpin and
  // the waiting point stay on screen
  bool close = !own.currentRoads.empty() || own.hasEntranceRoad || isInsideRoadAlert(kind) ||
               kind.rfind("ENTRY_", 0) == 0;
  bool ghat = own.mountain.active || kind.rfind("BEND_", 0) == 0;

  MapView mv;
  mv.lat0 = own.lat;
  mv.lon0 = own.lon;
  mv.mPerDegLon = 111320.0 * cos(own.lat * M_PI / 180.0);
  mv.scale = close ? MAP_SCALE_CLOSE : ghat ? MAP_SCALE_GHAT : MAP_SCALE_NORMAL;
  mv.cx = area.x1 + kMapW / 2;
  // Lower when a card covers the top, so the road around the car stays visible
  mv.cy = area.y1 + (view.show ? kMapH * 3 / 4 : kMapH / 2);

  // A light grid every 50 m, to show movement
  float gridStep = 50.0f * mv.scale;
  if (gridStep >= 40) {
    double offX = fmod((own.lon * mv.mPerDegLon) * mv.scale, gridStep);
    double offY = fmod((own.lat * 110540.0) * mv.scale, gridStep);
    for (float x = mv.cx - offX - gridStep * 8; x < area.x2; x += gridStep) {
      if (x > area.x1) drawLine(ctx, x, area.y1, x, area.y2, pal->mapGrid, 1);
    }
    for (float y = mv.cy + offY - gridStep * 8; y < area.y2; y += gridStep) {
      if (y > area.y1) drawLine(ctx, area.x1, y, area.x2, y, pal->mapGrid, 1);
    }
  }

  // At an entrance: the road ahead, coloured by whether it's free
  if (own.hasEntranceRoad) {
    uint32_t c = roadStatusColour(own.entranceStatus);
    drawPath(ctx, mv, own.entranceRoad, true, c, 5);
    lv_point_t p = mv.toScreen(own.entrancePoint.lat, own.entrancePoint.lon);
    drawCircle(ctx, p.x, p.y, 8, 0xffffff, c, 3);
  }

  // Inside a narrow road: its outline in the alert's colour
  uint32_t outline = view.show ? toneColour(view.tone) : kAmber;
  for (const Path &road : own.currentRoads) drawPath(ctx, mv, road, true, outline, 4);

  // Mountain Mode: the next hairpin, and where to wait
  if (own.mountain.active && own.mountain.hasNextBend) {
    drawPath(ctx, mv, own.mountain.nextBendZone, false, kGhatZoneColour, 10);
  }
  if (own.alert.hasWaitPoint) {
    lv_point_t p = mv.toScreen(own.alert.waitPoint.lat, own.alert.waitPoint.lon);
    drawCircle(ctx, p.x, p.y, 9, kRed, 0xffffff, 3);
    drawText(ctx, p.x - 50, p.y + 11, 100, "Wait here", kRed, &lv_font_montserrat_12);
  }

  // Other vehicles, with their places in the queue
  for (const Vehicle &v : fleet.others) {
    if (!v.hasPosition) continue;
    lv_point_t p = mv.toScreen(v.lat, v.lon);
    drawVehicle(ctx, p.x, p.y, v, false);
    if (v.queuePosition) drawBadge(ctx, p.x + 14, p.y - 16, v.queuePosition, 0x56606c);
  }

  drawVehicle(ctx, mv.cx, mv.cy, own, true);
  if (own.alert.queuePosition) drawBadge(ctx, mv.cx + 16, mv.cy - 18, own.alert.queuePosition, kOwnColour);

  // North, and a scale bar
  drawText(ctx, area.x1 + 6, area.y2 - 40, 24, "N", pal->muted, &lv_font_montserrat_12);
  drawArrow(ctx, area.x1 + 18, area.y2 - 50, 0, 6, pal->muted);
  float barM = close ? 10 : ghat ? 25 : 50;
  lv_coord_t barPx = barM * mv.scale;
  drawLine(ctx, area.x1 + 38, area.y2 - 14, area.x1 + 38 + barPx, area.y2 - 14, pal->muted, 3);
  char barText[16];
  snprintf(barText, sizeof(barText), "%.0f m", barM);
  drawText(ctx, area.x1 + 38, area.y2 - 32, barPx, barText, pal->muted, &lv_font_montserrat_12);
}

// ── The alert card's icon and road picture ──────────────────────────────────
void drawCardIcon(lv_event_t *e) {
  if (!view.show) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(cardIcon, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
  uint32_t c = toneColour(view.tone);
  // The shapes below are laid out for a 64 px icon; k() scales them to fit
  const float kScale = static_cast<float>(kCardIconSize) / 64.0f;
  auto k = [&](float v) { return static_cast<lv_coord_t>(lroundf(v * kScale)); };
  auto pt = [&](float dx, float dy) {
    lv_point_t p = {static_cast<lv_coord_t>(cx + k(dx)), static_cast<lv_coord_t>(cy + k(dy))};
    return p;
  };

  switch (view.icon) {
    case AlertIcon::Yield: {
      lv_point_t outer[3] = {pt(-28, -22), pt(28, -22), pt(0, 26)};
      lv_point_t inner[3] = {pt(-16, -15), pt(16, -15), pt(0, 12)};
      drawPolygon(ctx, outer, 3, c);
      drawPolygon(ctx, inner, 3, 0xffffff);
      break;
    }
    case AlertIcon::ArrowUp:
      drawArrow(ctx, cx, cy, 0, 26 * kScale, c);
      break;
    case AlertIcon::Check:
      drawLine(ctx, cx + k(-20), cy, cx + k(-6), cy + k(16), c, k(8));
      drawLine(ctx, cx + k(-6), cy + k(16), cx + k(22), cy + k(-16), c, k(8));
      break;
    case AlertIcon::Car:
      drawRect(ctx, cx + k(-26), cy + k(-10), cx + k(26), cy + k(12), c, k(6));
      drawRect(ctx, cx + k(-15), cy + k(-22), cx + k(15), cy + k(-6), c, k(6));
      drawCircle(ctx, cx + k(-14), cy + k(14), k(6), pal->surface, c, k(3));
      drawCircle(ctx, cx + k(14), cy + k(14), k(6), pal->surface, c, k(3));
      break;
    case AlertIcon::Road:
      drawLine(ctx, cx + k(-10), cy + k(-24), cx + k(-22), cy + k(24), c, k(5));
      drawLine(ctx, cx + k(10), cy + k(-24), cx + k(22), cy + k(24), c, k(5));
      drawLine(ctx, cx, cy + k(-18), cx, cy + k(-8), c, k(4));
      drawLine(ctx, cx, cy + k(4), cx, cy + k(16), c, k(4));
      break;
    case AlertIcon::Warning: {
      lv_point_t tri[3] = {pt(0, -26), pt(28, 22), pt(-28, 22)};
      drawPolygon(ctx, tri, 3, c);
      drawText(ctx, cx - 8, cy - 8, 16, "!", 0x000000, &lv_font_montserrat_20);
      break;
    }
  }
}

void drawSceneVehicle(lv_draw_ctx_t *ctx, lv_coord_t x, lv_coord_t y, bool facingRight,
                      uint32_t colour, bool highlight) {
  if (highlight) drawRect(ctx, x - 26, y - 13, x + 26, y + 13, colour, 7, colour, 0, LV_OPA_30);
  drawRect(ctx, x - 20, y - 8, x + 20, y + 8, colour, 4);
  lv_coord_t nose = facingRight ? x + 15 : x - 15;
  drawRect(ctx, nose - 3, y - 6, nose + 3, y + 6, 0xffffff, 2, 0, 0, LV_OPA_60);
}

void drawScene(lv_event_t *e) {
  if (!view.show || !view.scene.show) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(cardScene, &a);
  const AlertScene &s = view.scene;
  uint32_t tone = toneColour(view.tone);
  lv_coord_t w = a.x2 - a.x1, mid = a.y1 + 15;

  // The road: starts after the other vehicle when it's still outside
  lv_coord_t roadStart = s.outside ? a.x1 + 84 : a.x1;
  drawRect(ctx, roadStart, mid - 13, a.x2, mid + 13, pal->road, 5);

  lv_coord_t otherX = a.x1 + 44, ownX = a.x2 - 44;
  std::string otherType = fleet.own.alert.otherVehicleType;
  drawSceneVehicle(ctx, otherX, mid, true, typeColour(otherType), s.goes < 0);
  drawSceneVehicle(ctx, ownX, mid, false, kOwnColour, s.goes > 0);
  if (fleet.own.alert.otherCount > 1) {
    char more[8];
    snprintf(more, sizeof(more), "+%d", fleet.own.alert.otherCount - 1);
    drawText(ctx, otherX + 22, mid - 26, 30, more, pal->text, &lv_font_montserrat_12);
  }

  // Chevrons showing who moves
  if (s.goes != 0) {
    for (int i = 0; i < 3; i++) {
      lv_coord_t x = a.x1 + w / 2 - 30 + i * 30;
      int dir = s.goes < 0 ? 1 : -1;  // the other vehicle goes: move right
      drawLine(ctx, x - 6 * dir, mid - 8, x + 5 * dir, mid, tone, 3);
      drawLine(ctx, x + 5 * dir, mid, x - 6 * dir, mid + 8, tone, 3);
    }
  }
  if (s.stopLine) drawLine(ctx, ownX - 32, mid - 15, ownX - 32, mid + 15, kRed, 4);

  std::string otherName = vehicleLabel(otherType);
  if (otherType == "priority") otherName = "Priority";
  if (otherName.empty()) otherName = "Vehicle";
  std::string otherText = screenText(otherName + " · " + s.otherLabel);
  std::string ownText = screenText("You · " + s.ownLabel);
  drawText(ctx, a.x1, mid + 17, 150, otherText.c_str(), pal->text, &lv_font_montserrat_12,
           LV_TEXT_ALIGN_LEFT);
  drawText(ctx, a.x2 - 150, mid + 17, 150, ownText.c_str(), pal->text, &lv_font_montserrat_12,
           LV_TEXT_ALIGN_RIGHT);
}

// ── The side panel's compass ────────────────────────────────────────────────
const char *compassName(float deg) {
  static const char *names[] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  int i = static_cast<int>(floorf(fmodf(deg + 22.5f + 360.0f, 360.0f) / 45.0f)) % 8;
  return names[i];
}

// The panel's heading: straight from the main unit when it's on the hotspot,
// otherwise the server's direction for this car
bool panelHeading(float &deg) {
  if (localHeadingFresh) {
    deg = localHeading;
    return true;
  }
  if (haveFleet && fleet.own.active && fleet.own.hasPosition) {
    deg = travelDirection(fleet.own);
    return true;
  }
  return false;
}

void drawCompass(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(compassObj, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
  drawCircle(ctx, cx, cy, 23, pal->surface, pal->border, 2);
  drawText(ctx, cx - 10, cy - 22, 20, "N", pal->muted, &lv_font_montserrat_12);
  float d;
  if (panelHeading(d)) drawArrow(ctx, cx, cy, d, 14, kOwnColour);
}

// ── Building widgets ────────────────────────────────────────────────────────
lv_obj_t *plainBox(lv_obj_t *parent) {
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, const char *text = "") {
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, 0);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t *panelTitle(const char *text) {
  lv_obj_t *t = label(panel, &lv_font_montserrat_12, text);
  panelTitles.push_back(t);
  return t;
}

void applyTheme() {
  pal = lightMode ? &kLight : &kDark;
  lv_obj_set_style_bg_color(screen, col(pal->background), 0);
  lv_obj_set_style_bg_color(topBar, col(pal->surface), 0);
  lv_obj_set_style_border_color(topBar, col(pal->border), 0);
  lv_obj_set_style_bg_color(mapObj, col(pal->mapBackground), 0);
  lv_obj_set_style_bg_color(panel, col(pal->surface), 0);
  lv_obj_set_style_border_color(panel, col(pal->border), 0);
  lv_obj_set_style_bg_color(card, col(pal->surface), 0);
  lv_obj_set_style_bg_color(overlay, col(pal->surface), 0);
  lv_obj_set_style_text_color(screen, col(pal->text), 0);
  for (lv_obj_t *t : panelTitles) lv_obj_set_style_text_color(t, col(pal->muted), 0);
  lv_obj_set_style_text_color(cardNote, col(pal->muted), 0);
  lv_obj_invalidate(screen);
}

void setStatusLabel(lv_obj_t *l, const char *text, uint32_t colour) {
  lv_label_set_text(l, text);
  lv_obj_set_style_text_color(l, col(colour), 0);
}

void refreshPanel() {
  const OwnVehicle &own = fleet.own;
  bool live = haveFleet && own.active && own.hasPosition;

  float d;
  if (panelHeading(d)) {
    lv_label_set_text_fmt(headingLabel, "%s %d°", compassName(d), static_cast<int>(lroundf(d)) % 360);
  } else {
    lv_label_set_text(headingLabel, "--");
  }

  bool inside = isInsideRoadAlert(own.alert.kind);
  if (!live) {
    lv_label_set_text(roadLabel, "--");
  } else if (inside) {
    lv_label_set_text(roadLabel, hasRoadName(own.alert.roadName) ? own.alert.roadName.c_str()
                                                                 : "Narrow road");
  } else {
    lv_label_set_text(roadLabel, own.mountain.active ? "Ghat road" : "Regular road");
  }

  // Vehicles in the same narrow road, nearest first
  std::vector<std::pair<double, std::string>> inRoad;
  if (live && inside) {
    for (const Vehicle &v : fleet.others) {
      if (!v.active || !v.inSameRoad || !v.hasPosition) continue;
      double dx = (v.lon - own.lon) * 111320.0 * cos(own.lat * M_PI / 180.0);
      double dy = (v.lat - own.lat) * 110540.0;
      double dist = sqrt(dx * dx + dy * dy);
      std::string label = vehicleLabel(v.vehicleType);
      if (label.empty()) label = "Vehicle";
      char line[64];
      snprintf(line, sizeof(line), "%s \xE2\x80\xA2 %s \xE2\x80\xA2 %.0f m", label.c_str(),
               isMoving(v) ? "moving" : "stopped", dist);
      inRoad.push_back({dist, line});
    }
  }
  std::sort(inRoad.begin(), inRoad.end());
  if (inside) {
    lv_obj_clear_flag(inRoadTitle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(inRoadLabel, LV_OBJ_FLAG_HIDDEN);
    std::string text = inRoad.empty() ? "No other vehicles" : "";
    for (size_t i = 0; i < inRoad.size() && i < 3; i++) {
      text += (i ? "\n" : "") + inRoad[i].second;
    }
    lv_label_set_text(inRoadLabel, screenText(text).c_str());
  } else {
    lv_obj_add_flag(inRoadTitle, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(inRoadLabel, LV_OBJ_FLAG_HIDDEN);
  }

  // Mountain Mode: "Hairpin 5 of 18 in 90 m"
  const MountainInfo &m = own.mountain;
  if (live && m.active) {
    lv_obj_clear_flag(mountainBox, LV_OBJ_FLAG_HIDDEN);
    // "MOUNTAIN MODE · UPHILL" doesn't fit the narrow panel on one line
    std::string title = m.heading == "UP" ? "UPHILL" : m.heading == "DOWN" ? "DOWNHILL" : "MOUNTAIN MODE";
    lv_label_set_text(mountainTitle, screenText(title).c_str());
    lv_label_set_text(mountainRoad, m.roadName.c_str());
    if (m.inBend) {
      lv_label_set_text_fmt(mountainBend, "In hairpin %d of %d", m.inBend, m.bendCount);
    } else if (m.hasNextBend) {
      lv_label_set_text_fmt(mountainBend, "Hairpin %d of %d in %d m", m.nextBendNumber, m.bendCount,
                            m.nextBendDistanceM);
    } else {
      lv_label_set_text_fmt(mountainBend, "%d hairpins", m.bendCount);
    }
  } else {
    lv_obj_add_flag(mountainBox, LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_invalidate(compassObj);
}

void refreshCard() {
  if (!view.show) {
    lv_obj_add_flag(card, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(card, LV_OBJ_FLAG_HIDDEN);
  uint32_t tone = toneColour(view.tone);
  lv_obj_set_style_border_color(card, col(tone), 0);
  lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(cardTitle, col(tone), 0);
  lv_label_set_text(cardTitle, screenText(view.title).c_str());
  lv_label_set_text(cardDetail, screenText(view.detail).c_str());
  lv_label_set_text(cardNote, screenText(view.note).c_str());
  if (view.note.empty()) lv_obj_add_flag(cardNote, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_clear_flag(cardNote, LV_OBJ_FLAG_HIDDEN);

  if (view.scene.show) lv_obj_clear_flag(cardScene, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(cardScene, LV_OBJ_FLAG_HIDDEN);

  if (view.step >= 0) {
    lv_obj_clear_flag(cardSteps, LV_OBJ_FLAG_HIDDEN);
    static const char *names[] = {"Stop", "Let it pass", "Continue"};
    for (int i = 0; i < 3; i++) {
      bool done = i < view.step, current = i == view.step;
      if (done) lv_label_set_text_fmt(stepLabels[i], LV_SYMBOL_OK " %s", names[i]);
      else lv_label_set_text_fmt(stepLabels[i], "%d  %s", i + 1, names[i]);
      lv_obj_set_style_bg_opa(stepLabels[i], current ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_bg_color(stepLabels[i], col(tone), 0);
      lv_obj_set_style_text_color(stepLabels[i], col(current ? 0x000000 : (done ? tone : pal->muted)), 0);
    }
  } else {
    lv_obj_add_flag(cardSteps, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_invalidate(cardIcon);
  lv_obj_invalidate(cardScene);
}

void refreshStatus() {
  setStatusLabel(serverLabel, serverOnline ? LV_SYMBOL_WIFI " Online" : LV_SYMBOL_REFRESH " Connecting",
                 serverOnline ? kGreen : kAmber);

  const OwnVehicle &own = fleet.own;
  if (!haveFleet || !own.active) setStatusLabel(gpsLabel, LV_SYMBOL_GPS " No GPS", pal->muted);
  else if (own.weakSignal) setStatusLabel(gpsLabel, LV_SYMBOL_GPS " Weak", kAmber);
  else setStatusLabel(gpsLabel, LV_SYMBOL_GPS " Live", kGreen);

  // Why there's no car on the map
  std::string reason = problem;
  if (reason.empty() && haveFleet && !own.active) {
    reason = "No position from the main unit yet.\nIt needs a GPS fix: a clear view of the sky helps.";
  }
  if (reason.empty()) {
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_label_set_text(overlayLabel, reason.c_str());
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  }
}

}  // namespace

void uiBegin() {
  lightMode = false;  // dark theme only

  screen = lv_scr_act();
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);

  // Top bar: the title on the left, then a row that sizes itself to what it
  // shows: server, GPS, clock, light/dark button
  topBar = plainBox(screen);
  lv_obj_set_size(topBar, LCD_WIDTH, kTopBarH);
  lv_obj_set_style_bg_opa(topBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(topBar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(topBar, 1, 0);
  lv_obj_set_style_pad_hor(topBar, 6, 0);
  lv_obj_set_flex_flow(topBar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(topBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  // "Narrow Road · name"; a long account name is cut off with "..."
  titleLabel = label(topBar, &lv_font_montserrat_14, screenText("Narrow Road · " ACCOUNT_USERNAME).c_str());
  lv_obj_set_size(titleLabel, 150, 18);  // one line: "..." needs a fixed height
  lv_label_set_long_mode(titleLabel, LV_LABEL_LONG_DOT);

  statusGroup = plainBox(topBar);
  lv_obj_set_size(statusGroup, kStatusGroupW, kTopBarH - 2);
  lv_obj_set_flex_flow(statusGroup, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(statusGroup, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(statusGroup, 10, 0);

  serverLabel = label(statusGroup, &lv_font_montserrat_12);
  gpsLabel = label(statusGroup, &lv_font_montserrat_12);
  clockLabel = label(statusGroup, &lv_font_montserrat_16, "--:--");

  // Map
  mapObj = plainBox(screen);
  lv_obj_set_pos(mapObj, 0, kTopBarH);
  lv_obj_set_size(mapObj, kMapW, kMapH);
  lv_obj_set_style_bg_opa(mapObj, LV_OPA_COVER, 0);
  lv_obj_add_event_cb(mapObj, drawMap, LV_EVENT_DRAW_MAIN, nullptr);

  // Message over the map when there's no car to show
  overlay = plainBox(mapObj);
  lv_obj_set_size(overlay, kMapW - 40, LV_SIZE_CONTENT);
  lv_obj_center(overlay);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_90, 0);
  lv_obj_set_style_radius(overlay, 10, 0);
  lv_obj_set_style_pad_all(overlay, 12, 0);
  overlayLabel = label(overlay, &lv_font_montserrat_16);
  lv_obj_set_width(overlayLabel, LV_PCT(100));
  lv_label_set_long_mode(overlayLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(overlayLabel, LV_TEXT_ALIGN_CENTER, 0);

  // Alert card
  card = plainBox(screen);
  lv_obj_set_pos(card, kCardMargin, kTopBarH + kCardMargin);
  lv_obj_set_size(card, kCardW, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_border_width(card, 3, 0);
  lv_obj_set_style_pad_all(card, kCardPad, 0);
  lv_obj_set_style_pad_row(card, 4, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

  lv_obj_t *head = plainBox(card);
  lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(head, 8, 0);
  cardIcon = plainBox(head);
  lv_obj_set_size(cardIcon, kCardIconSize, kCardIconSize);
  lv_obj_add_event_cb(cardIcon, drawCardIcon, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_t *texts = plainBox(head);
  // Card width, minus its padding (both sides), its 3 px border, the icon and the gap
  lv_obj_set_size(texts, kCardW - 2 * kCardPad - 6 - kCardIconSize - 8, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(texts, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(texts, 1, 0);
  cardTitle = label(texts, &lv_font_montserrat_20);
  cardDetail = label(texts, &lv_font_montserrat_14);
  cardNote = label(texts, &lv_font_montserrat_12);
  for (lv_obj_t *l : {cardTitle, cardDetail, cardNote}) {
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  }

  cardScene = plainBox(card);
  lv_obj_set_size(cardScene, LV_PCT(100), 48);
  lv_obj_add_event_cb(cardScene, drawScene, LV_EVENT_DRAW_MAIN, nullptr);

  cardSteps = plainBox(card);
  lv_obj_set_size(cardSteps, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(cardSteps, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(cardSteps, 6, 0);
  for (int i = 0; i < 3; i++) {
    stepLabels[i] = label(cardSteps, &lv_font_montserrat_14);
    lv_obj_set_style_pad_hor(stepLabels[i], 8, 0);
    lv_obj_set_style_pad_ver(stepLabels[i], 3, 0);
    lv_obj_set_style_radius(stepLabels[i], 10, 0);
  }

  // Side panel. It scrolls with a finger when its contents are taller than
  // the screen (inside a narrow road on a ghat road, for instance); what
  // matters most is at the top, and fuel and battery are last.
  panel = plainBox(screen);
  lv_obj_add_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(panel, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_pos(panel, kMapW, kTopBarH);
  lv_obj_set_size(panel, kPanelW, kMapH);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_LEFT, 0);
  lv_obj_set_style_border_width(panel, 1, 0);
  lv_obj_set_style_pad_all(panel, 8, 0);
  lv_obj_set_style_pad_row(panel, 3, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);

  panelTitle("HEADING");
  lv_obj_t *headingRow = plainBox(panel);
  lv_obj_set_size(headingRow, LV_PCT(100), 48);
  compassObj = plainBox(headingRow);
  lv_obj_set_size(compassObj, 48, 48);
  lv_obj_add_event_cb(compassObj, drawCompass, LV_EVENT_DRAW_MAIN, nullptr);
  headingLabel = label(headingRow, &lv_font_montserrat_16, "--");
  lv_obj_align(headingLabel, LV_ALIGN_RIGHT_MID, 0, 0);

  panelTitle("ROAD");
  roadLabel = label(panel, &lv_font_montserrat_14, "--");
  lv_obj_set_width(roadLabel, LV_PCT(100));
  lv_label_set_long_mode(roadLabel, LV_LABEL_LONG_WRAP);

  inRoadTitle = panelTitle("IN THIS ROAD");
  inRoadLabel = label(panel, &lv_font_montserrat_12);
  lv_obj_set_width(inRoadLabel, LV_PCT(100));

  mountainBox = plainBox(panel);
  lv_obj_set_size(mountainBox, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(mountainBox, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(mountainBox, 1, 0);
  lv_obj_set_style_pad_top(mountainBox, 3, 0);
  mountainTitle = label(mountainBox, &lv_font_montserrat_12, "MOUNTAIN MODE");
  lv_obj_set_width(mountainTitle, LV_PCT(100));
  lv_label_set_long_mode(mountainTitle, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_color(mountainTitle, col(kGhatColour), 0);
  mountainRoad = label(mountainBox, &lv_font_montserrat_12);
  lv_obj_set_width(mountainRoad, LV_PCT(100));
  lv_label_set_long_mode(mountainRoad, LV_LABEL_LONG_WRAP);
  mountainBend = label(mountainBox, &lv_font_montserrat_14);
  lv_obj_set_width(mountainBend, LV_PCT(100));
  lv_label_set_long_mode(mountainBend, LV_LABEL_LONG_WRAP);

  panelTitle("FUEL \xE2\x80\xA2 BATTERY");
  fuelLabel = label(panel, &lv_font_montserrat_14);
  batteryLabel = label(panel, &lv_font_montserrat_14);
  batteryDetail = label(panel, &lv_font_montserrat_12);
  for (lv_obj_t *l : {fuelLabel, batteryLabel, batteryDetail}) {
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
  }

  applyTheme();
  refreshPanel();
  uiShowFuel(false, false, false, -1, -1, false);
  uiShowBattery(false, false, 0, 0, -1, -1, false);
  refreshCard();
  refreshStatus();
}

void uiShowFleet(const Fleet &f) {
  fleet = f;
  haveFleet = f.hasOwn;
  view = (haveFleet && fleet.own.active) ? describeAlert(fleet.own.alert, fleet.own) : AlertView();
  refreshCard();
  refreshPanel();
  refreshStatus();
  lv_obj_invalidate(mapObj);
}

void uiShowStatus(bool online, const std::string &p) {
  if (online == serverOnline && p == problem) return;
  serverOnline = online;
  problem = p;
  if (!online) {
    haveFleet = false;
    view = AlertView();
    refreshCard();
    refreshPanel();
    lv_obj_invalidate(mapObj);
  }
  refreshStatus();
}

void uiShowLocalHeading(bool fresh, float heading) {
  bool changed = fresh != localHeadingFresh || (fresh && fabsf(heading - localHeading) >= 1.0f);
  if (!changed) return;
  localHeadingFresh = fresh;
  localHeading = heading;
  refreshPanel();
}

namespace {

// Only touch a label when its text or colour actually changes
void setLabel(lv_obj_t *l, const char *text, uint32_t colour) {
  if (strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);
  lv_obj_set_style_text_color(l, col(colour), 0);
}

}  // namespace

void uiShowFuel(bool fresh, bool ok, bool calibrated, float percent, float litres, bool low) {
  char text[48];
  uint32_t colour = pal->text;
  if (!fresh) {
    snprintf(text, sizeof(text), "Fuel: no reading");
    colour = pal->muted;
  } else if (!ok) {
    snprintf(text, sizeof(text), "Fuel: sensor not reading");
    colour = kAmber;
  } else if (!calibrated || percent < 0) {
    snprintf(text, sizeof(text), "Fuel: set empty and full");
    colour = pal->muted;
  } else if (litres >= 0) {
    snprintf(text, sizeof(text), "Fuel %.0f%% \xE2\x80\xA2 %.1f L%s", percent, litres, low ? " \xE2\x80\xA2 LOW" : "");
    colour = low ? kRed : kGreen;
  } else {
    snprintf(text, sizeof(text), "Fuel %.0f%%%s", percent, low ? " \xE2\x80\xA2 LOW" : "");
    colour = low ? kRed : kGreen;
  }
  setLabel(fuelLabel, text, colour);
}

void uiShowBattery(bool fresh, bool ok, float volts, float amps, float percent,
                   float minutesLeft, bool low) {
  char text[48], detail[64];
  uint32_t colour = pal->text;
  detail[0] = '\0';
  if (!fresh) {
    snprintf(text, sizeof(text), "Battery: no reading");
    colour = pal->muted;
  } else if (!ok) {
    snprintf(text, sizeof(text), "Battery: not connected");
    colour = kAmber;
  } else {
    snprintf(text, sizeof(text), "Battery %.0f%%%s", percent, low ? " \xE2\x80\xA2 LOW" : "");
    colour = low ? kRed : (percent < 40 ? kAmber : kGreen);
    if (minutesLeft >= 0) {
      int m = static_cast<int>(lroundf(minutesLeft));
      snprintf(detail, sizeof(detail), "%.1f V \xE2\x80\xA2 %.2f A \xE2\x80\xA2 %dh %02dm left", volts,
               amps, m / 60, m % 60);
    } else {
      snprintf(detail, sizeof(detail), "%.1f V \xE2\x80\xA2 %.2f A", volts, amps);
    }
  }
  setLabel(batteryLabel, text, colour);
  setLabel(batteryDetail, detail, pal->muted);
  if (detail[0]) {
    lv_obj_clear_flag(batteryDetail, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(batteryDetail, LV_OBJ_FLAG_HIDDEN);
  }
}

void uiTick() {
  uint32_t now = millis();

  // Danger alerts flash, as there's no sound
  if (view.show && view.tone == Tone::Stop && now - lastFlashMs >= ALERT_FLASH_MS) {
    lastFlashMs = now;
    flashOn = !flashOn;
    lv_obj_set_style_border_opa(card, flashOn ? LV_OPA_COVER : LV_OPA_20, 0);
  }

  if (now - lastClockMs >= 1000) {
    lastClockMs = now;
    struct tm t;
    if (getLocalTime(&t, 0)) lv_label_set_text_fmt(clockLabel, "%02d:%02d", t.tm_hour, t.tm_min);
  }
}
