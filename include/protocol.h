#pragma once
#include <stdint.h>

// Shared ESP-NOW packet protocol between Adafruit MEMENTO (TX)
// and M5StickC Plus2 (RX).

#define DESKSENSE_MAGIC     0x53495431UL  // ASCII "SIT1"
#define DESKSENSE_VERSION   1
#define ESPNOW_CHANNEL      1

// Default broadcast MAC works out-of-the-box with zero pairing needed.
// Optional: replace with your M5StickC Plus2 Wi-Fi STA MAC (shown on the
// M5StickC Debug view) if you want private unicast delivery later.
static const uint8_t TARGET_PEER_MAC[6] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF
};

enum PresenceState : uint8_t {
    STATE_UNCALIBRATED = 0,
    STATE_AWAY         = 1,
    STATE_PRESENT      = 2
};

typedef struct __attribute__((packed)) {
    uint32_t magic;      // Must match DESKSENSE_MAGIC
    uint8_t  version;    // Protocol version
    uint8_t  state;      // PresenceState
    uint16_t diffScore;  // Mean DC-compensated pixel diff x10 (e.g., 185 = 18.5)
    uint16_t threshold;  // Active detection threshold x10
    uint32_t seq;        // Monotonic packet sequence number
} PresencePacket;
