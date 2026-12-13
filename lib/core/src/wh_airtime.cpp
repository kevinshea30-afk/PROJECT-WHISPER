#include "wh_airtime.h"

#include <math.h>

namespace wh {

bool lowDataRateOptimize(const LoraParams& p) {
  double tsym = (double)(1u << p.sf) / p.bwKhz;  // ms
  return tsym >= 16.0;
}

double timeOnAirMs(const LoraParams& p, size_t pl) {
  double tsym = (double)(1u << p.sf) / p.bwKhz;
  double tpre = (p.preamble + 4.25) * tsym;
  int de = lowDataRateOptimize(p) ? 1 : 0;
  int ih = p.explicitHeader ? 0 : 1;
  int crc = p.crc ? 1 : 0;
  double num = 8.0 * pl - 4.0 * p.sf + 28 + 16 * crc - 20 * ih;
  double den = 4.0 * (p.sf - 2 * de);
  double n = ceil(num / den) * (p.cr);  // (CR+4) where cr is already 5..8
  if (n < 0) n = 0;
  double symbols = 8 + n;
  return tpre + symbols * tsym;
}

void AirtimeBudget::roll(uint32_t now) {
  uint32_t slotMs = windowMs_ / SLOTS;
  if (!started_) {
    started_ = true;
    slotStart_ = now;
    return;
  }
  while ((uint32_t)(now - slotStart_) >= slotMs) {
    slotStart_ += slotMs;
    cur_ = (cur_ + 1) % SLOTS;
    slots_[cur_] = 0;
    // fast-forward after long idle
    if ((uint32_t)(now - slotStart_) >= windowMs_) {
      for (auto& s : slots_) s = 0;
      slotStart_ = now;
    }
  }
}

uint32_t AirtimeBudget::usedMs(uint32_t now) {
  roll(now);
  uint32_t sum = 0;
  for (auto s : slots_) sum += s;
  return sum;
}

bool AirtimeBudget::allow(uint32_t ms, uint32_t now, float fractionOfLimit) {
  return usedMs(now) + ms <= (uint32_t)(limitMs() * fractionOfLimit);
}

void AirtimeBudget::record(uint32_t ms, uint32_t now) {
  roll(now);
  slots_[cur_] += ms;
}

float AirtimeBudget::usedPercentOfLimit(uint32_t now) {
  uint32_t lim = limitMs();
  return lim ? 100.0f * (float)usedMs(now) / (float)lim : 0.0f;
}

}  // namespace wh
