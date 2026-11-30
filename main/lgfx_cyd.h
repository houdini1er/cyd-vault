// Options ecran (ILI9341, couleurs) : voir main/CMakeLists.txt
// Configuration LovyanGFX du NM-CYD-C5 : ecran, tactile et SD sur le meme bus SPI
#pragma once
#define LGFX_USE_V1
#include <driver/spi_master.h>
#include <LovyanGFX.hpp>

#ifndef CYD_INVERT
#define CYD_INVERT 0
#endif
#ifndef CYD_RGB
#define CYD_RGB 0
#endif

constexpr int PIN_SCK = 6, PIN_MISO = 2, PIN_MOSI = 7;
constexpr int PIN_LCD_CS = 23, PIN_LCD_DC = 24, PIN_LCD_BL = 25;
constexpr int PIN_TOUCH_CS = 1, PIN_SD_CS = 10, PIN_BOOT = 28;

class LGFX : public lgfx::LGFX_Device {
#ifdef CYD_ILI9341
  lgfx::Panel_ILI9341 _panel;
#else
  lgfx::Panel_ST7789 _panel;
#endif
  lgfx::Bus_SPI _bus;
  lgfx::Light_PWM _light;
  lgfx::Touch_XPT2046 _touch;

public:
  LGFX() {
    {  // Bus partage
      auto cfg = _bus.config();
      cfg.spi_host = SPI2_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = 40000000;
      cfg.freq_read = 16000000;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = PIN_SCK;
      cfg.pin_mosi = PIN_MOSI;
      cfg.pin_miso = PIN_MISO;
      cfg.pin_dc = PIN_LCD_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {  // Dalle
      auto cfg = _panel.config();
      cfg.pin_cs = PIN_LCD_CS;
      cfg.pin_rst = -1;  // reset relie a celui de la puce
      cfg.pin_busy = -1;
      cfg.panel_width = 240;
      cfg.panel_height = 320;
      cfg.readable = false;
      cfg.invert = CYD_INVERT;
      cfg.rgb_order = CYD_RGB;
      cfg.bus_shared = true;
      _panel.config(cfg);
    }
    {  // Retroeclairage
      auto cfg = _light.config();
      cfg.pin_bl = PIN_LCD_BL;
      cfg.freq = 12000;
      cfg.pwm_channel = 0;
      _light.config(cfg);
      _panel.setLight(&_light);
    }
    {  // Tactile XPT2046, sans broche d'interruption
      auto cfg = _touch.config();
      cfg.x_min = 300;
      cfg.x_max = 3900;
      cfg.y_min = 200;
      cfg.y_max = 3700;
      cfg.pin_int = -1;
      cfg.bus_shared = true;
      cfg.spi_host = SPI2_HOST;
      cfg.freq = 2000000;
      cfg.pin_sclk = PIN_SCK;
      cfg.pin_mosi = PIN_MOSI;
      cfg.pin_miso = PIN_MISO;
      cfg.pin_cs = PIN_TOUCH_CS;
      _touch.config(cfg);
      _panel.setTouch(&_touch);
    }
    setPanel(&_panel);
  }
};
