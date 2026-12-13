#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "wh_geo.h"
#include "wh_radioplan.h"
#include "wh_time.h"

namespace ui {

using namespace wh;

static constexpr int TOP_H = 10;      // status bar rows 0..9
static constexpr int BOT_Y = 125;     // hint bar rows 125..134
static constexpr int CONTENT_Y = 11;  // first content row
static constexpr float PI_F = 3.14159265f;

static const char* const TAB_NAMES[] = {"CHAT", "NAV", "GPS", "SYS", "SET", "HELP"};

// ---------------------------------------------------------------- LineEdit
bool LineEdit::insert(char c) {
  if (len_ >= max_) return false;
  uint8_t u = (uint8_t)c;
  if (u < 0x20 || u == 0x7F) return false;
  buf_[len_++] = c;
  buf_[len_] = 0;
  return true;
}

void LineEdit::set(const char* s) {
  clear();
  while (s && *s) insert(*s++);
}

// ---------------------------------------------------------------- helpers
static bool blink(uint32_t now, uint32_t period = 1000) { return (now % period) < period / 2; }

static void localClock(const UiModel& m, char* out, size_t cap, bool withSeconds = false, bool* dst = nullptr) {
  if (!m.utcValid || !m.settings) {
    snprintf(out, cap, withSeconds ? "--:--:--" : "--:--");
    return;
  }
  CivilTime t = localFromUtc(m.utc, m.settings->tzQuarterHours, m.settings->usDst, dst);
  if (withSeconds) snprintf(out, cap, "%02d:%02d:%02d", t.hour, t.minute, t.second);
  else snprintf(out, cap, "%02d:%02d", t.hour, t.minute);
}

static Units unitsOf(const UiModel& m) { return m.settings && m.settings->units ? Units::Metric : Units::Imperial; }

bool Ui::peerGeometry(const UiModel& m, double& distM, double& brg) const {
  if (!m.msg || !m.gps || !m.gps->fix) return false;
  const PeerState& pr = m.msg->peer();
  if (!pr.hasPos) return false;
  double plat = pr.pos.latE7 / 1e7, plon = pr.pos.lonE7 / 1e7;
  distM = distanceM(m.gps->lat, m.gps->lon, plat, plon);
  brg = bearingDeg(m.gps->lat, m.gps->lon, plat, plon);
  return true;
}

// ---------------------------------------------------------------- lifecycle
void Ui::begin(UiHost* host) {
  host_ = host;
  chatInput_.setMax(MAX_TEXT);
}

void Ui::setScreen(Screen s) {
  screen_ = s;
  if (s == Screen::Chat) unread_ = 0;
}

void Ui::toast(const char* text, uint32_t now, uint32_t ms) {
  snprintf(toast_, sizeof toast_, "%s", text);
  toastUntil_ = now + ms;
}

void Ui::raiseAlarm(uint32_t now) {
  alarm_ = true;
  alarmSince_ = now;
}

void Ui::debugOpenModal(Modal md, const char* text) {
  modal_ = md;
  modalInput_.setMax(md == Modal::Nick ? MAX_NICK : MAX_PASSPHRASE);
  modalInput_.set(text ? text : "");
}

void Ui::tick(const UiModel& m) {
  if (!m.msg) return;
  if (m.sosHoldMs == 0) {
    sosHoldFired_ = false;
  } else if (m.sosHoldMs >= 2000 && !sosHoldFired_) {
    sosHoldFired_ = true;
    if (m.msg->sosActive()) {
      host_->cancelSos();
      toast("SOS CANCELLED", m.nowMs);
    } else {
      host_->startSos();
      toast("SOS ACTIVATED", m.nowMs);
    }
  }
}

// ---------------------------------------------------------------- input
void Ui::handleKey(const KeyEvent& e, const UiModel& m) {
  if (e.key == Key::None) return;
  if (alarm_) {  // any key silences an incoming SOS alarm
    alarm_ = false;
    setScreen(Screen::Nav);
    toast("ALARM SILENCED - NAV SHOWS SENDER", m.nowMs, 3000);
    return;
  }
  if (host_) host_->playSfx(Sfx::KeyClick);
  if (modal_ != Modal::None) {
    modalKey(e, m);
    return;
  }
  switch (e.key) {
    case Key::Tab: setScreen((Screen)(((int)screen_ + 1) % (int)Screen::COUNT)); return;
    case Key::BackTab: setScreen((Screen)(((int)screen_ + (int)Screen::COUNT - 1) % (int)Screen::COUNT)); return;
    case Key::Screen:
      if (e.c >= '1' && e.c <= '6') setScreen((Screen)(e.c - '1'));
      return;
    case Key::Esc:
      if (screen_ != Screen::Chat) setScreen(Screen::Chat);
      else chatInput_.clear();
      return;
    default: break;
  }
  if (screen_ != Screen::Chat && e.key == Key::Char && e.c >= '1' && e.c <= '6' && screen_ != Screen::Settings) {
    setScreen((Screen)(e.c - '1'));
    return;
  }
  switch (screen_) {
    case Screen::Chat:
      if (e.key == Key::Char) {
        if (!chatInput_.insert(e.c) && host_) host_->playSfx(Sfx::Error);
      } else if (e.key == Key::Backspace) {
        chatInput_.backspace();
      } else if (e.key == Key::Enter) {
        if (!chatInput_.len()) return;
        if (!m.keySet) {
          toast("SET A SHARED KEY FIRST (SET)", m.nowMs);
          if (host_) host_->playSfx(Sfx::Error);
        } else if (host_ && host_->sendChat(chatInput_.str())) {
          chatInput_.clear();
          chatScroll_ = 0;
          host_->playSfx(Sfx::MsgSent);
        } else {
          toast("OUTBOX FULL - WAIT", m.nowMs);
          if (host_) host_->playSfx(Sfx::Error);
        }
      } else if (e.key == Key::Up) {
        chatScroll_++;
      } else if (e.key == Key::Down) {
        if (chatScroll_ > 0) chatScroll_--;
      }
      break;
    case Screen::Settings: settingsKey(e, m); break;
    case Screen::Help:
      if (e.key == Key::Up && helpScroll_ > 0) helpScroll_--;
      if (e.key == Key::Down) helpScroll_++;
      break;
    default: break;
  }
}

// ---------------------------------------------------------------- settings model
enum SetItem {
  S_NICK, S_KEY, S_PAIR, S_LOCK, S_REGION, S_PRESET, S_CHANNEL, S_POWER, S_BEACON, S_SMART, S_UNITS, S_TZ, S_DST,
  S_THEME, S_SCAN, S_BRIGHT, S_DIM, S_OFF, S_SOUND, S_VOLUME, S_CLICK, S_SDLOG, S_CAP, S_SELFTEST, S_RESET, S_ABOUT,
  S_COUNT
};
static const char* const SET_LABELS[S_COUNT] = {
    "CALLSIGN", "SHARED KEY", "PAIR", "PEER LOCK", "REGION", "PRESET", "CHANNEL", "TX POWER", "BEACON", "SMART BCN",
    "UNITS", "UTC OFFSET", "US DST", "THEME", "SCANLINES", "BRIGHTNESS", "DIM AFTER", "SCREEN OFF", "SOUND", "VOLUME",
    "KEY CLICK", "SD LOGGING", "LORA CAP", "SELF TEST", "FACTORY RESET", "ABOUT"};
static const uint8_t DIM_CHOICES[] = {0, 15, 30, 60, 120};
static const uint8_t OFF_CHOICES[] = {0, 1, 2, 5, 10, 30};

template <typename T, size_t N>
static T cycle(const T (&arr)[N], T cur, int dir) {
  size_t i = 0;
  for (size_t k = 0; k < N; k++)
    if (arr[k] == cur) i = k;
  i = (i + N + (size_t)(dir > 0 ? 1 : N - 1)) % N;
  return arr[i];
}

void Ui::settingValue(int it, const UiModel& m, char* o, size_t n) {
  const Settings& s = edit_;
  auto onoff = [&](uint8_t v) { snprintf(o, n, "%s", v ? "ON" : "OFF"); };
  switch (it) {
    case S_NICK: snprintf(o, n, "%s", s.nick); break;
    case S_KEY: snprintf(o, n, "%s", m.keySet ? m.keyFp : "NOT SET"); break;
    case S_PAIR: snprintf(o, n, "%s", s.peerId ? (s.peerNick[0] ? s.peerNick : "PAIRED") : "NONE"); break;
    case S_LOCK: onoff(s.peerLock); break;
    case S_REGION: snprintf(o, n, "%s", regionName((Region)s.region)); break;
    case S_PRESET: snprintf(o, n, "%s", presetName((Preset)s.preset)); break;
    case S_CHANNEL:
      if (s.region == (uint8_t)Region::EU868) snprintf(o, n, "869.525");
      else snprintf(o, n, "%.1f MHz", (double)usChannelMhz(s.channel));
      break;
    case S_POWER: {
      RadioPlan pl = makePlan((Region)s.region, (Preset)s.preset, s.channel);
      snprintf(o, n, "%d dBm", clampPower(pl, s.txPowerDbm));
      break;
    }
    case S_BEACON:
      if (!s.beaconSec) snprintf(o, n, "OFF");
      else if (s.beaconSec < 60) snprintf(o, n, "%us", (unsigned)s.beaconSec);
      else snprintf(o, n, "%um", (unsigned)(s.beaconSec / 60));
      break;
    case S_SMART: onoff(s.smartBeacon); break;
    case S_UNITS: snprintf(o, n, "%s", s.units ? "METRIC" : "IMPERIAL"); break;
    case S_TZ: {
      int q = s.tzQuarterHours;
      int a = q < 0 ? -q : q;
      snprintf(o, n, "UTC%c%d:%02d", q < 0 ? '-' : '+', a / 4, (a % 4) * 15);
      break;
    }
    case S_DST: onoff(s.usDst); break;
    case S_THEME: snprintf(o, n, "%s", s.theme == 1 ? "AMBER" : (s.theme == 2 ? "WHITE" : "GREEN")); break;
    case S_SCAN: onoff(s.scanlines); break;
    case S_BRIGHT: snprintf(o, n, "%u/10", (unsigned)s.brightness); break;
    case S_DIM:
      if (!s.dimSec) snprintf(o, n, "NEVER");
      else if (s.dimSec < 60) snprintf(o, n, "%us", (unsigned)s.dimSec);
      else snprintf(o, n, "%um", (unsigned)(s.dimSec / 60));
      break;
    case S_OFF:
      if (!s.offMin) snprintf(o, n, "NEVER");
      else snprintf(o, n, "%um", (unsigned)s.offMin);
      break;
    case S_SOUND: onoff(s.sound); break;
    case S_VOLUME: snprintf(o, n, "%u/10", (unsigned)s.volume); break;
    case S_CLICK: onoff(s.keyClick); break;
    case S_SDLOG: snprintf(o, n, "%s", s.sdLog ? (m.sdOk ? "ON" : "ON (NO SD)") : "OFF"); break;
    case S_CAP: {
      static const char* const C[] = {"AUTO", "LORA-1262", "LORA868", "NONE"};
      snprintf(o, n, "%s", C[s.capOverride % 4]);
      break;
    }
    case S_SELFTEST: snprintf(o, n, "RUN \x05"); break;
    case S_RESET: snprintf(o, n, "\x05"); break;
    case S_ABOUT: snprintf(o, n, "v%s", m.version); break;
    default: o[0] = 0;
  }
}

void Ui::settingChange(int it, int dir, const UiModel& m) {
  Settings& s = edit_;
  switch (it) {
    case S_LOCK:
      if (s.peerId) s.peerLock ^= 1;
      else toast("PAIR FIRST", m.nowMs);
      break;
    case S_REGION: s.region = (uint8_t)((s.region + (dir > 0 ? 1 : (int)Region::COUNT - 1)) % (int)Region::COUNT); break;
    case S_PRESET: s.preset = (uint8_t)((s.preset + (dir > 0 ? 1 : (int)Preset::COUNT - 1)) % (int)Preset::COUNT); break;
    case S_CHANNEL:
      if (s.region != (uint8_t)Region::EU868)
        s.channel = (uint8_t)((s.channel + (dir > 0 ? 1 : US_CHANNELS - 1)) % US_CHANNELS);
      break;
    case S_POWER: {
      RadioPlan pl = makePlan((Region)s.region, (Preset)s.preset, s.channel);
      int v = clampPower(pl, s.txPowerDbm) + dir * 2;
      s.txPowerDbm = clampPower(pl, v);
      break;
    }
    case S_BEACON: s.beaconSec = cycle(BEACON_CHOICES, s.beaconSec, dir); break;
    case S_SMART: s.smartBeacon ^= 1; break;
    case S_UNITS: s.units ^= 1; break;
    case S_TZ: {
      int q = s.tzQuarterHours + dir * 2;  // 30-minute steps
      if (q < -48) q = 56;
      if (q > 56) q = -48;
      s.tzQuarterHours = (int8_t)q;
      break;
    }
    case S_DST: s.usDst ^= 1; break;
    case S_THEME: s.theme = (uint8_t)((s.theme + (dir > 0 ? 1 : (int)Theme::COUNT - 1)) % (int)Theme::COUNT); break;
    case S_SCAN: s.scanlines ^= 1; break;
    case S_BRIGHT: {
      int v = s.brightness + dir;
      s.brightness = (uint8_t)(v < 1 ? 1 : (v > 10 ? 10 : v));
      break;
    }
    case S_DIM: s.dimSec = cycle(DIM_CHOICES, s.dimSec, dir); break;
    case S_OFF: s.offMin = cycle(OFF_CHOICES, s.offMin, dir); break;
    case S_SOUND: s.sound ^= 1; break;
    case S_VOLUME: {
      int v = s.volume + dir;
      s.volume = (uint8_t)(v < 1 ? 1 : (v > 10 ? 10 : v));
      break;
    }
    case S_CLICK: s.keyClick ^= 1; break;
    case S_SDLOG: s.sdLog ^= 1; break;
    case S_CAP:
      s.capOverride = (uint8_t)((s.capOverride + (dir > 0 ? 1 : 3)) % 4);
      toast("LORA CAP: REBOOT TO APPLY", m.nowMs);
      break;
    default: return;
  }
  sanitizeSettings(s);
  if (host_) host_->applySettings(s);
}

void Ui::settingActivate(int it, const UiModel& m) {
  switch (it) {
    case S_NICK: debugOpenModal(Modal::Nick, edit_.nick); break;
    case S_KEY: debugOpenModal(Modal::Key, ""); break;
    case S_PAIR: debugOpenModal(Modal::Pair); break;
    case S_SELFTEST:
      if (host_) host_->runSelfTest();
      setScreen(Screen::Sys);
      toast("SELF TEST RUNNING...", m.nowMs);
      break;
    case S_RESET: debugOpenModal(Modal::Confirm); break;
    case S_ABOUT: debugOpenModal(Modal::About); break;
    default: settingChange(it, +1, m); break;
  }
}

void Ui::settingsKey(const KeyEvent& e, const UiModel& m) {
  if (m.settings) edit_ = *m.settings;  // device may have changed it (pairing)
  if (e.key == Key::Up) setCursor_ = (setCursor_ + S_COUNT - 1) % S_COUNT;
  else if (e.key == Key::Down) setCursor_ = (setCursor_ + 1) % S_COUNT;
  else if (e.key == Key::Left) settingChange(setCursor_, -1, m);
  else if (e.key == Key::Right) settingChange(setCursor_, +1, m);
  else if (e.key == Key::Enter) settingActivate(setCursor_, m);
}

void Ui::modalKey(const KeyEvent& e, const UiModel& m) {
  if (e.key == Key::Esc) {
    modal_ = Modal::None;
    modalInput_.clear();  // never leave a half-typed passphrase in RAM
    return;
  }
  switch (modal_) {
    case Modal::Key:
    case Modal::Nick:
      if (e.key == Key::Char) modalInput_.insert(e.c);
      else if (e.key == Key::Backspace) modalInput_.backspace();
      else if (e.key == Key::Enter) {
        if (modal_ == Modal::Nick) {
          if (m.settings) edit_ = *m.settings;
          char tmp[MAX_NICK + 1];
          sanitizeText(modalInput_.str(), MAX_NICK, tmp, sizeof tmp);
          if (!tmp[0]) { toast("CALLSIGN EMPTY", m.nowMs); return; }
          for (char* q = tmp; *q; q++)
            if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);
          snprintf(edit_.nick, sizeof edit_.nick, "%s", tmp);
          if (host_) host_->applySettings(edit_);
          modal_ = Modal::None;
          toast("CALLSIGN SAVED", m.nowMs);
        } else {
          if (modalInput_.len() < MIN_PASSPHRASE) {
            toast("TOO SHORT - MIN 8 CHARACTERS", m.nowMs);
            if (host_) host_->playSfx(Sfx::Error);
            return;
          }
          if (host_ && host_->setPassphrase(modalInput_.str())) {
            modalInput_.clear();
            modal_ = Modal::None;
            toast("KEY SET - COMPARE KEY ID ON BOTH", m.nowMs, 4000);
          } else {
            toast("KEY ERROR", m.nowMs);
          }
        }
      }
      break;
    case Modal::Pair:
      if (e.key == Key::Enter) {
        if (host_) host_->startPairing();
      } else if (e.key == Key::Char && (e.c == 'd' || e.c == 'D')) {
        if (host_) host_->unpair();
        toast("UNPAIRED", m.nowMs);
      }
      break;
    case Modal::Confirm:
      if (e.key == Key::Char && (e.c == 'y' || e.c == 'Y')) {
        if (host_) host_->factoryReset();
        modal_ = Modal::None;
      } else if (e.key == Key::Char || e.key == Key::Enter) {
        modal_ = Modal::None;
      }
      break;
    case Modal::About:
      if (e.key == Key::Enter) modal_ = Modal::None;
      break;
    default: modal_ = Modal::None;
  }
}

// ---------------------------------------------------------------- drawing: frame
void Ui::draw(Canvas& c, const UiModel& m) {
  p_ = paletteFor(m.settings ? m.settings->theme : 0);
  if (m.settings && screen_ != Screen::Settings) edit_ = *m.settings;
  c.clear(p_.bg);
  if (alarm_) {
    drawAlarm(c, m);
    return;
  }
  drawTopBar(c, m);
  switch (screen_) {
    case Screen::Chat: drawChat(c, m); break;
    case Screen::Nav: drawNav(c, m); break;
    case Screen::Gps: drawGps(c, m); break;
    case Screen::Sys: drawSys(c, m); break;
    case Screen::Settings: drawSettings(c, m); break;
    case Screen::Help: drawHelp(c, m); break;
    default: break;
  }
  drawBottomBar(c, m);
  if (modal_ != Modal::None) drawModal(c, m);
  if (m.sosHoldMs) drawSosHold(c, m);
}

void Ui::drawTopBar(Canvas& c, const UiModel& m) {
  c.fill(0, 0, W, TOP_H, p_.fg);
  int x = 1;
  for (int i = 0; i < (int)Screen::COUNT; i++) {
    const char* name = TAB_NAMES[i];
    int w = Canvas::textWidth(F_SMALL, name) + 4;
    bool active = i == (int)screen_;
    bool flag = i == 0 && unread_ > 0 && !active;
    if (active) c.fill(x, 1, w, TOP_H - 1, p_.bg);
    uint16_t col = active ? p_.hi : p_.bg;
    if (flag && blink(m.nowMs, 600)) {
      c.fill(x, 1, w, TOP_H - 1, p_.bg);
      col = p_.hi;
    }
    c.text(F_SMALL, x + 2, 1, name, col);
    x += w + 1;
  }
  // right side: GPS sats, link bars, battery, clock
  char clk[8];
  localClock(m, clk, sizeof clk);
  int xr = W - 1;
  xr -= c.textRight(F_SMALL, xr, 1, clk, p_.bg) + 3;
  int bx = xr - 14;  // battery icon 12x6
  c.rect(bx, 2, 12, 6, p_.bg);
  c.fill(bx + 12, 4, 1, 2, p_.bg);
  if (m.battPct >= 0) {
    int fw = (m.battPct * 10 + 50) / 100;
    if (m.battPct > 15 || blink(m.nowMs)) c.fill(bx + 1, 3, fw, 4, p_.bg);
  }
  xr = bx - 3;
  int bars = 0;  // link bars from peer RSSI and recency
  bool stale = true;
  if (m.msg && m.msg->peer().heard) {
    uint32_t age = (m.nowMs - m.msg->peer().lastHeardMs) / 1000;
    stale = age > 300;
    int r = m.msg->peer().rssi;
    bars = r > -90 ? 4 : r > -105 ? 3 : r > -115 ? 2 : 1;
  }
  int lx = xr - 11;
  for (int i = 0; i < 4; i++) {
    int h = 2 + i * 2;
    if (i < bars && !stale) c.fill(lx + i * 3, 9 - h, 2, h, p_.bg);
    else c.pixel(lx + i * 3, 8, p_.bg);
  }
  if (!m.radioOk) c.text(F_SMALL, lx, 1, "x", p_.bg);
  xr = lx - 3;
  char g[6];
  if (m.gps && m.gps->fix) snprintf(g, sizeof g, "G%u", (unsigned)m.gps->satsUsed);
  else snprintf(g, sizeof g, "G-");
  c.textRight(F_SMALL, xr, 1, g, p_.bg);
}

void Ui::drawBottomBar(Canvas& c, const UiModel& m) {
  c.hline(0, BOT_Y - 1, W, p_.dim);
  if (toast_[0] && (int32_t)(toastUntil_ - m.nowMs) > 0) {
    c.fill(0, BOT_Y, W, H - BOT_Y, p_.hi);
    c.textCenter(F_SMALL, W / 2, BOT_Y + 1, toast_, p_.bg);
    return;
  }
  toast_[0] = 0;
  if (modal_ == Modal::None && drawBanners(c, m)) return;
  const char* hint = "";
  switch (screen_) {
    case Screen::Chat: hint = "ENTER SEND  FN+;/. SCROLL  TAB SCREENS"; break;
    case Screen::Nav: hint = "PEER COMPASS   HOLD ^+ALT+S = SOS"; break;
    case Screen::Gps: hint = "OWN POSITION   HOLD ^+ALT+S = SOS"; break;
    case Screen::Sys: hint = "SYSTEM STATUS   SET > SELF TEST"; break;
    case Screen::Settings: hint = "FN+;/. SELECT  FN+,// CHANGE  ENTER"; break;
    case Screen::Help: hint = "FN+;/. SCROLL  ESC BACK  TAB NEXT"; break;
    default: break;
  }
  if (modal_ != Modal::None) hint = "ENTER OK   ESC CANCEL";
  c.text(F_SMALL, 2, BOT_Y + 1, hint, p_.mid);
}

bool Ui::drawBanners(Canvas& c, const UiModel& m) {
  // SOS status lives in the bottom bar so it never hides content; it outranks key hints but not toasts.
  if (!m.msg) return false;
  char b[64];
  if (m.msg->peer().sosActive) {
    double d, brg;
    char ds[16] = "?";
    if (peerGeometry(m, d, brg)) {
      formatDistance(d, unitsOf(m), ds, sizeof ds);
      snprintf(b, sizeof b, "SOS! %s %s %s - SEE NAV", m.msg->peer().nick, ds, cardinal16(brg));
    } else {
      snprintf(b, sizeof b, "SOS! %s - POSITION UNKNOWN", m.msg->peer().nick);
    }
    bool on = blink(m.nowMs, 700);
    c.fill(0, BOT_Y, W, H - BOT_Y, on ? p_.hi : p_.bg);
    c.textCenter(F_SMALL, W / 2, BOT_Y + 1, b, on ? p_.bg : p_.hi);
    return true;
  }
  if (m.msg->sosActive()) {
    snprintf(b, sizeof b, "SOS TX #%u  ACK:%s  HOLD ^+ALT+S = STOP", (unsigned)m.msg->sosSeq(),
             m.msg->sosAcked() ? "YES" : "NO");
    bool on = blink(m.nowMs, 900);
    c.fill(0, BOT_Y, W, H - BOT_Y, on ? p_.fg : p_.bg);
    c.textCenter(F_SMALL, W / 2, BOT_Y + 1, b, on ? p_.bg : p_.fg);
    return true;
  }
  return false;
}

void Ui::drawInputLine(Canvas& c, int x, int y, int cols, const LineEdit& ed, const UiModel& m, bool mask) {
  c.text(F_BODY, x, y, ">", p_.hi);
  int avail = cols - 2;
  const char* s = ed.str();
  size_t len = ed.len();
  size_t start = len > (size_t)avail ? len - (size_t)avail : 0;
  int tx = x + F_BODY.w * 2;
  if (mask) {
    for (size_t i = start; i < len; i++) c.glyph(F_BODY, tx + (int)(i - start) * F_BODY.w, y, '*', p_.fg, -1);
  } else {
    c.textN(F_BODY, tx, y, s + start, len - start, p_.fg);
  }
  if (blink(m.nowMs)) c.fill(tx + (int)(len - start) * F_BODY.w, y + 1, F_BODY.w, F_BODY.h - 2, p_.fg);
  if (start > 0) c.glyph(F_SMALL, x + F_BODY.w, y + 3, (uint8_t)G_LEFT, p_.dim, -1);
}

// ---------------------------------------------------------------- CHAT
struct WrapLine { int16_t entry; uint8_t off; uint8_t len; bool first; bool last; };

void Ui::drawChat(Canvas& c, const UiModel& m) {
  const int lineH = 13, top = CONTENT_Y + 2, rows = 7, cols = 39;
  const int inputY = BOT_Y - 14;
  c.dottedH(0, inputY - 2, W, p_.dim, 2);
  drawInputLine(c, 2, inputY, cols, chatInput_, m);
  char cnt[12];
  snprintf(cnt, sizeof cnt, " %u/%u ", (unsigned)chatInput_.len(), (unsigned)MAX_TEXT);
  int cw = Canvas::textWidth(F_SMALL, cnt);
  c.fill(W - cw - 4, inputY - 6, cw, 8, p_.bg);
  c.text(F_SMALL, W - cw - 4, inputY - 6, cnt, p_.dim);

  if (!m.msg || m.msg->historyCount() == 0) {
    c.textCenter(F_BOLD, W / 2, top + 14, "NO MESSAGES YET", p_.mid);
    if (!m.keySet) {
      c.textCenter(F_MED, W / 2, top + 36, "SET A SHARED KEY FIRST:", p_.fg);
      c.textCenter(F_MED, W / 2, top + 48, "TAB TO SET > SHARED KEY", p_.fg);
    } else {
      c.textCenter(F_MED, W / 2, top + 36, "TYPE A MESSAGE, PRESS ENTER", p_.dim);
      char ln[40];
      snprintf(ln, sizeof ln, "KEY ID %s", m.keyFp);
      c.textCenter(F_MED, W / 2, top + 50, ln, p_.dim);
    }
    return;
  }
  // Wrapped lines from newest to oldest: enough to fill the view plus the scroll offset.
  static WrapLine lines[96];
  int nLines = 0;
  const int want = rows + chatScroll_;
  for (int i = m.msg->historyCount() - 1; i >= 0 && nLines < want && nLines < 90; i--) {
    const ChatEntry& e = m.msg->history(i);
    int prefix = 0;
    if (e.dir == ChatEntry::In) prefix = (int)strlen(m.msg->peer().nick[0] ? m.msg->peer().nick : "PEER") + 2;
    else if (e.dir == ChatEntry::Out) prefix = 4;  // "ME> "
    else prefix = 2;                               // "* "
    WrapLine tmp[12];
    int nt = 0;
    int len = (int)strlen(e.text), off = 0;
    bool first = true;
    while (off < len && nt < 12) {
      int avail = (first ? cols - prefix : cols - 2) - (e.dir == ChatEntry::Out ? 2 : 0);
      int take = len - off;
      if (take > avail) {
        take = avail;
        for (int k = avail; k > avail / 2; k--)
          if (e.text[off + k] == ' ') { take = k; break; }
      }
      tmp[nt++] = WrapLine{(int16_t)i, (uint8_t)off, (uint8_t)take, first, false};
      off += take;
      while (off < len && e.text[off] == ' ') off++;
      first = false;
    }
    if (nt) tmp[nt - 1].last = true;
    for (int k = nt - 1; k >= 0 && nLines < 90; k--) lines[nLines++] = tmp[k];
  }
  int maxScroll = nLines - rows;
  if (maxScroll < 0) maxScroll = 0;
  if (chatScroll_ > maxScroll) chatScroll_ = maxScroll;
  for (int r = 0; r < rows; r++) {  // lines[0] is the newest (bottom row)
    int li = chatScroll_ + (rows - 1 - r);
    if (li >= nLines) continue;
    const WrapLine& L = lines[li];
    const ChatEntry& e = m.msg->history(L.entry);
    int y = top + r * lineH;
    int x = 2;
    uint16_t txt = p_.fg;
    if (e.dir == ChatEntry::In) {
      const char* nk = m.msg->peer().nick[0] ? m.msg->peer().nick : "PEER";
      if (L.first) {
        x += c.text(F_BOLD, x, y, nk, p_.hi);
        x += c.text(F_BODY, x, y, "> ", p_.dim);
      } else {
        x += F_BODY.w * 2;
      }
    } else if (e.dir == ChatEntry::Out) {
      if (L.first) {
        x += c.text(F_BODY, x, y, "ME", p_.mid);
        x += c.text(F_BODY, x, y, "> ", p_.dim);
      } else {
        x += F_BODY.w * 2;
      }
      txt = p_.mid;
    } else {
      if (L.first) x += c.text(F_BODY, x, y, "* ", p_.dim);
      else x += F_BODY.w * 2;
      txt = p_.dim;
    }
    x += c.textN(F_BODY, x, y, e.text + L.off, L.len, txt);
    if (e.dir == ChatEntry::Out && L.last) {
      x += F_BODY.w;
      if (e.status == ChatEntry::Pending) {
        static const char SPIN[4] = {'|', '/', '-', '\\'};
        char sp[2] = {SPIN[(m.nowMs / 150) % 4], 0};
        c.text(F_BODY, x, y, sp, p_.dim);
      } else if (e.status == ChatEntry::Delivered) {
        c.glyph(F_BODY, x, y, (uint8_t)G_CHECK, p_.hi, -1);
      } else if (e.status == ChatEntry::Failed) {
        c.glyph(F_BODY, x, y, (uint8_t)G_CROSS, blink(m.nowMs) ? p_.hi : p_.dim, -1);
      }
    }
  }
  if (chatScroll_ < maxScroll) c.glyph(F_SMALL, W - 7, top, (uint8_t)G_UP, p_.dim, -1);
  if (chatScroll_ > 0) {
    c.fill(W - 50, inputY - 12, 48, 9, p_.bg);
    char more[16];
    snprintf(more, sizeof more, "\x04 %d MORE", chatScroll_);
    c.text(F_SMALL, W - 48, inputY - 12, more, p_.hi);
  }
}

// ---------------------------------------------------------------- NAV
void Ui::drawCompass(Canvas& c, int cx, int cy, int r, float rot, bool have, float rel, bool alert,
                     const UiModel& m) {
  c.circle(cx, cy, r, p_.dim);
  c.circle(cx, cy, r - 1, scale565(p_.dim, 128));
  for (int d = 0; d < 360; d += 30) {
    float a = (d - rot) * PI_F / 180.0f;
    int len = (d % 90 == 0) ? 5 : 3;
    int x0 = cx + (int)lroundf(sinf(a) * (r - 1)), y0 = cy - (int)lroundf(cosf(a) * (r - 1));
    int x1 = cx + (int)lroundf(sinf(a) * (r - 1 - len)), y1 = cy - (int)lroundf(cosf(a) * (r - 1 - len));
    c.line(x0, y0, x1, y1, p_.mid);
  }
  static const char* const CARD[4] = {"N", "E", "S", "W"};
  for (int i = 0; i < 4; i++) {
    float a = (i * 90 - rot) * PI_F / 180.0f;
    int x = cx + (int)lroundf(sinf(a) * (r - 13)) - 3, y = cy - (int)lroundf(cosf(a) * (r - 13)) - 4;
    c.text(F_SMALL, x, y, CARD[i], i == 0 ? p_.hi : p_.dim);
  }
  for (int i = -r + 18; i <= r - 18; i += 3) {  // dotted crosshair
    c.pixel(cx + i, cy, scale565(p_.dim, 160));
    c.pixel(cx, cy + i, scale565(p_.dim, 160));
  }
  if (have) {
    float a = rel * PI_F / 180.0f;
    float sx = sinf(a), sy = -cosf(a);
    int tipX = cx + (int)lroundf(sx * (r - 17)), tipY = cy + (int)lroundf(sy * (r - 17));
    int tailX = cx - (int)lroundf(sx * (r - 26)), tailY = cy - (int)lroundf(sy * (r - 26));
    uint16_t col = alert && blink(m.nowMs, 500) ? p_.hi : p_.fg;
    for (int o = -1; o <= 1; o++) {  // thick shaft
      c.line(tailX + (int)lroundf(-sy * o), tailY + (int)lroundf(sx * o), tipX + (int)lroundf(-sy * o),
             tipY + (int)lroundf(sx * o), col);
    }
    int bx = cx + (int)lroundf(sx * (r - 29)), by = cy + (int)lroundf(sy * (r - 29));
    int lx = bx + (int)lroundf(-sy * 7), ly = by + (int)lroundf(sx * 7);
    int rx = bx - (int)lroundf(-sy * 7), ry = by - (int)lroundf(sx * 7);
    int hx = cx + (int)lroundf(sx * (r - 15)), hy = cy + (int)lroundf(sy * (r - 15));
    c.fillTriangle(hx, hy, lx, ly, rx, ry, col);
  } else {
    c.textCenter(F_SMALL, cx, cy + 10, "?", p_.dim);
  }
  c.fill(cx - 2, cy - 2, 5, 5, p_.hi);
}

void Ui::drawNav(Canvas& c, const UiModel& m) {
  const int cx = 56, cy = 70, r = 46;
  bool own = m.gps && m.gps->fix;
  bool courseUp = own && m.gps->courseValid && m.gps->speedKmh > 2.0f;
  float rot = courseUp ? m.gps->courseDeg : 0.0f;
  double dist = -1, brg = 0;
  bool have = peerGeometry(m, dist, brg);
  bool alert = m.msg && m.msg->peer().sosActive;
  drawCompass(c, cx, cy, r, rot, have, (float)norm360(brg - rot), alert, m);
  c.text(F_SMALL, 2, CONTENT_Y + 2, courseUp ? "CRS-UP" : "N-UP", p_.dim);
  if (courseUp) {
    char cs[12];
    snprintf(cs, sizeof cs, "%03d\xB0", (int)lroundf(m.gps->courseDeg));
    c.textRight(F_SMALL, cx + r + 4, CONTENT_Y + 2, cs, p_.dim);
  }

  const int px = 110, py = CONTENT_Y + 5, pw = W - px - 1, ph = BOT_Y - py - 3;
  const PeerState* pr = m.msg ? &m.msg->peer() : nullptr;
  char title[24];
  snprintf(title, sizeof title, "%s", pr && pr->known && pr->nick[0] ? pr->nick : "PEER");
  c.titledFrame(px, py, pw, ph, title, p_, alert);
  int x = px + 6, y = py + 6;
  char b[40], v[24];
  if (!m.keySet) {
    c.text(F_BOLD, x, y + 8, "NO KEY SET", p_.hi);
    c.text(F_MED, x, y + 26, "SET > SHARED KEY", p_.mid);
    return;
  }
  if (!pr || !pr->heard) {
    if (blink(m.nowMs, 1400)) c.text(F_BOLD, x, y + 6, "NO SIGNAL", p_.hi);
    c.text(F_MED, x, y + 24, "WAITING FOR PEER", p_.mid);
    c.text(F_MED, x, y + 35, "BEACON...", p_.mid);
    c.text(F_MED, x, y + 54, "SAME KEY+REGION?", p_.dim);
    snprintf(b, sizeof b, "%s", m.planCode);
    c.text(F_MED, x, y + 65, b, p_.dim);
    return;
  }
  if (have) formatDistance(dist, unitsOf(m), v, sizeof v);
  else snprintf(v, sizeof v, "%s", own ? "NO FIX" : "--");
  c.text(F_BIG, x, y, v, alert ? p_.hi : p_.fg);
  y += 21;
  if (have) snprintf(b, sizeof b, "BRG %03d\xB0 %s", (int)lround(brg), cardinal16(brg));
  else snprintf(b, sizeof b, "%s", own ? "PEER HAS NO FIX" : "OWN GPS: NO FIX");
  c.text(F_BODY, x, y, b, have ? p_.fg : p_.mid);
  y += 13;
  char age[8];
  formatAge((m.nowMs - pr->lastHeardMs) / 1000, age, sizeof age);
  snprintf(b, sizeof b, "HEARD %s AGO", age);
  c.text(F_MED, x, y, b, p_.mid);
  y += 11;
  snprintf(b, sizeof b, "RSSI %d  SNR %.1f", pr->rssi, (double)pr->snr);
  c.text(F_MED, x, y, b, p_.mid);
  y += 11;
  if (pr->pos.battPct <= 100)
    snprintf(b, sizeof b, "SAT %u  BAT %u%%", (unsigned)pr->pos.sats, (unsigned)pr->pos.battPct);
  else snprintf(b, sizeof b, "SAT %u", (unsigned)pr->pos.sats);
  c.text(F_MED, x, y, b, p_.mid);
  y += 11;
  if (pr->hasPos) {
    char sp[16];
    formatSpeed(pr->pos.speedDkmh / 10.0, unitsOf(m), sp, sizeof sp);
    snprintf(b, sizeof b, "SPD %s", sp);
    c.text(F_MED, x, y, b, p_.dim);
    y += 11;
    formatAge((m.nowMs - pr->posMs) / 1000, age, sizeof age);
    snprintf(b, sizeof b, "POS %s OLD", age);
    c.text(F_MED, x, y, b, p_.dim);
  }
}

// ---------------------------------------------------------------- GPS
void Ui::drawGps(Canvas& c, const UiModel& m) {
  const GpsData* g = m.gps;
  int x = 4, y = CONTENT_Y + 1;
  const int dy = 12;
  char v[32];
  auto row = [&](const char* label, const char* value, uint16_t col) {
    c.text(F_BODY, x, y, label, p_.dim);
    c.text(F_BODY, x + 6 * F_BODY.w, y, value, col);
    y += dy;
  };
  bool fix = g && g->fix;
  if (!m.gpsAlive) row("GNSS", blink(m.nowMs) ? "NO DATA FROM GPS" : "", p_.hi);
  else if (!fix) row("FIX", blink(m.nowMs, 1200) ? "SEARCHING..." : "", p_.hi);
  else {
    snprintf(v, sizeof v, "%s  Q%u", g->altValid ? "3D" : "2D", (unsigned)g->fixQuality);
    row("FIX", v, p_.hi);
  }
  snprintf(v, sizeof v, "%u USED / %u SEEN", g ? (unsigned)g->satsUsed : 0u, g ? (unsigned)g->satsInView : 0u);
  row("SATS", v, p_.fg);
  if (fix) formatLat(g->lat, v, sizeof v);
  else snprintf(v, sizeof v, "--");
  row("LAT", v, p_.fg);
  if (fix) formatLon(g->lon, v, sizeof v);
  else snprintf(v, sizeof v, "--");
  row("LON", v, p_.fg);
  if (fix && g->altValid) formatAltitude(g->altM, unitsOf(m), v, sizeof v);
  else snprintf(v, sizeof v, "--");
  row("ALT", v, p_.fg);
  if (fix) {
    char sp[16];
    formatSpeed(g->speedKmh, unitsOf(m), sp, sizeof sp);
    if (g->courseValid) snprintf(v, sizeof v, "%s %03d\xB0", sp, (int)lroundf(g->courseDeg));
    else snprintf(v, sizeof v, "%s", sp);
  } else {
    snprintf(v, sizeof v, "--");
  }
  row("SPEED", v, p_.fg);
  if (g && g->hdop < 99) snprintf(v, sizeof v, "%.1f", (double)g->hdop);
  else snprintf(v, sizeof v, "--");
  row("HDOP", v, p_.fg);
  if (m.utcValid) {
    CivilTime t = fromEpoch(m.utc);
    snprintf(v, sizeof v, "%02d:%02d:%02d %02d-%02d", t.hour, t.minute, t.second, t.month, t.day);
  } else {
    snprintf(v, sizeof v, "--:--:--");
  }
  row("UTC", v, p_.mid);
  bool dst = false;
  char lc[12];
  localClock(m, lc, sizeof lc, true, &dst);
  snprintf(v, sizeof v, "%s %s", lc, m.settings && m.settings->tzQuarterHours == -20 ? (dst ? "EDT" : "EST") : "");
  row("LOCAL", v, p_.mid);

  const int rx = 178, rw = W - rx - 2;  // right column: big sat counter + quality meter
  c.titledFrame(rx, CONTENT_Y + 5, rw, 52, "SATS", p_);
  snprintf(v, sizeof v, "%02u", g ? (unsigned)g->satsUsed : 0u);
  c.textCenter(F_BIG, rx + rw / 2, CONTENT_Y + 13, v, fix ? p_.hi : p_.dim);
  float q = g && fix ? (g->hdop <= 1 ? 1.0f : (g->hdop >= 10 ? 0.1f : 1.0f / g->hdop)) : 0.0f;
  c.meter(rx + 5, CONTENT_Y + 38, rw - 9, 5, q, p_.fg, scale565(p_.dim, 120));
  c.textCenter(F_SMALL, rx + rw / 2, CONTENT_Y + 45, "QUALITY", p_.dim);
  c.titledFrame(rx, CONTENT_Y + 64, rw, 46, "AGE", p_);
  if (fix) formatAge(m.fixAgeS, v, sizeof v);
  else snprintf(v, sizeof v, "--");
  c.textCenter(F_BOLD, rx + rw / 2, CONTENT_Y + 74, v, p_.fg);
  c.textCenter(F_SMALL, rx + rw / 2, CONTENT_Y + 92, fix ? "LIVE" : "NO FIX", fix ? p_.mid : p_.hi);
}

// ---------------------------------------------------------------- SYS
void Ui::drawSys(Canvas& c, const UiModel& m) {
  int x = 3, y = CONTENT_Y + 1;
  char v[96];
  auto row = [&](const char* label, const char* value, uint16_t col) {
    c.text(F_MED, x, y, label, p_.dim);
    c.text(F_MED, x + 6 * F_MED.w, y, value, col);
    y += 10;
  };
  row("HOST", m.hostName, p_.fg);
  row("CAP", m.capName, p_.fg);
  if (m.radioOk) snprintf(v, sizeof v, "SX1262 OK  NOISE %.0f dBm", (double)m.noiseFloorDbm);
  else snprintf(v, sizeof v, "SX1262 FAIL (ERR %d)", m.radioErr);
  row("RADIO", v, m.radioOk ? p_.fg : p_.hi);
  snprintf(v, sizeof v, "%s %.0fk %ddBm", m.planCode, (double)m.bwKhz, m.txPowerDbm);
  row("PLAN", v, p_.fg);
  if (m.keySet) snprintf(v, sizeof v, "ID %s  NET %04X", m.keyFp, (unsigned)m.netId);
  else snprintf(v, sizeof v, "NOT SET");
  row("KEY", v, m.keySet ? p_.fg : p_.hi);
  if (m.msg && m.msg->peer().known)
    snprintf(v, sizeof v, "%08lX  PEER %08lX", (unsigned long)m.nodeId, (unsigned long)m.msg->peer().id);
  else snprintf(v, sizeof v, "%08lX  PEER NONE", (unsigned long)m.nodeId);
  row("NODE", v, p_.fg);
  if (m.sdOk) snprintf(v, sizeof v, "OK %lu MB FREE  LOGS %lu KB", (unsigned long)m.sdFreeMB, (unsigned long)m.sdLogKB);
  else snprintf(v, sizeof v, "NO CARD (LOGGING OFF)");
  row("SD", v, m.sdOk ? p_.fg : p_.mid);
  if (m.msg) {
    const Stats& s = m.msg->stats();
    snprintf(v, sizeof v, "%.1f%%  TX %lu RX %lu RTY %lu", (double)m.airtimePct, (unsigned long)s.txFrames,
             (unsigned long)s.rxFrames, (unsigned long)s.retries);
    row("AIR", v, p_.fg);
    snprintf(v, sizeof v, "AUTH %lu RPLY %lu NET %lu LOCK %lu", (unsigned long)s.rxBadAuth, (unsigned long)s.rxReplay,
             (unsigned long)s.rxForeignNet, (unsigned long)s.rxLockedOut);
    row("DROP", v, p_.mid);
  }
  char up[8];
  formatAge(m.uptimeS, up, sizeof up);
  if (m.battPct >= 0)
    snprintf(v, sizeof v, "%s  BATT %d%% %.2fV%s", up, m.battPct, (double)m.battV, m.charging ? " CHG" : "");
  else snprintf(v, sizeof v, "%s  BATT ?", up);
  row("UP", v, p_.fg);
  snprintf(v, sizeof v, "WHISPER v%s", m.version);
  row("FW", v, p_.dim);
}

// ---------------------------------------------------------------- SETTINGS
void Ui::drawSettings(Canvas& c, const UiModel& m) {
  const int rows = 8, lineH = 13, top = CONTENT_Y + 3;
  if (setCursor_ < setTop_) setTop_ = setCursor_;
  if (setCursor_ >= setTop_ + rows) setTop_ = setCursor_ - rows + 1;
  char v[32];
  for (int r = 0; r < rows; r++) {
    int it = setTop_ + r;
    if (it >= S_COUNT) break;
    int y = top + r * lineH;
    bool sel = it == setCursor_;
    settingValue(it, m, v, sizeof v);
    if (sel) c.fill(0, y - 1, W - 6, lineH, p_.fg);
    uint16_t lc = sel ? p_.bg : p_.mid, vc = sel ? p_.bg : p_.fg;
    c.text(F_BODY, 2, y, sel ? "\x05" : " ", lc);
    int lw = c.text(F_BODY, 2 + F_BODY.w, y, SET_LABELS[it], lc);
    int vw = Canvas::textWidth(F_BODY, v);
    int vx = W - 10 - vw;
    int dotStart = 2 + F_BODY.w + lw + 4;
    for (int dx = dotStart; dx < vx - 3; dx += 3) c.pixel(dx, y + 9, sel ? p_.bg : p_.dim);
    c.text(F_BODY, vx, y, v, vc);
  }
  int trackY = top - 1, trackH = rows * lineH;  // scrollbar
  c.vline(W - 3, trackY, trackH, p_.dim);
  int thumbH = trackH * rows / S_COUNT;
  int thumbY = trackY + (trackH - thumbH) * setTop_ / (S_COUNT - rows);
  c.fill(W - 4, thumbY, 3, thumbH, p_.fg);
}

// ---------------------------------------------------------------- HELP
static const char* const HELP_LINES[] = {
    "== WHISPER QUICK REFERENCE ==",
    "TAB / SHIFT+TAB   NEXT / PREV SCREEN",
    "FN+1..6           JUMP TO SCREEN",
    "FN+; FN+.         UP / DOWN",
    "FN+, FN+/         LEFT / RIGHT",
    "FN+\x60 OR G0 BUTTON BACK / ESCAPE",
    "ENTER             SEND / SELECT",
    "",
    "-- CHAT --",
    "TYPE, ENTER SENDS (MAX 160 CHARS).",
    "SPINNER = SENDING, \x01 = DELIVERED,",
    "\x02 = NOT DELIVERED AFTER 5 TRIES.",
    "",
    "-- SOS --",
    "HOLD CTRL+ALT+S FOR 2 SECONDS.",
    "REPEATS WITH YOUR POSITION UNTIL YOU",
    "HOLD CTRL+ALT+S AGAIN TO CANCEL.",
    "INCOMING SOS: ALARM + FLASHING SCREEN.",
    "ANY KEY SILENCES; NAV POINTS TO THEM.",
    "",
    "-- PAIRING --",
    "1. SET > SHARED KEY: SAME PASSPHRASE",
    "   ON BOTH UNITS. KEY ID MUST MATCH.",
    "2. SET > PAIR > ENTER ON BOTH UNITS",
    "   WITHIN 60 SECONDS.",
    "3. REGION/PRESET/CHANNEL MUST MATCH.",
    "",
    "-- LOGS --",
    "MICROSD: /WHISPER/CHAT.CSV, POS.CSV,",
    "TRACK-YYYYMMDD.GPX (OPTIONAL CARD).",
    "",
    "!! NEVER POWER ON WITHOUT ANTENNA !!",
};

void Ui::drawHelp(Canvas& c, const UiModel& m) {
  (void)m;
  const int n = (int)(sizeof(HELP_LINES) / sizeof(HELP_LINES[0]));
  const int rows = 11;
  if (helpScroll_ > n - rows) helpScroll_ = n - rows;
  if (helpScroll_ < 0) helpScroll_ = 0;
  for (int r = 0; r < rows && helpScroll_ + r < n; r++) {
    const char* s = HELP_LINES[helpScroll_ + r];
    uint16_t col = (s[0] == '=' || s[0] == '-' || s[0] == '!') ? p_.hi : p_.fg;
    c.text(F_MED, 3, CONTENT_Y + 2 + r * 10, s, col);
  }
  if (helpScroll_ > 0) c.glyph(F_SMALL, W - 7, CONTENT_Y + 2, (uint8_t)G_UP, p_.dim, -1);
  if (helpScroll_ < n - rows) c.glyph(F_SMALL, W - 7, BOT_Y - 10, (uint8_t)G_DOWN, p_.dim, -1);
}

// ---------------------------------------------------------------- modals & overlays
void Ui::drawModal(Canvas& c, const UiModel& m) {
  const int x = 8, y = 18, w = W - 16, h = 100;
  c.fill(x - 2, y - 2, w + 4, h + 4, p_.bg);
  c.frameDouble(x, y, w, h, p_.fg);
  auto title = [&](const char* t) {
    int tw = Canvas::textWidth(F_BOLD, t) + 8;
    c.fill(x + (w - tw) / 2, y - 6, tw, 13, p_.bg);
    c.textCenter(F_BOLD, x + w / 2, y - 6, t, p_.hi);
  };
  int tx = x + 8, ty = y + 10;
  char b[48];
  switch (modal_) {
    case Modal::Key:
      title(" SHARED KEY ");
      c.text(F_MED, tx, ty, "TYPE THE SAME PASSPHRASE ON", p_.fg);
      c.text(F_MED, tx, ty + 11, "BOTH UNITS (8-63 CHARACTERS).", p_.fg);
      c.text(F_MED, tx, ty + 22, "AES-256-GCM, NEVER SENT OVER AIR.", p_.dim);
      drawInputLine(c, tx, ty + 40, 34, modalInput_, m);
      snprintf(b, sizeof b, "%u/%u", (unsigned)modalInput_.len(), (unsigned)MAX_PASSPHRASE);
      c.textRight(F_SMALL, x + w - 8, ty + 56, b, modalInput_.len() >= MIN_PASSPHRASE ? p_.mid : p_.hi);
      c.text(F_SMALL, tx, ty + 72, "ENTER = SAVE    ESC = CANCEL", p_.mid);
      break;
    case Modal::Nick:
      title(" CALLSIGN ");
      c.text(F_MED, tx, ty, "NAME SHOWN ON THE OTHER UNIT", p_.fg);
      c.text(F_MED, tx, ty + 11, "(MAX 12 CHARACTERS)", p_.dim);
      drawInputLine(c, tx, ty + 34, 20, modalInput_, m);
      c.text(F_SMALL, tx, ty + 72, "ENTER = SAVE    ESC = CANCEL", p_.mid);
      break;
    case Modal::Pair: {
      title(" PAIRING ");
      bool pairing = m.msg && m.msg->pairing();
      if (pairing) {
        uint32_t left = (m.msg->pairingEndsMs() - m.nowMs) / 1000;
        static const char SPIN[4] = {'|', '/', '-', '\\'};
        snprintf(b, sizeof b, "SEARCHING %c  %lus", SPIN[(m.nowMs / 150) % 4], (unsigned long)left);
        c.text(F_BOLD, tx, ty, b, p_.hi);
        c.text(F_MED, tx, ty + 18, "NOW SELECT PAIR ON THE OTHER", p_.fg);
        c.text(F_MED, tx, ty + 29, "UNIT AND PRESS ENTER THERE.", p_.fg);
        int rcx = x + w - 26, rcy = ty + 52, rr = 14;  // radar sweep
        c.circle(rcx, rcy, rr, p_.dim);
        c.circle(rcx, rcy, rr / 2, p_.dim);
        float a = (m.nowMs % 2000) / 2000.0f * 2 * PI_F;
        c.line(rcx, rcy, rcx + (int)lroundf(sinf(a) * rr), rcy - (int)lroundf(cosf(a) * rr), p_.hi);
      } else if (m.settings && m.settings->peerId) {
        snprintf(b, sizeof b, "PAIRED: %s", m.settings->peerNick[0] ? m.settings->peerNick : "?");
        c.text(F_BOLD, tx, ty, b, p_.hi);
        snprintf(b, sizeof b, "NODE %08lX  LOCK %s", (unsigned long)m.settings->peerId,
                 m.settings->peerLock ? "ON" : "OFF");
        c.text(F_MED, tx, ty + 18, b, p_.fg);
        c.text(F_MED, tx, ty + 34, "ENTER = PAIR AGAIN", p_.mid);
        c.text(F_MED, tx, ty + 45, "D     = UNPAIR", p_.mid);
      } else {
        c.text(F_BOLD, tx, ty, "NOT PAIRED", p_.hi);
        c.text(F_MED, tx, ty + 18, "BOTH UNITS NEED THE SAME KEY.", p_.fg);
        c.text(F_MED, tx, ty + 29, "PRESS ENTER HERE AND ON THE", p_.fg);
        c.text(F_MED, tx, ty + 40, "OTHER UNIT WITHIN 60 SECONDS.", p_.fg);
      }
      snprintf(b, sizeof b, "KEY ID %s", m.keySet ? m.keyFp : "NOT SET");
      c.text(F_SMALL, tx, ty + 72, b, m.keySet ? p_.dim : p_.hi);
      break;
    }
    case Modal::Confirm:
      title(" FACTORY RESET ");
      c.text(F_BOLD, tx, ty + 4, "ERASE EVERYTHING?", p_.hi);
      c.text(F_MED, tx, ty + 22, "KEY, PAIRING AND SETTINGS ARE", p_.fg);
      c.text(F_MED, tx, ty + 33, "WIPED. SD CARD LOGS ARE KEPT.", p_.fg);
      c.text(F_BOLD, tx, ty + 56, "Y = YES     ANY OTHER = NO", p_.mid);
      break;
    case Modal::About:
      title(" ABOUT ");
      c.textCenter(F_BIG, x + w / 2, ty - 2, "WHISPER", p_.hi);
      snprintf(b, sizeof b, "v%s  ENCRYPTED LORA MESSENGER", m.version);
      c.textCenter(F_MED, x + w / 2, ty + 22, b, p_.fg);
      c.textCenter(F_MED, x + w / 2, ty + 34, "M5STACK CARDPUTER-ADV + CAP LORA", p_.mid);
      c.textCenter(F_MED, x + w / 2, ty + 46, "AES-256-GCM  SX1262  NMEA GNSS", p_.mid);
      c.textCenter(F_SMALL, x + w / 2, ty + 62, "MIT LICENSE - PROJECT ISIS", p_.dim);
      c.textCenter(F_SMALL, x + w / 2, ty + 74, "ENTER / ESC = CLOSE", p_.dim);
      break;
    default: break;
  }
}

void Ui::drawAlarm(Canvas& c, const UiModel& m) {
  bool inv = ((m.nowMs - alarmSince_) / 350) % 2 == 0;
  uint16_t bg = inv ? p_.hi : p_.bg, fg = inv ? p_.bg : p_.hi;
  c.clear(bg);
  c.frameDouble(2, 2, W - 4, H - 4, fg);
  c.textCenter(F_BIG, W / 2, 8, "!! S O S !!", fg);
  const PeerState* pr = m.msg ? &m.msg->peer() : nullptr;
  char b[48];
  snprintf(b, sizeof b, "FROM %s", pr && pr->nick[0] ? pr->nick : "PEER");
  c.textCenter(F_BOLD, W / 2, 32, b, fg);
  double d, brg;
  if (peerGeometry(m, d, brg)) {
    char ds[16];
    formatDistance(d, unitsOf(m), ds, sizeof ds);
    snprintf(b, sizeof b, "%s %s", ds, cardinal16(brg));
    c.textCenter(F_BIG, W / 2, 50, b, fg);
    snprintf(b, sizeof b, "BEARING %03d\xB0 TRUE", (int)lround(brg));
    c.textCenter(F_MED, W / 2, 74, b, fg);
  } else if (pr && pr->hasPos) {
    c.textCenter(F_BOLD, W / 2, 54, "OWN GPS HAS NO FIX", fg);
    snprintf(b, sizeof b, "%.5f %.5f", pr->pos.latE7 / 1e7, pr->pos.lonE7 / 1e7);
    c.textCenter(F_MED, W / 2, 72, b, fg);
  } else {
    c.textCenter(F_BOLD, W / 2, 54, "SENDER POSITION UNKNOWN", fg);
  }
  if (pr) {
    char age[8];
    formatAge((m.nowMs - pr->lastHeardMs) / 1000, age, sizeof age);
    snprintf(b, sizeof b, "HEARD %s AGO  RSSI %d", age, pr->rssi);
    c.textCenter(F_MED, W / 2, 88, b, fg);
  }
  c.fill(8, 104, W - 16, 22, fg);
  c.textCenter(F_BOLD, W / 2, 108, "ANY KEY = SILENCE ALARM", bg);
}

void Ui::drawSosHold(Canvas& c, const UiModel& m) {
  const int w = 170, h = 44, x = (W - w) / 2, y = 42;
  bool cancel = m.msg && m.msg->sosActive();
  c.fill(x - 2, y - 2, w + 4, h + 4, p_.bg);
  c.frameDouble(x, y, w, h, p_.hi);
  c.textCenter(F_BOLD, W / 2, y + 6, cancel ? "HOLD TO CANCEL SOS" : "HOLD FOR SOS", p_.hi);
  float f = m.sosHoldMs / 2000.0f;
  c.meter(x + 10, y + 24, w - 20, 8, f, p_.hi, scale565(p_.dim, 120));
  char b[16];
  float left = (2000.0f - (float)(m.sosHoldMs > 2000 ? 2000 : m.sosHoldMs)) / 1000.0f;
  snprintf(b, sizeof b, "%.1fs", (double)left);
  c.textCenter(F_SMALL, W / 2, y + 34, b, p_.mid);
}

// ---------------------------------------------------------------- BOOT
void Ui::drawBoot(Canvas& c, const BootLog& log, const UiModel& m) {
  p_ = paletteFor(m.settings ? m.settings->theme : 0);
  c.clear(p_.bg);
  c.text(F_BIG, 4, 2, "WHISPER", p_.hi);
  char b[40];
  snprintf(b, sizeof b, "BIOS v%s", m.version);
  c.text(F_SMALL, 78, 4, b, p_.mid);
  c.text(F_SMALL, 78, 13, "ENCRYPTED LORA TERMINAL", p_.dim);
  c.hline(0, 23, W, p_.dim);
  int y = 26;
  for (int i = 0; i < log.count && i < BootLog::MAX; i++) {
    const BootLine& L = log.lines[i];
    int x = 3;
    c.text(F_MED, x, y, L.label, p_.fg);
    int lw = Canvas::textWidth(F_MED, L.label);
    const char* res = L.result;
    uint16_t col = p_.fg;
    char spin[24];
    if (L.state == 0) {
      int dots = (int)((m.nowMs / 200) % 4);
      snprintf(spin, sizeof spin, "%.*s", dots, "...");
      res = spin;
      col = p_.mid;
    } else if (L.state == 2) col = p_.hi;
    else if (L.state == 3) col = blink(m.nowMs, 600) ? p_.hi : p_.mid;
    else if (L.state == 4) col = p_.mid;
    int rw = Canvas::textWidth(F_MED, res);
    int rx = W - 3 - rw;
    for (int dx = x + lw + 3; dx < rx - 3; dx += 3) c.pixel(dx, y + 7, p_.dim);
    if (L.state == 3) {
      c.fill(rx - 1, y - 1, rw + 2, 10, col);
      c.text(F_MED, rx, y, res, p_.bg);
    } else {
      c.text(F_MED, rx, y, res, col);
    }
    y += 10;
  }
  if (blink(m.nowMs, log.done ? 1000 : 400)) c.fill(3, y + 1, F_MED.w, F_MED.h - 2, p_.fg);
}

}  // namespace ui
