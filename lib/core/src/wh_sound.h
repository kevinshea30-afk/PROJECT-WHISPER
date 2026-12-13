#pragma once
// Retro sound effects as tone sequences (square-ish beeps through the Cardputer speaker).
#include <stddef.h>
#include <stdint.h>

namespace wh {

struct Note { uint16_t hz; uint16_t ms; };  // hz = 0 -> rest

enum class Sfx : uint8_t {
  None, KeyClick, BootOk, BootFail, BootReady, MsgIn, MsgSent, Delivered, Failed, PeerFound, SosAlarm, SosSent,
  SosCancelled, Error, Pair
};

struct SfxPattern { const Note* notes; uint8_t count; bool loop; uint8_t priority; };
SfxPattern sfxPattern(Sfx s);

class SoundSequencer {
 public:
  // Starts a pattern unless a higher-priority one is playing.
  void play(Sfx s, uint32_t nowMs);
  void stop();
  bool playing() const { return cur_ != Sfx::None; }
  Sfx current() const { return cur_; }
  // Returns true and fills hz/ms when a new note must start now (hz may be 0 for a rest).
  bool tick(uint32_t nowMs, uint16_t& hz, uint16_t& ms);

 private:
  Sfx cur_ = Sfx::None;
  SfxPattern pat_{nullptr, 0, false, 0};
  uint8_t idx_ = 0;
  uint32_t nextMs_ = 0;
  bool started_ = false;
};

}  // namespace wh
