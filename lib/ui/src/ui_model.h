#pragma once
// Everything the UI needs to draw, filled in by the device glue (or by the PC screenshot renderer).
#include <stddef.h>
#include <stdint.h>

#include "wh_messenger.h"
#include "wh_nmea.h"
#include "wh_settings.h"
#include "wh_sound.h"

namespace ui {

struct BootLine {
  char label[28];
  char result[20];
  uint8_t state;  // 0 = running, 1 = OK, 2 = WARN, 3 = FAIL, 4 = INFO
};

struct BootLog {
  static constexpr int MAX = 10;
  BootLine lines[MAX];
  int count = 0;
  bool done = false;
};

struct UiModel {
  uint32_t nowMs = 0;
  const char* version = "1.0.1";
  // hardware / self test
  char hostName[20] = "?";
  char capName[24] = "?";
  bool radioOk = false;
  int radioErr = 0;
  float noiseFloorDbm = 0;
  char planCode[24] = "";
  float freqMhz = 0;
  float bwKhz = 0;
  int sf = 0;
  int txPowerDbm = 0;
  bool gpsAlive = false;
  bool sdOk = false;
  uint32_t sdFreeMB = 0;
  uint32_t sdLogKB = 0;
  int battPct = -1;
  float battV = 0;
  bool charging = false;
  uint32_t uptimeS = 0;
  // identity
  uint32_t nodeId = 0;
  bool keySet = false;
  char keyFp[10] = "";
  uint16_t netId = 0;
  // GPS + time
  const wh::GpsData* gps = nullptr;
  uint32_t fixAgeS = 0;
  bool utcValid = false;
  int64_t utc = 0;
  // protocol engine + settings
  const wh::Messenger* msg = nullptr;
  const wh::Settings* settings = nullptr;
  float airtimePct = 0;
  // own SOS hold-to-trigger progress (0 = not held)
  uint32_t sosHoldMs = 0;
};

enum class Key : uint8_t {
  None, Char, Enter, Backspace, Tab, BackTab, Esc, Up, Down, Left, Right, Screen /* c = '1'..'6' */
};

struct KeyEvent {
  Key key = Key::None;
  char c = 0;
};

// Actions the UI asks the device to perform.
struct UiHost {
  virtual ~UiHost() {}
  virtual bool sendChat(const char* text) = 0;
  virtual void startSos() = 0;
  virtual void cancelSos() = 0;
  virtual void startPairing() = 0;
  virtual void unpair() = 0;
  virtual void applySettings(const wh::Settings& s) = 0;  // persist + reconfigure
  virtual bool setPassphrase(const char* pass) = 0;     // derive + persist key
  virtual void runSelfTest() = 0;
  virtual void factoryReset() = 0;
  virtual void playSfx(wh::Sfx s) = 0;
};

}  // namespace ui
