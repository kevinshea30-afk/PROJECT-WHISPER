#pragma once
// Retro terminal UI for Whisper (240x135). Pure C++: draws into a Canvas from a UiModel and reports
// user actions through UiHost, so the exact same code renders on the Cardputer and in PC screenshots.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "gfx.h"
#include "ui_model.h"

namespace ui {

enum class Screen : uint8_t { Chat = 0, Nav, Gps, Sys, Settings, Help, COUNT };
enum class Modal : uint8_t { None, Key, Nick, Pair, Confirm, About };

class LineEdit {
 public:
  void setMax(size_t m) { max_ = m < sizeof(buf_) - 1 ? m : sizeof(buf_) - 1; }
  void clear() { memset(buf_, 0, sizeof buf_); len_ = 0; }  // zero all of it (passphrases pass through here)
  bool insert(char c);
  void backspace() { if (len_) buf_[--len_] = 0; }
  void set(const char* s);
  const char* str() const { return buf_; }
  size_t len() const { return len_; }
  size_t max() const { return max_; }

 private:
  char buf_[164] = {0};
  size_t len_ = 0, max_ = 160;
};

class Ui {
 public:
  void begin(UiHost* host);
  void handleKey(const KeyEvent& e, const UiModel& m);
  void tick(const UiModel& m);
  void draw(Canvas& c, const UiModel& m);
  void drawBoot(Canvas& c, const BootLog& log, const UiModel& m);

  void toast(const char* text, uint32_t nowMs, uint32_t ms = 2500);
  void raiseAlarm(uint32_t nowMs);
  bool alarmRinging() const { return alarm_; }
  void silenceAlarm() { alarm_ = false; }
  void notifyChatIn() { if (screen_ != Screen::Chat) unread_++; chatScroll_ = 0; }
  void closeModal() { modal_ = Modal::None; }
  Screen screen() const { return screen_; }
  void setScreen(Screen s);
  Modal modal() const { return modal_; }

  // used by the PC screenshot renderer
  void debugSetChatInput(const char* s) { chatInput_.set(s); }
  void debugOpenModal(Modal m, const char* text = nullptr);
  void debugSetSettingsCursor(int i) { setCursor_ = i; }
  void debugSetHelpScroll(int i) { helpScroll_ = i; }

 private:
  void drawTopBar(Canvas& c, const UiModel& m);
  void drawBottomBar(Canvas& c, const UiModel& m);
  bool drawBanners(Canvas& c, const UiModel& m);
  void drawChat(Canvas& c, const UiModel& m);
  void drawNav(Canvas& c, const UiModel& m);
  void drawGps(Canvas& c, const UiModel& m);
  void drawSys(Canvas& c, const UiModel& m);
  void drawSettings(Canvas& c, const UiModel& m);
  void drawHelp(Canvas& c, const UiModel& m);
  void drawModal(Canvas& c, const UiModel& m);
  void drawAlarm(Canvas& c, const UiModel& m);
  void drawSosHold(Canvas& c, const UiModel& m);
  void drawInputLine(Canvas& c, int x, int y, int cols, const LineEdit& ed, const UiModel& m, bool mask = false);
  void drawCompass(Canvas& c, int cx, int cy, int r, float rotation, bool haveTarget, float relBearing, bool alert,
                   const UiModel& m);

  void settingsKey(const KeyEvent& e, const UiModel& m);
  void settingValue(int item, const UiModel& m, char* out, size_t cap);
  void settingChange(int item, int dir, const UiModel& m);
  void settingActivate(int item, const UiModel& m);
  void modalKey(const KeyEvent& e, const UiModel& m);
  bool peerGeometry(const UiModel& m, double& distM, double& brg) const;

  UiHost* host_ = nullptr;
  Palette p_{};
  Screen screen_ = Screen::Chat;
  Modal modal_ = Modal::None;
  LineEdit chatInput_, modalInput_;
  int chatScroll_ = 0;
  int unread_ = 0;
  int setCursor_ = 0, setTop_ = 0;
  int helpScroll_ = 0;
  wh::Settings edit_{};
  char toast_[48] = {0};
  uint32_t toastUntil_ = 0;
  bool alarm_ = false;
  uint32_t alarmSince_ = 0;
  bool sosHoldFired_ = false;
};

}  // namespace ui
