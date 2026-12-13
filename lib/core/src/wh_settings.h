#pragma once
// Persistent user settings. Serialized as a versioned, CRC-protected blob (stored in NVS on the device).
#include <stddef.h>
#include <stdint.h>

#include "wh_packet.h"

namespace wh {

enum class Theme : uint8_t { Green = 0, Amber = 1, White = 2, COUNT };
enum class CapOverride : uint8_t { Auto = 0, LoRa1262 = 1, LoRa868 = 2, None = 3, COUNT };

struct Settings {
  char nick[MAX_NICK + 1];
  uint8_t region;       // Region
  uint8_t preset;       // Preset
  uint8_t channel;      // US channel 0..7
  int8_t txPowerDbm;    // requested, clamped by plan
  uint16_t beaconSec;   // 0 = off
  uint8_t smartBeacon;  // also beacon early when moved > 50 m
  uint8_t units;        // Units
  int8_t tzQuarterHours;// UTC offset in 15-min steps (-48..56)
  uint8_t usDst;        // apply US DST rule
  uint8_t theme;        // Theme
  uint8_t scanlines;    // CRT scanline effect
  uint8_t brightness;   // 1..10
  uint8_t dimSec;       // dim backlight after N s idle (0 = never)
  uint8_t offMin;       // screen off after N min idle (0 = never)
  uint8_t sound;        // master sound enable
  uint8_t volume;       // 1..10
  uint8_t keyClick;     // key click sound
  uint8_t sdLog;        // log to SD when present
  uint8_t capOverride;  // CapOverride
  uint8_t peerLock;     // only accept the paired peer id
  uint32_t peerId;      // paired peer node id (0 = none)
  char peerNick[MAX_NICK + 1];
};

void defaultSettings(Settings& s);
// Clamp every field to a legal value. Returns true if anything was changed.
bool sanitizeSettings(Settings& s);

constexpr uint8_t SETTINGS_VERSION = 1;
constexpr size_t SETTINGS_BLOB_MAX = 96;
size_t serializeSettings(const Settings& s, uint8_t* out, size_t cap);
// Returns false (and leaves defaults) if the blob is missing, truncated, corrupt or from an unknown version.
bool deserializeSettings(const uint8_t* in, size_t len, Settings& s);

uint16_t crc16Ccitt(const uint8_t* d, size_t n);

// Beacon interval choices shown in the settings UI.
constexpr uint16_t BEACON_CHOICES[] = {0, 15, 30, 60, 120, 300, 600};
constexpr size_t BEACON_CHOICES_N = sizeof(BEACON_CHOICES) / sizeof(BEACON_CHOICES[0]);

}  // namespace wh
