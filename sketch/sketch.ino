#define LGFX_USE_V1
#include <Arduino.h>
#include <WiFi.h>
#include <sys/time.h>
#include <time.h>
#include <LovyanGFX.hpp>

// ---------------- Settings ----------------
#define WIFI_SSID    "Delta6"
#define WIFI_PASS    "bb2057756"
#define CLOCK_LABEL  "NORVI"
#define TZ_STRING    "<+0530>-5:30"

// Fallback time (used until NTP arrives)
#define EXAMPLE_YEAR   2026
#define EXAMPLE_MONTH  12
#define EXAMPLE_DAY    1
#define EXAMPLE_HOUR   12
#define EXAMPLE_MINUTE 0
#define EXAMPLE_SECOND 0

// Display pins
#define PIN_TFT_MOSI 11
#define PIN_TFT_SCLK 7
#define PIN_TFT_CS   12
#define PIN_TFT_DC   10
#define PIN_TFT_RST  9
#define PIN_TFT_BL   5

// Debug output to both UART0 and USB CDC
#define DBG(fmt, ...) do { Serial0.printf(fmt "\n", ##__VA_ARGS__); Serial.printf(fmt "\n", ##__VA_ARGS__); } while (0)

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
      cfg.pin_sclk    = PIN_TFT_SCLK;
      cfg.pin_mosi    = PIN_TFT_MOSI;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = PIN_TFT_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs           = PIN_TFT_CS;
      cfg.pin_rst          = PIN_TFT_RST;
      cfg.pin_busy         = -1;
      cfg.panel_width      = 240;
      cfg.panel_height     = 240;
      cfg.memory_width     = 240;
      cfg.memory_height    = 240;
      cfg.offset_x         = 0;
      cfg.offset_y         = 0;
      cfg.offset_rotation  = 0;
      cfg.readable         = false;
      cfg.invert           = true;
      cfg.rgb_order        = false;
      cfg.dlen_16bit       = false;
      cfg.bus_shared       = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = PIN_TFT_BL;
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

// ---------------- Geometry / colours ----------------
static const float CX = 120.0f, CY = 120.0f;
static const float DEG2RAD = 0.017453292519943295f;

// Date window
static const int DATE_X = 71, DATE_Y = 154, DATE_W = 98, DATE_H = 24;

static inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}
static const uint32_t COL_BLACK = 0x000000u;
static const uint32_t COL_WHITE = 0xFFFFFFu;

static const uint32_t COL_NAVY    = (10u << 16) | (14u << 8) | 34u;
static const uint32_t COL_CYAN    = (0u << 16) | (212u << 8) | 255u;
static const uint32_t COL_MAGENTA = (214u << 16) | (70u << 8) | 255u;
static const uint32_t COL_HOUR    = (235u << 16) | (240u << 8) | 255u;

// Theme gradient by x (bright and dim)
static uint32_t themeCol(float x) {
  if (x < 0) x = 0; if (x > 239) x = 239;
  float t = x / 239.0f;
  return rgb((uint8_t)(214.0f * t), (uint8_t)(212.0f - 142.0f * t), 255);
}
static uint32_t dimCol(float x) {
  if (x < 0) x = 0; if (x > 239) x = 239;
  float t = x / 239.0f;
  return rgb((uint8_t)(70.0f * t), (uint8_t)(60.0f - 25.0f * t), 90);
}

// Point at angle (0 = 12 o'clock, clockwise) and radius
static inline void polar(float ang, float r, float &x, float &y) {
  float a = ang * DEG2RAD;
  x = CX + sinf(a) * r;
  y = CY - cosf(a) * r;
}

// ---------------- Clock state ----------------
static bool paused   = false;   // redraws paused (during NTP sync)
static bool needFull = true;    // full redraw requested

static bool haveHands = false;  // hands currently drawn
static int  lastSec = -1;
static int  lastMin = -1;
static int  lastHr  = -1;       // 0..11
static int  lastDayKey = -1;
static float oldSecA = 0, oldMinA = 0, oldHrA = 0;

// Fallback time bookkeeping
static time_t   fallbackEpoch = 0;
static uint32_t fallbackMs    = 0;

// ---------------- Ticks ----------------
static void drawTick(int i, bool lit, bool eraseFirst) {
  float ang = i * 6.0f;
  bool hourTick = (i % 5) == 0;
  float r0 = hourTick ? 100.0f : 108.0f;
  float r1 = 116.0f;
  float w0 = hourTick ? 1.2f : 0.7f;
  float w1 = hourTick ? 1.8f : 0.7f;
  float x0, y0, x1, y1;
  polar(ang, r0, x0, y0);
  polar(ang, r1, x1, y1);
  float mx = (x0 + x1) * 0.5f;
  if (eraseFirst && !hourTick) tft.drawWedgeLine(x0, y0, x1, y1, w0 + 1.6f, w1 + 1.6f, COL_BLACK);
  uint32_t col = (hourTick || lit) ? themeCol(mx) : dimCol(mx);
  tft.drawWedgeLine(x0, y0, x1, y1, w0, w1, col);
}

static void drawRing(int sec, bool eraseFirst) {
  for (int i = 0; i < 60; i++) drawTick(i, i <= sec, eraseFirst);
}

// ---------------- Static text ----------------
static void drawNumerals() {
  tft.setFont(&fonts::FreeSansBold9pt7b);
  tft.setTextColor(COL_WHITE);
  tft.setTextDatum(textdatum_t::middle_center);
  tft.drawString("12", 120, 38);
  tft.drawString("3", 202, 120);
  tft.drawString("6", 120, 202);
  tft.drawString("9", 38, 120);
}

static void drawLabel() {
  tft.setFont(&fonts::Font2);
  tft.setTextColor(COL_CYAN);
  tft.setTextDatum(textdatum_t::middle_center);
  tft.drawString(CLOCK_LABEL, 120, 82);
}

static void drawDate(const tm &t, bool fillBg) {
  static const char *DOW[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  static const char *MON[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                              "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
  char buf[20];
  snprintf(buf, sizeof(buf), "%s %02d %s", DOW[t.tm_wday % 7], t.tm_mday, MON[t.tm_mon % 12]);
  if (fillBg) tft.fillRect(DATE_X, DATE_Y, DATE_W, DATE_H, COL_NAVY);
  tft.drawRect(DATE_X, DATE_Y, DATE_W, DATE_H, themeCol(120));
  tft.setFont(&fonts::Font2);
  tft.setTextColor(COL_WHITE);
  tft.setTextDatum(textdatum_t::middle_center);
  tft.drawString(buf, 120, 166);
}

static void drawHub() {
  tft.fillSmoothCircle(120, 120, 9, COL_MAGENTA);
  tft.fillSmoothCircle(120, 120, 3, COL_BLACK);
}

// ---------------- Hands ----------------
enum { H_HOUR = 0, H_MIN = 1, H_SEC = 2 };

// Anti-aliased tapered wedge
static void wedgeAA(float ang, float r0, float r1, float w0, float w1, uint32_t col) {
  float x0, y0, x1, y1;
  polar(ang, r0, x0, y0);
  polar(ang, r1, x1, y1);
  tft.drawWedgeLine(x0, y0, x1, y1, w0, w1, col);
}

// Solid (two triangles) tapered wedge for the date box
static void wedgeSolid(float ang, float r0, float r1, float w0, float w1, uint32_t col, float pad) {
  float dir = (r1 > r0) ? 1.0f : -1.0f;
  r0 -= dir * pad;
  r1 += dir * pad;
  float x0, y0, x1, y1;
  polar(ang, r0, x0, y0);
  polar(ang, r1, x1, y1);
  float a = ang * DEG2RAD;
  float nx = cosf(a), ny = sinf(a);
  int ax = lroundf(x0 + nx * w0), ay = lroundf(y0 + ny * w0);
  int bx = lroundf(x0 - nx * w0), by = lroundf(y0 - ny * w0);
  int cx = lroundf(x1 + nx * w1), cy = lroundf(y1 + ny * w1);
  int dx = lroundf(x1 - nx * w1), dy = lroundf(y1 - ny * w1);
  tft.fillTriangle(ax, ay, bx, by, cx, cy, col);
  tft.fillTriangle(bx, by, dx, dy, cx, cy, col);
}

static void piece(float ang, float r0, float r1, float w0, float w1,
                  uint32_t col, float pad, bool solid) {
  if (solid) wedgeSolid(ang, r0, r1, w0 + pad, w1 + pad, col, pad);
  else       wedgeAA(ang, r0, r1, w0 + pad, w1 + pad, col);
}

// Draw (or erase, via pad > 0) one hand in the current clip region
static void handShape(int kind, float ang, uint32_t col, float pad, bool solid) {
  switch (kind) {
    case H_HOUR:
      piece(ang, 15.0f, 54.0f, 3.2f, 1.2f, col, pad, solid);
      break;
    case H_MIN:
      piece(ang, 14.5f, 80.0f, 2.7f, 1.0f, col, pad, solid);
      break;
    default: {
      piece(ang, 13.0f, 96.0f, 1.05f, 0.8f, col, pad, solid);     // forward piece
      piece(ang, -13.0f, -24.0f, 1.1f, 1.1f, col, pad, solid);    // tail stub
      float tx, ty;
      polar(ang, -24.0f, tx, ty);
      int ix = lroundf(tx), iy = lroundf(ty);
      if (solid || pad > 0) tft.fillCircle(ix, iy, 3 + (int)lroundf(pad), col);
      else                  tft.fillSmoothCircle(ix, iy, 3, col);
      break;
    }
  }
}

struct Rect { int x, y, w, h; };
static const Rect REGIONS[5] = {
  {0, 0, 240, DATE_Y},                                   // above the date box
  {0, DATE_Y + DATE_H, 240, 240 - DATE_Y - DATE_H},      // below it
  {0, DATE_Y, DATE_X, DATE_H},                           // left of it
  {DATE_X + DATE_W, DATE_Y, 240 - DATE_X - DATE_W, DATE_H}, // right of it
  {DATE_X, DATE_Y, DATE_W, DATE_H}                       // inside it
};

static uint32_t handColor(int kind) {
  return kind == H_HOUR ? COL_HOUR : (kind == H_MIN ? COL_CYAN : COL_MAGENTA);
}

// Draw or erase a hand in all 5 clip regions
static void paintHand(int kind, float ang, bool erase) {
  const float PAD = 1.6f;
  for (int i = 0; i < 5; i++) {
    bool solid = (i == 4);
    tft.setClipRect(REGIONS[i].x, REGIONS[i].y, REGIONS[i].w, REGIONS[i].h);
    uint32_t col = erase ? (solid ? COL_NAVY : COL_BLACK) : handColor(kind);
    handShape(kind, ang, col, erase ? PAD : 0.0f, solid);
  }
  tft.clearClipRect();
}

// ---------------- Geometry helpers ----------------
// Does a hand (from -tail to len) pass near the date box (6 px margin)?
static bool hitsDate(float ang, float len, float tail) {
  float a = ang * DEG2RAD;
  float s = sinf(a), c = cosf(a);
  const float M = 6.0f;
  for (float r = -tail; r <= len; r += 2.0f) {
    float x = CX + s * r, y = CY - c * r;
    if (x >= DATE_X - M && x <= DATE_X + DATE_W + M &&
        y >= DATE_Y - M && y <= DATE_Y + DATE_H + M) return true;
  }
  return false;
}

static float ptSegDist(float px, float py, float ax, float ay, float bx, float by) {
  float vx = bx - ax, vy = by - ay;
  float l2 = vx * vx + vy * vy;
  float t = (l2 > 0) ? ((px - ax) * vx + (py - ay) * vy) / l2 : 0;
  if (t < 0) t = 0; if (t > 1) t = 1;
  float qx = ax + t * vx - px, qy = ay + t * vy - py;
  return sqrtf(qx * qx + qy * qy);
}

static bool segsIntersect(float ax, float ay, float bx, float by,
                          float cx, float cy, float dx, float dy) {
  float d1 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
  float d2 = (bx - ax) * (dy - ay) - (by - ay) * (dx - ax);
  float d3 = (dx - cx) * (ay - cy) - (dy - cy) * (ax - cx);
  float d4 = (dx - cx) * (by - cy) - (dy - cy) * (bx - cx);
  return ((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0));
}

static float segSegDist(float ax, float ay, float bx, float by,
                        float cx, float cy, float dx, float dy) {
  if (segsIntersect(ax, ay, bx, by, cx, cy, dx, dy)) return 0;
  float m = ptSegDist(ax, ay, cx, cy, dx, dy);
  m = fminf(m, ptSegDist(bx, by, cx, cy, dx, dy));
  m = fminf(m, ptSegDist(cx, cy, ax, ay, bx, by));
  m = fminf(m, ptSegDist(dx, dy, ax, ay, bx, by));
  return m;
}

// Did the old second hand (forward + tail) touch a hand segment h0..h1 of half-width hw?
static bool secCrossesHand(float secAng, float handAng, float h0, float h1, float hw) {
  float hx0, hy0, hx1, hy1;
  polar(handAng, h0, hx0, hy0);
  polar(handAng, h1, hx1, hy1);
  float sx0, sy0, sx1, sy1;
  float limit = hw + 1.05f + 1.6f + 1.5f;
  polar(secAng, 13.0f, sx0, sy0);
  polar(secAng, 96.0f, sx1, sy1);
  if (segSegDist(sx0, sy0, sx1, sy1, hx0, hy0, hx1, hy1) < limit) return true;
  polar(secAng, -13.0f, sx0, sy0);
  polar(secAng, -24.0f, sx1, sy1);
  return segSegDist(sx0, sy0, sx1, sy1, hx0, hy0, hx1, hy1) < limit + 3.0f;
}

// ---------------- Frame rendering ----------------
static void renderFrame(const tm &t, bool full) {
  int ss = t.tm_sec, mm = t.tm_min, hh = t.tm_hour % 12;
  int dayKey = t.tm_year * 400 + t.tm_yday;
  float secA = ss * 6.0f, minA = mm * 6.0f, hrA = hh * 30.0f;

  bool minuteChanged = full || !haveHands || mm != lastMin || hh != lastHr;
  bool dayChanged    = full || dayKey != lastDayKey;

  tft.startWrite();

  // Ticks
  if (full) {
    tft.fillScreen(COL_BLACK);
    drawRing(ss, false);
    drawHub();                                  // hub painted once per full redraw
  } else if (ss < lastSec) {
    drawRing(ss, true);                         // seconds wrapped: whole ring
  } else {
    for (int i = lastSec + 1; i <= ss; i++) drawTick(i, true, true);  // newly lit ticks
  }

  bool oldDrawn = haveHands && !full;

  // Does the date need to be redrawn?
  bool dateRedraw = dayChanged;
  if (!dateRedraw && oldDrawn) {
    if (hitsDate(oldSecA, 96, 24) || hitsDate(secA, 96, 24)) dateRedraw = true;
    if (minuteChanged &&
        (hitsDate(oldMinA, 80, 0) || hitsDate(minA, 80, 0) ||
         hitsDate(oldHrA, 54, 0)  || hitsDate(hrA, 54, 0))) dateRedraw = true;
  }

  // Did the old second hand cross the hour/minute hands?
  bool crossed = false;
  if (oldDrawn && !minuteChanged) {
    crossed = secCrossesHand(oldSecA, oldHrA, 15.0f, 54.0f, 3.2f) ||
              secCrossesHand(oldSecA, oldMinA, 14.5f, 80.0f, 2.7f);
  }

  // Erase old hands
  if (oldDrawn) {
    paintHand(H_SEC, oldSecA, true);
    if (minuteChanged) {
      paintHand(H_HOUR, oldHrA, true);
      paintHand(H_MIN, oldMinA, true);
    }
  }

  // Numerals, label, date
  drawNumerals();
  drawLabel();
  if (dateRedraw) drawDate(t, dayChanged);

  // Hour/minute hands only when needed
  if (minuteChanged || crossed || dateRedraw) {
    paintHand(H_HOUR, hrA, false);
    paintHand(H_MIN, minA, false);
  }
  paintHand(H_SEC, secA, false);

  tft.endWrite();

  haveHands = true;
  lastSec = ss; lastMin = mm; lastHr = hh; lastDayKey = dayKey;
  oldSecA = secA; oldMinA = minA; oldHrA = hrA;
}

static void updateClock() {
  if (paused) return;
  time_t now = time(nullptr);
  tm t;
  localtime_r(&now, &t);
  if (!needFull && t.tm_sec == lastSec) return;   // redraw only when the second changes
  bool full = needFull;
  needFull = false;
  renderFrame(t, full);
}

// ---------------- Time ----------------
static void setSystemTime(time_t sec) {
  timeval tv = { sec, 0 };
  settimeofday(&tv, nullptr);
}

// Fallback time from EXAMPLE_* defines, ticking from millis()
static void initFallbackTime() {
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
  fallbackEpoch = mktime(&t);
  fallbackMs = millis();
  setSystemTime(fallbackEpoch);
}

static void restoreFallbackTime() {
  setSystemTime(fallbackEpoch + (time_t)((millis() - fallbackMs) / 1000UL));
}

// ---------------- Wi-Fi / NTP state machine ----------------
enum WState { W_CONNECTING, W_SYNCING, W_SYNCED, W_RETRY_WAIT };
static WState wstate = W_CONNECTING;
static uint32_t wstart = 0;

static const uint32_t CONNECT_TIMEOUT_MS = 20000;
static const uint32_t SYNC_TIMEOUT_MS    = 15000;
static const uint32_t RETRY_WAIT_MS      = 60000;

static void startWifi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  wstate = W_CONNECTING;
  wstart = millis();
  DBG("WiFi: connecting to %s", WIFI_SSID);
}

static void wifiFail(bool restoreTime) {
  WiFi.disconnect();
  if (restoreTime) restoreFallbackTime();
  paused = false;
  needFull = true;
  wstate = W_RETRY_WAIT;
  wstart = millis();
  DBG("WiFi/NTP failed, retry in %lu s", RETRY_WAIT_MS / 1000UL);
}

static void wifiTask() {
  uint32_t now = millis();
  switch (wstate) {
    case W_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        DBG("WiFi: connected, IP %s", WiFi.localIP().toString().c_str());
        setSystemTime(946684800);          // known-old time so NTP arrival is detectable
        paused = true;
        configTzTime(TZ_STRING, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        wstate = W_SYNCING;
        wstart = now;
      } else if (now - wstart > CONNECT_TIMEOUT_MS) {
        DBG("WiFi: connect timeout");
        wifiFail(false);
      }
      break;

    case W_SYNCING:
      if (time(nullptr) > 1600000000) {
        DBG("NTP: synced");
        paused = false;
        needFull = true;
        wstate = W_SYNCED;                 // keep Wi-Fi on
      } else if (now - wstart > SYNC_TIMEOUT_MS) {
        DBG("NTP: timeout");
        wifiFail(true);
      }
      break;

    case W_SYNCED:
      break;

    case W_RETRY_WAIT:
      if (now - wstart >= RETRY_WAIT_MS) startWifi();
      break;
  }
}

// ---------------- Arduino ----------------
void setup() {
  Serial0.begin(115200);
  Serial.begin(115200);

  tft.init();
  tft.setRotation(0);
  tft.setBrightness(255);
  tft.fillScreen(COL_BLACK);

  initFallbackTime();
  startWifi();
}

void loop() {
  wifiTask();
  updateClock();
  delay(2);
}
