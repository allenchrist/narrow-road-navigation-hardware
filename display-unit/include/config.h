#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and fill it in"
#endif

// ── Server ──────────────────────────────────────────────────────────────────
// For a server on your laptop: SERVER_USE_TLS 0, SERVER_HOST the laptop's
// address on the hotspot, SERVER_PORT 5000.
#define SERVER_HOST "narrow-road-navigation-ckml.onrender.com"
#define SERVER_PORT 443
#define SERVER_USE_TLS 1

// ── Clock ───────────────────────────────────────────────────────────────────
#define TIME_ZONE_OFFSET_S (5 * 3600 + 30 * 60)  // India, UTC+5:30
#define NTP_SERVER "pool.ntp.org"

// ── Other units on the hotspot ──────────────────────────────────────────────
// The main unit's heading and the health unit's readings arrive as small UDP
// broadcasts on this port. Older than the times below and the screen stops
// showing them.
#define LOCAL_UDP_PORT 4210
#define LOCAL_HEADING_FRESH_MS 2000
#define HEALTH_FRESH_MS 5000

// ── Map ─────────────────────────────────────────────────────────────────────
// Pixels per metre: closer in a narrow road or at an alert, where lanes are
// only a few metres wide, like the website's map zooming in
#define MAP_SCALE_CLOSE 6.0f
#define MAP_SCALE_GHAT 2.2f  // the next hairpin can be 250 m ahead
#define MAP_SCALE_NORMAL 1.6f

// Danger alerts flash their border this often, since there's no sound
#define ALERT_FLASH_MS 450

// ── Pages ───────────────────────────────────────────────────────────────────
// The Cluster page (speed, fuel, battery) shows on ordinary roads. The
// Narrow Road page opens by itself at a narrow road's entrance, inside one,
// or whenever there's an alert to show, and stays this long after the car
// leaves, so it doesn't flick back and forth at the road's edge.
#define NARROW_PAGE_HOLD_MS 3000
// The speed dial's top speed, in km/h
#define CLUSTER_MAX_KMH 120

// The Battery page goes back to the Cluster page by itself after this long
#define BATTERY_PAGE_TIMEOUT_MS 30000

// ── Gear and the Rear view page ─────────────────────────────────────────────
// Touching R on the Cluster page (or the R button on the Narrow Road page)
// opens the Rear view page, which shows the Rear-View Sensor's distance.
// Touching D or N goes back. The sensor broadcasts on LOCAL_UDP_PORT; older
// than this and the page says the sensor isn't found.
#define REAR_FRESH_MS 1500
// Warning zones in cm: the same as the Rear-View Sensor's
#define REAR_ZONE_CAUTION_CM 150
#define REAR_ZONE_WARNING_CM 100
#define REAR_ZONE_DANGER_CM 50
#define REAR_ZONE_STOP_CM 30

// ── Turn-by-turn from the Drive Pulse app ───────────────────────────────────
// While the app is navigating with its Navigate screen open, the phone sends
// the next turn on LOCAL_UDP_PORT every second, and a banner across the top
// of the Cluster page shows it. Older than this and the banner hides (the
// app also says when it stops).
#define NAV_FRESH_MS 4000
