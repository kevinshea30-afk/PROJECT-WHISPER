#include "wh_radioplan.h"

#include <stdio.h>

namespace wh {

float usChannelMhz(uint8_t ch) {
  if (ch >= US_CHANNELS) ch = US_DEFAULT_CHANNEL;
  return 903.0f + 3.0f * ch;
}

const char* regionName(Region r) {
  switch (r) {
    case Region::US915: return "US915";
    case Region::US915N: return "US915-N";
    case Region::EU868: return "EU868";
    default: return "?";
  }
}

const char* presetName(Preset p) {
  switch (p) {
    case Preset::LongRange: return "LONG";
    case Preset::Balanced: return "BALANCED";
    case Preset::Fast: return "FAST";
    default: return "?";
  }
}

RadioPlan makePlan(Region r, Preset p, uint8_t channel) {
  RadioPlan plan{};
  plan.syncWord = 0x12;
  plan.lora.cr = 5;
  plan.lora.preamble = 16;
  plan.lora.explicitHeader = true;
  plan.lora.crc = true;
  plan.regionName = regionName(r);
  plan.presetName = presetName(p);
  static const uint8_t SF_WIDE[3] = {12, 11, 9};    // 500 kHz presets
  static const uint8_t SF_NARROW[3] = {11, 10, 8};  // 125 kHz presets
  int pi = (int)p;
  if (pi < 0 || pi > 2) pi = 1;
  switch (r) {
    case Region::US915N:
      plan.freqMhz = usChannelMhz(channel);
      plan.lora.bwKhz = 125.0f;
      plan.lora.sf = SF_NARROW[pi];
      plan.maxPowerDbm = 14;
      plan.dutyLimit = 0.10f;
      break;
    case Region::EU868:
      plan.freqMhz = 869.525f;
      plan.lora.bwKhz = 125.0f;
      plan.lora.sf = SF_NARROW[pi];
      plan.maxPowerDbm = 22;  // < 27 dBm ERP limit even with a 3 dBi antenna
      plan.dutyLimit = 0.10f;
      break;
    case Region::US915:
    default:
      plan.regionName = regionName(Region::US915);
      plan.freqMhz = usChannelMhz(channel);
      plan.lora.bwKhz = 500.0f;
      plan.lora.sf = SF_WIDE[pi];
      plan.maxPowerDbm = 22;
      plan.dutyLimit = 0.10f;  // courtesy/battery limit; not a US legal requirement
      break;
  }
  return plan;
}

void planCode(const RadioPlan& plan, char* out, size_t cap) {
  char reg = plan.regionName[0] == 'E' ? 'E' : (plan.lora.bwKhz < 400 ? 'N' : 'U');
  snprintf(out, cap, "%c%c-SF%u-%.1f", reg, plan.presetName[0], (unsigned)plan.lora.sf, (double)plan.freqMhz);
}

int8_t clampPower(const RadioPlan& plan, int req) {
  if (req < -9) req = -9;  // SX1262 minimum
  if (req > plan.maxPowerDbm) req = plan.maxPowerDbm;
  if (req > 22) req = 22;
  return (int8_t)req;
}

}  // namespace wh
