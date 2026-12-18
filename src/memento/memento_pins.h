#pragma once

// Verified hardware pinout for Adafruit MEMENTO (ESP32-S3 + OV5640)
// Ref: https://learn.adafruit.com/adafruit-memento-camera-board/pinouts

// Shared I2C Bus (OV5640 SCCB @ 0x3C, AW9523 @ 0x58, LIS3DH @ 0x19)
#define MEMENTO_I2C_SDA     34
#define MEMENTO_I2C_SCL     33
#define MEMENTO_AW9523_ADDR 0x58

// Direct Shutter Button (active LOW, internal pull-up)
#define MEMENTO_BTN_SHUTTER 0

// AW9523 Expander Button Pins (active LOW)
#define AW_BTN_SELECT       1
#define AW_BTN_OK           11
#define AW_BTN_RIGHT        12
#define AW_BTN_UP           13
#define AW_BTN_LEFT         14
#define AW_BTN_DOWN         15

// Front 1.54" 240x240 ST7789 TFT (SPI)
#define MEMENTO_TFT_MOSI    35
#define MEMENTO_TFT_SCK     36
#define MEMENTO_TFT_MISO    37
#define MEMENTO_TFT_RST     38
#define MEMENTO_TFT_CS      39
#define MEMENTO_TFT_DC      40
#define MEMENTO_TFT_BL      45

// Back OV5640 Camera Module
#define CAM_PIN_PWDN        21
#define CAM_PIN_RESET       47
#define CAM_PIN_XCLK        8
#define CAM_PIN_VSYNC       5
#define CAM_PIN_HREF        6
#define CAM_PIN_PCLK        11
#define CAM_PIN_Y2          13
#define CAM_PIN_Y3          15
#define CAM_PIN_Y4          16
#define CAM_PIN_Y5          14
#define CAM_PIN_Y6          12
#define CAM_PIN_Y7          10
#define CAM_PIN_Y8          9
#define CAM_PIN_Y9          7
