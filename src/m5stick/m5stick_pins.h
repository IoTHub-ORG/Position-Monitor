#pragma once

// Hardware pinout for M5StickC Plus2 (ESP32-PICO-V3-02)

// Power Hold Latch (MUST be driven HIGH on boot for battery operation!)
#define M5_PIN_HOLD     4

// Buttons (active LOW)
#define M5_PIN_BTN_A    37  // Front M5 button
#define M5_PIN_BTN_B    39  // Side button
#define M5_PIN_BTN_C    35  // Power button (hold 3s to power off)

// Audio, LED & Battery ADC
#define M5_PIN_BUZZER   2
#define M5_PIN_LED      19
#define M5_PIN_BAT_ADC  38  // 1:2 voltage divider -> Vbat = Vadc * 2

// Display SPI Pins
#define M5_TFT_MOSI     15
#define M5_TFT_SCLK     13
#define M5_TFT_CS       5
#define M5_TFT_DC       14
#define M5_TFT_RST      12
#define M5_TFT_BL       27
