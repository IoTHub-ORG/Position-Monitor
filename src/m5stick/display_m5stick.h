#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "m5stick_pins.h"

// ============================================================================
// Calibrated Display Geometry for Upgraded 0.96" ST7735S Screen
// Note: LovyanGFX applies offset_x / offset_y in portrait (rotation 0) coords
// and rotates them automatically when setRotation(1) or setRotation(3) is set.
// Tweak these 6 constants if you ever swap panels or adjust alignment by 1-2px.
// ============================================================================
#define SCREEN_W            82
#define SCREEN_H            161
#define SCREEN_OFFSET_X     23     // Short-axis (82px) offset inside 132px GRAM
#define SCREEN_OFFSET_Y     1      // Long-axis (161px) offset inside 162px GRAM
#define SCREEN_INVERT       false  // Matches tft.invertDisplay(false)
#define SCREEN_RGB_ORDER    false  // false = RGB, true = BGR

class LGFX_M5StickCustom : public lgfx::LGFX_Device {
    lgfx::Panel_ST7735S _panel_instance;
    lgfx::Bus_SPI       _bus_instance;
    lgfx::Light_PWM     _light_instance;

public:
    LGFX_M5StickCustom(void) {
        {
            auto cfg = _bus_instance.config();
            cfg.spi_host    = VSPI_HOST;
            cfg.spi_mode    = 0;
            cfg.freq_write  = 27000000;
            cfg.freq_read   = 16000000;
            cfg.spi_3wire   = true;
            cfg.use_lock    = true;
            cfg.dma_channel = SPI_DMA_CH_AUTO;
            cfg.pin_sclk    = M5_TFT_SCLK;
            cfg.pin_mosi    = M5_TFT_MOSI;
            cfg.pin_miso    = -1;
            cfg.pin_dc      = M5_TFT_DC;
            _bus_instance.config(cfg);
            _panel_instance.setBus(&_bus_instance);
        }
        {
            auto cfg = _panel_instance.config();
            cfg.pin_cs           = M5_TFT_CS;
            cfg.pin_rst          = M5_TFT_RST;
            cfg.pin_busy         = -1;
            cfg.memory_width     = 132;
            cfg.memory_height    = 162;
            cfg.panel_width      = SCREEN_W;
            cfg.panel_height     = SCREEN_H;
            cfg.offset_x         = SCREEN_OFFSET_X;
            cfg.offset_y         = SCREEN_OFFSET_Y;
            cfg.offset_rotation  = 0;
            cfg.dummy_read_pixel = 8;
            cfg.dummy_read_bits  = 1;
            cfg.readable         = false;
            cfg.invert           = SCREEN_INVERT;
            cfg.rgb_order        = SCREEN_RGB_ORDER;
            cfg.dlen_16bit       = false;
            cfg.bus_shared       = false;
            _panel_instance.config(cfg);
        }
        {
            auto cfg = _light_instance.config();
            cfg.pin_bl      = M5_TFT_BL;
            cfg.invert      = false;
            cfg.freq        = 12000;
            cfg.pwm_channel = 6; // Keep channel 0 free for buzzer
            _light_instance.config(cfg);
            _panel_instance.setLight(&_light_instance);
        }
        setPanel(&_panel_instance);
    }
};
