// Off-device renderer: draws every Whisper screen with the real UI code into PPM files.
// Build + run: tools/render/render.sh   (needs g++, libmbedtls-dev, python3-pil)
#include <stdio.h>
#include <string.h>

#include <string>

#include "gfx.h"
#include "ui.h"
#include "wh_messenger.h"
#include "wh_radioplan.h"
#include "wh_time.h"

using namespace wh;

struct NullStore : CounterStore {
  uint32_t v = 0;
  uint32_t loadReserved() override { return v; }
  void saveReserved(uint32_t x) override { v = x; }
};
static uint32_t rs = 7;
static uint32_t rng() { rs = rs * 1103515245u + 12345u; return rs >> 8; }

struct Host : ui::UiHost {
  bool sendChat(const char*) override { return true; }
  void startSos() override {}
  void cancelSos() override {}
  void startPairing() override {}
  void unpair() override {}
  void applySettings(const Settings&) override {}
  bool setPassphrase(const char*) override { return true; }
  void runSelfTest() override {}
  void factoryReset() override {}
  void playSfx(Sfx) override {}
};

static ui::Canvas canvas;
static uint16_t outbuf[ui::W * ui::H];

static void save(const char* dir, const char* name, bool scan) {
  ui::postProcessRows(canvas, 0, ui::H, scan, outbuf);
  std::string path = std::string(dir) + "/" + name + ".ppm";
  FILE* f = fopen(path.c_str(), "wb");
  if (!f) { perror(path.c_str()); return; }
  fprintf(f, "P6\n%d %d\n255\n", ui::W, ui::H);
  for (int i = 0; i < ui::W * ui::H; i++) {
    uint16_t c = outbuf[i];
    uint8_t r = (uint8_t)(((c >> 11) & 0x1F) * 255 / 31), g = (uint8_t)(((c >> 5) & 0x3F) * 255 / 63),
            b = (uint8_t)((c & 0x1F) * 255 / 31);
    fputc(r, f); fputc(g, f); fputc(b, f);
  }
  fclose(f);
}

static void deliver(Messenger& a, Messenger& b, uint32_t& now, int ms, bool dropFromA = false) {
  for (int t = 0; t < ms; t += 10, now += 10) {
    uint8_t buf[MAX_FRAME];
    size_t n = a.nextTx(now, buf, sizeof buf);
    if (n && !dropFromA) b.onReceive(buf, n, -94, 7.5f, now, 0, false);
    n = b.nextTx(now, buf, sizeof buf);
    if (n) a.onReceive(buf, n, -94, 7.5f, now, 0, false);
  }
}

int main(int argc, char** argv) {
  const char* dir = argc > 1 ? argv[1] : ".";
  NullStore sa, sb;
  Messenger A, B;
  KeyMaterial km;
  deriveKeyMaterial("demo passphrase - not a real key", km);
  A.begin(0x3A7F12C4, &sa, rng);
  B.begin(0x91D0BE07, &sb, rng);
  A.setNick("KEV-1");
  B.setNick("KEV-2");
  A.setKey(km);
  B.setKey(km);
  RadioPlan plan = makePlan(Region::US915, Preset::Balanced, US_DEFAULT_CHANNEL);
  A.setLora(plan.lora);
  B.setLora(plan.lora);
  A.setBeacon(60, true);
  B.setBeacon(60, true);
  // demo coordinates (a public landmark, not anyone's home): Grand Canyon Village area
  const double aLat = 36.05440, aLon = -112.14010, bLat = 36.06600, bLon = -112.12300;
  PosReport pa, pb;
  pa.latE7 = (int32_t)(aLat * 1e7); pa.lonE7 = (int32_t)(aLon * 1e7); pa.flags = POS_FIX | POS_COURSE;
  pa.sats = 9; pa.battPct = 82; pa.courseCdeg = 4500; pa.speedDkmh = 48;
  pb = pa;
  pb.latE7 = (int32_t)(bLat * 1e7); pb.lonE7 = (int32_t)(bLon * 1e7); pb.sats = 7; pb.battPct = 64; pb.speedDkmh = 32;
  A.setOwnPosition(pa, aLat, aLon);
  B.setOwnPosition(pb, bLat, bLon);
  uint32_t now = 1000;
  char fp[10];
  formatFingerprint(km.fingerprint, fp);
  char note[64];
  snprintf(note, sizeof note, "KEY ID %s - PAIRED WITH KEV-2", fp);
  A.addSystemNote(note, now);
  deliver(A, B, now, 6000);
  B.sendChat("Made it to the overlook. Signal is great up here.", now, 0, false);
  deliver(A, B, now, 3000);
  A.sendChat("Copy that. Heading your way on the rim trail", now, 0, false);
  deliver(A, B, now, 3000);
  B.sendChat("Water stop at the next bench?", now, 0, false);
  deliver(A, B, now, 3000);
  A.sendChat("Yes - 10 min", now, 0, false);
  deliver(A, B, now, 3000);
  A.sendChat("Bring the spare headlamp please", now, 0, false);  // stays pending in the screenshot
  deliver(A, B, now, 40, true);

  Settings s;
  defaultSettings(s);
  strcpy(s.nick, "KEV-1");
  s.peerId = 0x91D0BE07;
  s.peerLock = 1;
  strcpy(s.peerNick, "KEV-2");

  GpsData g;
  g.fix = true; g.lat = aLat; g.lon = aLon; g.altM = 2134; g.altValid = true; g.speedKmh = 4.8f; g.courseDeg = 45;
  g.courseValid = true; g.fixQuality = 1; g.satsUsed = 9; g.satsInView = 21; g.hdop = 0.9f;
  g.timeValid = g.dateValid = true; g.year = 2026; g.month = 12; g.day = 13; g.hour = 20; g.minute = 36; g.second = 5;
  g.sentencesOk = 1234;

  ui::UiModel m;
  m.nowMs = now + 200;
  snprintf(m.hostName, sizeof m.hostName, "CARDPUTER-ADV");
  snprintf(m.capName, sizeof m.capName, "LORA-1262 (PI4IOE OK)");
  m.radioOk = true;
  m.noiseFloorDbm = -114;
  planCode(plan, m.planCode, sizeof m.planCode);
  m.freqMhz = plan.freqMhz; m.bwKhz = plan.lora.bwKhz; m.sf = plan.lora.sf; m.txPowerDbm = 20;
  m.gpsAlive = true; m.sdOk = true; m.sdFreeMB = 7412; m.sdLogKB = 38;
  m.battPct = 82; m.battV = 3.98f; m.uptimeS = 4380;
  m.nodeId = 0x3A7F12C4;
  m.keySet = true;
  memcpy(m.keyFp, fp, sizeof fp);
  m.netId = km.netId;
  m.gps = &g; m.fixAgeS = 1;
  m.utcValid = true;
  m.utc = toEpoch(CivilTime{2026, 12, 13, 20, 36, 5});
  m.msg = &A;
  m.settings = &s;
  m.airtimePct = 3.4f;

  Host host;
  ui::Ui u;
  u.begin(&host);
  u.debugSetChatInput("on my way, ETA 10");

  char keyLine[24];
  snprintf(keyLine, sizeof keyLine, "ID %s", fp);
  for (int theme = 0; theme < 3; theme++) {
    s.theme = (uint8_t)theme;
    const char* tn = theme == 0 ? "green" : (theme == 1 ? "amber" : "white");
    char name[64];
    ui::BootLog log;
    const char* L[][2] = {{"CPU ESP32-S3 @240MHZ", "OK"}, {"HOST", "CARDPUTER-ADV"},
                          {"I2C PI4IOE @0X43", "FOUND"},   {"CAP", "LORA-1262"},
                          {"RF SWITCH (P0)", "ON"},        {"SX1262 SELF-TEST", "OK -114DBM"},
                          {"GNSS UART 115200", "NMEA OK"}, {"MICROSD", "7.4 GB"},
                          {"KEY", keyLine},                {"RADIO US915 SF11", "915.0 MHZ"}};
    for (int i = 0; i < 10; i++) {
      snprintf(log.lines[i].label, sizeof log.lines[i].label, "%s", L[i][0]);
      snprintf(log.lines[i].result, sizeof log.lines[i].result, "%s", L[i][1]);
      log.lines[i].state = 1;
    }
    log.lines[1].state = 4; log.lines[3].state = 4; log.lines[8].state = 4;
    log.count = 10; log.done = true;
    u.drawBoot(canvas, log, m);
    snprintf(name, sizeof name, "%s-00-boot", tn); save(dir, name, s.scanlines);
    const ui::Screen screens[] = {ui::Screen::Chat, ui::Screen::Nav, ui::Screen::Gps, ui::Screen::Sys,
                                  ui::Screen::Settings, ui::Screen::Help};
    const char* sn[] = {"01-chat", "02-nav", "03-gps", "04-sys", "05-settings", "06-help"};
    for (int i = 0; i < 6; i++) {
      u.setScreen(screens[i]);
      u.draw(canvas, m);
      snprintf(name, sizeof name, "%s-%s", tn, sn[i]); save(dir, name, s.scanlines);
    }
  }
  s.theme = 0;
  {
    u.setScreen(ui::Screen::Settings);
    u.debugOpenModal(ui::Modal::Key, "correct horse batt");
    u.draw(canvas, m);
    save(dir, "green-07-key", true);
    u.debugOpenModal(ui::Modal::Pair);
    u.draw(canvas, m);
    save(dir, "green-08-pair", true);
    u.closeModal();
    u.setScreen(ui::Screen::Chat);
    m.sosHoldMs = 1300;
    u.draw(canvas, m);
    save(dir, "green-09-sos-hold", true);
    m.sosHoldMs = 0;
    B.startSos(now);
    deliver(A, B, now, 1500);
    m.nowMs = now;
    u.raiseAlarm(now - 100);
    u.draw(canvas, m);
    save(dir, "green-10-sos-alarm-a", true);
    m.nowMs = now + 350;
    u.draw(canvas, m);
    save(dir, "green-11-sos-alarm-b", true);
    u.silenceAlarm();
    u.setScreen(ui::Screen::Nav);
    m.nowMs = now + 1000;
    u.draw(canvas, m);
    save(dir, "green-12-nav-sos", true);
    s.scanlines = 0;
    u.setScreen(ui::Screen::Chat);
    u.draw(canvas, m);
    save(dir, "green-13-chat-noscan", false);
    s.scanlines = 1;
    // own SOS active (sender view)
    u.silenceAlarm();
    B.cancelSos(now);
    deliver(A, B, now, 12000);
    A.startSos(now);
    deliver(A, B, now, 1500);
    m.nowMs = now;
    u.setScreen(ui::Screen::Gps);
    u.draw(canvas, m);
    save(dir, "green-14-gps-sos-tx", true);
  }
  return 0;
}
