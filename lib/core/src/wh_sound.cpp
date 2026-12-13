#include "wh_sound.h"

namespace wh {

static const Note N_CLICK[] = {{2400, 4}};
static const Note N_BOOTOK[] = {{1200, 18}, {1800, 22}};
static const Note N_BOOTFAIL[] = {{300, 120}, {0, 40}, {220, 160}};
static const Note N_READY[] = {{880, 60}, {0, 20}, {1320, 60}, {0, 20}, {1760, 110}};
static const Note N_MSGIN[] = {{1568, 45}, {0, 15}, {2093, 45}, {0, 15}, {2637, 70}};
static const Note N_SENT[] = {{1760, 25}};
static const Note N_DELIV[] = {{2093, 30}, {0, 10}, {2637, 40}};
static const Note N_FAIL[] = {{440, 90}, {0, 30}, {330, 140}};
static const Note N_PEER[] = {{1046, 40}, {1318, 40}, {1568, 60}};
static const Note N_SOSALARM[] = {{1440, 220}, {960, 220}, {1440, 220}, {960, 220}, {0, 160}};
static const Note N_SOSSENT[] = {{1200, 70}, {0, 40}, {1200, 70}, {0, 40}, {1200, 70}};
static const Note N_SOSCANCEL[] = {{1320, 80}, {990, 80}, {660, 140}};
static const Note N_ERROR[] = {{200, 200}};
static const Note N_PAIR[] = {{988, 50}, {0, 20}, {1319, 50}, {0, 20}, {1976, 50}, {0, 20}, {2637, 90}};

#define PAT(a, loop, prio) SfxPattern{a, (uint8_t)(sizeof(a) / sizeof(a[0])), loop, prio}

SfxPattern sfxPattern(Sfx s) {
  switch (s) {
    case Sfx::KeyClick: return PAT(N_CLICK, false, 0);
    case Sfx::BootOk: return PAT(N_BOOTOK, false, 1);
    case Sfx::BootFail: return PAT(N_BOOTFAIL, false, 2);
    case Sfx::BootReady: return PAT(N_READY, false, 2);
    case Sfx::MsgIn: return PAT(N_MSGIN, false, 3);
    case Sfx::MsgSent: return PAT(N_SENT, false, 1);
    case Sfx::Delivered: return PAT(N_DELIV, false, 2);
    case Sfx::Failed: return PAT(N_FAIL, false, 3);
    case Sfx::PeerFound: return PAT(N_PEER, false, 2);
    case Sfx::SosAlarm: return PAT(N_SOSALARM, true, 9);
    case Sfx::SosSent: return PAT(N_SOSSENT, false, 5);
    case Sfx::SosCancelled: return PAT(N_SOSCANCEL, false, 5);
    case Sfx::Error: return PAT(N_ERROR, false, 3);
    case Sfx::Pair: return PAT(N_PAIR, false, 4);
    default: return SfxPattern{nullptr, 0, false, 0};
  }
}

void SoundSequencer::play(Sfx s, uint32_t now) {
  SfxPattern p = sfxPattern(s);
  if (!p.count) return;
  if (cur_ != Sfx::None && pat_.priority > p.priority) return;
  cur_ = s;
  pat_ = p;
  idx_ = 0;
  nextMs_ = now;
  started_ = false;
}

void SoundSequencer::stop() {
  cur_ = Sfx::None;
  pat_ = SfxPattern{nullptr, 0, false, 0};
}

bool SoundSequencer::tick(uint32_t now, uint16_t& hz, uint16_t& ms) {
  if (cur_ == Sfx::None) return false;
  if ((int32_t)(now - nextMs_) < 0) return false;
  if (idx_ >= pat_.count) {
    if (pat_.loop) idx_ = 0;
    else { stop(); return false; }
  }
  const Note& n = pat_.notes[idx_++];
  hz = n.hz;
  ms = n.ms;
  nextMs_ = now + n.ms;
  started_ = true;
  return true;
}

}  // namespace wh
