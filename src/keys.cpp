#include "keys.h"

#include <M5Cardputer.h>

static constexpr uint32_t REPEAT_DELAY_MS = 450;
static constexpr uint32_t REPEAT_RATE_MS = 75;

static bool wordHas(const Keyboard_Class::KeysState& st, char c) {
  for (char w : st.word) if (w == c) return true;
  return false;
}

int KeyInput::translate(ui::KeyEvent* out, int cap) {
  int n = 0;
  auto emit = [&](ui::Key k, char c = 0) {
    if (n < cap) { out[n].key = k; out[n].c = c; n++; }
  };
  auto& kb = M5Cardputer.Keyboard;
  if (!kb.isPressed()) return 0;
  Keyboard_Class::KeysState st = kb.keysState();
  // SOS combo is handled by the hold timer, never typed.
  if (st.ctrl && st.alt && (wordHas(st, 's') || wordHas(st, 'S'))) return 0;
  if (st.fn) {
    if (wordHas(st, ';')) emit(ui::Key::Up);
    else if (wordHas(st, '.')) emit(ui::Key::Down);
    else if (wordHas(st, ',')) emit(ui::Key::Left);
    else if (wordHas(st, '/')) emit(ui::Key::Right);
    else if (wordHas(st, '\x60') || st.del) emit(st.del ? ui::Key::Backspace : ui::Key::Esc);
    else {
      for (char d = '1'; d <= '6'; d++) if (wordHas(st, d)) { emit(ui::Key::Screen, d); break; }
    }
    return n;
  }
  if (st.ctrl || st.alt || st.opt) return 0;  // no other shortcuts; ignore to avoid stray characters
  if (st.tab) { emit(st.shift ? ui::Key::BackTab : ui::Key::Tab); return n; }
  if (st.enter) { emit(ui::Key::Enter); return n; }
  if (st.del) { emit(ui::Key::Backspace); return n; }
  for (char c : st.word) {
    if ((unsigned char)c >= 0x20 && (unsigned char)c < 0x7F) emit(ui::Key::Char, c);
  }
  return n;
}

int KeyInput::poll(uint32_t now, ui::KeyEvent* out, int cap) {
  auto& kb = M5Cardputer.Keyboard;
  int n = 0;
  // SOS hold timer (Ctrl + Alt + S)
  bool combo = false;
  if (kb.isPressed()) {
    Keyboard_Class::KeysState st = kb.keysState();
    combo = st.ctrl && st.alt && (wordHas(st, 's') || wordHas(st, 'S'));
  }
  if (combo) {
    if (!sosHeld_) { sosHeld_ = true; sosStart_ = now; }
    sosHoldMs_ = now - sosStart_;
    if (sosHoldMs_ == 0) sosHoldMs_ = 1;
    activity_ = true;
  } else {
    sosHeld_ = false;
    sosHoldMs_ = 0;
  }

  if (kb.isChange()) {
    repeatable_ = false;
    if (kb.isPressed()) {
      activity_ = true;
      n = translate(out, cap);
      if (n == 1) {
        ui::Key k = out[0].key;
        repeatable_ = k == ui::Key::Up || k == ui::Key::Down || k == ui::Key::Left || k == ui::Key::Right ||
                      k == ui::Key::Backspace;
        repeatEv_ = out[0];
        nextRepeatMs_ = now + REPEAT_DELAY_MS;
      }
    }
  } else if (repeatable_ && kb.isPressed() && (int32_t)(now - nextRepeatMs_) >= 0 && cap > 0) {
    out[0] = repeatEv_;
    n = 1;
    nextRepeatMs_ = now + REPEAT_RATE_MS;
    activity_ = true;
  }
  // G0 (BtnA) acts as Esc
  if (M5.BtnA.wasPressed() && n < cap) {
    out[n].key = ui::Key::Esc;
    out[n].c = 0;
    n++;
    activity_ = true;
  }
  return n;
}
