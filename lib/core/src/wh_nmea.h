#pragma once
// Minimal, allocation-free NMEA-0183 parser for the ATGM336H / AT6668 receivers.
// Accepts any talker id (GP, GN, GL, GA, BD, GB, GQ). Validates the checksum of every sentence.
#include <stddef.h>
#include <stdint.h>

namespace wh {

struct GpsData {
  // position (valid only when fix == true)
  bool fix = false;
  double lat = 0, lon = 0;
  float altM = 0;
  bool altValid = false;
  float speedKmh = 0;
  float courseDeg = 0;
  bool courseValid = false;
  uint8_t fixQuality = 0;  // GGA: 0 none, 1 GPS, 2 DGPS, 6 dead reckoning
  uint8_t satsUsed = 0;    // GGA
  uint8_t satsInView = 0;  // sum of GSV across constellations
  float hdop = 99.9f;
  // UTC from RMC (valid even without fix once the receiver has time)
  bool timeValid = false, dateValid = false;
  uint16_t year = 0;
  uint8_t month = 0, day = 0, hour = 0, minute = 0, second = 0;
  // stats
  uint32_t sentencesOk = 0, checksumErrors = 0;
};

class NmeaParser {
 public:
  // Feed one byte. Returns true when a complete, checksum-valid sentence was applied to data().
  bool feed(char c);
  const GpsData& data() const { return d_; }
  GpsData& data() { return d_; }
  // True once at least one valid sentence has been seen (receiver alive).
  bool alive() const { return d_.sentencesOk > 0; }
  // Which sentence types updated during the last successful feed().
  bool lastWasRmc() const { return lastRmc_; }
  bool lastWasGga() const { return lastGga_; }

 private:
  bool process();
  bool parseRmc(char** f, int n);
  bool parseGga(char** f, int n);
  bool parseGsv(char** f, int n, const char* talker);
  char buf_[100];
  size_t len_ = 0;
  bool inSentence_ = false;
  bool lastRmc_ = false, lastGga_ = false;
  uint8_t gsvCount_[8] = {0};  // per-talker sats in view
  GpsData d_;
};

// Helpers exposed for unit tests.
bool nmeaChecksumOk(const char* sentence);              // "$....*hh"
bool nmeaParseCoord(const char* v, const char* hemi, double& out);  // "4807.038","N" -> 48.117300

}  // namespace wh
