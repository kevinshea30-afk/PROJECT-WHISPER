// WHISPER - encrypted LoRa messenger / GPS beacon / SOS for M5Stack Cardputer-Adv + Cap LoRa-1262 / LoRa868.
// Device glue: wires the hardware (radio, GNSS, keyboard, speaker, display, SD, NVS) to the hardware-independent
// protocol engine (lib/core) and the retro terminal UI (lib/ui).
#include <Arduino.h>
#include <M5Cardputer.h>
#include <Preferences.h>
#include <bootloader_random.h>
#include <esp_random.h>
#include <math.h>
#include <stdarg.h>

#include "board.h"
#include "gfx.h"
#include "keys.h"
#include "pins.h"
#include "radio_hw.h"
#include "sdlog.h"
#include "ui.h"
#include "wh_airtime.h"
#include "wh_crypto.h"
#include "wh_geo.h"
#include "wh_messenger.h"
#include "wh_nmea.h"
#include "wh_radioplan.h"
#include "wh_settings.h"
#include "wh_sound.h"
#include "wh_time.h"

#ifndef WHISPER_VERSION
#define WHISPER_VERSION "1.0.1"
#endif

using namespace wh;

// ------------------------------------------------------------------------------------------------ state
static Preferences prefs;
static BoardInfo board;
static RadioHw radio;
static SdLog sdlog;
static KeyInput keys;
static NmeaParser nmea;
static Messenger msgr;
static AirtimeBudget budget;
static SoundSequencer sound;
static ui::Ui gui;
static ui::Canvas canvas;
static ui::UiModel model;
static ui::BootLog bootLog;
static Settings settings;
static RadioPlan plan;
static int8_t txPower = 0;
static bool gpsEnabled = false;

static int64_t utcBase = 0;
static uint32_t utcBaseMs = 0;
static bool utcValid = false;
static uint32_t lastGpsByteMs = 0, lastFixMs = 0, gpsSentencesAtCheck = 0;
static uint32_t lastPosLogMs = 0, lastTrackMs = 0;
static double lastTrackLat = 0, lastTrackLon = 0;
static bool haveTrackPoint = false;
static uint32_t lastFloorSaveMs = 0;
static uint32_t lastBattMs = 0;
static uint32_t announcedPeer = 0;
static bool alarmVolume = false;

enum class Backlight : uint8_t { On, Dim, Off };
static Backlight bl = Backlight::On;
static uint32_t lastActivityMs = 0;
static uint32_t lastRenderMs = 0;
static bool forceRedraw = true;

static uint32_t uptimeS() { return millis() / 1000; }
static int64_t utcNow(uint32_t now) { return utcValid ? utcBase + (int64_t)((now - utcBaseMs) / 1000) : 0; }
// Without Wi-Fi/BT running, esp_random() is only fully random while the SAR-ADC entropy source is enabled.
// We harvest a seed with it enabled at the very start of setup() (before M5Unified configures the ADC for the
// battery), then mix that seed with esp_random() for every later draw (fresh TX counter start, jitter).
static uint64_t rngSeed = 0;
static void harvestEntropy() {
  bootloader_random_enable();
  for (int i = 0; i < 8; i++) {
    rngSeed = (rngSeed << 13) ^ (rngSeed >> 7) ^ esp_random();
    delayMicroseconds(50);
  }
  bootloader_random_disable();
}
static uint32_t rngFn() {
  rngSeed ^= esp_random();
  rngSeed += 0x9E3779B97F4A7C15ull;  // splitmix64
  uint64_t z = rngSeed;
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return (uint32_t)((z ^ (z >> 31)) >> 16);
}

// ------------------------------------------------------------------------------------------------ NVS
// Namespace "whisper": set = settings blob, km = derived key material (never the passphrase),
// ctr = reserved TX counter block, pfl = replay floor of the paired peer.
struct NvsCounter : CounterStore {
  uint32_t loadReserved() override { return prefs.getUInt("ctr", 0); }
  void saveReserved(uint32_t v) override { prefs.putUInt("ctr", v); }
};
static NvsCounter counterStore;

static void loadSettings() {
  defaultSettings(settings);
  uint8_t blob[SETTINGS_BLOB_MAX];
  size_t n = prefs.getBytesLength("set");
  if (n > 0 && n <= sizeof blob && prefs.getBytes("set", blob, n) == n) {
    if (!deserializeSettings(blob, n, settings)) defaultSettings(settings);
  }
  sanitizeSettings(settings);
}

static void saveSettings() {
  uint8_t blob[SETTINGS_BLOB_MAX];
  size_t n = serializeSettings(settings, blob, sizeof blob);
  if (n) prefs.putBytes("set", blob, n);
}

static constexpr size_t KM_BLOB = KEY_LEN + 2 + 4 + 2;
static bool loadKey(KeyMaterial& km) {
  uint8_t b[KM_BLOB];
  km.valid = false;
  if (prefs.getBytesLength("km") != KM_BLOB || prefs.getBytes("km", b, KM_BLOB) != KM_BLOB) return false;
  uint16_t crc = (uint16_t)(b[KM_BLOB - 2] << 8 | b[KM_BLOB - 1]);
  if (crc16Ccitt(b, KM_BLOB - 2) != crc) { secureZero(b, sizeof b); return false; }
  memcpy(km.enc, b, KEY_LEN);
  km.netId = (uint16_t)(b[KEY_LEN] << 8 | b[KEY_LEN + 1]);
  memcpy(km.fingerprint, b + KEY_LEN + 2, 4);
  km.valid = true;
  secureZero(b, sizeof b);
  return true;
}

static void saveKey(const KeyMaterial& km) {
  uint8_t b[KM_BLOB];
  memcpy(b, km.enc, KEY_LEN);
  b[KEY_LEN] = (uint8_t)(km.netId >> 8);
  b[KEY_LEN + 1] = (uint8_t)km.netId;
  memcpy(b + KEY_LEN + 2, km.fingerprint, 4);
  uint16_t crc = crc16Ccitt(b, KM_BLOB - 2);
  b[KM_BLOB - 2] = (uint8_t)(crc >> 8);
  b[KM_BLOB - 1] = (uint8_t)crc;
  prefs.putBytes("km", b, KM_BLOB);
  secureZero(b, sizeof b);
}

static void refreshKeyModel() {
  model.keySet = msgr.hasKey();
  if (model.keySet) {
    formatFingerprint(msgr.key().fingerprint, model.keyFp);
    model.netId = msgr.key().netId;
  } else {
    model.keyFp[0] = 0;
    model.netId = 0;
  }
}

static uint32_t makeNodeId() {
  uint64_t mac = ESP.getEfuseMac();
  uint32_t x = (uint32_t)(mac ^ (mac >> 24) ^ (mac >> 40));
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;  // mix (lowbias32)
  if (x == 0 || x == BROADCAST) x = 0x57485350U;
  return x;
}

// ------------------------------------------------------------------------------------------------ sound
static void setVolumeFromSettings() { M5.Speaker.setVolume((uint8_t)(settings.volume * 25)); }

static void sfx(Sfx s) {
  uint32_t now = millis();
  if (s == Sfx::SosAlarm) {  // safety: the incoming-SOS alarm always sounds, at full volume
    M5.Speaker.setVolume(255);
    alarmVolume = true;
    sound.play(s, now);
    return;
  }
  if (!settings.sound) return;
  if (s == Sfx::KeyClick && !settings.keyClick) return;
  sound.play(s, now);
}

static void pumpSound(uint32_t now) {
  if (sound.current() == Sfx::SosAlarm && !gui.alarmRinging()) {
    sound.stop();
    M5.Speaker.stop();
  }
  if (alarmVolume && sound.current() != Sfx::SosAlarm) {
    alarmVolume = false;
    setVolumeFromSettings();
  }
  uint16_t hz = 0, ms = 0;
  if (sound.tick(now, hz, ms) && hz) M5.Speaker.tone(hz, ms);
}

// ------------------------------------------------------------------------------------------------ display
static constexpr int STRIP = 27;  // 135 = 5 strips of 27 rows
static uint16_t stripBuf[ui::W * STRIP];
static uint32_t stripHash[ui::H / STRIP];

static void pushFrame(bool force) {
  bool scan = settings.scanlines != 0;
  M5.Display.startWrite();
  for (int s = 0; s < ui::H / STRIP; s++) {
    ui::postProcessRows(canvas, s * STRIP, STRIP, scan, stripBuf);
    uint32_t h = 2166136261u;
    const uint32_t* w = (const uint32_t*)stripBuf;
    for (int i = 0; i < ui::W * STRIP / 2; i++) h = (h ^ w[i]) * 16777619u;
    if (!force && h == stripHash[s]) continue;
    stripHash[s] = h;
    M5.Display.pushImage(0, s * STRIP, ui::W, STRIP, (const m5gfx::rgb565_t*)stripBuf);
  }
  M5.Display.endWrite();
}

static uint8_t levelFor(Backlight b) {
  int full = settings.brightness * 25;
  if (b == Backlight::Off) return 0;
  if (b == Backlight::Dim) return (uint8_t)(full / 5 < 8 ? 8 : full / 5);
  return (uint8_t)(full > 255 ? 255 : full);
}

static void setBacklight(Backlight b) {
  if (b == bl) return;
  if (bl == Backlight::Off) {
    M5.Display.wakeup();
    forceRedraw = true;
  }
  if (b == Backlight::Off) M5.Display.sleep();
  bl = b;
  M5.Display.setBrightness(levelFor(b));
}

// Returns true if the screen was dark (the waking key press should then be swallowed).
static bool noteActivity(uint32_t now) {
  lastActivityMs = now;
  bool wasDark = bl == Backlight::Off;
  setBacklight(Backlight::On);
  return wasDark;
}

static void updateBacklight(uint32_t now) {
  if (gui.alarmRinging() || keys.sosHoldMs()) { setBacklight(Backlight::On); lastActivityMs = now; return; }
  uint32_t idle = now - lastActivityMs;
  Backlight want = Backlight::On;
  if (settings.offMin && idle >= (uint32_t)settings.offMin * 60000u) want = Backlight::Off;
  else if (settings.dimSec && idle >= (uint32_t)settings.dimSec * 1000u) want = Backlight::Dim;
  setBacklight(want);
  static uint8_t applied = 255;  // re-apply only when the level changes (brightness setting edits)
  uint8_t lvl = levelFor(bl);
  if (lvl != applied) {
    applied = lvl;
    M5.Display.setBrightness(lvl);
  }
}

static void render(uint32_t now) {
  if (bl == Backlight::Off) return;
  if (!forceRedraw && now - lastRenderMs < 100) return;
  lastRenderMs = now;
  gui.draw(canvas, model);
  pushFrame(forceRedraw);
  forceRedraw = false;
}

// ------------------------------------------------------------------------------------------------ model
static void updateModel(uint32_t now) {
  model.nowMs = now;
  model.uptimeS = uptimeS();
  if (now - lastBattMs > 5000 || lastBattMs == 0) {
    lastBattMs = now;
    int32_t lvl = M5.Power.getBatteryLevel();
    model.battPct = (lvl >= 0 && lvl <= 100) ? (int)lvl : -1;
    model.battV = M5.Power.getBatteryVoltage() / 1000.0f;
    model.charging = M5.Power.isCharging();
  }
  model.gpsAlive = gpsEnabled && nmea.alive() && (now - lastGpsByteMs) < 3000;
  model.fixAgeS = lastFixMs ? (now - lastFixMs) / 1000 : 0;
  model.utcValid = utcValid;
  model.utc = utcNow(now);
  model.airtimePct = budget.usedPercentOfLimit(now);
  model.sdOk = sdlog.ok();
  model.sdFreeMB = sdlog.freeMB();
  model.sdLogKB = sdlog.logKB();
  model.radioOk = radio.ok();
  if (!radio.ok() && radio.lastError()) model.radioErr = radio.lastError();
  model.sosHoldMs = keys.sosHoldMs();
}

static void applyRadioPlan(bool reconfigure) {
  plan = makePlan((Region)settings.region, (Preset)settings.preset, settings.channel);
  txPower = clampPower(plan, settings.txPowerDbm);
  budget.configure(3600000u, plan.dutyLimit);
  msgr.setLora(plan.lora);
  planCode(plan, model.planCode, sizeof model.planCode);
  model.freqMhz = plan.freqMhz;
  model.bwKhz = plan.lora.bwKhz;
  model.sf = plan.lora.sf;
  model.txPowerDbm = txPower;
  if (reconfigure && radio.ok()) {
    int st = radio.apply(plan, txPower);
    if (st != 0) {
      char t[40];
      snprintf(t, sizeof t, "RADIO CONFIG ERR %d", st);
      gui.toast(t, millis(), 4000);
    }
  }
}

// ------------------------------------------------------------------------------------------------ logging helpers
static bool peerGeo(double& d, double& b) {
  const PeerState& p = msgr.peer();
  const GpsData& g = nmea.data();
  if (!g.fix || !p.hasPos || !(p.pos.flags & POS_FIX)) return false;
  double plat = p.pos.latE7 / 1e7, plon = p.pos.lonE7 / 1e7;
  d = distanceM(g.lat, g.lon, plat, plon);
  b = bearingDeg(g.lat, g.lon, plat, plon);
  return true;
}

static const char* peerNick() {
  const PeerState& p = msgr.peer();
  return p.nick[0] ? p.nick : (settings.peerNick[0] ? settings.peerNick : "PEER");
}

static void logSystem(const char* text) {
  sdlog.chat(utcNow(millis()), utcValid, uptimeS(), "SYS", settings.nick, "INFO", 0, 0, text);
}

static void logSosWithPosition(const char* what) {
  char t[96];
  const GpsData& g = nmea.data();
  if (g.fix) snprintf(t, sizeof t, "%s at %.6f,%.6f", what, g.lat, g.lon);
  else snprintf(t, sizeof t, "%s (no GPS fix)", what);
  logSystem(t);
}

// ------------------------------------------------------------------------------------------------ UiHost
struct App : ui::UiHost {
  bool sendChat(const char* text) override {
    uint32_t now = millis();
    bool ok = msgr.sendChat(text, now, utcNow(now), utcValid);
    if (ok) sdlog.chat(utcNow(now), utcValid, uptimeS(), "OUT", settings.nick, "QUEUED", 0, 0, text);
    return ok;
  }
  void startSos() override {
    msgr.startSos(millis());
    sfx(Sfx::SosSent);
    logSosWithPosition("SOS STARTED");
  }
  void cancelSos() override {
    msgr.cancelSos(millis());
    sfx(Sfx::SosCancelled);
    logSystem("SOS CANCELLED");
  }
  void startPairing() override {
    msgr.startPairing(millis());
    sfx(Sfx::Pair);
  }
  void unpair() override {
    settings.peerId = 0;
    settings.peerLock = 0;
    settings.peerNick[0] = 0;
    msgr.setPeerLock(false, 0, "");
    msgr.clearPeer();
    prefs.remove("pfl");
    announcedPeer = 0;
    saveSettings();
  }
  void applySettings(const Settings& s) override {
    Settings old = settings;
    settings = s;
    sanitizeSettings(settings);
    saveSettings();
    if (strcmp(old.nick, settings.nick) != 0) msgr.setNick(settings.nick);
    if (old.region != settings.region || old.preset != settings.preset || old.channel != settings.channel ||
        old.txPowerDbm != settings.txPowerDbm)
      applyRadioPlan(true);
    if (old.beaconSec != settings.beaconSec || old.smartBeacon != settings.smartBeacon)
      msgr.setBeacon(settings.beaconSec, settings.smartBeacon != 0);
    if (old.peerLock != settings.peerLock || old.peerId != settings.peerId)
      msgr.setPeerLock(settings.peerLock != 0, settings.peerId, settings.peerNick);
    if (old.volume != settings.volume && !alarmVolume) setVolumeFromSettings();
    if (settings.sdLog && !old.sdLog && !sdlog.ok()) sdlog.mount();
    if (old.capOverride != settings.capOverride) gui.toast("LORA CAP: REBOOT TO APPLY", millis(), 3500);
    forceRedraw = true;
  }
  bool setPassphrase(const char* pass) override {
    KeyMaterial km;
    if (!deriveKeyMaterial(pass, km)) return false;
    saveKey(km);
    msgr.setKey(km);
    secureZero(&km, sizeof km);
    prefs.remove("pfl");  // new network: old replay floor is meaningless
    msgr.setPeerReplayFloor(0);
    refreshKeyModel();
    char note[40];
    snprintf(note, sizeof note, "NEW KEY ID %s", model.keyFp);
    msgr.addSystemNote(note, millis());
    logSystem(note);
    return true;
  }
  void runSelfTest() override {
    char t[48];
    bool rok = radio.ok();
    if (!rok && board.cap != CapKind::None) {  // try again (cap reseated?)
      rok = radio.begin(plan, txPower) == 0;
    }
    if (rok) model.noiseFloorDbm = radio.noiseFloor();
    model.radioOk = rok;
    model.radioErr = rok ? 0 : radio.lastError();
    bool gpsOk = gpsEnabled && nmea.data().sentencesOk != gpsSentencesAtCheck;
    gpsSentencesAtCheck = nmea.data().sentencesOk;
    bool sdOk = settings.sdLog ? sdlog.mount() : sdlog.ok();
    if (rok) snprintf(t, sizeof t, "RF OK %.0fdBm GPS %s SD %s", (double)model.noiseFloorDbm, gpsOk ? "OK" : "--",
                      sdOk ? "OK" : "--");
    else snprintf(t, sizeof t, "RF FAIL %d GPS %s SD %s", model.radioErr, gpsOk ? "OK" : "--", sdOk ? "OK" : "--");
    gui.toast(t, millis(), 5000);
    sfx(rok ? Sfx::BootOk : Sfx::BootFail);
  }
  void factoryReset() override {
    prefs.clear();
    prefs.end();
    delay(100);
    ESP.restart();
  }
  void playSfx(Sfx s) override { sfx(s); }
};
static App app;

// ------------------------------------------------------------------------------------------------ GPS
static void onGpsSentence(uint32_t now) {
  const GpsData& g = nmea.data();
  if (!nmea.lastWasRmc()) return;
  if (g.timeValid && g.dateValid && g.year >= 2024) {
    utcBase = toEpoch(CivilTime{g.year, g.month, g.day, g.hour, g.minute, g.second});
    utcBaseMs = now;
    utcValid = true;
  }
  PosReport p;
  if (g.fix) {
    lastFixMs = now;
    p.latE7 = (int32_t)lround(g.lat * 1e7);
    p.lonE7 = (int32_t)lround(g.lon * 1e7);
    p.altM = (int16_t)(g.altValid ? lroundf(g.altM) : 0);
    p.flags = POS_FIX;
    if (g.courseValid) {
      p.flags |= POS_COURSE;
      p.courseCdeg = (uint16_t)((int)lroundf(g.courseDeg * 100) % 36000);
    }
    float sp = g.speedKmh * 10.0f;
    p.speedDkmh = (uint16_t)(sp < 0 ? 0 : (sp > 65535 ? 65535 : sp));
  }
  p.sats = g.satsUsed;
  p.battPct = model.battPct >= 0 ? (uint8_t)model.battPct : 255;
  float h = g.hdop * 10.0f;
  p.hdopX10 = (uint8_t)(h > 254 ? 254 : (h < 0 ? 0 : h));
  msgr.setOwnPosition(p, g.lat, g.lon);

  if (!g.fix) return;
  if (now - lastPosLogMs >= 60000 || lastPosLogMs == 0) {
    lastPosLogMs = now;
    double d = 0, b = 0;
    bool pg = peerGeo(d, b);
    sdlog.pos(utcNow(now), utcValid, uptimeS(), "ME", g.lat, g.lon, g.altM, g.speedKmh, g.courseDeg, g.satsUsed,
              pg ? d : -1, pg ? b : -1, 0, 0);
  }
  if (utcValid && (now - lastTrackMs >= 10000 || lastTrackMs == 0)) {
    double moved = haveTrackPoint ? distanceM(lastTrackLat, lastTrackLon, g.lat, g.lon) : 1e9;
    if (moved >= 10.0 || now - lastTrackMs >= 60000) {
      lastTrackMs = now;
      lastTrackLat = g.lat;
      lastTrackLon = g.lon;
      haveTrackPoint = true;
      sdlog.track(utcNow(now), g.lat, g.lon, g.altM, g.altValid);
    }
  }
}

static void pumpGps(uint32_t now) {
  if (!gpsEnabled) return;
  int budgetChars = 512;
  while (Serial1.available() && budgetChars-- > 0) {
    lastGpsByteMs = now;
    if (nmea.feed((char)Serial1.read())) onGpsSentence(now);
  }
}

// ------------------------------------------------------------------------------------------------ radio
static void pumpRadio(uint32_t now) {
  if (!radio.ok()) return;
  static uint8_t rx[256], tx[MAX_FRAME];
  size_t len = 0;
  int16_t rssi = 0;
  float snr = 0;
  if (radio.poll(rx, sizeof rx, len, rssi, snr, now)) msgr.onReceive(rx, len, rssi, snr, now, utcNow(now), utcValid);
  if (!radio.busyTx()) {
    size_t n = msgr.nextTx(now, tx, sizeof tx);
    if (n) radio.transmit(tx, n, (uint32_t)ceil(timeOnAirMs(plan.lora, n)), now);
  }
}

// ------------------------------------------------------------------------------------------------ events
static void pumpEvents(uint32_t now) {
  Event e;
  char t[64];
  while (msgr.pollEvent(e)) {
    switch (e.type) {
      case EventType::ChatIn: {
        int i = msgr.historyIndexOf(e.historyIdx);
        gui.notifyChatIn();
        sfx(Sfx::MsgIn);
        noteActivity(now);
        if (i >= 0) {
          const ChatEntry& c = msgr.history(i);
          sdlog.chat(utcNow(now), utcValid, uptimeS(), "IN", peerNick(), "RECEIVED", c.rssi, c.snr, c.text);
        }
        break;
      }
      case EventType::ChatDelivered:
      case EventType::ChatFailed: {
        bool ok = e.type == EventType::ChatDelivered;
        sfx(ok ? Sfx::Delivered : Sfx::Failed);
        if (!ok) gui.toast("NOT DELIVERED - NO ACK", now, 3500);
        int i = msgr.historyIndexOf(e.historyIdx);
        if (i >= 0) {
          const ChatEntry& c = msgr.history(i);
          sdlog.chat(utcNow(now), utcValid, uptimeS(), "OUT", settings.nick, ok ? "DELIVERED" : "FAILED", 0, 0,
                     c.text);
        }
        break;
      }
      case EventType::PeerPosition: {
        const PeerState& p = msgr.peer();
        if (p.hasPos && (p.pos.flags & POS_FIX)) {
          double d = 0, b = 0;
          bool pg = peerGeo(d, b);
          sdlog.pos(utcNow(now), utcValid, uptimeS(), peerNick(), p.pos.latE7 / 1e7, p.pos.lonE7 / 1e7, p.pos.altM,
                    p.pos.speedDkmh / 10.0f, p.pos.courseCdeg / 100.0f, p.pos.sats, pg ? d : -1, pg ? b : -1, p.rssi,
                    p.snr);
        }
        if (announcedPeer != p.id) {
          announcedPeer = p.id;
          snprintf(t, sizeof t, "%s IN RANGE", peerNick());
          gui.toast(t, now);
          sfx(Sfx::PeerFound);
        }
        break;
      }
      case EventType::PeerHello:
        if (announcedPeer != msgr.peer().id) {
          announcedPeer = msgr.peer().id;
          snprintf(t, sizeof t, "%s IN RANGE", peerNick());
          gui.toast(t, now);
          sfx(Sfx::PeerFound);
        }
        break;
      case EventType::SosIn:
        noteActivity(now);
        gui.raiseAlarm(now);
        sfx(Sfx::SosAlarm);
        snprintf(t, sizeof t, "SOS RECEIVED FROM %s", peerNick());
        logSystem(t);
        break;
      case EventType::SosCancelled:
        if (gui.alarmRinging()) gui.silenceAlarm();
        snprintf(t, sizeof t, "%s CANCELLED SOS", peerNick());
        gui.toast(t, now, 5000);
        logSystem(t);
        sfx(Sfx::SosCancelled);
        break;
      case EventType::SosAcked:
        gui.toast("SOS RECEIVED BY PEER", now, 4000);
        sfx(Sfx::Delivered);
        logSystem("SOS ACKNOWLEDGED BY PEER");
        break;
      case EventType::PairComplete: {
        const PeerState& p = msgr.peer();
        settings.peerId = p.id;
        snprintf(settings.peerNick, sizeof settings.peerNick, "%s", p.nick);
        settings.peerLock = 1;
        saveSettings();
        msgr.setPeerLock(true, p.id, p.nick);
        snprintf(t, sizeof t, "PAIRED WITH %s", p.nick[0] ? p.nick : "PEER");
        gui.toast(t, now, 4000);
        logSystem(t);
        sfx(Sfx::Pair);
        break;
      }
      case EventType::PairTimeout:
        gui.toast("PAIRING TIMED OUT", now, 3500);
        sfx(Sfx::Failed);
        break;
    }
  }
  if (msgr.peerFloorDirty() && now - lastFloorSaveMs >= 2000) {
    lastFloorSaveMs = now;
    prefs.putUInt("pfl", msgr.takePeerFloor());
  }
  if (sdlog.justFailed()) gui.toast("SD WRITE ERROR - LOGGING PAUSED", now, 4000);
}

// ------------------------------------------------------------------------------------------------ boot
static void renderBoot() {
  model.nowMs = millis();
  gui.drawBoot(canvas, bootLog, model);
  pushFrame(true);
}

static int bootBegin(const char* fmt, ...) {
  if (bootLog.count >= ui::BootLog::MAX) return -1;
  int i = bootLog.count++;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(bootLog.lines[i].label, sizeof bootLog.lines[i].label, fmt, ap);
  va_end(ap);
  bootLog.lines[i].result[0] = 0;
  bootLog.lines[i].state = 0;
  renderBoot();
  delay(90);  // retro pacing: let the "running" cursor show briefly
  return i;
}

static void bootEnd(int i, uint8_t state, const char* fmt, ...) {
  if (i < 0) return;
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(bootLog.lines[i].result, sizeof bootLog.lines[i].result, fmt, ap);
  va_end(ap);
  bootLog.lines[i].state = state;
  if (settings.sound) {
    if (state == 1) M5.Speaker.tone(1800, 18);
    else if (state == 3) M5.Speaker.tone(220, 120);
  }
  renderBoot();
  delay(60);
}

void setup() {
  harvestEntropy();
  setCpuFrequencyMhz(160);  // plenty for this app, lower current than 240 MHz
  auto cfg = M5.config();
  M5Cardputer.begin(cfg, true);
  // Landscape. With the pinned M5GFX the Cardputer / Cardputer-Adv panel is described as 135x240 with
  // offset_rotation 1, so rotation 0 is already landscape and setRotation(1) turns it to portrait (v1.0.0 bug).
  // Older M5GFX releases and the M5Cardputer examples use setRotation(1) for landscape, so pick whichever
  // rotation gives a wider-than-tall screen; this works with both library generations.
  M5.Display.setRotation(0);
  if (M5.Display.width() < M5.Display.height()) M5.Display.setRotation(1);
  M5.Display.setBrightness(0);
  M5.Display.fillScreen(TFT_BLACK);

  prefs.begin("whisper", false);
  loadSettings();
  model.version = WHISPER_VERSION;
  model.settings = &settings;
  model.msg = &msgr;
  model.gps = &nmea.data();
  model.nodeId = makeNodeId();
  gui.begin(&app);
  setVolumeFromSettings();
  M5.Display.setBrightness(levelFor(Backlight::On));

  // 1. CPU
  int i = bootBegin("CPU ESP32-S3 @%luMHZ", (unsigned long)getCpuFrequencyMhz());
  bootEnd(i, 1, "OK");
  // 2. host board
  detectHost(board);
  i = bootBegin("HOST");
  bootEnd(i, board.host == HostKind::Unknown ? 2 : 4, "%s", hostName(board.host));
  snprintf(model.hostName, sizeof model.hostName, "%s", hostName(board.host));
  // 3. PI4IOE5V6408 probe
  i = bootBegin("I2C PI4IOE @0X43");
  probeExpander(board);
  if (!board.capBus) bootEnd(i, 4, "N/A (NO CAP BUS)");
  else if (board.expanderFound) bootEnd(i, 1, "FOUND ID %02X", board.expanderId);
  else bootEnd(i, 4, "ABSENT");
  // 4. cap variant
  selectCap(board, (CapOverride)settings.capOverride);
  i = bootBegin("CAP");
  if (!board.capBus) bootEnd(i, 2, "UNSUPPORTED HOST");
  else bootEnd(i, board.cap == CapKind::None ? 2 : 4, "%s%s", capName(board.cap), board.overridden ? " (SET)" : "");
  // 5. RF switch (LoRa-1262 only)
  if (board.cap == CapKind::LoRa1262) {
    i = bootBegin("RF SWITCH (P0)");
    if (board.rfSwitchOn) bootEnd(i, 1, "ON");
    else bootEnd(i, 3, board.expanderFound ? "WRITE FAIL" : "NO EXPANDER");
  }
  // 6. SX1262 self test
  RadioHw::beginSpiBus(board.capBus);
  applyRadioPlan(false);
  if (board.cap != CapKind::None) {
    i = bootBegin("SX1262 SELF-TEST");
    int st = radio.begin(plan, txPower);
    if (st == 0) {
      model.noiseFloorDbm = radio.noiseFloor();
      bootEnd(i, 1, "OK %.0fDBM", (double)model.noiseFloorDbm);
    } else {
      model.radioErr = st;
      bootEnd(i, 3, "FAIL ERR %d", st);
    }
  }
  model.radioOk = radio.ok();
  {
    const char* cn = capName(board.cap);
    if (!board.capBus) snprintf(model.capName, sizeof model.capName, "NONE (NO CAP BUS)");
    else if (board.cap == CapKind::LoRa1262)
      snprintf(model.capName, sizeof model.capName, "%s (PI4IOE %s)", cn, board.expanderFound ? "OK" : "--");
    else if (board.cap == CapKind::LoRa868 && !radio.ok() && !board.overridden)
      snprintf(model.capName, sizeof model.capName, "NOT DETECTED");
    else snprintf(model.capName, sizeof model.capName, "%s%s", cn, board.overridden ? " (SET)" : "");
  }
  // 7. GNSS
  if (board.capBus && board.cap != CapKind::None) {
    i = bootBegin("GNSS UART %lu", (unsigned long)pins::GPS_BAUD);
    Serial1.setRxBufferSize(1024);
    Serial1.begin(pins::GPS_BAUD, SERIAL_8N1, pins::GPS_RX, pins::GPS_TX);
    gpsEnabled = true;
    uint32_t t0 = millis();
    while (millis() - t0 < 1500 && !nmea.alive()) {
      uint32_t now = millis();
      while (Serial1.available()) {
        lastGpsByteMs = now;
        if (nmea.feed((char)Serial1.read())) onGpsSentence(now);
      }
      delay(5);
    }
    if (nmea.alive()) bootEnd(i, 1, "NMEA OK");
    else bootEnd(i, 2, "NO DATA YET");
  }
  // 8. microSD
  i = bootBegin("MICROSD");
  if (!settings.sdLog) bootEnd(i, 4, "LOGGING OFF");
  else if (sdlog.mount()) bootEnd(i, 1, "%.1f GB", sdlog.totalMB() / 1024.0);
  else bootEnd(i, 2, "NO CARD");
  // 9. key + protocol engine
  msgr.begin(model.nodeId, &counterStore, rngFn);
  msgr.setNick(settings.nick);
  msgr.setBudget(&budget);
  msgr.setLora(plan.lora);
  msgr.setBeacon(settings.beaconSec, settings.smartBeacon != 0);
  msgr.setPeerLock(settings.peerLock != 0, settings.peerId, settings.peerNick);
  msgr.setPeerReplayFloor(prefs.getUInt("pfl", 0));
  {
    KeyMaterial km;
    if (loadKey(km)) msgr.setKey(km);
    secureZero(&km, sizeof km);
  }
  refreshKeyModel();
  i = bootBegin("KEY");
  if (model.keySet) bootEnd(i, 4, "ID %s", model.keyFp);
  else bootEnd(i, 2, "NOT SET");
  // 10. radio plan
  i = bootBegin("RADIO %s SF%d", plan.regionName, plan.lora.sf);
  if (radio.ok()) bootEnd(i, 1, "%.1f MHZ", (double)plan.freqMhz);
  else bootEnd(i, 2, "OFF (NO RADIO)");

  bootLog.done = true;
  renderBoot();
  bool anyFail = false;
  for (int k = 0; k < bootLog.count; k++) anyFail |= bootLog.lines[k].state == 3;
  sfx(anyFail ? Sfx::BootFail : Sfx::BootReady);
  uint32_t t0 = millis();
  while (millis() - t0 < 1200) {  // hold the boot log briefly (any key skips)
    M5Cardputer.update();
    pumpSound(millis());
    if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) break;
    delay(10);
  }
  if (!model.keySet) msgr.addSystemNote("NO KEY SET - SET SHARED KEY", millis());
  if (board.capBus && board.cap != CapKind::None && !radio.ok())
    msgr.addSystemNote("RADIO NOT FOUND - CHECK CAP", millis());
  if (!board.capBus) msgr.addSystemNote("NO CAP BUS: LORA NEEDS CARDPUTER-ADV", millis());
  lastActivityMs = millis();
  forceRedraw = true;
}

void loop() {
  uint32_t now = millis();
  M5Cardputer.update();
  pumpGps(now);
  pumpRadio(now);
  pumpEvents(now);

  ui::KeyEvent evs[8];
  int n = keys.poll(now, evs, 8);
  if (keys.anyActivity()) {
    bool wasDark = noteActivity(now);
    if (wasDark && !gui.alarmRinging()) n = 0;  // the key that wakes the screen is not typed
  }
  updateModel(now);
  for (int k = 0; k < n; k++) {
    gui.handleKey(evs[k], model);
    forceRedraw = true;
  }
  gui.tick(model);
  pumpSound(now);
  updateBacklight(now);
  render(now);
  delay(radio.busyTx() ? 2 : 5);
}
