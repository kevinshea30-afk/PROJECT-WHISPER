#pragma once
// microSD logging: /whisper/chat.csv, /whisper/pos.csv and /whisper/track-YYYYMMDD.gpx.
// Every write opens, appends and closes the file so a pulled card or power loss costs at most one line.
// Without a card (or after a write error) everything here is a cheap no-op.
#include <stddef.h>
#include <stdint.h>

class SdLog {
 public:
  bool mount();            // (re)mount; true if a card is usable
  bool ok() const { return ok_; }
  uint32_t freeMB() const { return freeMB_; }
  uint32_t totalMB() const { return totalMB_; }
  uint32_t logKB() const { return (uint32_t)(logBytes_ / 1024); }
  bool justFailed() { bool f = failedFlag_; failedFlag_ = false; return f; }

  void chat(int64_t utc, bool utcValid, uint32_t uptimeS, const char* dir, const char* nick, const char* status,
            int rssi, float snr, const char* text);
  void pos(int64_t utc, bool utcValid, uint32_t uptimeS, const char* who, double lat, double lon, float altM,
           float speedKmh, float courseDeg, int sats, double distM, double brgDeg, int rssi, float snr);
  void track(int64_t utc, double lat, double lon, float altM, bool altValid);

 private:
  bool append(const char* path, const char* header, const char* line, size_t len);
  void fail();
  bool ok_ = false;
  bool failedFlag_ = false;
  uint32_t freeMB_ = 0, totalMB_ = 0;
  uint64_t logBytes_ = 0;
  char gpxPath_[40] = {0};
};
