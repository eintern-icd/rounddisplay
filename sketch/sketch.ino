#define LGFX_USE_V1
#include <Arduino.h>
#include <WiFi.h>
#include <sys/time.h>
#include <time.h>
#include <LovyanGFX.hpp>

// ---------------- Settings ----------------
#define WIFI_SSID     "Delta6"
#define WIFI_PASS     "bb2057756"
#define CLOCK_LABEL   "NORVI"
#define TZ_STRING     "<+0530>-5:30"

// Fallback time (local), used until NTP arrives
#define EXAMPLE_YEAR   2026
#define EXAMPLE_MONTH  12
#define EXAMPLE_DAY    1
#define EXAMPLE_HOUR   12
#define EXAMPLE_MINUTE 0
#define EXAMPLE_SECOND 0

// Display pins
#define PIN_MOSI 11
#define PIN_SCLK 7
#define PIN_CS   12
#define PIN_DC   10
#define PIN_RST  9
#define PIN_BL   5

// Debug to both UART0 and USB CDC
#define DBG(...) do { Serial0.printf(__VA_ARGS__); Serial.printf(__VA_ARGS__); } while (0)

// ---------------- Display driver ----------------
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Light_PWM    _light;
public:
  LGFX() {
    {
      auto cfg = _bus.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = 40000000;
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = true;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = PIN_SCLK;
      cfg.pin_mosi    = PIN_MOSI;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = PIN_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs       = PIN_CS;
      cfg.pin_rst      = PIN_RST;
      cfg.pin_busy     = -1;
      cfg.panel_width  = 240;
      cfg.panel_height = 240;
      cfg.offset_x     = 0;
      cfg.offset_y     = 0;
      cfg.readable     = false;
      cfg.invert       = true;
      cfg.rgb_order    = false;
      cfg.bus_shared   = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = PIN_BL;
      cfg.invert      = false;
      cfg.freq        = 12000;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};

static LGFX tft;

// ---------------- Colours ----------------
static inline uint16_t C565(uint8_t r, uint8_t g, uint8_t b) {
  return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}
static const uint16_t COL_BLACK   = 0x0000;
static const uint16_t COL_WHITE   = 0xFFFF;
static const uint16_t COL_NAVY    = C565(10, 14, 34);
static const uint16_t COL_CYAN    = C565(0, 212, 255);
static const uint16_t COL_MAGENTA = C565(214, 70, 255);
static const uint16_t COL_HOUR    = C565(235, 240, 255);

// Theme gradient by x (bright / dim)
static uint16_t themeAt(float x) {
  float t = constrain(x, 0.0f, 239.0f) / 239.0f;
  return C565((uint8_t)(214 * t), (uint8_t)(212 - 142 * t), 255);
}
static uint16_t themeDimAt(float x) {
  float t = constrain(x, 0.0f, 239.0f) / 239.0f;
  return C565((uint8_t)(70 * t), (uint8_t)(60 - 25 * t), 90);
}

// ---------------- Geometry ----------------
static const int CX = 120, CY = 120;
static const int DX = 71, DY = 154, DW = 98, DH = 24;   // date box

static inline float rad(float deg) { return deg * (float)PI / 180.0f; }
static inline float px(float ang, float r) { return CX + r * sinf(rad(ang)); }
static inline float py(float ang, float r) { return CY - r * cosf(rad(ang)); }

// Anti-aliased wedge, or solid quad (two triangles) when solid==true
static void wedge(float ang, float r0, float r1, float w0, float w1, uint16_t col, bool solid) {
  float ax = px(ang, r0), ay = py(ang, r0);
  float bx = px(ang, r1), by = py(ang, r1);
  if (!solid) {
    tft.drawWedgeLine(ax, ay, bx, by, w0, w1, col);
  } else {
    float nx = cosf(rad(ang)), ny = sinf(rad(ang));   // perpendicular
    int x0 = lroundf(ax + nx * w0), y0 = lroundf(ay + ny * w0);
    int x1 = lroundf(ax - nx * w0), y1 = lroundf(ay - ny * w0);
    int x2 = lroundf(bx - nx * w1), y2 = lroundf(by - ny * w1);
    int x3 = lroundf(bx + nx * w1), y3 = lroundf(by + ny * w1);
    tft.fillTriangle(x0, y0, x1, y1, x2, y2, col);
    tft.fillTriangle(x0, y0, x2, y2, x3, y3, col);
  }
}

// ---------------- Hit tests ----------------
// Sample the hand every 2 px; true if any sample is inside rect grown by margin
static bool sampleHit(float ang, float len, float tail, int rx, int ry, int rw, int rh, int margin) {
  for (float d = -tail; d <= len; d += 2.0f) {
    float x = px(ang, d), y = py(ang, d);
    if (x >= rx - margin && x <= rx + rw + margin && y >= ry - margin && y <= ry + rh + margin) return true;
  }
  return false;
}
static bool hitsDate(float ang, float len, float tail) {
  return sampleHit(ang, len, tail, DX, DY, DW, DH, 6);
}
// Does the hand touch the label or a numeral?
static bool nearText(float ang, float len) {
  return sampleHit(ang, len, 0, 98, 72, 44, 20, 2) ||
         sampleHit(ang, len, 0, 106, 30, 28, 16, 2) ||
         sampleHit(ang, len, 0, 186, 110, 32, 20, 2) ||
         sampleHit(ang, len, 0, 106, 194, 28, 16, 2) ||
         sampleHit(ang, len, 0, 22, 110, 32, 20, 2);
}

// Segment-to-segment distance helpers
static float ptSegDist(float x, float y, float ax, float ay, float bx, float by) {
  float dx = bx - ax, dy = by - ay;
  float l2 = dx * dx + dy * dy;
  float u = (l2 > 0) ? ((x - ax) * dx + (y - ay) * dy) / l2 : 0;
  u = constrain(u, 0.0f, 1.0f);
  float qx = ax + u * dx - x, qy = ay + u * dy - y;
  return sqrtf(qx * qx + qy * qy);
}
static float crossP(float ax, float ay, float bx, float by, float cx, float cy) {
  return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}
static float segSegDist(float ax, float ay, float bx, float by, float cx, float cy, float dx, float dy) {
  float d1 = crossP(cx, cy, dx, dy, ax, ay), d2 = crossP(cx, cy, dx, dy, bx, by);
  float d3 = crossP(ax, ay, bx, by, cx, cy), d4 = crossP(ax, ay, bx, by, dx, dy);
  if (d1 * d2 < 0 && d3 * d4 < 0) return 0;
  float m = ptSegDist(ax, ay, cx, cy, dx, dy);
  m = fminf(m, ptSegDist(bx, by, cx, cy, dx, dy));
  m = fminf(m, ptSegDist(cx, cy, ax, ay, bx, by));
  m = fminf(m, ptSegDist(dx, dy, ax, ay, bx, by));
  return m;
}
// Did the (old) second hand pass close to a hour/minute hand?
static bool secCrossesHand(float secAng, float handAng, float handLen) {
  float d = segSegDist(px(secAng, -24), py(secAng, -24), px(secAng, 96), py(secAng, 96),
                       px(handAng, 15), py(handAng, 15), px(handAng, handLen), py(handAng, handLen));
  return d < 5.0f;
}

// ---------------- Drawing ----------------
// Clip regions: above, below, left, right of date box, and inside it
struct Region { int16_t x, y, w, h; bool inside; };
static const Region REG[5] = {
  {0, 0, 240, DY, false},
  {0, DY + DH, 240, 240 - DY - DH, false},
  {0, DY, DX, DH, false},
  {DX + DW, DY, 240 - DX - DW, DH, false},
  {DX, DY, DW, DH, true}
};

// kind: 0 hour, 1 minute, 2 second
static void drawHand(int kind, float ang, bool erase) {
  float e = erase ? 1.6f : 0.0f;
  for (int i = 0; i < 5; i++) {
    const Region &r = REG[i];
    bool solid = r.inside;
    uint16_t col;
    if (erase) col = solid ? COL_NAVY : COL_BLACK;
    else col = (kind == 0) ? COL_HOUR : (kind == 1) ? COL_CYAN : COL_MAGENTA;
    tft.setClipRect(r.x, r.y, r.w, r.h);
    if (kind == 0) {
      wedge(ang, 15, 54, 3.2f + e, 1.2f + e, col, solid);
    } else if (kind == 1) {
      wedge(ang, 14.5f, 80, 2.7f + e, 1.0f + e, col, solid);
    } else {
      wedge(ang, 13, 96, 1.05f + e, 0.8f + e, col, solid);     // forward piece
      wedge(ang, -13, -24, 1.1f + e, 1.1f + e, col, solid);    // tail stub
      int tx = lroundf(px(ang, -24)), ty = lroundf(py(ang, -24));
      if (erase) tft.fillCircle(tx, ty, 5, col);
      else if (solid) tft.fillCircle(tx, ty, 3, col);
      else tft.fillSmoothCircle(tx, ty, 3, col);
    }
  }
  tft.clearClipRect();
}

// One tick of the 60-tick ring
static void drawTick(int i, bool lit) {
  float ang = i * 6.0f;
  bool hourTick = (i % 5 == 0);
  float mx = px(ang, hourTick ? 108 : 112);
  if (hourTick) {
    tft.drawWedgeLine(px(ang, 100), py(ang, 100), px(ang, 116), py(ang, 116), 1.2f, 1.8f, themeAt(mx));
  } else {
    uint16_t col = lit ? themeAt(mx) : themeDimAt(mx);
    tft.drawWedgeLine(px(ang, 108), py(ang, 108), px(ang, 116), py(ang, 116), 0.7f, 0.7f, col);
  }
}

// Whole ring: minute ticks lit up to and including sec
static void drawRing(int sec) {
  for (int i = 0; i < 60; i++) {
    if (i % 5 != 0) {   // clear old (possibly bright) minute tick first
      float ang = i * 6.0f;
      tft.drawWedgeLine(px(ang, 108), py(ang, 108), px(ang, 116), py(ang, 116), 2.3f, 2.3f, COL_BLACK);
    }
    drawTick(i, i <= sec);
  }
}

// Numerals and label
static void drawLabels() {
  tft.setTextDatum(textdatum_t::middle_center);
  tft.setFont(&fonts::FreeSansBold9pt7b);
  tft.setTextColor(COL_WHITE);
  tft.drawString("12", 120, 38);
  tft.drawString("3", 202, 120);
  tft.drawString("6", 120, 202);
  tft.drawString("9", 38, 120);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(COL_CYAN);
  tft.drawString(CLOCK_LABEL, 120, 82);
}

// Date window; fill only on first draw / day change
static void drawDate(bool fill, const tm &t) {
  if (fill) tft.fillRect(DX, DY, DW, DH, COL_NAVY);
  tft.drawRect(DX, DY, DW, DH, themeAt(120));
  char buf[20];
  strftime(buf, sizeof(buf), "%a %d %b", &t);
  for (char *p = buf; *p; p++) *p = toupper((unsigned char)*p);
  tft.setTextDatum(textdatum_t::middle_center);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(COL_WHITE);
  tft.drawString(buf, 120, 166);
}

// ---------------- Clock state ----------------
static bool clockPaused = false;
static bool needFull = true;
static time_t lastEpoch = 0;
static int lastSec = 0, lastMin = 0, lastHour = 0, lastDay = 0;

static void drawFrame(bool full) {
  time_t now = time(nullptr);
  tm t;
  localtime_r(&now, &t);
  int sec = t.tm_sec, mn = t.tm_min, hr = t.tm_hour % 12;

  tft.startWrite();
  if (full) {
    tft.fillScreen(COL_BLACK);
    drawRing(sec);
    tft.fillSmoothCircle(CX, CY, 9, COL_MAGENTA);   // hub: once per full redraw
    tft.fillCircle(CX, CY, 3, COL_BLACK);
    drawLabels();
    drawDate(true, t);
    drawHand(0, hr * 30.0f, false);
    drawHand(1, mn * 6.0f, false);
    drawHand(2, sec * 6.0f, false);
  } else {
    bool minCh = (mn != lastMin) || (hr != lastHour);
    bool dayCh = (t.tm_mday != lastDay);
    float oSec = lastSec * 6.0f, oMin = lastMin * 6.0f, oHour = lastHour * 30.0f;
    float nSec = sec * 6.0f,     nMin = mn * 6.0f,      nHour = hr * 30.0f;

    // Ticks: only new ones, whole ring on wrap
    if (sec < lastSec) drawRing(sec);
    else for (int i = lastSec + 1; i <= sec; i++) drawTick(i, true);

    // Did the old second hand cross hour/minute hands (damaging them)?
    bool crossed = secCrossesHand(oSec, oMin, 80) || secCrossesHand(oSec, oHour, 54);

    // Erase old hands
    drawHand(2, oSec, true);
    if (minCh) {
      drawHand(0, oHour, true);
      drawHand(1, oMin, true);
    }

    drawLabels();

    // Date text needed?
    bool needDate = dayCh || hitsDate(oSec, 96, 24) || hitsDate(nSec, 96, 24);
    if (minCh) {
      needDate = needDate || hitsDate(oMin, 80, 0) || hitsDate(nMin, 80, 0) ||
                 hitsDate(oHour, 54, 0) || hitsDate(nHour, 54, 0);
    }
    if (needDate) drawDate(dayCh, t);

    // Text was redrawn over the hands: repaint them if they touch it
    bool textOver = nearText(nMin, 80) || nearText(nHour, 54);

    if (minCh || crossed || needDate || textOver) {
      drawHand(0, nHour, false);
      drawHand(1, nMin, false);
    }
    drawHand(2, nSec, false);
  }
  tft.endWrite();

  lastSec = sec; lastMin = mn; lastHour = hr; lastDay = t.tm_mday;
}

static void updateClock() {
  if (clockPaused) return;
  time_t now = time(nullptr);
  if (!needFull && now == lastEpoch) return;   // redraw only when the second changes
  lastEpoch = now;
  drawFrame(needFull);
  needFull = false;
}

// ---------------- Fallback time ----------------
static time_t   fbEpoch = 0;
static uint32_t fbMs = 0;

static void applyFallbackTime() {
  struct timeval tv;
  tv.tv_sec = fbEpoch + (millis() - fbMs) / 1000;
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
}

static void setFallbackTime() {
  setenv("TZ", TZ_STRING, 1);
  tzset();
  tm t = {};
  t.tm_year = EXAMPLE_YEAR - 1900;
  t.tm_mon  = EXAMPLE_MONTH - 1;
  t.tm_mday = EXAMPLE_DAY;
  t.tm_hour = EXAMPLE_HOUR;
  t.tm_min  = EXAMPLE_MINUTE;
  t.tm_sec  = EXAMPLE_SECOND;
  t.tm_isdst = -1;
  fbEpoch = mktime(&t);   // local time via TZ
  fbMs = millis();
  applyFallbackTime();
}

// ---------------- Wi-Fi / NTP state machine ----------------
enum WifiState { W_CONNECTING, W_SYNCING, W_SYNCED, W_RETRY_WAIT };
static WifiState wstate = W_CONNECTING;
static uint32_t wstart = 0;

static void startConnect() {
  DBG("WiFi: connecting to %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  wstate = W_CONNECTING;
  wstart = millis();
}

// Give up: drop Wi-Fi, restore fallback time if needed, resume clock, retry later
static void wifiTimeout(bool restoreTime) {
  DBG("WiFi: timeout (%s)\n", restoreTime ? "NTP" : "connect");
  WiFi.disconnect(true);
  if (restoreTime) applyFallbackTime();
  clockPaused = false;
  needFull = true;
  wstate = W_RETRY_WAIT;
  wstart = millis();
}

static void wifiTask() {
  uint32_t now = millis();
  switch (wstate) {
    case W_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        DBG("WiFi: connected, IP %s\n", WiFi.localIP().toString().c_str());
        struct timeval tv = {946684800, 0};   // so NTP arrival is detectable
        settimeofday(&tv, nullptr);
        clockPaused = true;
        configTzTime(TZ_STRING, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        wstate = W_SYNCING;
        wstart = now;
      } else if (now - wstart > 20000) {
        wifiTimeout(false);
      }
      break;

    case W_SYNCING:
      if (time(nullptr) > 1600000000) {
        DBG("NTP: synced\n");
        clockPaused = false;
        needFull = true;      // restart clock with full redraw
        wstate = W_SYNCED;    // keep Wi-Fi on
      } else if (now - wstart > 15000) {
        wifiTimeout(true);
      }
      break;

    case W_SYNCED:
      break;

    case W_RETRY_WAIT:
      if (now - wstart > 60000) startConnect();
      break;
  }
}

// ---------------- Arduino ----------------
void setup() {
  Serial0.begin(115200);
  Serial.begin(115200);
  DBG("RoundDisplay analog clock\n");

  tft.init();
  tft.setRotation(0);
  tft.setBrightness(255);
  tft.fillScreen(COL_BLACK);

  setFallbackTime();
  needFull = true;
  startConnect();
}

void loop() {
  wifiTask();
  updateClock();
  delay(2);
}
