#pragma once
// Hardware variant detection: host (Cardputer vs Cardputer-Adv) and LoRa cap (LoRa-1262 vs LoRa868).
#include <stdint.h>

#include "wh_settings.h"

enum class HostKind : uint8_t { Unknown, Cardputer, CardputerAdv };
enum class CapKind : uint8_t { None, LoRa1262, LoRa868 };

struct BoardInfo {
  HostKind host = HostKind::Unknown;
  bool capBus = false;          // host has the EXT Cap-Bus (Cardputer-Adv only)
  bool expanderFound = false;   // PI4IOE5V6408 answered at 0x43
  uint8_t expanderId = 0;
  bool rfSwitchOn = false;      // P0 driven high
  CapKind cap = CapKind::None;  // what we will drive (detected, or forced by the settings override)
  bool overridden = false;
};

const char* hostName(HostKind h);
const char* capName(CapKind c);

// Step 1: identify the host board (M5Unified board id).
void detectHost(BoardInfo& b);
// Step 2: probe the PI4IOE5V6408 on the internal I2C bus (only on a host with a Cap-Bus).
void probeExpander(BoardInfo& b);
// Step 3: choose the cap variant (auto from the probe, or the override) and enable the RF switch if needed.
void selectCap(BoardInfo& b, wh::CapOverride ov);
