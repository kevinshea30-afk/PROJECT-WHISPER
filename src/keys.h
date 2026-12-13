#pragma once
// Cardputer keyboard -> Whisper UI key events, with auto-repeat and the Ctrl+Alt+S SOS hold timer.
#include <stdint.h>

#include "ui_model.h"

class KeyInput {
 public:
  // Call after M5Cardputer.update(). Returns up to 'cap' events; sets sosHoldMs (0 when not held).
  int poll(uint32_t nowMs, ui::KeyEvent* out, int cap);
  uint32_t sosHoldMs() const { return sosHoldMs_; }
  bool anyActivity() { bool a = activity_; activity_ = false; return a; }

 private:
  int translate(ui::KeyEvent* out, int cap);
  uint32_t sosStart_ = 0, sosHoldMs_ = 0;
  bool sosHeld_ = false;
  bool repeatable_ = false;
  ui::KeyEvent repeatEv_{};
  uint32_t nextRepeatMs_ = 0;
  bool activity_ = false;
};
