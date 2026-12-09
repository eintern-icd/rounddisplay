#define LGFX_USE_V1
#include <Arduino.h>
#include <WiFi.h>
#include <sys/time.h>
#include <time.h>
#include <LovyanGFX.hpp>

// ===================== SETTINGS =====================
#define WIFI_SSID     "Delta6"
#define WIFI_PASS     "bb2057756"
#define CLOCK_LABEL   "NORVI"
#define TZ_STRING     "<+0530>-5:30"

// Fallback time used until NTP answers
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

// Print to both UART0 and USB-CDC
#define DBG(...) do { Serial0.printf(__VA_ARGS__); Serial.printf(__VA_ARGS__); } while (0)

// ===================== DISPLAY =====================
class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_GC9A01 _panel;
  lgfx::Bus_SPI      _bus;
  lgfx::Light_PWM    _light;
public:
  LGFX() {
    {
      auto c = _bus.config();
      c.spi_host    = SPI2_HOST;
      c.spi_mode    = 0;
      c.freq_write  = 40000000;
      c.freq_read   = 16000000;
      c.spi_3wire   = true;
      c.use_lock    = true;
      c.dma_channel = SPI_DMA_CH_AUTO;
      c.pin_sclk    = PIN_TFT_SCLK;
      c.pin_mosi    = PIN_TFT_MOSI;
      c.pin_miso    = -1;
      c.pin_dc      = PIN_TFT_DC;
      _bus.config(c);
      _panel.setBus(&_bus);
    }
    {
      auto c = _panel.config();
      c.pin_cs           = PIN_TFT_CS;
      c.pin_rst          = PIN_TFT_RST;
      c.pin_busy         = -1;
      c.memory_width     = 240;
      c.memory_height    = 240;
      c.panel_width      = 240;
      c.panel_height     = 240;
      c.offset_x         = 0;
      c.offset_y         = 0;
      c.offset_rotation  = 0;
      c.readable         = false;
      c.invert           = true;
      c.rgb_order        = false;
      c.dlen_16bit       = false;
      c.bus_shared       = false;
      _panel.config(c);
    }
    {
      auto c = _light.config();
      c.pin_bl      = PIN_TFT_BL;
      c.invert      = false;
      c.freq        = 12000;
      c.pwm_channel = 7;
      _light.config(c);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};

static LGFX tft;

// ===================== GEOMETRY / COLOURS =====================
static const int   CX = 120, CY = 120;
static const int   DX = 71, DY = 154, DW = 98, DH = 24;   // date window
static const float DEG = 0.01745329252f;

static inline uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}
static const uint32_t C_BG    = 0x000000;
static const uint32_t C_NAVY  = rgb(10, 14, 34);
static const uint32_t C_WHITE = rgb(255, 255, 255);
static const uint32_t C_CYAN  = rgb(0, 212, 255);
static const uint32_t C_MAG   = rgb(214, 70, 255);
static const uint32_t C_HOUR  = rgb(235, 240, 255);

// Theme gradient by x (bright and dim)
static uint32_t themeColor(float x) {
  float k = fminf(1.0f, fmaxf(0.0f, x / 239.0f));
  return rgb((uint8_t)(214.0f * k), (uint8_t)(212.0f - 142.0f * k), 255);
}
static uint32_t themeDim(float x) {
  float k = fminf(1.0f, fmaxf(0.0f, x / 239.0f));
  return rgb((uint8_t)(70.0f * k), (uint8_t)(60.0f - 25.0f * k), 90);
}

// Angle 0 = 12 o'clock, clockwise
static inline void polar(float ang, float r, float &x, float &y) {
  x = CX + r * sinf(ang * DEG);
  y = CY - r * cosf(ang * DEG);
}

// ===================== STATE =====================
static bool    clockPaused = false;   // redraws paused while NTP is pending
static bool    needFull    = true;    // request a full redraw
static int     prevSec = -1, prevMin = -1, prevHour = -1, prevDay = -1;

static time_t   fbEpoch = 0;          // fallback epoch (UTC)
static uint32_t fbMs    = 0;          // millis() when fallback was set

// ===================== TIME =====================
// boot=true: compute fallback from the EXAMPLE defines; always sets system time
static void setFallbackTime(bool boot) {
  if (boot) {
    setenv("TZ", TZ_STRING, 1);
    tzset();
    struct tm tm = {};
    tm.tm_year  = EXAMPLE_YEAR - 1900;
    tm.tm_mon   = EXAMPLE_MONTH - 1;
    tm.tm_mday  = EXAMPLE_DAY;
    tm.tm_hour  = EXAMPLE_HOUR;
    tm.tm_min   = EXAMPLE_MINUTE;
    tm.tm_sec   = EXAMPLE_SECOND;
    tm.tm_isdst = -1;
    fbEpoch = mktime(&tm);
    fbMs    = millis();
  }
  struct timeval tv;
  tv.tv_sec  = fbEpoch + (millis() - fbMs) / 1000;   // ticks from millis()
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
}

// ===================== DRAWING PRIMITIVES =====================
// Tapered hand/tick: anti-aliased wedge, or solid quad (for the date box)
static void wedge(float ang, float r0, float r1, float w0, float w1, uint32_t col, bool solid) {
  float x0, y0, x1, y1;
  polar(ang, r0, x0, y0);
  polar(ang, r1, x1, y1);
  if (!solid) {
    tft.drawWedgeLine(x0, y0, x1, y1, w0, w1, col);
    return;
  }
  float nx = cosf(ang * DEG), ny = sinf(ang * DEG);   // perpendicular
  int ax = lroundf(x0 + nx * w0), ay = lroundf(y0 + ny * w0);
  int bx = lroundf(x0 - nx * w0), by = lroundf(y0 - ny * w0);
  int cx = lroundf(x1 - nx * w1), cy = lroundf(y1 - ny * w1);
  int dx = lroundf(x1 + nx * w1), dy = lroundf(y1 + ny * w1);
  tft.fillTriangle(ax, ay, bx, by, cx, cy, col);
  tft.fillTriangle(ax, ay, cx, cy, dx, dy, col);
}

// Tick ring: minute ticks (lit if passed by the seconds) and hour ticks
static void drawTick(int i, bool lit, bool eraseFirst) {
  float a = i * 6.0f, x0, y0, x1, y1, mx, my;
  if (i % 5 == 0) {                          // hour tick, always bright
    polar(a, 100, x0, y0); polar(a, 116, x1, y1); polar(a, 108, mx, my);
    tft.drawWedgeLine(x0, y0, x1, y1, 1.2f, 1.8f, themeColor(mx));
  } else {                                   // minute tick
    polar(a, 108, x0, y0); polar(a, 116, x1, y1); polar(a, 112, mx, my);
    if (eraseFirst) tft.drawWedgeLine(x0, y0, x1, y1, 0.7f + 1.6f, 0.7f + 1.6f, C_BG);
    tft.drawWedgeLine(x0, y0, x1, y1, 0.7f, 0.7f, lit ? themeColor(mx) : themeDim(mx));
  }
}
static void drawRing(int sec, bool erase) {
  for (int i = 0; i < 60; i++) {
    if (erase && i % 5 == 0) continue;       // hour ticks never change
    drawTick(i, i <= sec, erase);
  }
}

// Numerals and label
static void drawFace() {
  tft.setTextDatum(lgfx::middle_center);
  tft.setFont(&fonts::FreeSansBold9pt7b);
  tft.setTextColor(C_WHITE);
  tft.drawString("12", 120, 38);
  tft.drawString("3", 202, 120);
  tft.drawString("6", 120, 202);
  tft.drawString("9", 38, 120);
  tft.setFont(&fonts::Font2);
  tft.setTextColor(C_CYAN);
  tft.drawString(CLOCK_LABEL, 120, 82);
}

// Date window, e.g. "TUE 01 DEC"; navy fill only when asked
static void drawDate(const struct tm &t, bool fill) {
  tft.clearClipRect();
  if (fill) tft.fillRect(DX, DY, DW, DH, C_NAVY);
  tft.drawRect(DX, DY, DW, DH, themeColor(120));
  char buf[16];
  strftime(buf, sizeof(buf), "%a %d %b", &t);
  for (char *p = buf; *p; p++) *p = toupper((unsigned char)*p);
  tft.setFont(&fonts::Font2);
  tft.setTextDatum(lgfx::middle_center);
  tft.setTextColor(C_WHITE);
  tft.drawString(buf, 120, 166);
}

// Hub: painted once per full redraw, nothing else draws inside it
static void drawHub() {
  tft.fillSmoothCircle(CX, CY, 9, C_MAG);
  tft.fillSmoothCircle(CX, CY, 3, C_BG);
}

// ===================== HANDS =====================
// part: 0 hour, 1 minute, 2 second. Erase = same shape, 1.6 px wider, in bg colour.
static void drawHand(int part, float ang, bool erase, bool solid) {
  float e = erase ? 1.6f : 0.0f;
  uint32_t bg = solid ? C_NAVY : C_BG;
  if (part == 0) {
    wedge(ang, 15, 54, 3.2f + e, 1.2f + e, erase ? bg : C_HOUR, solid);
  } else if (part == 1) {
    wedge(ang, 14.5f, 80, 2.7f + e, 1.0f + e, erase ? bg : C_CYAN, solid);
  } else {
    uint32_t c = erase ? bg : C_MAG;
    wedge(ang, 13, 96, 1.05f + e, 0.8f + e, c, solid);      // forward piece
    wedge(ang, -13, -24, 1.1f + e, 1.1f + e, c, solid);     // tail stub (gap between)
    float x, y;
    polar(ang, -24, x, y);
    int rr = erase ? 5 : 3;
    if (solid) tft.fillCircle(lroundf(x), lroundf(y), rr, c);
    else       tft.fillSmoothCircle(lroundf(x), lroundf(y), rr, c);
  }
}

// 5 clip regions: above, below, left, right of the date box, and inside it
struct Region { int x, y, w, h; };
static const Region REG[5] = {
  {0, 0, 240, DY},
  {0, DY + DH, 240, 240 - DY - DH},
  {0, DY, DX, DH},
  {DX + DW, DY, 240 - DX - DW, DH},
  {DX, DY, DW, DH}
};

// mask bit0 hour, bit1 minute, bit2 second
static void paintHands(uint8_t mask, float aH, float aM, float aS, bool erase) {
  for (int r = 0; r < 5; r++) {
    bool solid = (r == 4);                    // inside date box: solid triangles
    tft.setClipRect(REG[r].x, REG[r].y, REG[r].w, REG[r].h);
    if (mask & 1) drawHand(0, aH, erase, solid);
    if (mask & 2) drawHand(1, aM, erase, solid);
    if (mask & 4) drawHand(2, aS, erase, solid);
  }
  tft.clearClipRect();
}

// ===================== HIT TESTS =====================
// Does a hand (len forward, tail backward) pass near the date box?
static bool hitsDate(float ang, float len, float tail) {
  const float m = 6.0f;
  for (float r = -tail; r <= len; r += 2.0f) {
    float x, y;
    polar(ang, r, x, y);
    if (x >= DX - m && x <= DX + DW + m && y >= DY - m && y <= DY + DH + m) return true;
  }
  return false;
}

// Point to segment distance
static float ptSeg(float px, float py, float ax, float ay, float bx, float by) {
  float dx = bx - ax, dy = by - ay;
  float l2 = dx * dx + dy * dy;
  float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
  t = fminf(1.0f, fmaxf(0.0f, t));
  float qx = ax + t * dx - px, qy = ay + t * dy - py;
  return sqrtf(qx * qx + qy * qy);
}
static float crossZ(float ax, float ay, float bx, float by, float cx, float cy) {
  return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}
static bool segsIntersect(float ax, float ay, float bx, float by,
                          float cx, float cy, float dx, float dy) {
  float d1 = crossZ(cx, cy, dx, dy, ax, ay), d2 = crossZ(cx, cy, dx, dy, bx, by);
  float d3 = crossZ(ax, ay, bx, by, cx, cy), d4 = crossZ(ax, ay, bx, by, dx, dy);
  return ((d1 > 0 && d2 < 0) || (d1 < 0 && d2 > 0)) &&
         ((d3 > 0 && d4 < 0) || (d3 < 0 && d4 > 0));
}
// Segment to segment distance
static float segSegDist(float ax, float ay, float bx, float by,
                        float cx, float cy, float dx, float dy) {
  if (segsIntersect(ax, ay, bx, by, cx, cy, dx, dy)) return 0;
  return fminf(fminf(ptSeg(ax, ay, cx, cy, dx, dy), ptSeg(bx, by, cx, cy, dx, dy)),
               fminf(ptSeg(cx, cy, ax, ay, bx, by), ptSeg(dx, dy, ax, ay, bx, by)));
}
// Did the old second hand's erase area touch this hand?
static bool secCrossesHand(float secAng, float handAng, float r0, float r1, float halfW) {
  float sx0, sy0, sx1, sy1, hx0, hy0, hx1, hy1;
  polar(secAng, -24, sx0, sy0);
  polar(secAng, 96, sx1, sy1);
  polar(handAng, r0, hx0, hy0);
  polar(handAng, r1, hx1, hy1);
  return segSegDist(sx0, sy0, sx1, sy1, hx0, hy0, hx1, hy1) < halfW + 4.0f;
}

// ===================== CLOCK =====================
static void fullRedraw(const struct tm &t) {
  float aH = (t.tm_hour % 12) * 30.0f, aM = t.tm_min * 6.0f, aS = t.tm_sec * 6.0f;
  tft.startWrite();
  tft.fillScreen(C_BG);
  drawRing(t.tm_sec, false);
  drawHub();
  drawFace();
  drawDate(t, true);
  paintHands(7, aH, aM, aS, false);
  tft.endWrite();
  prevSec = t.tm_sec; prevMin = t.tm_min; prevHour = t.tm_hour; prevDay = t.tm_mday;
}

static void drawFrame(const struct tm &t) {
  int s = t.tm_sec, m = t.tm_min, h = t.tm_hour;
  bool minChanged = (m != prevMin) || (h != prevHour);
  bool dayChanged = (t.tm_mday != prevDay);

  // Hands move in whole steps only
  float oS = prevSec * 6.0f, oM = prevMin * 6.0f, oH = (prevHour % 12) * 30.0f;
  float nS = s * 6.0f,       nM = m * 6.0f,       nH = (h % 12) * 30.0f;

  tft.startWrite();

  // 1) erase old hands (hour/minute only when the minute changed)
  paintHands(4 | (minChanged ? 3 : 0), oH, oM, oS, true);

  // 2) tick ring: newly lit ticks, or whole ring when seconds wrap
  if (s < prevSec) {
    drawRing(s, true);
  } else {
    for (int i = prevSec + 1; i <= s; i++) if (i % 5 != 0) drawTick(i, true, false);
  }

  // 3) numerals and label
  drawFace();

  // 4) date, only when needed
  bool needDate = dayChanged || hitsDate(oS, 96, 24) || hitsDate(nS, 96, 24);
  if (minChanged) {
    needDate = needDate || hitsDate(oM, 80, 0) || hitsDate(nM, 80, 0) ||
                           hitsDate(oH, 54, 0) || hitsDate(nH, 54, 0);
  }
  if (needDate) drawDate(t, dayChanged);

  // 5) hands: second always; hour/minute when needed
  bool repaintHM = minChanged || needDate ||
                   secCrossesHand(oS, nH, 15, 54, 3.2f) ||
                   secCrossesHand(oS, nM, 14.5f, 80, 2.7f);
  paintHands(4 | (repaintHM ? 3 : 0), nH, nM, nS, false);

  tft.endWrite();
  prevSec = s; prevMin = m; prevHour = h; prevDay = t.tm_mday;
}

static void updateClock() {
  if (clockPaused) return;
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  if (needFull) {
    needFull = false;
    fullRedraw(t);
    return;
  }
  if (t.tm_sec == prevSec) return;       // redraw only when the second changes
  drawFrame(t);
}

// ===================== WI-FI / NTP STATE MACHINE =====================
enum WifiState { W_CONNECTING, W_SYNCING, W_SYNCED, W_RETRY_WAIT };
static WifiState wState = W_CONNECTING;
static uint32_t  wStamp = 0;
static bool      wBegun = false;

static void wifiFail(bool restoreTime) {
  WiFi.disconnect(true);
  if (restoreTime) setFallbackTime(false);
  clockPaused = false;
  needFull = true;
  wState = W_RETRY_WAIT;
  wStamp = millis();
}

static void wifiTask() {
  switch (wState) {
    case W_CONNECTING:
      if (!wBegun) {
        WiFi.mode(WIFI_STA);
        WiFi.begin(WIFI_SSID, WIFI_PASS);
        wBegun = true;
        wStamp = millis();
        DBG("WiFi: connecting to %s\n", WIFI_SSID);
      }
      if (WiFi.status() == WL_CONNECTED) {
        DBG("WiFi: connected, starting NTP\n");
        struct timeval tv = {946684800, 0};        // known-old time so NTP arrival is detectable
        settimeofday(&tv, nullptr);
        clockPaused = true;                        // pause redraws until NTP arrives
        configTzTime(TZ_STRING, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        wState = W_SYNCING;
        wStamp = millis();
      } else if (millis() - wStamp > 20000) {
        DBG("WiFi: connect timeout\n");
        wifiFail(false);
      }
      break;

    case W_SYNCING:
      if (time(nullptr) > 1600000000) {
        DBG("NTP: synced\n");
        clockPaused = false;
        needFull = true;                           // restart clock with full redraw
        wState = W_SYNCED;
      } else if (millis() - wStamp > 15000) {
        DBG("NTP: timeout\n");
        wifiFail(true);
      }
      break;

    case W_SYNCED:                                 // keep Wi-Fi on
      break;

    case W_RETRY_WAIT:
      if (millis() - wStamp >= 60000) {
        DBG("WiFi: retry\n");
        wBegun = false;
        wState = W_CONNECTING;
      }
      break;
  }
}

// ===================== ARDUINO =====================
void setup() {
  Serial0.begin(115200);
  Serial.begin(115200);

  tft.init();
  tft.setRotation(0);
  tft.setBrightness(255);
  tft.fillScreen(C_BG);

  setFallbackTime(true);
  DBG("Analog clock started (fallback time set)\n");
}

void loop() {
  wifiTask();
  updateClock();
  delay(2);
}
