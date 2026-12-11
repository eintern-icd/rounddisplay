// NORVI logo firmware - ESP32-2432S028 (two-USB CYD)
// Board: ESP32 Dev Module. Library: LovyanGFX. No User_Setup.h needed.
// Shows the NORVI logo in the centre of the screen. Nothing else.

#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "norvi_logo.h"

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel;
  lgfx::Bus_SPI bus;
public:
  LGFX() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST;               // HSPI
    b.spi_mode = 0;
    b.freq_write = 40000000;           // use 20000000 if the screen glitches
    b.freq_read = 10000000;
    b.dma_channel = 0;                    // DMA off: stops doubled images
    b.pin_sclk = 14;
    b.pin_mosi = 13;
    b.pin_miso = 12;
    b.pin_dc = 2;
    bus.config(b);
    panel.setBus(&bus);

    auto p = panel.config();
    p.pin_cs = 15;
    p.pin_rst = -1;
    p.pin_busy = -1;
    p.panel_width = 240;
    p.panel_height = 320;
    p.invert = false;                     // true if colours look negative
    p.rgb_order = false;                  // true if red and blue are swapped
    p.bus_shared = false;
    panel.config(p);
    setPanel(&panel);
  }
};

LGFX tft;

const int BACKLIGHT = 21;

void setup() {
  tft.init();
  tft.setRotation(1);                     // landscape 320 x 240
  pinMode(BACKLIGHT, OUTPUT);
  digitalWrite(BACKLIGHT, HIGH);

  tft.fillScreen(TFT_BLACK);
  const lgfx::rgb565_t* img = (const lgfx::rgb565_t*)norvi_logo;
  tft.pushImage((tft.width() - NORVI_LOGO_W) / 2,
                (tft.height() - NORVI_LOGO_H) / 2,
                NORVI_LOGO_W, NORVI_LOGO_H, img);
}

void loop() {
  delay(1000);
}
