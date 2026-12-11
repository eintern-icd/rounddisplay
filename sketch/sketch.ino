// ESP32-S2 + GC9A01 240x240 round clock (LovyanGFX), clock only.
// Direct drawing, no sprites. Anti-aliased hands outside the date box; solid
// hands inside it (erased in navy so the date background is never refilled).
// Second, minute and hour hands all move in whole steps.
// Tick marks are anti-aliased too.
// No hand is ever drawn inside the centre hub, so the hub is painted once and
// never flickers.
#define LGFX_USE_V1
#include <Arduino.h>
#include <WiFi.h>
#include <sys/time.h>
#include <time.h>
#include <LovyanGFX.hpp>

// Debug goes to UART0 (GPIO43) and to the USB serial monitor
#define DBG(...) do { Serial0.printf(__VA_ARGS__); Serial.printf(__VA_ARGS__); } while (0)

// ---------------- Settings ----------------
#define WIFI_SSID    "Delta6"
#define WIFI_PASS    "bb2057756"
#define CLOCK_LABEL  "NORVI"
#define TZ_STRING    "<+0530>-5:30"

#define EXAMPLE_YEAR   2026
#define EXAMPLE_MONTH  12
#define EXAMPLE_DAY    1
#define EXAMPLE_HOUR   12
#define EXAMPLE_MINUTE 0
#define EXAMPLE_SECOND 0

// ---------------- Pins ----------------
#define PIN_MOSI 11
#define PIN_SCLK 7
#define PIN_CS   12
#define PIN_DC   10
#define PIN_RST  9
#define PIN_BL   5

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
      cfg.panel_width  = 240;
      cfg.panel_height = 240;
      cfg.readable     = false;
      cfg.invert       = true;
      cfg.rgb_order    = false;
      _panel.config(cfg);
    }
    {
      auto cfg = _light.config();
      cfg.pin_bl      = PIN_BL;
      cfg.freq        = 12000;
      cfg.pwm_channel = 7;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    setPanel(&_panel);
  }
};

LGFX tft;

// Date rectangle
static const int DX0 = 71, DY0 = 154, DW = 98, DH = 24;

// Centre hub radius is 9. Every hand starts far enough out that neither its
// drawing nor its erase (which is 1.6 px wider) can reach into the hub.
static const float HUB_R   = 9.0f;
static const float SEC_IN  = 13.0f;   // second hand start radius
static const float HOUR_IN = 15.0f;   // hour hand start radius
static const float MIN_IN  = 14.5f;   // minute hand start radius

static bool clockPaused = false;

// ---------------- Theme colours ----------------
static void themeRGB(int x, uint8_t& r, uint8_t& gg, uint8_t& b) {
  float t = constrain(x, 0, 239) / 239.0f;
  r  = 0   + (uint8_t)(t * 214);
  gg = 212 - (uint8_t)(t * 142);
  b  = 255;
}
static uint32_t themeColor(int x) {
  uint8_t r, gg, b;
  themeRGB(x, r, gg, b);
  return tft.color888(r, gg, b);
}
static uint32_t dimColor(int x) {
  float t = constrain(x, 0, 239) / 239.0f;
  uint8_t r = (uint8_t)(t * 70);
  uint8_t gg = 60 - (uint8_t)(t * 25);
  uint8_t b = 90;
  return tft.color888(r, gg, b);
}
static uint32_t navyColor() { return tft.color888(10, 14, 34); }

// ======================================================================
static const char* DAYS[]   = {"SUN","MON","TUE","WED","THU","FRI","SAT"};
static const char* MONTHS[] = {"JAN","FEB","MAR","APR","MAY","JUN",
                               "JUL","AUG","SEP","OCT","NOV","DEC"};

static int   clkLastSecInt = -1;
static int   clkLastSTick  = -1;
static int   clkLastMTick  = -1;
static int   clkLastDayKey = -1;
static bool  clkHandsDrawn = false;
static float clkPrevH = 0, clkPrevM = 0, clkPrevS = 0;

// ---------------- Hands ----------------
// One tapered piece of a hand between two radii along its direction
// (negative radius = behind the centre).
//  solid = false: anti-aliased wedge (edges blend toward black, so it is only
//                 used over the black background)
//  solid = true : plain filled triangle (used inside the navy date box)
// grow > 0 widens the shape so an erase also removes the soft edge pixels.
static void segHand(float ang, float rFrom, float rTo, float wFrom, float wTo,
                    uint32_t col, float grow, bool solid) {
  float dx = sinf(ang), dy = -cosf(ang);
  float px = cosf(ang), py = sinf(ang);
  float ax = 120 + dx * rFrom, ay = 120 + dy * rFrom;
  float bx = 120 + dx * rTo,   by = 120 + dy * rTo;
  if (solid) {
    float w = wFrom + grow;
    tft.fillTriangle((int)lroundf(ax + px * w), (int)lroundf(ay + py * w),
                     (int)lroundf(ax - px * w), (int)lroundf(ay - py * w),
                     (int)lroundf(bx), (int)lroundf(by), col);
  } else {
    tft.drawWedgeLine((int)lroundf(ax), (int)lroundf(ay),
                      (int)lroundf(bx), (int)lroundf(by),
                      wFrom + grow, wTo + grow, col);
  }
}

static void hourHandAA(float a, uint32_t col, float grow, bool solid) {
  segHand(a, HOUR_IN, 54.0f, 3.2f, 1.2f, col, grow, solid);
}
static void minHandAA(float a, uint32_t col, float grow, bool solid) {
  segHand(a, MIN_IN, 80.0f, 2.7f, 1.0f, col, grow, solid);
}

// Second hand: tip piece + tail stub, with a gap in the middle.
static void secHandAA(float a, uint32_t col, float grow, bool solid) {
  float dx = sinf(a), dy = -cosf(a);
  segHand(a,  SEC_IN,  96.0f, 1.05f, 0.8f, col, grow, solid);   // forward piece
  segHand(a, -SEC_IN, -24.0f, 1.1f,  1.1f, col, grow, solid);   // tail stub
  int cx = 120 - (int)lroundf(dx * 24), cy = 120 - (int)lroundf(dy * 24);
  int cr = 3 + (int)lroundf(grow);
  if (solid) tft.fillCircle(cx, cy, cr, col);
  else       tft.fillSmoothCircle(cx, cy, cr, col);
}

// Draw or erase hands region by region: AA on black, solid in the date box.
// what: bit0 = hour+minute, bit1 = second
static void handsPass(float aH, float aM, float aS, int what, bool erase) {
  for (int k = 0; k < 5; k++) {
    bool solid = false;
    uint32_t bg = TFT_BLACK;
    switch (k) {
      case 0: tft.setClipRect(0, 0, 240, DY0); break;
      case 1: tft.setClipRect(0, DY0 + DH, 240, 240 - DY0 - DH); break;
      case 2: tft.setClipRect(0, DY0, DX0, DH); break;
      case 3: tft.setClipRect(DX0 + DW, DY0, 240 - DX0 - DW, DH); break;
      default: tft.setClipRect(DX0, DY0, DW, DH); bg = navyColor(); solid = true; break;
    }
    float grow = erase ? 1.6f : 0.0f;
    if (what & 1) {
      hourHandAA(aH, erase ? bg : tft.color888(235, 240, 255), grow, solid);
      minHandAA(aM,  erase ? bg : tft.color888(0, 212, 255),   grow, solid);
    }
    if (what & 2) {
      secHandAA(aS, erase ? bg : tft.color888(214, 70, 255), grow, solid);
    }
  }
  tft.clearClipRect();
}

// Centre hub: purple circle with a black dot. Drawn once per full redraw;
// nothing else ever paints inside it.
static void drawCap() {
  tft.fillSmoothCircle(120, 120, (int)HUB_R, tft.color888(214, 70, 255));
  tft.fillCircle(120, 120, 3, TFT_BLACK);
}

// ---------------- Tick marks (anti-aliased) ----------------
static void drawTick(int i, int curSec) {
  float a  = i * 6.0f * PI / 180.0f;
  float dx = sinf(a), dy = -cosf(a);
  bool hourTick = (i % 5 == 0);
  float r0 = hourTick ? 100.0f : 108.0f;   // inner end
  float r1 = 116.0f;                       // outer end
  float x0 = 120 + dx * r0, y0 = 120 + dy * r0;
  float x1 = 120 + dx * r1, y1 = 120 + dy * r1;

  if (hourTick) {
    // slightly tapered, wider at the outer end, always bright
    tft.drawWedgeLine(x0, y0, x1, y1, 1.2f, 1.8f, themeColor((int)x1));
  } else {
    // thin minute tick: lit once the second hand has passed it
    uint32_t col = (i <= curSec) ? themeColor((int)x1) : dimColor((int)x1);
    tft.drawWedgeLine(x0, y0, x1, y1, 0.7f, 0.7f, col);
  }
}

static void drawRing(int curSec) {
  for (int i = 0; i < 60; i++) drawTick(i, curSec);
}

// Does a hand come near the date rectangle?
static bool hitsDate(float ang, float len, float tail) {
  float dx = sinf(ang), dy = -cosf(ang);
  const int M = 6;
  for (float r = -tail; r <= len; r += 2.0f) {
    float x = 120 + dx * r;
    float y = 120 + dy * r;
    if (x >= DX0 - M && x <= DX0 + DW + M && y >= DY0 - M && y <= DY0 + DH + M) return true;
  }
  return false;
}

// ---------------- Geometry: does the second hand cross a hand? ----------------
static float orient2(float ax, float ay, float bx, float by, float cx, float cy) {
  return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

static float ptSegDist(float px, float py, float ax, float ay, float bx, float by) {
  float vx = bx - ax, vy = by - ay;
  float wx = px - ax, wy = py - ay;
  float vv = vx * vx + vy * vy;
  float t = (vv > 0.0001f) ? (vx * wx + vy * wy) / vv : 0.0f;
  if (t < 0.0f) t = 0.0f;
  if (t > 1.0f) t = 1.0f;
  float qx = ax + t * vx - px, qy = ay + t * vy - py;
  return sqrtf(qx * qx + qy * qy);
}

static float segSegDist(float a0x, float a0y, float a1x, float a1y,
                        float b0x, float b0y, float b1x, float b1y) {
  float d1 = orient2(b0x, b0y, b1x, b1y, a0x, a0y);
  float d2 = orient2(b0x, b0y, b1x, b1y, a1x, a1y);
  float d3 = orient2(a0x, a0y, a1x, a1y, b0x, b0y);
  float d4 = orient2(a0x, a0y, a1x, a1y, b1x, b1y);
  if (((d1 > 0) != (d2 > 0)) && ((d3 > 0) != (d4 > 0))) return 0.0f;
  float m = ptSegDist(a0x, a0y, b0x, b0y, b1x, b1y);
  float v;
  v = ptSegDist(a1x, a1y, b0x, b0y, b1x, b1y); if (v < m) m = v;
  v = ptSegDist(b0x, b0y, a0x, a0y, a1x, a1y); if (v < m) m = v;
  v = ptSegDist(b1x, b1y, a0x, a0y, a1x, a1y); if (v < m) m = v;
  return m;
}

static void polarPt(float ang, float r, float& x, float& y) {
  x = 120 + sinf(ang) * r;
  y = 120 - cosf(ang) * r;
}

// True if the second hand (at angle aS) overlaps an hour/minute hand
// that runs from radius rIn to len with a half-width of about hw.
static bool secCrossesHand(float aS, float aHand, float rIn, float len, float hw) {
  float s0x, s0y, s1x, s1y, t0x, t0y, t1x, t1y, h0x, h0y, h1x, h1y;
  polarPt(aS,  SEC_IN, s0x, s0y);  polarPt(aS,  96.0f, s1x, s1y);
  polarPt(aS, -SEC_IN, t0x, t0y);  polarPt(aS, -24.0f, t1x, t1y);
  polarPt(aHand, rIn, h0x, h0y);   polarPt(aHand, len, h1x, h1y);
  float lim = 2.8f + hw + 1.0f;
  return segSegDist(s0x, s0y, s1x, s1y, h0x, h0y, h1x, h1y) < lim ||
         segSegDist(t0x, t0y, t1x, t1y, h0x, h0y, h1x, h1y) < lim;
}

// Numerals and label (glyph pixels only; none overlap the date rectangle)
static void drawStatics() {
  tft.setFont(&fonts::FreeSansBold9pt7b);
  tft.setTextDatum(middle_center);
  tft.setTextColor(TFT_WHITE);
  tft.drawString("12", 120, 38);
  tft.drawString("3",  202, 120);
  tft.drawString("6",  120, 202);
  tft.drawString("9",  38,  120);

  tft.setFont(&fonts::Font2);
  tft.setTextColor(tft.color888(0, 212, 255));
  tft.drawString(CLOCK_LABEL, 120, 82);
}

// Date: full = refill navy background; otherwise only redraw border + text glyphs
static void drawDate(const struct tm& t, bool full) {
  if (full) tft.fillRect(DX0, DY0, DW, DH, navyColor());
  tft.drawRect(DX0, DY0, DW, DH, themeColor(120));
  char buf[24];
  snprintf(buf, sizeof(buf), "%s %02d %s", DAYS[t.tm_wday], t.tm_mday, MONTHS[t.tm_mon]);
  tft.setFont(&fonts::Font2);
  tft.setTextDatum(middle_center);
  tft.setTextColor(TFT_WHITE);
  tft.drawString(buf, 120, 166);
}

static void updateClock() {
  if (clockPaused) return;

  struct timeval tv;
  gettimeofday(&tv, nullptr);
  time_t s = tv.tv_sec;
  struct tm t;
  localtime_r(&s, &t);

  int sTick = t.tm_sec * 10;                         // one step per second
  if (sTick == clkLastSTick) return;

  int mTick = (t.tm_hour % 12) * 60 + t.tm_min;      // changes once per minute
  bool first = !clkHandsDrawn;
  bool minuteChanged = first || (mTick != clkLastMTick);
  bool newSecond = (t.tm_sec != clkLastSecInt);
  int dayKey = (t.tm_year * 16 + t.tm_mon) * 32 + t.tm_mday;
  bool dayChanged = first || (dayKey != clkLastDayKey);

  const float TWO_PI_F = 2.0f * PI;
  float aSec = sTick / 600.0f * TWO_PI_F;
  float minute = t.tm_min;                           // whole minutes only
  float hour   = t.tm_hour % 12;                     // whole hours only
  float aHour = hour   / 12.0f * TWO_PI_F;
  float aMin  = minute / 60.0f * TWO_PI_F;

  // Redraw date text only when something touches it (or the day changed)
  bool dateTouched = dayChanged ||
                     hitsDate(clkPrevS, 96, 24) || hitsDate(aSec, 96, 24);
  if (minuteChanged) {
    dateTouched = dateTouched ||
                  hitsDate(clkPrevH, 54, 0) || hitsDate(aHour, 54, 0) ||
                  hitsDate(clkPrevM, 80, 0) || hitsDate(aMin, 80, 0);
  }

  // Repaint hour/minute hands only when needed:
  //  - the minute changed (hands moved), or first draw
  //  - the old second hand crossed one of them (its erase cut a notch)
  //  - the date text was redrawn and a hand lies over the date window
  bool needHM = minuteChanged ||
                secCrossesHand(clkPrevS, aHour, HOUR_IN, 54, 3.4f) ||
                secCrossesHand(clkPrevS, aMin,  MIN_IN,  80, 2.8f);
  if (dateTouched && (hitsDate(aHour, 54, 0) || hitsDate(aMin, 80, 0))) needHM = true;

  tft.startWrite();

  if (newSecond) {
    if (clkLastSecInt < 0 || t.tm_sec < clkLastSecInt) {
      drawRing(t.tm_sec);
    } else {
      for (int i = clkLastSecInt + 1; i <= t.tm_sec; i++) drawTick(i, t.tm_sec);
    }
    clkLastSecInt = t.tm_sec;
  }

  // erase what moved (hour/minute only when the minute changed)
  if (!first) handsPass(clkPrevH, clkPrevM, clkPrevS, minuteChanged ? 3 : 2, true);

  drawStatics();
  if (dateTouched) drawDate(t, dayChanged);

  handsPass(aHour, aMin, aSec, needHM ? 3 : 2, false);
  if (first) drawCap();                              // hub: painted once, never touched again

  tft.endWrite();

  clkPrevH = aHour;
  clkPrevM = aMin;
  clkPrevS = aSec;
  clkLastSTick = sTick;
  clkLastMTick = mTick;
  clkLastDayKey = dayKey;
  clkHandsDrawn = true;
}

static void startClock() {
  clkLastSecInt = -1;
  clkLastSTick = -1;
  clkLastMTick = -1;
  clkLastDayKey = -1;
  clkHandsDrawn = false;
  tft.fillScreen(TFT_BLACK);
  updateClock();
}

// ---------------- Fallback time ----------------
static time_t   exampleEpoch = 0;
static uint32_t exampleBootMs = 0;

static void setExampleTime() {
  setenv("TZ", TZ_STRING, 1);
  tzset();
  struct tm tmv = {};
  tmv.tm_year = EXAMPLE_YEAR - 1900;
  tmv.tm_mon  = EXAMPLE_MONTH - 1;
  tmv.tm_mday = EXAMPLE_DAY;
  tmv.tm_hour = EXAMPLE_HOUR;
  tmv.tm_min  = EXAMPLE_MINUTE;
  tmv.tm_sec  = EXAMPLE_SECOND;
  tmv.tm_isdst = 0;
  exampleEpoch = mktime(&tmv);
  exampleBootMs = millis();
  struct timeval tv = { exampleEpoch, 0 };
  settimeofday(&tv, nullptr);
}

static void restoreExampleTime() {
  time_t now = exampleEpoch + (time_t)((millis() - exampleBootMs) / 1000);
  struct timeval tv = { now, 0 };
  settimeofday(&tv, nullptr);
}

// ======================================================================
#define NET_CONNECTING 0
#define NET_SYNCING    1
#define NET_SYNCED     2
#define NET_RETRY_WAIT 3

static uint8_t  netState = NET_CONNECTING;
static uint32_t netT0 = 0;

static void netStart() {
  DBG("WiFi: connecting to %s\n", WIFI_SSID);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  netT0 = millis();
  netState = NET_CONNECTING;
}

static void netGiveUp(const char* why) {
  DBG("Net: %s - using fallback time, retry in 60 s\n", why);
  WiFi.disconnect(true);
  netT0 = millis();
  netState = NET_RETRY_WAIT;
}

static void wifiTask() {
  static uint32_t lastDbg = 0;

  // Status codes: 0 idle, 1 SSID not found, 3 connected,
  //               4 connect failed, 6 wrong password / disconnected
  if (netState == NET_CONNECTING && millis() - lastDbg > 3000) {
    lastDbg = millis();
    DBG("WiFi: status %d\n", (int)WiFi.status());
  }

  switch (netState) {
    case NET_CONNECTING:
      if (WiFi.status() == WL_CONNECTED) {
        DBG("WiFi: connected, IP %s\n", WiFi.localIP().toString().c_str());
        struct timeval mk = { 946684800, 0 };
        settimeofday(&mk, nullptr);
        clockPaused = true;
        configTzTime(TZ_STRING, "pool.ntp.org", "time.google.com", "time.cloudflare.com");
        netT0 = millis();
        netState = NET_SYNCING;
      } else if (millis() - netT0 > 20000) {
        netGiveUp("WiFi connect timeout");
      }
      break;

    case NET_SYNCING:
      if (time(nullptr) > 1600000000) {
        struct timeval tv;
        gettimeofday(&tv, nullptr);
        DBG("NTP: time synced (epoch %ld)\n", (long)tv.tv_sec);
        clockPaused = false;
        netState = NET_SYNCED;
        startClock();
      } else if (millis() - netT0 > 15000) {
        restoreExampleTime();
        clockPaused = false;
        netGiveUp("NTP timeout");
        startClock();
      }
      break;

    case NET_RETRY_WAIT:
      if (millis() - netT0 > 60000) netStart();
      break;

    case NET_SYNCED:
    default:
      break;
  }
}

void setup() {
  Serial0.begin(115200);
  Serial.begin(115200);
  delay(300);
  DBG("\nBOOT: ESP32-S2 round clock\n");

  setExampleTime();

  tft.init();
  tft.setRotation(0);
  tft.setBrightness(255);
  tft.fillScreen(TFT_BLACK);

  startClock();
  netStart();
  DBG("setup done\n");
}

void loop() {
  wifiTask();
  updateClock();
  delay(2);
}