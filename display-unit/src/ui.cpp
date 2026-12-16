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
// Narrow Road page: a top bar, then the map across the whole width, with the
// panel, the alert card and the speed floating over it
constexpr int kTopBarH = 40;
constexpr int kMapW = LCD_WIDTH;
constexpr int kMapH = LCD_HEIGHT - kTopBarH;
constexpr int kGap = 8;                             // between the floating boxes and the edges
constexpr int kPanelW = 148;
constexpr int kCardX = kGap + kPanelW + 10;          // the card starts right of the panel
constexpr int kCardW = LCD_WIDTH - kCardX - kGap;
constexpr int kCardPad = 8;
constexpr int kCardIconSize = 48;
constexpr int kSpeedBoxH = 68;
// The part of the map not covered by the panel: the car is drawn in its middle
constexpr int kFreeMapCx = (kCardX + LCD_WIDTH) / 2;

// Cluster page: the speed dial in the middle, fuel and battery either side,
// and the gear buttons along the bottom
constexpr int kDialCx = LCD_WIDTH / 2, kDialCy = 148;
constexpr int kDialR = 100;       // outer edge of the blue ring
constexpr int kDialRing = 12;     // its width
constexpr int kDialDiscR = 86;    // the dark disc inside
constexpr int kDialTickOut = 82, kDialTickIn = 75, kDialNumberR = 62;
constexpr int kSideR = 48, kSideRing = 9;
constexpr int kFuelCx = 72, kBatteryCx = LCD_WIDTH - 72, kSideCy = 140;

// Turn-by-turn banner from the Drive Pulse app, across the top of the Cluster
// page (over the clock and status), down to the top of the speed dial
constexpr int kNavX = 6, kNavY = 3, kNavW = LCD_WIDTH - 12, kNavH = 44;
constexpr int kNavIconSize = 40;
constexpr uint32_t kNavFill = 0x0e5a3f, kNavEdge = 0x22a774, kNavInk = 0xffffff, kNavSoft = 0xbfe6d6;

// Gear buttons: D N R, big enough to hit while driving
constexpr int kGearX = 60, kGearY = 262, kGearW = 360, kGearH = 50, kGearGap = 12;
constexpr int kGearBtnW = (kGearW - 2 * kGearGap) / 3;
// Like the battery gauge, each button takes touches from a much bigger area
// than it shows: the whole bottom strip of the screen, split into three where
// the buttons meet. Resistive touch is least accurate near the edges, so a
// press a little below, beside or between the buttons still counts.
constexpr int kGearZoneY = 248;  // just below the gauges' labels
// The R button on the Narrow Road page, bottom right, clear of the speed,
// and the bigger area around it that takes touches
constexpr int kNarrowRW = 64, kNarrowRH = 56;
constexpr int kNarrowRZoneW = 110, kNarrowRZoneH = 96;

// Rear view page: the car and its zone arcs on the left, the distance on the right
constexpr int kRearTop = 40, kRearH = 210;
constexpr int kRearSceneX = 8, kRearSceneW = 220;
constexpr int kRearInfoX = 236, kRearInfoW = LCD_WIDTH - kRearInfoX - 8;

// Battery page: the SOC ring on the left, tiles on the right
constexpr int kBatPageCx = 118, kBatPageCy = 182, kBatPageR = 84, kBatPageRing = 12;
constexpr int kTileX = 246, kTileY = 60, kTileW = 108, kTileH = 62, kTileGap = 10;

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
constexpr uint32_t kSky = 0x38bdf8;     // rear view: caution
constexpr uint32_t kOrange = 0xf97316;  // rear view: danger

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
bool localSpeedFresh = false;
float localSpeedMps = 0;

// Which page shows: the Narrow Road page from when it's needed until
// NARROW_PAGE_HOLD_MS after it stops being needed
bool narrowPage = false;
bool narrowEverWanted = false;
uint32_t lastNarrowWantedMs = 0;
bool flashOn = true;
uint32_t lastFlashMs = 0;
uint32_t lastClockMs = 0;

// ── Widgets ─────────────────────────────────────────────────────────────────
lv_obj_t *screen, *topBar, *logoObj, *titleLabel, *statusGroup, *serverLabel, *gpsLabel, *serverDot,
    *gpsDot, *clockLabel;
lv_obj_t *mapObj, *overlay, *overlayLabel;
lv_obj_t *card, *cardIcon, *cardTitle, *cardDetail, *cardNote, *cardScene, *cardSteps;
lv_obj_t *stepLabels[3];
lv_obj_t *panel, *compassObj, *headingLabel, *roadRow, *roadIcon, *roadLabel, *inRoadBox, *inRoadCount,
    *inRoadLabel, *mountainBox, *mountainTitle, *mountainRoad, *mountainBend, *speedBox, *speedValue;
uint32_t cardInk = 0x1b1404;  // text and icons on the coloured alert card
std::vector<lv_obj_t *> panelTitles;

// The Cluster page, which covers the whole screen when it shows
struct Gauge {
  lv_obj_t *arc, *value, *unit, *title, *detail, *extra;
};
lv_obj_t *cluster, *clusterClock, *clusterServer, *clusterGps, *dialObj, *dialArc, *dialValue,
    *dialUnit, *batteryHotspot;
Gauge fuelGauge, batteryGauge;

// The Battery page, over the Cluster page when its gauge is tapped
struct Tile {
  lv_obj_t *box, *title, *value;
};
enum { kTileSoh, kTileDod, kTileVolts, kTileAmps, kTilePower, kTileTime, kTileCount };
lv_obj_t *batteryPage, *batPageArc, *batPageValue, *batPageUnit, *batPageState, *batPageNote,
    *batPageLive;
Tile tiles[kTileCount];

// The gear the driver has touched: D at start-up
enum Gear { kDrive, kNeutral, kReverse, kGearCount };
Gear gear = kDrive;
lv_obj_t *navBanner, *navIcon, *navDist, *navText, *navLeft;
struct NavState {
  bool shown = false;
  std::string turn, text;
  int dist = -2, left = -2, minutes = -2;
} nav;

lv_obj_t *gearRow, *gearBtns[kGearCount], *gearKeys[kGearCount], *gearNames[kGearCount],
    *narrowReverseBtn, *narrowReverseZone;

// The Rear view page, while R is selected
lv_obj_t *rearPage, *rearClock, *rearSensor, *rearScene, *rearValue, *rearUnit, *rearChip, *rearChipText,
    *rearAdvice;
struct RearState {
  bool fresh = false;
  float cm = -1;
} rear;

// Shows or hides the Rear view page, the gear buttons and the Narrow Road
// page's R button to suit the page that's showing (below)
void refreshOverlays();

// The latest battery reading, kept for the Battery page
struct BatteryState {
  bool fresh = false, ok = false, low = false, sohMeasured = false, currentOk = true;
  float volts = 0, amps = 0, percent = -1, minutesLeft = -1, soh = -1, capacityMah = -1;
  int cells = 0;
} bat;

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
bool panelHeading(float &deg);  // below, with the panel's compass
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

// A small car seen from above, nose pointing to compass direction `deg`
void drawCar(lv_draw_ctx_t *ctx, lv_coord_t cx, lv_coord_t cy, float deg) {
  float r = deg * static_cast<float>(M_PI) / 180.0f;
  float s = sinf(r), c = cosf(r);
  // fwd: towards the nose; side: to the right
  auto pt = [&](float fwd, float side) {
    lv_point_t p;
    p.x = clampCoord(cx + fwd * s + side * c);
    p.y = clampCoord(cy - fwd * c + side * s);
    return p;
  };
  auto quad = [&](float f1, float f2, float s1, float s2, uint32_t colour) {
    lv_point_t q[4] = {pt(f1, s1), pt(f1, s2), pt(f2, s2), pt(f2, s1)};
    drawPolygon(ctx, q, 4, colour);
  };
  drawCircle(ctx, cx, cy, 24, kOwnColour, kOwnColour, 0, LV_OPA_20);  // a soft halo
  // Body with cut corners, so it reads as rounded at this size
  lv_point_t body[8] = {pt(17, -6), pt(17, 6), pt(13, 9), pt(-13, 9),
                        pt(-17, 6), pt(-17, -6), pt(-13, -9), pt(13, -9)};
  drawPolygon(ctx, body, 8, 0xe8edf2);
  quad(9, 2, -6.5f, 6.5f, 0x1b2430);     // windscreen
  quad(-6, -11, -6.5f, 6.5f, 0x1b2430);  // rear window
  quad(17, 14, -7, -3, kAmber);          // headlights
  quad(17, 14, 3, 7, kAmber);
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
  // In the middle of the map that the panel and the card don't cover
  mv.cx = area.x1 + kFreeMapCx;
  lv_coord_t freeTop = view.show ? lv_obj_get_y2(card) + 1 : area.y1;
  mv.cy = (freeTop + area.y2) / 2;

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
    drawPath(ctx, mv, own.entranceRoad, true, c, 12, LV_OPA_20);  // glow
    drawPath(ctx, mv, own.entranceRoad, true, c, 3);
    lv_point_t p = mv.toScreen(own.entrancePoint.lat, own.entrancePoint.lon);
    drawCircle(ctx, p.x, p.y, 8, 0xffffff, c, 3);
  }

  // Inside a narrow road: its outline in the alert's colour, glowing: a wide
  // see-through line under a thin solid one
  uint32_t outline = view.show ? toneColour(view.tone) : kAmber;
  for (const Path &road : own.currentRoads) {
    drawPath(ctx, mv, road, true, outline, 14, LV_OPA_20);
    drawPath(ctx, mv, road, true, outline, 3);
  }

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

  float ownDeg;
  if (!panelHeading(ownDeg)) ownDeg = travelDirection(own);
  drawCar(ctx, mv.cx, mv.cy, ownDeg);
  if (own.alert.queuePosition) drawBadge(ctx, mv.cx + 20, mv.cy - 22, own.alert.queuePosition, kOwnColour);

  // North and a scale bar, bottom right (the speed is bottom left), just
  // left of the R button
  lv_coord_t right = area.x2 - kNarrowRW - kGap;
  drawArrow(ctx, right - 18, area.y2 - 40, 0, 6, pal->muted);
  drawText(ctx, right - 30, area.y2 - 30, 24, "N", pal->muted, &lv_font_montserrat_12);
  float barM = close ? 10 : ghat ? 25 : 50;
  lv_coord_t barPx = barM * mv.scale;
  lv_coord_t barX2 = right - 40;
  drawLine(ctx, barX2 - barPx, area.y2 - 14, barX2, area.y2 - 14, pal->muted, 3);
  char barText[16];
  snprintf(barText, sizeof(barText), "%.0f m", barM);
  drawText(ctx, barX2 - barPx, area.y2 - 32, barPx, barText, pal->muted, &lv_font_montserrat_12);
}

// ── The alert card's icon and road picture ──────────────────────────────────
void drawCardIcon(lv_event_t *e) {
  if (!view.show) return;
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(cardIcon, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
  uint32_t c = cardInk;
  uint32_t tile = lv_color_to32(lv_color_darken(col(toneColour(view.tone)), LV_OPA_20)) & 0xffffff;
  drawRect(ctx, a.x1, a.y1, a.x2, a.y2, tile, 10);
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
      drawPolygon(ctx, inner, 3, tile);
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
      drawCircle(ctx, cx + k(-14), cy + k(14), k(6), tile, c, k(3));
      drawCircle(ctx, cx + k(14), cy + k(14), k(6), tile, c, k(3));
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
      drawText(ctx, cx - 8, cy - 8, 16, "!", tile, &lv_font_montserrat_20);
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
  uint32_t tone = cardInk;  // drawn on the card's colour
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
    drawText(ctx, otherX + 22, mid - 26, 30, more, cardInk, &lv_font_montserrat_12);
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
  if (s.stopLine) drawLine(ctx, ownX - 32, mid - 15, ownX - 32, mid + 15, cardInk, 4);

  std::string otherName = vehicleLabel(otherType);
  if (otherType == "priority") otherName = "Priority";
  if (otherName.empty()) otherName = "Vehicle";
  std::string otherText = screenText(otherName + " · " + s.otherLabel);
  std::string ownText = screenText("You · " + s.ownLabel);
  drawText(ctx, a.x1, mid + 17, 150, otherText.c_str(), cardInk, &lv_font_montserrat_12,
           LV_TEXT_ALIGN_LEFT);
  drawText(ctx, a.x2 - 150, mid + 17, 150, ownText.c_str(), cardInk, &lv_font_montserrat_12,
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
  drawCircle(ctx, cx, cy, 13, pal->surface, pal->border, 1);
  float d;
  if (panelHeading(d)) drawArrow(ctx, cx, cy, d, 8, 0x38bdf8);
}

// Two road edges and a dashed centre line, in `colour`, filling the object
void drawRoadSymbol(lv_draw_ctx_t *ctx, const lv_area_t &a, uint32_t colour, bool dashes) {
  lv_coord_t w = a.x2 - a.x1, h = a.y2 - a.y1;
  lv_point_t left[4] = {{static_cast<lv_coord_t>(a.x1 + w * 0.30f), a.y1},
                        {static_cast<lv_coord_t>(a.x1 + w * 0.42f), a.y1},
                        {static_cast<lv_coord_t>(a.x1 + w * 0.38f), a.y2},
                        {static_cast<lv_coord_t>(a.x1 + w * 0.17f), a.y2}};
  lv_point_t right[4] = {{static_cast<lv_coord_t>(a.x1 + w * 0.58f), a.y1},
                         {static_cast<lv_coord_t>(a.x1 + w * 0.70f), a.y1},
                         {static_cast<lv_coord_t>(a.x1 + w * 0.83f), a.y2},
                         {static_cast<lv_coord_t>(a.x1 + w * 0.62f), a.y2}};
  drawPolygon(ctx, left, 4, colour);
  drawPolygon(ctx, right, 4, colour);
  if (dashes) {
    lv_coord_t mx = a.x1 + w / 2;
    for (int i = 0; i < 3; i++) {
      lv_coord_t y = a.y1 + h * (0.08f + i * 0.34f);
      drawLine(ctx, mx, y, mx, y + h * 0.16f, colour, 2);
    }
  }
}

void drawLogo(lv_event_t *e) {
  lv_area_t a;
  lv_obj_get_coords(logoObj, &a);
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  drawRect(ctx, a.x1, a.y1, a.x2, a.y2, kAmber, 8);
  lv_area_t in = {static_cast<lv_coord_t>(a.x1 + 5), static_cast<lv_coord_t>(a.y1 + 5),
                  static_cast<lv_coord_t>(a.x2 - 5), static_cast<lv_coord_t>(a.y2 - 5)};
  drawRoadSymbol(ctx, in, 0x1b1404, true);
}

bool insideNarrowRoad() { return haveFleet && fleet.own.active && isInsideRoadAlert(fleet.own.alert.kind); }

void drawRoadIcon(lv_event_t *e) {
  lv_area_t a;
  lv_obj_get_coords(roadIcon, &a);
  a.x1 += 4;
  a.x2 -= 4;
  drawRoadSymbol(lv_event_get_draw_ctx(e), a, insideNarrowRoad() ? kAmber : pal->muted, false);
}

// ── The Cluster page's speed dial ───────────────────────────────────────────
// Compass-style angle on the dial for a speed: 0 at the bottom left, the top
// speed at the bottom right, 270 degrees in all
float dialAngle(float kmh) { return 225.0f + kmh / CLUSTER_MAX_KMH * 270.0f; }

void drawDial(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(dialObj, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
  drawCircle(ctx, cx, cy, kDialDiscR, pal->surface);

  // A tick and a number every 20 km/h, a small tick every 10
  for (int kmh = 0; kmh <= CLUSTER_MAX_KMH; kmh += 10) {
    float r = dialAngle(kmh) * static_cast<float>(M_PI) / 180.0f;
    float s = sinf(r), c = cosf(r);
    bool major = kmh % 20 == 0;
    float in = major ? kDialTickIn : kDialTickIn + 4;
    drawLine(ctx, cx + in * s, cy - in * c, cx + kDialTickOut * s, cy - kDialTickOut * c, pal->muted,
             major ? 2 : 1);
    if (major) {
      char text[8];
      snprintf(text, sizeof(text), "%d", kmh);
      lv_coord_t x = cx + kDialNumberR * s, y = cy - kDialNumberR * c;
      drawText(ctx, x - 16, y - 7, 32, text, pal->muted, &lv_font_montserrat_12);
    }
  }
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

void applyTheme() {
  pal = lightMode ? &kLight : &kDark;
  lv_obj_set_style_bg_color(screen, col(pal->background), 0);
  lv_obj_set_style_bg_color(topBar, col(pal->surface), 0);
  lv_obj_set_style_border_color(topBar, col(pal->border), 0);
  lv_obj_set_style_bg_color(mapObj, col(pal->mapBackground), 0);
  lv_obj_set_style_bg_color(panel, col(pal->surface), 0);
  lv_obj_set_style_border_color(panel, col(pal->border), 0);
  lv_obj_set_style_bg_color(overlay, col(pal->surface), 0);
  lv_obj_set_style_text_color(screen, col(pal->text), 0);
  for (lv_obj_t *t : panelTitles) lv_obj_set_style_text_color(t, col(pal->muted), 0);
  lv_obj_invalidate(screen);
}

void setStatusLabel(lv_obj_t *l, const char *text, uint32_t colour) {
  lv_label_set_text(l, text);
  lv_obj_set_style_text_color(l, col(colour), 0);
}

// Only touch a label when its text or colour actually changes: these are
// updated every loop, and each change redraws part of the screen
void setLabel(lv_obj_t *l, const char *text, uint32_t colour) {
  if (strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);
  if (lv_obj_get_style_text_color(l, 0).full != col(colour).full) {
    lv_obj_set_style_text_color(l, col(colour), 0);
  }
}

void setArc(lv_obj_t *arc, int value, uint32_t colour) {
  lv_arc_set_value(arc, value);  // only redraws when the value changes
  if (lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR).full != col(colour).full) {
    lv_obj_set_style_arc_color(arc, col(colour), LV_PART_INDICATOR);
  }
}

// A label of a fixed width, centred on cx, its top at y
lv_obj_t *centredLabel(lv_obj_t *parent, const lv_font_t *font, lv_coord_t cx, lv_coord_t y,
                       lv_coord_t w, const char *text = "") {
  lv_obj_t *l = label(parent, font, text);
  lv_obj_set_width(l, w);
  lv_obj_set_pos(l, cx - w / 2, y);
  lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
  return l;
}

// A 270-degree ring open at the bottom, like a car's gauges
lv_obj_t *ringArc(lv_obj_t *parent, lv_coord_t cx, lv_coord_t cy, lv_coord_t r, lv_coord_t width,
                  int max, uint32_t colour) {
  lv_obj_t *a = lv_arc_create(parent);
  lv_obj_remove_style_all(a);
  lv_obj_clear_flag(a, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(a, 2 * r, 2 * r);
  lv_obj_set_pos(a, cx - r, cy - r);
  lv_arc_set_rotation(a, 135);
  lv_arc_set_bg_angles(a, 0, 270);
  lv_arc_set_range(a, 0, max);
  lv_arc_set_value(a, 0);
  for (lv_part_t part : {LV_PART_MAIN, LV_PART_INDICATOR}) {
    lv_obj_set_style_arc_width(a, width, part);
    lv_obj_set_style_arc_rounded(a, true, part);
    lv_obj_set_style_arc_opa(a, LV_OPA_COVER, part);
  }
  lv_obj_set_style_arc_color(a, col(pal->border), LV_PART_MAIN);
  lv_obj_set_style_arc_color(a, col(colour), LV_PART_INDICATOR);
  return a;
}

Gauge sideGauge(lv_coord_t cx, const char *title, const char *unit) {
  Gauge g;
  g.arc = ringArc(cluster, cx, kSideCy, kSideR, kSideRing, 100, kGreen);
  g.value = centredLabel(cluster, &lv_font_montserrat_28, cx, kSideCy - 22, 2 * kSideR - 20, "--");
  g.unit = centredLabel(cluster, &lv_font_montserrat_12, cx, kSideCy + 10, 70, unit);
  g.title = centredLabel(cluster, &lv_font_montserrat_12, cx, kSideCy + kSideR + 6, 120, title);
  g.detail = centredLabel(cluster, &lv_font_montserrat_14, cx, kSideCy + kSideR + 22, 136);
  g.extra = centredLabel(cluster, &lv_font_montserrat_12, cx, kSideCy + kSideR + 42, 136);
  lv_obj_set_style_text_color(g.unit, col(pal->muted), 0);
  lv_obj_set_style_text_color(g.title, col(pal->muted), 0);
  lv_obj_set_style_text_letter_space(g.title, 1, 0);
  return g;
}

// ── Speed ───────────────────────────────────────────────────────────────────
// Straight from the main unit when it's on the hotspot, otherwise the
// server's speed for this car
bool currentKmh(float &kmh) {
  if (localSpeedFresh) {
    kmh = localSpeedMps * 3.6f;
  } else if (haveFleet && fleet.own.active && fleet.own.hasSpeed) {
    kmh = fleet.own.speed * 3.6f;
  } else {
    return false;
  }
  if (kmh < 2) kmh = 0;  // GPS wanders a little while standing still
  return true;
}

void refreshSpeed() {
  float kmh;
  char text[8] = "--";
  int dial = 0;
  if (currentKmh(kmh)) {
    snprintf(text, sizeof(text), "%d", static_cast<int>(lroundf(kmh)));
    dial = std::min(static_cast<int>(lroundf(kmh)), CLUSTER_MAX_KMH);
  }
  setLabel(dialValue, text, pal->text);
  setArc(dialArc, dial, kOwnColour);
  setLabel(speedValue, text, pal->text);
}

// ── Which page shows ────────────────────────────────────────────────────────
// At a narrow road's entrance, inside one, or with any alert to show: so a
// warning such as a hairpin's is never hidden behind the Cluster page
bool narrowPageWanted() {
  if (!haveFleet || !fleet.own.active) return false;
  const OwnVehicle &own = fleet.own;
  return view.show || !own.currentRoads.empty() || own.hasEntranceRoad ||
         isInsideRoadAlert(own.alert.kind);
}

void updatePage() {
  uint32_t now = millis();
  if (narrowPageWanted()) {
    narrowEverWanted = true;
    lastNarrowWantedMs = now;
  }
  bool want = narrowEverWanted && now - lastNarrowWantedMs < NARROW_PAGE_HOLD_MS;
  if (want != narrowPage) {
    narrowPage = want;
    if (narrowPage) {
      lv_obj_add_flag(cluster, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(cluster, LV_OBJ_FLAG_HIDDEN);
    }
  }
  refreshOverlays();
}

// ── Turn-by-turn banner ─────────────────────────────────────────────────────
// The turn's direction, in compass degrees from straight ahead
float navTurnDegrees(const std::string &t) {
  if (t == "slight_left") return -45;
  if (t == "left") return -90;
  if (t == "sharp_left") return -135;
  if (t == "slight_right") return 45;
  if (t == "right") return 90;
  if (t == "sharp_right") return 135;
  return 0;
}

// A stem from the bottom, bent the way to go, with an arrow head; a ring for
// a roundabout, a U for a U-turn, a target for arriving
void drawNavIcon(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(navIcon, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, cy = (a.y1 + a.y2) / 2;
  const std::string &t = nav.turn;
  const lv_coord_t w = 5;

  if (t == "arrive") {
    drawCircle(ctx, cx, cy, 14, kNavFill, kNavInk, 4);
    drawCircle(ctx, cx, cy, 5, kNavInk);
  } else if (t == "roundabout") {
    drawCircle(ctx, cx, cy - 4, 9, kNavFill, kNavInk, 4);
    drawLine(ctx, cx, a.y2 - 2, cx, cy + 6, kNavInk, w);
    drawLine(ctx, cx + 6, cy - 11, cx + 13, cy - 16, kNavInk, w);
    drawArrow(ctx, cx + 13, cy - 16, 45, 7, kNavInk);
  } else if (t == "uturn") {
    drawLine(ctx, cx + 8, a.y2 - 2, cx + 8, cy - 6, kNavInk, w);
    drawLine(ctx, cx + 8, cy - 6, cx, cy - 14, kNavInk, w);
    drawLine(ctx, cx, cy - 14, cx - 8, cy - 6, kNavInk, w);
    drawLine(ctx, cx - 8, cy - 6, cx - 8, cy + 6, kNavInk, w);
    drawArrow(ctx, cx - 8, cy + 9, 180, 8, kNavInk);
  } else {
    float deg = navTurnDegrees(t);
    float r = deg * static_cast<float>(M_PI) / 180.0f;
    const float len = deg == 0 ? 14.0f : 11.0f;
    lv_coord_t ex = clampCoord(cx + len * sinf(r)), ey = clampCoord(cy + 2 - len * cosf(r));
    drawLine(ctx, cx, a.y2 - 2, cx, cy + 2, kNavInk, w);
    drawLine(ctx, cx, cy + 2, ex, ey, kNavInk, w);
    drawArrow(ctx, ex, ey, deg, 8, kNavInk);
  }
}

// "350 m" to the nearest 10 m, "2.4 km", or "12 km"
std::string navDistanceText(int m) {
  char text[16];
  if (m < 0) return "";
  if (m < 1000) {
    snprintf(text, sizeof(text), "%d m", ((m + 5) / 10) * 10);
  } else if (m < 10000) {
    snprintf(text, sizeof(text), "%.1f km", m / 1000.0f);
  } else {
    snprintf(text, sizeof(text), "%d km", (m + 500) / 1000);
  }
  return text;
}

void buildNavBanner() {
  navBanner = plainBox(cluster);
  lv_obj_set_pos(navBanner, kNavX, kNavY);
  lv_obj_set_size(navBanner, kNavW, kNavH);
  lv_obj_set_style_radius(navBanner, 10, 0);
  lv_obj_set_style_bg_opa(navBanner, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(navBanner, col(kNavFill), 0);
  lv_obj_set_style_border_width(navBanner, 1, 0);
  lv_obj_set_style_border_color(navBanner, col(kNavEdge), 0);
  lv_obj_set_style_text_color(navBanner, col(kNavInk), 0);

  navIcon = plainBox(navBanner);
  lv_obj_set_size(navIcon, kNavIconSize, kNavIconSize);
  lv_obj_set_pos(navIcon, 4, (kNavH - kNavIconSize) / 2 - 1);
  lv_obj_add_event_cb(navIcon, drawNavIcon, LV_EVENT_DRAW_MAIN, nullptr);

  navDist = label(navBanner, &lv_font_montserrat_28, "");
  lv_obj_set_pos(navDist, 50, 6);
  lv_obj_set_width(navDist, 104);
  lv_label_set_long_mode(navDist, LV_LABEL_LONG_CLIP);

  navText = label(navBanner, &lv_font_montserrat_14, "");
  lv_obj_set_pos(navText, 156, 4);
  lv_obj_set_size(navText, kNavW - 156 - 84, 36);
  lv_label_set_long_mode(navText, LV_LABEL_LONG_DOT);

  navLeft = label(navBanner, &lv_font_montserrat_12, "");
  lv_obj_set_pos(navLeft, kNavW - 80, 5);
  lv_obj_set_width(navLeft, 74);
  lv_obj_set_style_text_align(navLeft, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_style_text_color(navLeft, col(kNavSoft), 0);

  lv_obj_add_flag(navBanner, LV_OBJ_FLAG_HIDDEN);
}

// ── Gear and the Rear view page ─────────────────────────────────────────────
// Only touch a hidden flag when it changes: called every loop
void setHidden(lv_obj_t *o, bool hidden) {
  if (!o || lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN) == hidden) return;
  if (hidden) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
  }
}

// What shows on top of the pages:
//   R selected        the Rear view page, with the gear buttons
//   Cluster page      the gear buttons (not over the Battery page)
//   Narrow Road page  only the small R button, bottom right
void refreshOverlays() {
  bool reverse = gear == kReverse;
  bool batteryOpen = batteryPage && !lv_obj_has_flag(batteryPage, LV_OBJ_FLAG_HIDDEN);
  setHidden(rearPage, !reverse);
  setHidden(gearRow, !(reverse || (!narrowPage && !batteryOpen)));
  setHidden(narrowReverseZone, !(narrowPage && !reverse));
}

struct GearLook {
  const char *key, *name;
  uint32_t fill, ink;  // when selected
};
const GearLook kGearLook[kGearCount] = {
    {"D", "Drive", kGreen, 0x0b2414},
    {"N", "Neutral", 0xe8edf2, 0x0e141b},
    {"R", "Reverse", kRed, 0xffffff},
};

void refreshGearButtons() {
  for (int i = 0; i < kGearCount; i++) {
    bool on = i == gear;
    const GearLook &g = kGearLook[i];
    lv_obj_set_style_bg_color(gearBtns[i], col(on ? g.fill : pal->surface), 0);
    lv_obj_set_style_border_color(gearBtns[i], col(on ? g.fill : pal->border), 0);
    setLabel(gearKeys[i], g.key, on ? g.ink : pal->text);
    setLabel(gearNames[i], g.name, on ? g.ink : pal->muted);
  }
}

void selectGear(Gear g) {
  if (g == gear) return;
  gear = g;
  Serial.printf("[Gear] %s\n", kGearLook[g].name);
  refreshGearButtons();
  refreshOverlays();
}

void onGearPressed(lv_event_t *e) {
  selectGear(static_cast<Gear>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
}

void buildGearRow() {
  // The strip along the bottom: the three buttons you see, and over them the
  // three touch areas that share out the whole strip
  gearRow = plainBox(screen);
  lv_obj_set_pos(gearRow, 0, kGearZoneY);
  lv_obj_set_size(gearRow, LCD_WIDTH, LCD_HEIGHT - kGearZoneY);
  for (int i = 0; i < kGearCount; i++) {
    lv_obj_t *b = plainBox(gearRow);
    gearBtns[i] = b;
    lv_obj_set_pos(b, kGearX + i * (kGearBtnW + kGearGap), kGearY - kGearZoneY);
    lv_obj_set_size(b, kGearBtnW, kGearH);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);  // its touch area (below) takes the press
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 8, 0);
    gearKeys[i] = label(b, &lv_font_montserrat_28, kGearLook[i].key);
    gearNames[i] = label(b, &lv_font_montserrat_12, kGearLook[i].name);
  }
  // Each touch area runs from the screen's edge, or from halfway across the
  // gap between two buttons, to the next: together they cover the strip
  for (int i = 0; i < kGearCount; i++) {
    lv_coord_t x1 = i == 0 ? 0 : kGearX + i * (kGearBtnW + kGearGap) - kGearGap / 2;
    lv_coord_t x2 = i == kGearCount - 1 ? LCD_WIDTH : kGearX + (i + 1) * (kGearBtnW + kGearGap) - kGearGap / 2;
    lv_obj_t *zone = plainBox(gearRow);
    lv_obj_set_pos(zone, x1, 0);
    lv_obj_set_size(zone, x2 - x1, LCD_HEIGHT - kGearZoneY);
    lv_obj_add_flag(zone, LV_OBJ_FLAG_CLICKABLE);
    // Changes as soon as the finger lands, like the battery gauge and Back
    lv_obj_add_event_cb(zone, onGearPressed, LV_EVENT_PRESSED, reinterpret_cast<void *>(static_cast<intptr_t>(i)));
  }

  // The Narrow Road page's R button, bottom right, in a bigger touch area
  narrowReverseZone = plainBox(screen);
  lv_obj_set_size(narrowReverseZone, kNarrowRZoneW, kNarrowRZoneH);
  lv_obj_set_pos(narrowReverseZone, LCD_WIDTH - kNarrowRZoneW, LCD_HEIGHT - kNarrowRZoneH);
  lv_obj_add_flag(narrowReverseZone, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(narrowReverseZone, [](lv_event_t *) { selectGear(kReverse); }, LV_EVENT_PRESSED, nullptr);
  narrowReverseBtn = plainBox(narrowReverseZone);
  lv_obj_set_size(narrowReverseBtn, kNarrowRW, kNarrowRH);
  lv_obj_set_pos(narrowReverseBtn, kNarrowRZoneW - kNarrowRW - kGap, kNarrowRZoneH - kNarrowRH - kGap);
  lv_obj_clear_flag(narrowReverseBtn, LV_OBJ_FLAG_CLICKABLE);  // the area around it takes the press
  lv_obj_set_style_radius(narrowReverseBtn, 12, 0);
  lv_obj_set_style_bg_opa(narrowReverseBtn, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(narrowReverseBtn, col(pal->surface), 0);
  lv_obj_set_style_border_width(narrowReverseBtn, 2, 0);
  lv_obj_set_style_border_color(narrowReverseBtn, col(kRed), 0);
  lv_obj_set_flex_flow(narrowReverseBtn, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(narrowReverseBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t *rKey = label(narrowReverseBtn, &lv_font_montserrat_20, "R");
  lv_obj_set_style_text_color(rKey, col(kRed), 0);
  lv_obj_t *rName = label(narrowReverseBtn, &lv_font_montserrat_12, "Reverse");
  lv_obj_set_style_text_color(rName, col(pal->muted), 0);

  refreshGearButtons();
}

// Which zone a distance is in. nothing: no object in range.
struct RearZone {
  const char *name, *advice;
  uint32_t colour, ink;
};

RearZone rearZone() {
  if (!rear.fresh) return {"NO SIGNAL", "Rear sensor not found", pal->border, pal->text};
  float cm = rear.cm;
  if (cm < 0 || cm >= REAR_ZONE_CAUTION_CM) return {"SAFE", "Nothing close behind", kGreen, 0x0b2414};
  if (cm >= REAR_ZONE_WARNING_CM) return {"CAUTION", "Keep reversing slowly", kSky, 0x06222f};
  if (cm >= REAR_ZONE_DANGER_CM) return {"WARNING", "Slow down", kAmber, 0x1b1404};
  if (cm >= REAR_ZONE_STOP_CM) return {"DANGER", "Very close", kOrange, 0x1f0d02};
  return {"STOP", "Stop now", kRed, 0xffffff};
}

// The car seen from above, its rear at the bottom, and four arcs behind it.
// The arcs light up from the outside in as the object gets closer: blue under
// 150 cm, then amber, orange, and red under 30 cm.
void drawRearScene(lv_event_t *e) {
  lv_draw_ctx_t *ctx = lv_event_get_draw_ctx(e);
  lv_area_t a;
  lv_obj_get_coords(rearScene, &a);
  lv_coord_t cx = (a.x1 + a.x2) / 2, top = a.y1 + 14;

  drawRect(ctx, cx - 22, top, cx + 22, top + 80, pal->text, 12);           // body
  drawRect(ctx, cx - 17, top + 14, cx + 17, top + 28, 0x1b2430, 3);         // windscreen
  drawRect(ctx, cx - 17, top + 54, cx + 17, top + 64, 0x1b2430, 3);         // rear window
  drawRect(ctx, cx - 19, top + 76, cx - 10, top + 80, kRed, 1);             // tail lights
  drawRect(ctx, cx + 10, top + 76, cx + 19, top + 80, kRed, 1);

  bool known = rear.fresh && rear.cm >= 0;
  struct Band {
    lv_coord_t r;
    float within;
    uint32_t colour;
  };
  const Band bands[] = {
      {28, REAR_ZONE_STOP_CM, kRed},
      {44, REAR_ZONE_DANGER_CM, kOrange},
      {60, REAR_ZONE_WARNING_CM, kAmber},
      {76, REAR_ZONE_CAUTION_CM, kSky},
  };
  lv_point_t centre = {cx, static_cast<lv_coord_t>(top + 84)};  // the rear bumper
  for (const Band &b : bands) {
    lv_draw_arc_dsc_t d;
    lv_draw_arc_dsc_init(&d);
    d.width = 10;
    d.color = col(known && rear.cm < b.within ? b.colour : 0x232a33);
    lv_draw_arc(ctx, &d, &centre, b.r, 22, 158);  // below the car, 0 degrees is to the right
  }
  drawText(ctx, a.x1, a.y2 - 24, a.x2 - a.x1, "Rear sensor", pal->muted, &lv_font_montserrat_12);
}

lv_obj_t *rearBox(lv_coord_t x, lv_coord_t w) {
  lv_obj_t *b = plainBox(rearPage);
  lv_obj_set_pos(b, x, kRearTop);
  lv_obj_set_size(b, w, kRearH);
  lv_obj_set_style_radius(b, 12, 0);
  lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(b, col(pal->surface), 0);
  lv_obj_set_style_border_width(b, 1, 0);
  lv_obj_set_style_border_color(b, col(pal->border), 0);
  return b;
}

void buildRearPage() {
  rearPage = plainBox(screen);
  lv_obj_set_pos(rearPage, 0, 0);
  lv_obj_set_size(rearPage, LCD_WIDTH, LCD_HEIGHT);
  lv_obj_set_style_bg_opa(rearPage, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(rearPage, col(pal->background), 0);
  lv_obj_set_style_text_color(rearPage, col(pal->text), 0);
  lv_obj_add_flag(rearPage, LV_OBJ_FLAG_CLICKABLE);  // touches stop here, not on the pages below
  lv_obj_add_flag(rearPage, LV_OBJ_FLAG_HIDDEN);

  // Top: a red REAR VIEW tag, the clock, the sensor's status
  lv_obj_t *tag = plainBox(rearPage);
  lv_obj_set_pos(tag, 10, 6);
  lv_obj_set_size(tag, LV_SIZE_CONTENT, 24);
  lv_obj_set_style_pad_hor(tag, 8, 0);
  lv_obj_set_style_radius(tag, 6, 0);
  lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(tag, col(kRed), 0);
  lv_obj_t *tagText = label(tag, &lv_font_montserrat_12, "R   REAR VIEW");
  lv_obj_set_style_text_color(tagText, col(0xffffff), 0);
  lv_obj_align(tagText, LV_ALIGN_LEFT_MID, 0, 0);
  rearClock = centredLabel(rearPage, &lv_font_montserrat_16, LCD_WIDTH / 2, 8, 80, "--:--");
  rearSensor = label(rearPage, &lv_font_montserrat_12);
  lv_obj_set_width(rearSensor, 170);
  lv_obj_set_pos(rearSensor, LCD_WIDTH - 170 - 8, 11);
  lv_obj_set_style_text_align(rearSensor, LV_TEXT_ALIGN_RIGHT, 0);

  // Left: the car and its arcs
  lv_obj_t *sceneBox = rearBox(kRearSceneX, kRearSceneW);
  rearScene = plainBox(sceneBox);
  lv_obj_set_size(rearScene, lv_pct(100), lv_pct(100));
  lv_obj_add_event_cb(rearScene, drawRearScene, LV_EVENT_DRAW_MAIN, nullptr);

  // Right: the distance, the zone, what to do
  lv_obj_t *info = rearBox(kRearInfoX, kRearInfoW);
  lv_obj_t *infoTitle = label(info, &lv_font_montserrat_12, "DISTANCE BEHIND");
  lv_obj_set_pos(infoTitle, 16, 14);
  lv_obj_set_style_text_color(infoTitle, col(pal->muted), 0);
  lv_obj_set_style_text_letter_space(infoTitle, 1, 0);
  rearValue = label(info, &lv_font_montserrat_48, "--");
  lv_obj_set_pos(rearValue, 16, 34);
  rearUnit = label(info, &lv_font_montserrat_16, "cm");
  lv_obj_set_style_text_color(rearUnit, col(pal->muted), 0);
  lv_obj_align_to(rearUnit, rearValue, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -8);
  rearChip = plainBox(info);
  lv_obj_set_pos(rearChip, 16, 104);
  lv_obj_set_size(rearChip, LV_SIZE_CONTENT, 28);
  lv_obj_set_style_pad_hor(rearChip, 10, 0);
  lv_obj_set_style_radius(rearChip, 6, 0);
  lv_obj_set_style_bg_opa(rearChip, LV_OPA_COVER, 0);
  rearChipText = label(rearChip, &lv_font_montserrat_16, "");
  lv_obj_align(rearChipText, LV_ALIGN_LEFT_MID, 0, 0);
  rearAdvice = label(info, &lv_font_montserrat_16, "");
  lv_obj_set_pos(rearAdvice, 16, 146);
  lv_obj_set_width(rearAdvice, kRearInfoW - 32);
  lv_label_set_long_mode(rearAdvice, LV_LABEL_LONG_WRAP);
}

bool rearArcsLit[4] = {false, false, false, false};

void refreshRearPage() {
  if (!rearPage) return;
  RearZone z = rearZone();
  char value[8] = "--";
  if (rear.fresh) {
    if (rear.cm < 0 || rear.cm >= REAR_ZONE_CAUTION_CM) {
      snprintf(value, sizeof(value), "%d+", REAR_ZONE_CAUTION_CM);
    } else {
      snprintf(value, sizeof(value), "%d", static_cast<int>(lroundf(rear.cm)));
    }
  }
  setLabel(rearValue, value, pal->text);
  lv_obj_align_to(rearUnit, rearValue, LV_ALIGN_OUT_RIGHT_BOTTOM, 6, -8);
  setLabel(rearChipText, z.name, z.ink);
  if (lv_obj_get_style_bg_color(rearChip, 0).full != col(z.colour).full) {
    lv_obj_set_style_bg_color(rearChip, col(z.colour), 0);
  }
  setLabel(rearAdvice, z.advice, rear.fresh ? pal->text : kAmber);
  setLabel(rearSensor, rear.fresh ? "Sensor live" : "Sensor not found", rear.fresh ? kGreen : kAmber);

  // Redraw the arcs only when one of them changes
  bool known = rear.fresh && rear.cm >= 0;
  const float within[4] = {REAR_ZONE_STOP_CM, REAR_ZONE_DANGER_CM, REAR_ZONE_WARNING_CM, REAR_ZONE_CAUTION_CM};
  bool changed = false;
  for (int i = 0; i < 4; i++) {
    bool lit = known && rear.cm < within[i];
    if (lit != rearArcsLit[i]) changed = true;
    rearArcsLit[i] = lit;
  }
  if (changed) lv_obj_invalidate(rearScene);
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
  // The road row turns amber inside a narrow road
  lv_obj_set_style_bg_opa(roadRow, live && inside ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_invalidate(roadIcon);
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
  if (live && inside) {
    lv_obj_clear_flag(inRoadBox, LV_OBJ_FLAG_HIDDEN);
    lv_label_set_text_fmt(inRoadCount, "%d", static_cast<int>(inRoad.size()));
    std::string text = inRoad.empty() ? "No other vehicles in this road" : "";
    for (size_t i = 0; i < inRoad.size() && i < 3; i++) {
      text += (i ? "\n" : "") + inRoad[i].second;
    }
    lv_label_set_text(inRoadLabel, screenText(text).c_str());
  } else {
    lv_obj_add_flag(inRoadBox, LV_OBJ_FLAG_HIDDEN);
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
  // Filled with the alert's colour, dark writing on it. Danger alerts get a
  // white border, which flashes (uiTick), as there's no sound.
  lv_obj_set_style_bg_color(card, col(tone), 0);
  lv_obj_set_style_border_width(card, view.tone == Tone::Stop ? 3 : 0, 0);
  lv_obj_set_style_border_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_text_color(card, col(cardInk), 0);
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
      // The current step: dark pill, the card's colour as its writing
      lv_obj_set_style_bg_opa(stepLabels[i], current ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
      lv_obj_set_style_bg_color(stepLabels[i], col(cardInk), 0);
      lv_obj_set_style_text_color(stepLabels[i], col(current ? tone : cardInk), 0);
      lv_obj_set_style_text_opa(stepLabels[i], current || done ? LV_OPA_COVER : LV_OPA_60, 0);
    }
  } else {
    lv_obj_add_flag(cardSteps, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_invalidate(cardIcon);
  lv_obj_invalidate(cardScene);
}

void refreshStatus() {
  const OwnVehicle &own = fleet.own;
  const char *serverText = serverOnline ? "Online" : "Connecting";
  uint32_t serverColour = serverOnline ? kGreen : kAmber;
  const char *gpsText = !haveFleet || !own.active ? "No GPS" : own.weakSignal ? "Weak" : "Live";
  uint32_t gpsColour = !haveFleet || !own.active ? pal->muted : own.weakSignal ? kAmber : kGreen;

  // Narrow Road page: a coloured dot, the word in the normal colour
  setLabel(serverLabel, serverText, pal->text);
  setLabel(gpsLabel, gpsText, pal->text);
  lv_obj_set_style_bg_color(serverDot, col(serverColour), 0);
  lv_obj_set_style_bg_color(gpsDot, col(gpsColour), 0);

  // Cluster page: one coloured line each
  std::string s1 = std::string(serverOnline ? LV_SYMBOL_WIFI " " : LV_SYMBOL_REFRESH " ") + serverText;
  std::string s2 = std::string(LV_SYMBOL_GPS " ") + gpsText;
  setStatusLabel(clusterServer, s1.c_str(), serverColour);
  setStatusLabel(clusterGps, s2.c_str(), gpsColour);

  // Why there's no car on the map
  std::string reason = problem;
  if (reason.empty() && haveFleet && !own.active) {
    reason = "No position from the GPS Unit yet.\nIt needs a GPS fix: a clear view of the sky helps.";
  }
  if (reason.empty()) {
    lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_label_set_text(overlayLabel, reason.c_str());
    lv_obj_clear_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  }
}

// ── Battery page ────────────────────────────────────────────────────────────
uint32_t batteryColour() {
  if (!(bat.fresh && bat.ok && bat.percent >= 0)) return kGreen;
  if (bat.low) return kRed;
  return bat.percent < 40 ? kAmber : kGreen;
}

Tile makeTile(int index, const char *title) {
  Tile t;
  int col_ = index % 2, row = index / 2;
  t.box = plainBox(batteryPage);
  lv_obj_set_size(t.box, kTileW, kTileH);
  lv_obj_set_pos(t.box, kTileX + col_ * (kTileW + kTileGap), kTileY + row * (kTileH + 8));
  lv_obj_set_style_radius(t.box, 10, 0);
  lv_obj_set_style_bg_opa(t.box, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(t.box, col(pal->surface), 0);
  lv_obj_set_style_border_width(t.box, 1, 0);
  lv_obj_set_style_border_color(t.box, col(pal->border), 0);
  t.title = label(t.box, &lv_font_montserrat_12, title);
  lv_obj_set_pos(t.title, 10, 8);
  lv_obj_set_style_text_color(t.title, col(pal->muted), 0);
  t.value = label(t.box, &lv_font_montserrat_20, "--");
  lv_obj_set_pos(t.value, 10, 30);
  return t;
}

void buildBatteryPage() {
  batteryPage = plainBox(cluster);
  lv_obj_set_pos(batteryPage, 0, 0);
  lv_obj_set_size(batteryPage, LCD_WIDTH, LCD_HEIGHT);
  lv_obj_set_style_bg_opa(batteryPage, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(batteryPage, col(pal->background), 0);
  lv_obj_set_style_text_color(batteryPage, col(pal->text), 0);
  lv_obj_add_flag(batteryPage, LV_OBJ_FLAG_CLICKABLE);  // touches stop here, not on the gauges below
  lv_obj_add_flag(batteryPage, LV_OBJ_FLAG_HIDDEN);

  // Back, top left. The visible button sits a little in from the corner,
  // where touch is more accurate, and the whole top-left area around it
  // (even the corner itself) counts as pressing it.
  lv_obj_t *backArea = plainBox(batteryPage);
  lv_obj_set_size(backArea, 190, 70);
  lv_obj_set_pos(backArea, 0, 0);
  lv_obj_add_flag(backArea, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(backArea, [](lv_event_t *) { uiCloseBatteryDetails(); }, LV_EVENT_PRESSED, nullptr);
  lv_obj_t *back = plainBox(backArea);
  lv_obj_set_size(back, 128, 42);
  lv_obj_set_pos(back, 10, 8);
  lv_obj_clear_flag(back, LV_OBJ_FLAG_CLICKABLE);  // the area around it takes the press
  lv_obj_set_style_radius(back, 21, 0);
  lv_obj_set_style_bg_opa(back, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(back, col(pal->surface), 0);
  lv_obj_set_style_border_width(back, 1, 0);
  lv_obj_set_style_border_color(back, col(pal->border), 0);
  lv_obj_t *backText = label(back, &lv_font_montserrat_16, LV_SYMBOL_LEFT "  Back");
  lv_obj_center(backText);

  // Touching the big ring also goes back
  lv_obj_t *ringArea = plainBox(batteryPage);
  lv_obj_set_size(ringArea, 2 * kBatPageR + 20, 2 * kBatPageR + 20);
  lv_obj_set_pos(ringArea, kBatPageCx - kBatPageR - 10, kBatPageCy - kBatPageR - 10);
  lv_obj_add_flag(ringArea, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(ringArea, [](lv_event_t *) { uiCloseBatteryDetails(); }, LV_EVENT_PRESSED, nullptr);

  lv_obj_t *title = centredLabel(batteryPage, &lv_font_montserrat_20, LCD_WIDTH / 2 + 20, 18, 160, "Battery");
  (void)title;
  batPageLive = label(batteryPage, &lv_font_montserrat_12);
  lv_obj_set_width(batPageLive, 110);
  lv_obj_set_pos(batPageLive, LCD_WIDTH - 118, 22);
  lv_obj_set_style_text_align(batPageLive, LV_TEXT_ALIGN_RIGHT, 0);

  // State of charge: the big ring
  batPageArc = ringArc(batteryPage, kBatPageCx, kBatPageCy, kBatPageR, kBatPageRing, 100, kGreen);
  batPageValue = centredLabel(batteryPage, &lv_font_montserrat_48, kBatPageCx, kBatPageCy - 34, 140, "--");
  batPageUnit = centredLabel(batteryPage, &lv_font_montserrat_14, kBatPageCx, kBatPageCy + 18, 120,
                             "% CHARGE (SOC)");
  lv_obj_set_style_text_color(batPageUnit, col(pal->muted), 0);
  batPageState = centredLabel(batteryPage, &lv_font_montserrat_14, kBatPageCx,
                              kBatPageCy + kBatPageR + 8, 2 * kBatPageR + 40);

  tiles[kTileSoh] = makeTile(kTileSoh, "HEALTH (SOH)");
  tiles[kTileDod] = makeTile(kTileDod, "USED (DOD)");
  tiles[kTileVolts] = makeTile(kTileVolts, "VOLTAGE");
  tiles[kTileAmps] = makeTile(kTileAmps, "CURRENT");
  tiles[kTilePower] = makeTile(kTilePower, "POWER");
  tiles[kTileTime] = makeTile(kTileTime, "TIME LEFT");

  batPageNote = label(batteryPage, &lv_font_montserrat_12);
  lv_obj_set_width(batPageNote, 2 * kTileW + kTileGap);
  lv_obj_set_pos(batPageNote, kTileX, kTileY + 3 * (kTileH + 8) + 4);
  lv_obj_set_style_text_color(batPageNote, col(pal->muted), 0);
  lv_label_set_long_mode(batPageNote, LV_LABEL_LONG_WRAP);
}

void refreshBatteryPage() {
  if (!batteryPage) return;
  bool known = bat.fresh && bat.ok && bat.percent >= 0;
  char text[48];

  setLabel(batPageLive, bat.fresh ? "LIVE" : "No reading", bat.fresh ? kGreen : kAmber);

  // The ring
  if (known) {
    snprintf(text, sizeof(text), "%.0f", bat.percent);
    setLabel(batPageValue, text, bat.low ? kRed : pal->text);
    setArc(batPageArc, static_cast<int>(lroundf(bat.percent)), batteryColour());
  } else {
    setLabel(batPageValue, "--", pal->text);
    setArc(batPageArc, 0, kGreen);
  }

  // Under the ring: charging or discharging, and LOW
  if (!bat.fresh) {
    setLabel(batPageState, "No reading from the Fuel-Battery Unit", pal->muted);
  } else if (!bat.ok) {
    setLabel(batPageState, "Battery not connected", kAmber);
  } else {
    const char *flow = "Idle";
    if (bat.currentOk && bat.amps > 0.05f) flow = "Discharging";
    if (bat.currentOk && bat.amps < -0.05f) flow = "Charging";
    if (!bat.currentOk) flow = "Current not measured";
    snprintf(text, sizeof(text), "%s%s", bat.low ? "LOW \xE2\x80\xA2 " : "", flow);
    setLabel(batPageState, text, bat.low ? kRed : pal->text);
  }

  // Tiles
  auto tile = [&](int i, const char *value, uint32_t colour) { setLabel(tiles[i].value, value, colour); };
  if (known && bat.soh >= 0) {
    snprintf(text, sizeof(text), "%s%.0f %%", bat.sohMeasured ? "" : "~", bat.soh);
    tile(kTileSoh, text, bat.sohMeasured && bat.soh < 80 ? kAmber : pal->text);
  } else {
    tile(kTileSoh, "--", pal->text);
  }
  if (known) {
    snprintf(text, sizeof(text), "%.0f %%", 100.0f - bat.percent);
    tile(kTileDod, text, pal->text);
  } else {
    tile(kTileDod, "--", pal->text);
  }
  if (bat.fresh && bat.ok) {
    snprintf(text, sizeof(text), "%.2f V", bat.volts);
    tile(kTileVolts, text, pal->text);
  } else {
    tile(kTileVolts, "--", pal->text);
  }
  if (bat.fresh && bat.ok && bat.currentOk) {
    snprintf(text, sizeof(text), "%.2f A", fabsf(bat.amps));
    tile(kTileAmps, text, pal->text);
    snprintf(text, sizeof(text), "%.1f W", bat.volts * fabsf(bat.amps));
    tile(kTilePower, text, pal->text);
  } else {
    tile(kTileAmps, "--", pal->text);
    tile(kTilePower, "--", pal->text);
  }
  if (known && bat.minutesLeft >= 0) {
    int m = static_cast<int>(lroundf(bat.minutesLeft));
    if (m >= 60) {
      snprintf(text, sizeof(text), "%dh %02dm", m / 60, m % 60);
    } else {
      snprintf(text, sizeof(text), "%d min", m);
    }
    tile(kTileTime, text, pal->text);
  } else {
    tile(kTileTime, "--", pal->text);
  }

  // Under the tiles: what the pack is
  std::string note;
  if (bat.fresh && bat.ok) {
    if (bat.cells > 0) {
      snprintf(text, sizeof(text), "%d cells in series (%.2f V each)", bat.cells, bat.volts / bat.cells);
      note = text;
    }
    if (bat.capacityMah > 0) {
      snprintf(text, sizeof(text), "%sFull capacity now %.0f mAh", note.empty() ? "" : "\n", bat.capacityMah);
      note += text;
    }
    if (bat.soh >= 0 && !bat.sohMeasured) note += "\n~ SOH assumed until the unit learns it";
  }
  setLabel(batPageNote, note.c_str(), pal->muted);
}

}  // namespace

void uiBegin() {
  lightMode = false;  // dark theme only

  screen = lv_scr_act();
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_text_font(screen, &lv_font_montserrat_14, 0);

  // ── Narrow Road page ──
  // Top bar: the Narrow Road logo and name on the left; server, GPS and the
  // clock on the right
  topBar = plainBox(screen);
  lv_obj_set_size(topBar, LCD_WIDTH, kTopBarH);
  lv_obj_set_style_bg_opa(topBar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_side(topBar, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(topBar, 1, 0);
  lv_obj_set_style_pad_hor(topBar, 10, 0);
  lv_obj_set_flex_flow(topBar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(topBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t *brand = plainBox(topBar);
  lv_obj_set_size(brand, 170, kTopBarH - 2);
  lv_obj_set_flex_flow(brand, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(brand, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(brand, 8, 0);
  logoObj = plainBox(brand);
  lv_obj_set_size(logoObj, 28, 28);
  lv_obj_add_event_cb(logoObj, drawLogo, LV_EVENT_DRAW_MAIN, nullptr);
  titleLabel = label(brand, &lv_font_montserrat_20, "Narrow Road");

  statusGroup = plainBox(topBar);
  lv_obj_set_size(statusGroup, 86 + 62 + 1 + 60 + 3 * 12, kTopBarH - 2);
  lv_obj_set_flex_flow(statusGroup, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(statusGroup, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(statusGroup, 12, 0);
  // A status: a coloured dot, a small caption over the word
  // Fixed widths: room for the longest word each can show ("Connecting", "No GPS")
  auto statusItem = [&](const char *caption, int width, lv_obj_t *&dot, lv_obj_t *&value) {
    lv_obj_t *item = plainBox(statusGroup);
    lv_obj_set_size(item, width, 32);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(item, 5, 0);
    dot = plainBox(item);
    lv_obj_set_size(dot, 8, 8);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    lv_obj_t *words = plainBox(item);
    lv_obj_set_size(words, width - 13, 32);
    lv_obj_set_flex_align(words, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *cap = label(words, &lv_font_montserrat_12, caption);
    panelTitles.push_back(cap);  // muted, like the panel's captions
    value = label(words, &lv_font_montserrat_12, "--");
  };
  statusItem("SERVER", 86, serverDot, serverLabel);
  statusItem("GPS", 62, gpsDot, gpsLabel);
  lv_obj_t *divider = plainBox(statusGroup);
  lv_obj_set_size(divider, 1, 24);
  lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(divider, col(pal->border), 0);
  clockLabel = label(statusGroup, &lv_font_montserrat_20, "--:--");

  // Map: the whole width under the top bar; the boxes below float over it
  mapObj = plainBox(screen);
  lv_obj_set_pos(mapObj, 0, kTopBarH);
  lv_obj_set_size(mapObj, kMapW, kMapH);
  lv_obj_set_style_bg_opa(mapObj, LV_OPA_COVER, 0);
  lv_obj_add_event_cb(mapObj, drawMap, LV_EVENT_DRAW_MAIN, nullptr);

  // Message over the map when there's no car to show, right of the panel
  overlay = plainBox(mapObj);
  lv_obj_set_size(overlay, kCardW, LV_SIZE_CONTENT);
  lv_obj_align(overlay, LV_ALIGN_LEFT_MID, kCardX, 0);
  lv_obj_set_style_bg_opa(overlay, LV_OPA_90, 0);
  lv_obj_set_style_radius(overlay, 10, 0);
  lv_obj_set_style_pad_all(overlay, 12, 0);
  overlayLabel = label(overlay, &lv_font_montserrat_14);
  lv_obj_set_width(overlayLabel, LV_PCT(100));
  lv_label_set_long_mode(overlayLabel, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(overlayLabel, LV_TEXT_ALIGN_CENTER, 0);

  // Alert card: top right, filled with the alert's colour (refreshCard)
  card = plainBox(screen);
  lv_obj_set_pos(card, kCardX, kTopBarH + kGap);
  lv_obj_set_size(card, kCardW, LV_SIZE_CONTENT);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, 12, 0);
  lv_obj_set_style_border_color(card, lv_color_white(), 0);
  lv_obj_set_style_pad_all(card, kCardPad, 0);
  lv_obj_set_style_pad_row(card, 6, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

  lv_obj_t *head = plainBox(card);
  lv_obj_set_size(head, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(head, 10, 0);
  cardIcon = plainBox(head);
  lv_obj_set_size(cardIcon, kCardIconSize, kCardIconSize);
  lv_obj_add_event_cb(cardIcon, drawCardIcon, LV_EVENT_DRAW_MAIN, nullptr);
  lv_obj_t *texts = plainBox(head);
  // Card width, minus its padding (both sides), a flashing border, the icon and the gap
  lv_obj_set_size(texts, kCardW - 2 * kCardPad - 6 - kCardIconSize - 10, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(texts, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(texts, 1, 0);
  cardTitle = label(texts, &lv_font_montserrat_20);
  cardDetail = label(texts, &lv_font_montserrat_14);
  cardNote = label(texts, &lv_font_montserrat_12);
  lv_obj_set_style_text_opa(cardNote, LV_OPA_80, 0);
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

  // Panel: top left, over the map. Heading, road, the vehicles in this road
  // and Mountain Mode, one section each. It scrolls with a finger if it ever
  // grows taller than the room above the speed.
  panel = plainBox(screen);
  lv_obj_add_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scroll_dir(panel, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_pos(panel, kGap, kTopBarH + kGap);
  lv_obj_set_size(panel, kPanelW, LV_SIZE_CONTENT);
  lv_obj_set_style_max_height(panel, kMapH - 3 * kGap - kSpeedBoxH, 0);
  lv_obj_set_style_bg_opa(panel, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(panel, 10, 0);
  lv_obj_set_style_clip_corner(panel, true, 0);
  lv_obj_set_style_border_width(panel, 1, 0);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);

  // One section: a full-width row with a line under it
  auto section = [&](bool row) {
    lv_obj_t *b = plainBox(panel);
    lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(b, 10, 0);
    lv_obj_set_style_pad_ver(b, 7, 0);
    lv_obj_set_style_border_side(b, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(b, 1, 0);
    lv_obj_set_style_border_color(b, col(pal->border), 0);
    lv_obj_set_flex_flow(b, row ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (row) lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 8, 0);
    lv_obj_set_style_pad_row(b, 3, 0);
    return b;
  };
  // A caption over a value
  auto captioned = [&](lv_obj_t *parent, const char *caption, lv_obj_t *&value) {
    lv_obj_t *w = plainBox(parent);
    lv_obj_set_size(w, kPanelW - 2 - 20 - 28 - 8, LV_SIZE_CONTENT);  // border, padding, icon, gap
    lv_obj_set_flex_flow(w, LV_FLEX_FLOW_COLUMN);
    lv_obj_t *cap = label(w, &lv_font_montserrat_12, caption);
    panelTitles.push_back(cap);
    value = label(w, &lv_font_montserrat_14, "--");
    lv_obj_set_width(value, LV_PCT(100));
    lv_label_set_long_mode(value, LV_LABEL_LONG_WRAP);
  };

  lv_obj_t *headingRow = section(true);
  compassObj = plainBox(headingRow);
  lv_obj_set_size(compassObj, 28, 28);
  lv_obj_add_event_cb(compassObj, drawCompass, LV_EVENT_DRAW_MAIN, nullptr);
  captioned(headingRow, "HEADING", headingLabel);

  roadRow = section(true);
  lv_obj_set_style_bg_color(roadRow, col(0x2b2618), 0);  // amber tint inside a narrow road
  roadIcon = plainBox(roadRow);
  lv_obj_set_size(roadIcon, 28, 22);  // as wide as the compass above, so the words line up
  lv_obj_add_event_cb(roadIcon, drawRoadIcon, LV_EVENT_DRAW_MAIN, nullptr);
  captioned(roadRow, "ROAD", roadLabel);

  inRoadBox = section(false);
  lv_obj_t *inRoadHead = plainBox(inRoadBox);
  lv_obj_set_size(inRoadHead, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_t *inRoadTitle = label(inRoadHead, &lv_font_montserrat_12, "IN THIS ROAD");
  panelTitles.push_back(inRoadTitle);
  lv_obj_align(inRoadTitle, LV_ALIGN_LEFT_MID, 0, 0);
  inRoadCount = label(inRoadHead, &lv_font_montserrat_12, "0");
  lv_obj_set_style_min_width(inRoadCount, 18, 0);
  lv_obj_set_style_text_align(inRoadCount, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_bg_opa(inRoadCount, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(inRoadCount, col(pal->background), 0);
  lv_obj_set_style_radius(inRoadCount, 9, 0);
  lv_obj_set_style_pad_hor(inRoadCount, 4, 0);
  lv_obj_set_style_pad_ver(inRoadCount, 2, 0);
  lv_obj_align(inRoadCount, LV_ALIGN_RIGHT_MID, 0, 0);
  inRoadLabel = label(inRoadBox, &lv_font_montserrat_12);
  lv_obj_set_width(inRoadLabel, LV_PCT(100));
  lv_label_set_long_mode(inRoadLabel, LV_LABEL_LONG_WRAP);

  mountainBox = section(false);
  lv_obj_set_style_border_width(mountainBox, 0, 0);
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

  // Speed: a big number, bottom left
  speedBox = plainBox(screen);
  lv_obj_set_size(speedBox, LV_SIZE_CONTENT, kSpeedBoxH);
  lv_obj_set_pos(speedBox, kGap, LCD_HEIGHT - kGap - kSpeedBoxH);
  lv_obj_set_style_radius(speedBox, 12, 0);
  lv_obj_set_style_border_width(speedBox, 1, 0);
  lv_obj_set_style_border_color(speedBox, col(pal->border), 0);
  lv_obj_set_style_bg_opa(speedBox, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(speedBox, col(pal->surface), 0);
  lv_obj_set_style_pad_hor(speedBox, 14, 0);
  lv_obj_set_flex_flow(speedBox, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(speedBox, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(speedBox, 6, 0);
  speedValue = label(speedBox, &lv_font_montserrat_48, "--");
  lv_obj_t *speedUnit = label(speedBox, &lv_font_montserrat_16, "km/h");
  lv_obj_set_style_pad_bottom(speedUnit, 10, 0);
  panelTitles.push_back(speedUnit);  // muted

  // Cluster page: over everything else, the whole screen
  cluster = plainBox(screen);
  lv_obj_set_pos(cluster, 0, 0);
  lv_obj_set_size(cluster, LCD_WIDTH, LCD_HEIGHT);
  lv_obj_set_style_bg_opa(cluster, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(cluster, col(pal->background), 0);
  lv_obj_set_style_text_color(cluster, col(pal->text), 0);

  clusterClock = centredLabel(cluster, &lv_font_montserrat_16, LCD_WIDTH / 2, 8, 80, "--:--");
  lv_obj_t *statusRow = plainBox(cluster);
  lv_obj_set_size(statusRow, 170, 20);
  lv_obj_set_pos(statusRow, LCD_WIDTH - 170 - 8, 9);
  lv_obj_set_flex_flow(statusRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(statusRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(statusRow, 10, 0);
  clusterServer = label(statusRow, &lv_font_montserrat_12);
  clusterGps = label(statusRow, &lv_font_montserrat_12);
  buildNavBanner();  // over the clock and status while navigating

  dialObj = plainBox(cluster);
  lv_obj_set_size(dialObj, 2 * kDialR, 2 * kDialR);
  lv_obj_set_pos(dialObj, kDialCx - kDialR, kDialCy - kDialR);
  lv_obj_add_event_cb(dialObj, drawDial, LV_EVENT_DRAW_MAIN, nullptr);
  dialArc = ringArc(cluster, kDialCx, kDialCy, kDialR, kDialRing, CLUSTER_MAX_KMH, kOwnColour);
  dialValue = centredLabel(cluster, &lv_font_montserrat_48, kDialCx, kDialCy - 34, 120, "--");
  dialUnit = centredLabel(cluster, &lv_font_montserrat_16, kDialCx, kDialCy + 18, 80, "km/h");
  lv_obj_set_style_text_color(dialUnit, col(pal->muted), 0);

  fuelGauge = sideGauge(kFuelCx, "FUEL", "%");
  batteryGauge = sideGauge(kBatteryCx, "BATTERY", "%");
  // Touching anywhere on the battery gauge (its percentage, ring or name)
  // opens the Battery page. It opens as soon as the finger lands, and the
  // area is bigger than the ring so it's easy to hit while driving.
  batteryHotspot = plainBox(cluster);
  lv_obj_set_size(batteryHotspot, 2 * kSideR + 36, 2 * kSideR + 70);
  lv_obj_set_pos(batteryHotspot, kBatteryCx - kSideR - 18, kSideCy - kSideR - 16);
  lv_obj_add_flag(batteryHotspot, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_radius(batteryHotspot, 14, 0);
  lv_obj_set_style_bg_color(batteryHotspot, col(pal->text), 0);
  lv_obj_set_style_bg_opa(batteryHotspot, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(batteryHotspot, LV_OPA_20, LV_STATE_PRESSED);
  lv_obj_add_event_cb(batteryHotspot, [](lv_event_t *) { uiOpenBatteryDetails(); }, LV_EVENT_PRESSED,
                      nullptr);

  buildBatteryPage();

  // Over every page: the Rear view page, then the gear buttons on top of it
  buildRearPage();
  buildGearRow();
  refreshOverlays();

  applyTheme();
  refreshPanel();
  uiShowFuel(false, false, false, -1, -1, false);
  uiShowBattery(false, false, 0, 0, -1, -1, false);
  refreshCard();
  refreshStatus();
  refreshSpeed();
  refreshRearPage();
}

void uiShowFleet(const Fleet &f) {
  fleet = f;
  haveFleet = f.hasOwn;
  view = (haveFleet && fleet.own.active) ? describeAlert(fleet.own.alert, fleet.own) : AlertView();
  refreshCard();
  refreshPanel();
  refreshStatus();
  refreshSpeed();
  updatePage();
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
    lv_obj_invalidate(mapObj);
  }
  refreshPanel();
  refreshStatus();
  refreshSpeed();
  updatePage();
}

void uiShowLocalHeading(bool fresh, float heading) {
  bool changed = fresh != localHeadingFresh || (fresh && fabsf(heading - localHeading) >= 1.0f);
  if (!changed) return;
  localHeadingFresh = fresh;
  localHeading = heading;
  refreshPanel();
}

void uiShowLocalSpeed(bool fresh, float speedMps) {
  bool changed = fresh != localSpeedFresh || (fresh && fabsf(speedMps - localSpeedMps) >= 0.1f);
  if (!changed) return;
  localSpeedFresh = fresh;
  localSpeedMps = speedMps;
  refreshSpeed();
}

void uiShowFuel(bool fresh, bool ok, bool calibrated, float percent, float litres, bool low) {
  (void)litres;  // the Cluster page shows only the percentage
  char value[8] = "--";
  const char *note = "";
  uint32_t arcColour = kGreen, noteColour = pal->muted;
  int arc = 0;
  if (!fresh) {
    note = "No reading";
  } else if (!ok) {
    note = "Sensor off";
    noteColour = kAmber;
  } else if (!calibrated || percent < 0) {
    note = "Not calibrated";
  } else {
    snprintf(value, sizeof(value), "%.0f", percent);
    arc = static_cast<int>(lroundf(percent));
    arcColour = low ? kRed : kGreen;
    if (low) {
      note = "LOW";
      noteColour = kRed;
    }
  }
  setLabel(fuelGauge.value, value, low && fresh && ok ? kRed : pal->text);
  setLabel(fuelGauge.detail, note, noteColour);
  setArc(fuelGauge.arc, arc, arcColour);
}

void uiShowBattery(bool fresh, bool ok, float volts, float amps, float percent,
                   float minutesLeft, bool low, float soh, bool sohMeasured, float capacityMah,
                   int cells, bool currentOk) {
  bat.fresh = fresh;
  bat.ok = ok;
  bat.volts = volts;
  bat.amps = amps;
  bat.percent = percent;
  bat.minutesLeft = minutesLeft;
  bat.low = low;
  bat.soh = soh;
  bat.sohMeasured = sohMeasured;
  bat.capacityMah = capacityMah;
  bat.cells = cells;
  bat.currentOk = currentOk;

  // Cluster page: the percentage only, and a word when something's wrong
  char value[8] = "--";
  const char *note = "";
  uint32_t noteColour = pal->muted;
  int arc = 0;
  bool known = fresh && ok && percent >= 0;
  if (!fresh) {
    note = "No reading";
  } else if (!known) {
    note = "Not connected";
    noteColour = kAmber;
  } else {
    snprintf(value, sizeof(value), "%.0f", percent);
    arc = static_cast<int>(lroundf(percent));
    if (low) {
      note = "LOW";
      noteColour = kRed;
    }
  }
  setLabel(batteryGauge.value, value, known && low ? kRed : pal->text);
  setLabel(batteryGauge.detail, note, noteColour);
  setArc(batteryGauge.arc, arc, batteryColour());

  refreshBatteryPage();
}

uint32_t batteryPageOpenedMs = 0;

void uiOpenBatteryDetails() {
  batteryPageOpenedMs = millis();
  refreshBatteryPage();
  lv_obj_clear_flag(batteryPage, LV_OBJ_FLAG_HIDDEN);
  refreshOverlays();  // the gear buttons step aside for the Battery page
}

void uiCloseBatteryDetails() {
  lv_obj_add_flag(batteryPage, LV_OBJ_FLAG_HIDDEN);
  refreshOverlays();
}

void uiShowRear(bool fresh, float cm) {
  // Small changes in the distance don't redraw the screen
  bool changed = fresh != rear.fresh || (fresh && fabsf(cm - rear.cm) >= 0.5f);
  if (!changed) return;
  rear.fresh = fresh;
  rear.cm = cm;
  refreshRearPage();
}

void uiShowNav(bool fresh, const char *turn, int distM, const char *text, int remainingM, int minutes) {
  if (!fresh) {
    if (nav.shown) {
      nav.shown = false;
      setHidden(navBanner, true);
    }
    return;
  }

  std::string t = turn ? turn : "straight";
  std::string what = screenText(text ? text : "");
  bool arrive = t == "arrive";
  int dist = arrive ? -1 : distM;

  if (t != nav.turn) {
    nav.turn = t;
    lv_obj_invalidate(navIcon);
  }
  if (dist != nav.dist) {
    nav.dist = dist;
    lv_label_set_text(navDist, navDistanceText(dist).c_str());
  }
  if (what != nav.text) {
    nav.text = what;
    lv_label_set_text(navText, what.c_str());
    // Without a distance (arriving) the words start where the distance was
    lv_obj_set_x(navText, arrive ? 50 : 156);
    lv_obj_set_width(navText, kNavW - (arrive ? 50 : 156) - 84);
  }
  if (remainingM != nav.left || minutes != nav.minutes) {
    nav.left = remainingM;
    nav.minutes = minutes;
    std::string left = navDistanceText(remainingM);
    if (minutes >= 0) {
      char m[16];
      if (minutes >= 60) {
        snprintf(m, sizeof(m), "%d h %d min", minutes / 60, minutes % 60);
      } else {
        snprintf(m, sizeof(m), "%d min", minutes);
      }
      left += (left.empty() ? "" : "\n") + std::string(m);
    }
    lv_label_set_text(navLeft, left.c_str());
  }
  if (!nav.shown) {
    nav.shown = true;
    setHidden(navBanner, false);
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
    if (getLocalTime(&t, 0)) {
      char text[8];
      snprintf(text, sizeof(text), "%02d:%02d", t.tm_hour, t.tm_min);
      setLabel(clockLabel, text, pal->text);
      setLabel(clusterClock, text, pal->text);
      setLabel(rearClock, text, pal->text);
    }
  }

  // Back to the Cluster page a little after leaving the narrow road
  updatePage();

  // The Battery page closes by itself after a while, so the speed comes back
  if (!lv_obj_has_flag(batteryPage, LV_OBJ_FLAG_HIDDEN) && now - batteryPageOpenedMs > BATTERY_PAGE_TIMEOUT_MS) {
    uiCloseBatteryDetails();
  }
}
