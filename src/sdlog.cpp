#include "sdlog.h"

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>

#include "pins.h"
#include "wh_logfmt.h"
#include "wh_time.h"

static const char* DIR = "/whisper";

static uint64_t dirBytes(File d) {
  uint64_t total = 0;
  if (!d) return 0;
  for (File e = d.openNextFile(); e; e = d.openNextFile()) {
    if (!e.isDirectory()) total += e.size();
    e.close();
  }
  return total;
}

bool SdLog::mount() {
  SD.end();
  ok_ = false;
  if (!SD.begin(pins::SD_CS, SPI, 20000000, "/sd", 5)) return false;
  if (SD.cardType() == CARD_NONE) { SD.end(); return false; }
  if (!SD.exists(DIR) && !SD.mkdir(DIR)) { SD.end(); return false; }
  totalMB_ = (uint32_t)(SD.totalBytes() / (1024ull * 1024ull));
  uint64_t used = SD.usedBytes();
  freeMB_ = (uint32_t)((SD.totalBytes() - used) / (1024ull * 1024ull));
  File d = SD.open(DIR);
  logBytes_ = dirBytes(d);
  if (d) d.close();
  gpxPath_[0] = 0;
  ok_ = true;
  return true;
}

void SdLog::fail() {
  if (ok_) failedFlag_ = true;
  ok_ = false;
  SD.end();
}

bool SdLog::append(const char* path, const char* header, const char* line, size_t len) {
  if (!ok_) return false;
  bool fresh = !SD.exists(path);
  File fh = SD.open(path, FILE_APPEND);
  if (!fh) { fail(); return false; }
  size_t want = len, wrote = 0;
  if (fresh && header) {
    size_t hl = strlen(header);
    want += hl;
    wrote += fh.write((const uint8_t*)header, hl);
  }
  wrote += fh.write((const uint8_t*)line, len);
  fh.close();
  if (wrote != want) { fail(); return false; }
  logBytes_ += wrote;
  return true;
}

void SdLog::chat(int64_t utc, bool utcValid, uint32_t uptimeS, const char* dir, const char* nick,
                 const char* status, int rssi, float snr, const char* text) {
  if (!ok_) return;
  char line[480];
  size_t n = wh::chatCsvRow(utc, utcValid, uptimeS, dir, nick, status, rssi, snr, text, line, sizeof line);
  if (n) append("/whisper/chat.csv", wh::chatCsvHeader(), line, n);
}

void SdLog::pos(int64_t utc, bool utcValid, uint32_t uptimeS, const char* who, double lat, double lon, float altM,
                float speedKmh, float courseDeg, int sats, double distM, double brgDeg, int rssi, float snr) {
  if (!ok_) return;
  char line[256];
  size_t n = wh::posCsvRow(utc, utcValid, uptimeS, who, lat, lon, altM, speedKmh, courseDeg, sats, distM, brgDeg,
                           rssi, snr, line, sizeof line);
  if (n) append("/whisper/pos.csv", wh::posCsvHeader(), line, n);
}

// GPX is kept valid after every point: the trailer is overwritten by the next point + a fresh trailer.
void SdLog::track(int64_t utc, double lat, double lon, float altM, bool altValid) {
  if (!ok_) return;
  wh::CivilTime t = wh::fromEpoch(utc);
  char path[40];
  snprintf(path, sizeof path, "/whisper/track-%04d%02d%02d.gpx", t.year, t.month, t.day);
  char pt[200];
  size_t pn = wh::gpxPoint(lat, lon, altM, altValid, utc, pt, sizeof pt);
  if (!pn) return;
  const char* trailer = wh::gpxTrailer();
  const size_t tl = wh::gpxTrailerLen();

  for (int suffix = 0; suffix < 10; suffix++) {
    char p[44];
    if (suffix == 0) snprintf(p, sizeof p, "%s", path);
    else snprintf(p, sizeof p, "%.*s-%d.gpx", (int)(strlen(path) - 4), path, suffix);
    if (!SD.exists(p)) {
      File fh = SD.open(p, FILE_WRITE);
      if (!fh) { fail(); return; }
      char hdr[400];
      char name[32];
      snprintf(name, sizeof name, "WHISPER %04d-%02d-%02d", t.year, t.month, t.day);
      size_t hn = wh::gpxHeader(name, hdr, sizeof hdr);
      size_t w = fh.write((const uint8_t*)hdr, hn) + fh.write((const uint8_t*)pt, pn) +
                 fh.write((const uint8_t*)trailer, tl);
      fh.close();
      if (w != hn + pn + tl) { fail(); return; }
      logBytes_ += w;
      return;
    }
    File fh = SD.open(p, "r+");
    if (!fh) { fail(); return; }
    size_t sz = fh.size();
    bool good = false;
    if (sz >= tl && fh.seek(sz - tl)) {
      char tail[64];
      size_t got = fh.read((uint8_t*)tail, tl < sizeof tail ? tl : sizeof tail);
      good = got == tl && memcmp(tail, trailer, tl) == 0;
    }
    if (!good) { fh.close(); continue; }  // not ours / damaged: never corrupt it further, use the next name
    fh.seek(sz - tl);
    size_t w = fh.write((const uint8_t*)pt, pn) + fh.write((const uint8_t*)trailer, tl);
    fh.close();
    if (w != pn + tl) { fail(); return; }
    logBytes_ += pn;
    return;
  }
}
