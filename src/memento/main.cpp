#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>
#include <Adafruit_AW9523.h>
#include "esp_camera.h"

#include "protocol.h"
#include "memento_pins.h"
#include "display_memento.h"

// ============================================================================
// Tuning Constants
// ============================================================================
static constexpr int FRAME_W = 96;
static constexpr int FRAME_H = 96;
static constexpr int ROI_X0  = 16;   // Center 64x64 Region of Interest
static constexpr int ROI_Y0  = 16;
static constexpr int ROI_W   = 64;
static constexpr int ROI_H   = 64;

static constexpr uint32_t SAMPLE_INTERVAL_MS   = 1000;  // 1 FPS analysis loop
static constexpr uint32_t HEARTBEAT_INTERVAL_MS = 2000; // ESP-NOW keepalive
static constexpr uint32_t AWAY_DEBOUNCE_MS     = 15000; // 15s grace before AWAY
static constexpr uint8_t  PRESENT_CONFIRM_CNT  = 2;     // 2 frames to confirm PRESENT
static constexpr uint8_t  CAL_COUNTDOWN_SEC    = 5;     // Seconds to step out of frame

// ============================================================================
// Globals
// ============================================================================
LGFX_Memento    tft;
Adafruit_AW9523 aw;
Preferences     prefs;

bool awReady       = false;
bool camReady      = false;
bool hasBaseline   = false;
bool screenOn      = true;

uint8_t baselineRoi[ROI_W * ROI_H];
int32_t baselineMean = 0;

float         diffThreshold = 16.0f;  // Saved in NVS; tune with UP/DOWN
float         lastDiffScore = 0.0f;
PresenceState currentState  = STATE_UNCALIBRATED;

uint8_t  presentStreak   = 0;
uint32_t belowSinceMs    = 0;
uint32_t lastSampleMs    = 0;
uint32_t lastSendMs      = 0;
uint32_t packetSeq       = 0;

// Debounced button edge tracking
uint32_t lastBtnPollMs   = 0;
bool prevShutter = true;
bool prevOk      = true;
bool prevUp      = true;
bool prevDown    = true;
bool prevSel     = true;

// ============================================================================
// Hardware Init
// ============================================================================
bool initCamera() {
    camera_config_t config = {};
    config.ledc_channel = LEDC_CHANNEL_0;
    config.ledc_timer   = LEDC_TIMER_0;
    config.pin_d0       = CAM_PIN_Y2;
    config.pin_d1       = CAM_PIN_Y3;
    config.pin_d2       = CAM_PIN_Y4;
    config.pin_d3       = CAM_PIN_Y5;
    config.pin_d4       = CAM_PIN_Y6;
    config.pin_d5       = CAM_PIN_Y7;
    config.pin_d6       = CAM_PIN_Y8;
    config.pin_d7       = CAM_PIN_Y9;
    config.pin_xclk     = CAM_PIN_XCLK;
    config.pin_pclk     = CAM_PIN_PCLK;
    config.pin_vsync    = CAM_PIN_VSYNC;
    config.pin_href     = CAM_PIN_HREF;
    // Share the already-initialized I2C port 0 with AW9523
    config.pin_sccb_sda  = -1;
    config.pin_sccb_scl  = -1;
    config.sccb_i2c_port = 0;
    config.pin_pwdn     = CAM_PIN_PWDN;
    config.pin_reset    = CAM_PIN_RESET;
    config.xclk_freq_hz = 20000000;
    config.pixel_format = PIXFORMAT_GRAYSCALE;
    config.frame_size   = FRAMESIZE_96X96;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_DRAM;
    config.grab_mode    = CAMERA_GRAB_LATEST;

    esp_err_t err = esp_camera_init(&config);
    if (err != ESP_OK) {
        Serial.printf("[CAM] Init failed: 0x%x\n", err);
        return false;
    }

    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        s->set_exposure_ctrl(s, 1);
        s->set_gain_ctrl(s, 1);
        s->set_awb_gain(s, 1);
    }
    return true;
}

bool initEspNow() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ESPNOW] Init failed");
        return false;
    }

    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, TARGET_PEER_MAC, 6);
    peerInfo.channel = ESPNOW_CHANNEL;
    peerInfo.encrypt = false;

    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
        Serial.println("[ESPNOW] Failed to add peer");
        return false;
    }
    return true;
}

void sendPresencePacket() {
    PresencePacket pkt = {};
    pkt.magic     = DESKSENSE_MAGIC;
    pkt.version   = DESKSENSE_VERSION;
    pkt.state     = static_cast<uint8_t>(currentState);
    pkt.diffScore = static_cast<uint16_t>(constrain((int)(lastDiffScore * 10.0f), 0, 65535));
    pkt.threshold = static_cast<uint16_t>(constrain((int)(diffThreshold * 10.0f), 0, 65535));
    pkt.seq       = ++packetSeq;

    esp_now_send(TARGET_PEER_MAC, reinterpret_cast<const uint8_t *>(&pkt), sizeof(pkt));
    lastSendMs = millis();
}

// ============================================================================
// Baseline Calibration & DC-Compensated Presence Scoring
// ============================================================================
void calibrateBaseline() {
    if (!camReady) return;

    // Unlock auto-exposure briefly so sensor settles for current room lighting
    sensor_t *s = esp_camera_sensor_get();
    if (s) {
        s->set_exposure_ctrl(s, 1);
        s->set_gain_ctrl(s, 1);
    }

    screenOn = true;
    tft.setBrightness(200);

    for (int sec = CAL_COUNTDOWN_SEC; sec > 0; --sec) {
        tft.fillScreen(TFT_BLACK);
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.setTextSize(2);
        tft.drawString("STEP AWAY", 120, 60);
        tft.setTextSize(6);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawNumber(sec, 120, 130);
        tft.setTextSize(1);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("Capturing empty chair...", 120, 200);

        // Flush a frame each second so auto-exposure converges cleanly
        camera_fb_t *fb = esp_camera_fb_get();
        if (fb) esp_camera_fb_return(fb);
        delay(950);
    }

    // Average 3 frames for a low-noise empty-chair reference
    // Declared static so the 16 KB buffer stays off the 8 KB Arduino task stack
    static uint32_t accum[ROI_W * ROI_H];
    memset(accum, 0, sizeof(accum));
    const int kFrames = 3;
    int captured = 0;

    for (int f = 0; f < kFrames; ++f) {
        camera_fb_t *fb = esp_camera_fb_get();
        if (!fb) continue;
        if (fb->width == FRAME_W && fb->height == FRAME_H) {
            for (int y = 0; y < ROI_H; ++y) {
                const uint8_t *row = fb->buf + (ROI_Y0 + y) * FRAME_W + ROI_X0;
                for (int x = 0; x < ROI_W; ++x) {
                    accum[y * ROI_W + x] += row[x];
                }
            }
            captured++;
        }
        esp_camera_fb_return(fb);
        delay(80);
    }

    if (captured > 0) {
        int32_t sum = 0;
        for (int i = 0; i < ROI_W * ROI_H; ++i) {
            baselineRoi[i] = static_cast<uint8_t>(accum[i] / captured);
            sum += baselineRoi[i];
        }
        baselineMean = sum / (ROI_W * ROI_H);
        hasBaseline  = true;
        currentState = STATE_AWAY;
        presentStreak = 0;
        belowSinceMs  = 0;

        // Lock exposure & gain to stop auto-exposure drift from faking motion
        if (s) {
            s->set_exposure_ctrl(s, 0);
            s->set_gain_ctrl(s, 0);
        }

        tft.fillScreen(TFT_BLACK);
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(TFT_GREEN, TFT_BLACK);
        tft.setTextSize(2);
        tft.drawString("CALIBRATED", 120, 120);
        sendPresencePacket();
        delay(600);
        tft.fillScreen(TFT_BLACK);
    }
}

float computePresenceDiff(const uint8_t *buf) {
    // 1. Measure current mean brightness in ROI for DC lighting compensation
    int32_t curSum = 0;
    for (int y = 0; y < ROI_H; ++y) {
        const uint8_t *row = buf + (ROI_Y0 + y) * FRAME_W + ROI_X0;
        for (int x = 0; x < ROI_W; ++x) {
            curSum += row[x];
        }
    }
    int32_t curMean = curSum / (ROI_W * ROI_H);
    int32_t dcShift = constrain(curMean - baselineMean, -45, 45);

    // 2. Mean absolute difference after removing uniform lighting drift
    uint32_t diffSum = 0;
    for (int y = 0; y < ROI_H; ++y) {
        const uint8_t *row  = buf + (ROI_Y0 + y) * FRAME_W + ROI_X0;
        const uint8_t *base = baselineRoi + y * ROI_W;
        for (int x = 0; x < ROI_W; ++x) {
            int32_t adjusted = static_cast<int32_t>(row[x]) - dcShift;
            int32_t delta = adjusted - static_cast<int32_t>(base[x]);
            diffSum += (delta < 0) ? -delta : delta;
        }
    }
    return static_cast<float>(diffSum) / static_cast<float>(ROI_W * ROI_H);
}

// ============================================================================
// UI Rendering (240x240 TFT — toggles off via SELECT button for stealth mode)
// ============================================================================
void drawPreviewUI(const uint8_t *grayBuf) {
    if (!screenOn) return;

    // Header bar
    uint16_t badgeColor = TFT_CYAN;
    const char *label   = "PRESS SHUTTER TO CAL";
    if (currentState == STATE_PRESENT) {
        badgeColor = TFT_GREEN;
        label      = "PRESENT  (SITTING)";
    } else if (currentState == STATE_AWAY) {
        badgeColor = TFT_ORANGE;
        label      = "AWAY     (EMPTY)";
    }

    tft.fillRect(0, 0, 240, 22, badgeColor);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_BLACK, badgeColor);
    tft.setTextSize(1);
    tft.drawString(label, 120, 11);

    // 96x96 grayscale scaled 2x -> 192x192 centered at (24, 24)
    if (grayBuf) {
        static uint16_t lineBuf[FRAME_W * 2];
        tft.startWrite();
        for (int y = 0; y < FRAME_H; ++y) {
            const uint8_t *src = grayBuf + y * FRAME_W;
            for (int x = 0; x < FRAME_W; ++x) {
                uint8_t g = src[x];
                uint16_t c565 = ((g & 0xF8) << 8) | ((g & 0xFC) << 3) | (g >> 3);
                lineBuf[x * 2]     = c565;
                lineBuf[x * 2 + 1] = c565;
            }
            tft.pushImage(24, 24 + y * 2, FRAME_W * 2, 1, lineBuf);
            tft.pushImage(24, 24 + y * 2 + 1, FRAME_W * 2, 1, lineBuf);
        }
        tft.endWrite();

        // Draw ROI bounding box
        tft.drawRect(24 + ROI_X0 * 2, 24 + ROI_Y0 * 2, ROI_W * 2, ROI_H * 2, badgeColor);
    }

    // Footer telemetry & controls
    tft.fillRect(0, 218, 240, 22, TFT_BLACK);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(1);
    char info[48];
    snprintf(info, sizeof(info), "DIFF:%4.1f  THR:%4.1f  TX:%lu",
             lastDiffScore, diffThreshold, static_cast<unsigned long>(packetSeq));
    tft.drawString(info, 6, 221);
    tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft.drawString("OK/SHU:CAL  UP/DN:THR  SEL:SCR", 6, 231);
}

// ============================================================================
// Button Polling
// ============================================================================
void pollButtons() {
    uint32_t now = millis();
    if (now - lastBtnPollMs < 60) return;
    lastBtnPollMs = now;

    bool shutter = digitalRead(MEMENTO_BTN_SHUTTER);
    bool okBtn   = awReady ? aw.digitalRead(AW_BTN_OK)     : true;
    bool upBtn   = awReady ? aw.digitalRead(AW_BTN_UP)     : true;
    bool downBtn = awReady ? aw.digitalRead(AW_BTN_DOWN)   : true;
    bool selBtn  = awReady ? aw.digitalRead(AW_BTN_SELECT) : true;

    if ((!shutter && prevShutter) || (!okBtn && prevOk)) {
        calibrateBaseline();
    }
    if (!upBtn && prevUp) {
        diffThreshold = constrain(diffThreshold + 1.0f, 5.0f, 60.0f);
        prefs.putFloat("thr", diffThreshold);
        sendPresencePacket();
    }
    if (!downBtn && prevDown) {
        diffThreshold = constrain(diffThreshold - 1.0f, 5.0f, 60.0f);
        prefs.putFloat("thr", diffThreshold);
        sendPresencePacket();
    }
    if (!selBtn && prevSel) {
        screenOn = !screenOn;
        tft.setBrightness(screenOn ? 200 : 0);
        if (screenOn) tft.fillScreen(TFT_BLACK);
    }

    prevShutter = shutter;
    prevOk      = okBtn;
    prevUp      = upBtn;
    prevDown    = downBtn;
    prevSel     = selBtn;
}

// ============================================================================
// Setup & Loop
// ============================================================================
void setup() {
    Serial.begin(115200);
    pinMode(MEMENTO_BTN_SHUTTER, INPUT_PULLUP);

    prefs.begin("desksense", false);
    diffThreshold = prefs.getFloat("thr", 16.0f);

    // 1. Initialize shared I2C bus BEFORE camera init
    Wire.begin(MEMENTO_I2C_SDA, MEMENTO_I2C_SCL);
    if (aw.begin(MEMENTO_AW9523_ADDR)) {
        awReady = true;
        aw.pinMode(AW_BTN_SELECT, INPUT);
        aw.pinMode(AW_BTN_OK,     INPUT);
        aw.pinMode(AW_BTN_UP,     INPUT);
        aw.pinMode(AW_BTN_DOWN,   INPUT);
        aw.pinMode(AW_BTN_LEFT,   INPUT);
        aw.pinMode(AW_BTN_RIGHT,  INPUT);
    } else {
        Serial.println("[AW9523] Not detected; shutter button still works.");
    }

    // 2. Display
    tft.init();
    tft.setRotation(0);
    tft.setBrightness(200);
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(MC_DATUM);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setTextSize(2);
    tft.drawString("DeskSense CAM", 120, 100);
    tft.setTextSize(1);
    tft.drawString("Initializing OV5640...", 120, 130);

    // 3. Camera & ESP-NOW
    camReady = initCamera();
    initEspNow();

    if (!camReady) {
        tft.fillScreen(TFT_RED);
        tft.setTextColor(TFT_WHITE, TFT_RED);
        tft.setTextSize(2);
        tft.drawString("CAMERA ERR", 120, 120);
    } else {
        tft.fillScreen(TFT_BLACK);
    }
}

void loop() {
    pollButtons();

    uint32_t now = millis();
    if (!camReady || (now - lastSampleMs < SAMPLE_INTERVAL_MS)) {
        return;
    }
    lastSampleMs = now;

    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb) return;

    bool stateChanged = false;
    if (hasBaseline && fb->width == FRAME_W && fb->height == FRAME_H) {
        lastDiffScore = computePresenceDiff(fb->buf);

        if (lastDiffScore >= diffThreshold) {
            belowSinceMs = 0;
            if (presentStreak < PRESENT_CONFIRM_CNT) presentStreak++;
            if (presentStreak >= PRESENT_CONFIRM_CNT && currentState != STATE_PRESENT) {
                currentState = STATE_PRESENT;
                stateChanged = true;
            }
        } else {
            presentStreak = 0;
            if (currentState == STATE_PRESENT) {
                if (belowSinceMs == 0) {
                    belowSinceMs = now;
                } else if (now - belowSinceMs >= AWAY_DEBOUNCE_MS) {
                    currentState = STATE_AWAY;
                    stateChanged = true;
                }
            }
        }
    }

    drawPreviewUI(fb->buf);
    esp_camera_fb_return(fb);

    if (stateChanged || (now - lastSendMs >= HEARTBEAT_INTERVAL_MS)) {
        sendPresencePacket();
    }
}
