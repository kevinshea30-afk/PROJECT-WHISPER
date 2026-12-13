#include "board.h"

#include <M5Unified.h>
#include <utility/PI4IOE5V6408_Class.hpp>

#include "pins.h"

static m5::PI4IOE5V6408_Class ioe(pins::IOE_ADDR, 400000, &m5::In_I2C);

const char* hostName(HostKind h) {
  switch (h) {
    case HostKind::Cardputer: return "CARDPUTER";
    case HostKind::CardputerAdv: return "CARDPUTER-ADV";
    default: return "UNKNOWN";
  }
}

const char* capName(CapKind c) {
  switch (c) {
    case CapKind::LoRa1262: return "LORA-1262";
    case CapKind::LoRa868: return "LORA868";
    default: return "NONE";
  }
}

void detectHost(BoardInfo& b) {
  switch (M5.getBoard()) {
    case m5::board_t::board_M5CardputerADV: b.host = HostKind::CardputerAdv; b.capBus = true; break;
    case m5::board_t::board_M5Cardputer: b.host = HostKind::Cardputer; b.capBus = false; break;
    default:
      // Unknown S3 board: assume an Adv-compatible Cap-Bus so the radio can still be tried.
      b.host = HostKind::Unknown;
      b.capBus = true;
      break;
  }
}

void probeExpander(BoardInfo& b) {
  b.expanderFound = false;
  b.expanderId = 0;
  if (!b.capBus) return;
  if (!m5::In_I2C.isEnabled()) return;
  // Device ID / control register 0x01: bits 7..5 are the manufacturer id (0b101 for PI4IOE5V6408).
  uint8_t id = 0;
  if (!m5::In_I2C.readRegister(pins::IOE_ADDR, 0x01, &id, 1, 400000)) return;
  b.expanderId = id;
  b.expanderFound = ((id & 0xE0) == 0xA0) && ioe.begin();
}

static bool enableRfSwitch() {
  bool ok = ioe.setDirection(pins::IOE_RF_PIN, true);   // output
  ok = ioe.setHighImpedance(pins::IOE_RF_PIN, false) && ok;
  ok = ioe.digitalWrite(pins::IOE_RF_PIN, true) && ok;
  return ok;
}

void selectCap(BoardInfo& b, wh::CapOverride ov) {
  b.overridden = false;
  b.rfSwitchOn = false;
  if (!b.capBus) {  // original Cardputer: its keyboard uses the cap pins, never drive them
    b.cap = CapKind::None;
    return;
  }
  switch (ov) {
    case wh::CapOverride::LoRa1262: b.cap = CapKind::LoRa1262; b.overridden = true; break;
    case wh::CapOverride::LoRa868: b.cap = CapKind::LoRa868; b.overridden = true; break;
    case wh::CapOverride::None: b.cap = CapKind::None; b.overridden = true; break;
    default: b.cap = b.expanderFound ? CapKind::LoRa1262 : CapKind::LoRa868; break;
  }
  if (b.cap == CapKind::LoRa1262 && b.expanderFound) b.rfSwitchOn = enableRfSwitch();
}
