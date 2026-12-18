#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Preferences.h>

#include "protocol.h"
#include "m5stick_pins.h"
#include "display_m5stick.h"

// ============================================================================
// Timer & Alert Configuration
// ============================================================================
static constexpr uint32_t LINK_TIMEOUT_MS     = 8000;    // Mark NO CAM after 8s silence
static constexpr uint32_t AWAY_REMIND_SEC     = 300;     // Chirp after 5 min away
static constexpr uint32_t AWAY_REPEAT_SEC     = 120;     // Repeat chirp every 2 min
static constexpr uint32_t STRETCH_ALERT_SEC   = 3000;    // Gentle chime at 50 min focus
static constexpr uint32_t NVS_SAVE_INTERVAL_S = 60;      // Persist daily total every 60s
static constexpr uint8_t  BUZZER_LEDC_CH      = 0;

// ============================================================================
// Globals
// ============================================================================
LGFX_M5StickCustom tft;
Preferences        prefs;

portMUX_TYPE pktMux = portMUX_INITIALIZER_UNLOCKED;
PresencePacket latestPkt  = {};
bool           hasNewPkt  = false;
uint32_t       rxCount    = 0;
uint32_t       lastRxMs   = 0;

PresenceState  camState      = STATE_UNCALIBRATED;
uint32_t       sessionSec    = 0;
uint32_t       todaySec      = 0;
uint32_t       awaySec       = 0;
uint32_t       unsavedSec    = 0;
uint32_t       lastTickMs    = 0;
uint32_t       lastUiMs      = 0;

bool           muted         = false;
bool           debugView     = false;
uint8_t        screenRot     = 1;   // 1 or 3 (landscape 161x82)
bool           stretchChimed = false;
String         myMacStr;

// Button press timing
uint32_t btnADownMs = 0;
bool     btnALongFired = false;
uint32_t btnBDownMs = 0;
bool     btnBLongFired = false;
uint32_t btnCDownMs = 0;

// ============================================================================
// Buzzer & Battery Helpers
// ============================================================================
void beep(uint16_t freqHz, uint16_t durationMs) {
    if (muted) return;
    ledcWriteTone(BUZZER_LEDC_CH, freqHz);
    delay(durationMs);
    ledcWriteTone(BUZZER_LEDC_CH, 0);
}

int readBatteryPercent() {
    uint32_t mv = analogReadMilliVolts(M5_PIN_BAT_ADC) * 2;
    int pct = map(static_cast<long>(mv), 3300, 4150, 0, 100);
    return constrain(pct, 0, 100);
}

void formatMMSS(uint32_t totalSec, char *buf, size_t len) {
    uint32_t h = totalSec / 3600;
    uint32_t m = (totalSec % 3600) / 60;
    uint32_t s = totalSec % 60;
    if (h > 0) {
        snprintf(buf, len, "%lu:%02lu:%02lu",
                 static_cast<unsigned long>(h),
                 static_cast<unsigned long>(m),
                 static_cast<unsigned long>(s));
    } else {
        snprintf(buf, len, "%02lu:%02lu",
                 static_cast<unsigned long>(m),
                 static_cast<unsigned long>(s));
    }
}

void formatHHMM(uint32_t totalSec, char *buf, size_t len) {
    uint32_t h = totalSec / 3600;
    uint32_t m = (totalSec % 3600) / 60;
    snprintf(buf, len, "%02luh %02lum",
             static_cast<unsigned long>(h),
             static_cast<unsigned long>(m));
}

// ============================================================================
// ESP-NOW Receiver Callback (Compatible with ESP-IDF 4.x and 5.x)
// ============================================================================
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
void onEspNowRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    (void)info;
#else
void onEspNowRecv(const uint8_t *mac, const uint8_t *data, int len) {
    (void)mac;
#endif
    if (len != sizeof(PresencePacket)) return;

    PresencePacket incoming;
    memcpy(&incoming, data, sizeof(incoming));
    if (incoming.magic != DESKSENSE_MAGIC) return;

    portENTER_CRITICAL_ISR(&pktMux);
    latestPkt = incoming;
    hasNewPkt = true;
    rxCount++;
    lastRxMs = millis();
    portEXIT_CRITICAL_ISR(&pktMux);
}

bool initEspNow() {
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    myMacStr = WiFi.macAddress();

    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);

    if (esp_now_init() != ESP_OK) {
        Serial.println("[ESPNOW] Init failed");
        return false;
    }
    esp_now_register_recv_cb(onEspNowRecv);
    return true;
}

// ============================================================================
// Utilitarian Desk UI (161x82 Landscape)
// ============================================================================
void drawUI() {
    uint32_t now = millis();
    bool linkOk = (rxCount > 0) && ((now - lastRxMs) < LINK_TIMEOUT_MS);

    PresencePacket snap;
    portENTER_CRITICAL(&pktMux);
    snap = latestPkt;
    portEXIT_CRITICAL(&pktMux);

    int w = tft.width();
    int h = tft.height();

    if (debugView) {
        tft.fillScreen(TFT_BLACK);
        tft.fillRect(0, 0, w, 15, TFT_DARKGREY);
        tft.setTextDatum(TL_DATUM);
        tft.setTextSize(1);
        tft.setTextColor(TFT_WHITE, TFT_DARKGREY);
        tft.drawString("SENSOR DEBUG & MAC", 4, 4);

        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("MAC: " + myMacStr, 4, 20);

        char line[40];
        snprintf(line, sizeof(line), "LINK: %s  RX: %lu",
                 linkOk ? "OK" : "LOST", static_cast<unsigned long>(rxCount));
        tft.setTextColor(linkOk ? TFT_GREEN : TFT_RED, TFT_BLACK);
        tft.drawString(line, 4, 34);

        snprintf(line, sizeof(line), "DIFF: %4.1f / THR: %4.1f",
                 snap.diffScore / 10.0f, snap.threshold / 10.0f);
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawString(line, 4, 48);

        snprintf(line, sizeof(line), "SEQ:%lu  BAT:%d%%",
                 static_cast<unsigned long>(snap.seq), readBatteryPercent());
        tft.setTextColor(TFT_CYAN, TFT_BLACK);
        tft.drawString(line, 4, 64);
        return;
    }

    // Top status bar
    uint16_t barColor = TFT_DARKGREY;
    const char *statusText = "WAITING CAM";

    if (!linkOk) {
        barColor   = TFT_RED;
        statusText = "NO CAM LINK";
    } else if (camState == STATE_UNCALIBRATED) {
        barColor   = TFT_CYAN;
        statusText = "CALIBRATE CAM";
    } else if (camState == STATE_PRESENT) {
        barColor   = TFT_DARKGREEN;
        statusText = "FOCUS ACTIVE";
    } else {
        barColor   = TFT_ORANGE;
        statusText = "BACK TO DESK";
    }

    tft.fillRect(0, 0, w, 16, barColor);
    tft.setTextDatum(TL_DATUM);
    tft.setTextSize(1);
    tft.setTextColor(TFT_WHITE, barColor);
    tft.drawString(statusText, 4, 4);

    char batBuf[12];
    snprintf(batBuf, sizeof(batBuf), "%d%%", readBatteryPercent());
    tft.setTextDatum(TR_DATUM);
    tft.drawString(batBuf, w - 4, 4);

    // Center focus / away readout
    tft.fillRect(0, 16, w, h - 32, TFT_BLACK);
    char bigTime[16];
    if (linkOk && camState == STATE_AWAY) {
        formatMMSS(awaySec, bigTime, sizeof(bigTime));
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor(TFT_ORANGE, TFT_BLACK);
        tft.setTextSize(3);
        tft.drawString(bigTime, w / 2, 36);
        tft.setTextSize(1);
        tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        tft.drawString("AWAY TIME", w / 2, 57);
    } else {
        formatMMSS(sessionSec, bigTime, sizeof(bigTime));
        tft.setTextDatum(MC_DATUM);
        tft.setTextColor((linkOk && camState == STATE_PRESENT) ? TFT_WHITE : TFT_LIGHTGREY, TFT_BLACK);
        tft.setTextSize(strlen(bigTime) > 5 ? 2 : 3);
        tft.drawString(bigTime, w / 2, 41);
    }

    // Bottom footer: daily total + mute state
    tft.drawFastHLine(0, h - 16, w, TFT_DARKGREY);
    tft.fillRect(0, h - 15, w, 15, TFT_BLACK);

    char todayBuf[20];
    formatHHMM(todaySec, todayBuf, sizeof(todayBuf));
    tft.setTextDatum(TL_DATUM);
    tft.setTextSize(1);
    tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    tft.drawString(String("TODAY ") + todayBuf, 4, h - 11);

    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(muted ? TFT_RED : TFT_DARKGREY, TFT_BLACK);
    tft.drawString(muted ? "MUTE" : "SND", w - 4, h - 11);
}

// ============================================================================
// Button Handling
// ============================================================================
void handleButtons() {
    uint32_t now = millis();

    // Button A (Front): short = toggle Debug view, hold 2s = reset today's stats
    bool aPressed = (digitalRead(M5_PIN_BTN_A) == LOW);
    if (aPressed) {
        if (btnADownMs == 0) {
            btnADownMs = now;
            btnALongFired = false;
        } else if (!btnALongFired && (now - btnADownMs >= 2000)) {
            btnALongFired = true;
            sessionSec = 0;
            todaySec   = 0;
            awaySec    = 0;
            prefs.putUInt("todaySec", 0);
            beep(1200, 90);
            delay(50);
            beep(1600, 90);
            drawUI();
        }
    } else if (btnADownMs != 0) {
        if (!btnALongFired && (now - btnADownMs >= 40)) {
            debugView = !debugView;
            tft.fillScreen(TFT_BLACK);
            drawUI();
        }
        btnADownMs = 0;
    }

    // Button B (Side): short = mute/unmute, hold 2s = flip 180 deg rotation
    bool bPressed = (digitalRead(M5_PIN_BTN_B) == LOW);
    if (bPressed) {
        if (btnBDownMs == 0) {
            btnBDownMs = now;
            btnBLongFired = false;
        } else if (!btnBLongFired && (now - btnBDownMs >= 2000)) {
            btnBLongFired = true;
            screenRot = (screenRot == 1) ? 3 : 1;
            prefs.putUChar("rot", screenRot);
            tft.setRotation(screenRot);
            tft.fillScreen(TFT_BLACK);
            beep(1000, 60);
            drawUI();
        }
    } else if (btnBDownMs != 0) {
        if (!btnBLongFired && (now - btnBDownMs >= 40)) {
            muted = !muted;
            prefs.putBool("muted", muted);
            if (!muted) beep(1400, 50);
            drawUI();
        }
        btnBDownMs = 0;
    }

    // Button C (Power): hold 3s to save & shut down cleanly on battery
    bool cPressed = (digitalRead(M5_PIN_BTN_C) == LOW);
    if (cPressed) {
        if (btnCDownMs == 0) {
            btnCDownMs = now;
        } else if (now - btnCDownMs >= 3000) {
            prefs.putUInt("todaySec", todaySec);
            tft.fillScreen(TFT_BLACK);
            tft.setTextDatum(MC_DATUM);
            tft.setTextSize(1);
            tft.setTextColor(TFT_ORANGE, TFT_BLACK);
            tft.drawString("SAVED - POWER OFF", tft.width() / 2, tft.height() / 2);
            beep(800, 120);
            delay(400);
            digitalWrite(M5_PIN_HOLD, LOW);
            while (true) delay(100);
        }
    } else {
        btnCDownMs = 0;
    }
}

// ============================================================================
// Setup & Loop
// ============================================================================
void setup() {
    // 1. Latch battery power immediately
    pinMode(M5_PIN_HOLD, OUTPUT);
    digitalWrite(M5_PIN_HOLD, HIGH);

    Serial.begin(115200);
    pinMode(M5_PIN_BTN_A, INPUT);
    pinMode(M5_PIN_BTN_B, INPUT);
    pinMode(M5_PIN_BTN_C, INPUT);
    pinMode(M5_PIN_LED, OUTPUT);
    digitalWrite(M5_PIN_LED, LOW);

    analogReadResolution(12);
    ledcSetup(BUZZER_LEDC_CH, 2000, 8);
    ledcAttachPin(M5_PIN_BUZZER, BUZZER_LEDC_CH);

    // 2. Restore saved settings & today's total
    prefs.begin("desksense", false);
    todaySec  = prefs.getUInt("todaySec", 0);
    muted     = prefs.getBool("muted", false);
    screenRot = prefs.getUChar("rot", 1);
    if (screenRot != 1 && screenRot != 3) screenRot = 1;

    // 3. Initialize calibrated 0.96" ST7735S display
    tft.init();
    tft.setRotation(screenRot);
    tft.setBrightness(210);
    tft.fillScreen(TFT_BLACK);

    // 4. Start ESP-NOW listener
    initEspNow();

    beep(1500, 60);
    lastTickMs = millis();
    drawUI();
}

void loop() {
    handleButtons();

    // Pull latest ESP-NOW state safely
    bool gotPacket = false;
    PresencePacket snap;
    portENTER_CRITICAL(&pktMux);
    if (hasNewPkt) {
        snap = latestPkt;
        hasNewPkt = false;
        gotPacket = true;
    }
    portEXIT_CRITICAL(&pktMux);

    if (gotPacket) {
        PresenceState prev = camState;
        camState = static_cast<PresenceState>(snap.state);

        if (prev != STATE_PRESENT && camState == STATE_PRESENT) {
            // Returned to desk
            awaySec = 0;
            stretchChimed = false;
            beep(1800, 50);
            drawUI();
        } else if (prev == STATE_PRESENT && camState == STATE_AWAY) {
            // Left desk: reset active streak, keep today's total
            prefs.putUInt("todaySec", todaySec);
            sessionSec = 0;
            awaySec    = 0;
            beep(900, 70);
            drawUI();
        }
    }

    // 1-second timer tick
    uint32_t now = millis();
    if (now - lastTickMs >= 1000) {
        lastTickMs += 1000;
        bool linkOk = (rxCount > 0) && ((now - lastRxMs) < LINK_TIMEOUT_MS);

        if (linkOk && camState == STATE_PRESENT) {
            sessionSec++;
            todaySec++;
            unsavedSec++;
            digitalWrite(M5_PIN_LED, LOW);

            if (unsavedSec >= NVS_SAVE_INTERVAL_S) {
                prefs.putUInt("todaySec", todaySec);
                unsavedSec = 0;
            }
            if (!stretchChimed && sessionSec >= STRETCH_ALERT_SEC) {
                stretchChimed = true;
                beep(1200, 80);
                delay(60);
                beep(1600, 80);
            }
        } else if (linkOk && camState == STATE_AWAY) {
            awaySec++;
            if (awaySec >= AWAY_REMIND_SEC &&
                ((awaySec - AWAY_REMIND_SEC) % AWAY_REPEAT_SEC == 0)) {
                beep(1000, 100);
                delay(70);
                beep(1000, 100);
            }
        }
        drawUI();
    }
}
