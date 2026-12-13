#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wh {

struct LoraParams {
  float bwKhz = 125.0f;
  uint8_t sf = 10;
  uint8_t cr = 5;          // 5..8 => 4/5..4/8
  uint16_t preamble = 16;
  bool explicitHeader = true;
  bool crc = true;
};

// Semtech time-on-air formula (AN1200.13 / SX1262 datasheet 6.1.4), SF7..SF12. Milliseconds.
double timeOnAirMs(const LoraParams& p, size_t payloadLen);
// Low data-rate optimisation required when symbol time >= 16.38 ms.
bool lowDataRateOptimize(const LoraParams& p);

// Rolling-window airtime budget (e.g. 10 % per hour for EU 869.4-869.65 MHz).
class AirtimeBudget {
 public:
  static constexpr int SLOTS = 60;  // 1-minute buckets
  void configure(uint32_t windowMs, float maxFraction) { windowMs_ = windowMs; maxFraction_ = maxFraction; }
  // May we transmit 'ms' now while staying under 'fraction' of the limit (0..1 of maxFraction)?
  bool allow(uint32_t ms, uint32_t nowMs, float fractionOfLimit = 1.0f);
  void record(uint32_t ms, uint32_t nowMs);
  uint32_t usedMs(uint32_t nowMs);
  float usedPercentOfLimit(uint32_t nowMs);  // 0..100+
  uint32_t limitMs() const { return (uint32_t)(windowMs_ * maxFraction_); }

 private:
  void roll(uint32_t nowMs);
  uint32_t windowMs_ = 3600000;
  float maxFraction_ = 0.10f;
  uint32_t slots_[SLOTS] = {0};
  uint32_t slotStart_ = 0;  // ms timestamp of current slot start
  int cur_ = 0;
  bool started_ = false;
};

}  // namespace wh
