#pragma once
// Region / preset / channel plan.
//
// US915 (default): 902-928 MHz ISM under FCC Part 15.247 as a digital transmission system (DTS):
//   500 kHz LoRa bandwidth (6 dB BW >= 500 kHz), single channel, power <= 30 dBm conducted / PSD <= 8 dBm/3 kHz.
//   SX1262 max is 22 dBm, so the PSD limit is met with margin. Channels 903.0..924.0 MHz, 3 MHz apart (default 915.0).
// US915-N (narrow): 125 kHz bandwidth for extra range. Single-channel narrowband operation is NOT clearly covered by
//   15.247 (which expects frequency hopping below 500 kHz); provided for experiments, power capped at 14 dBm.
// EU868: 869.525 MHz (869.40-869.65 MHz, ETSI EN 300 220 band "P"), 125 kHz, 10 % duty cycle, 500 mW ERP max.
#include <stddef.h>
#include <stdint.h>

#include "wh_airtime.h"

namespace wh {

enum class Region : uint8_t { US915 = 0, US915N = 1, EU868 = 2, COUNT };
enum class Preset : uint8_t { LongRange = 0, Balanced = 1, Fast = 2, COUNT };

constexpr int US_CHANNELS = 8;
constexpr int US_DEFAULT_CHANNEL = 4;  // 915.0 MHz

struct RadioPlan {
  float freqMhz;
  LoraParams lora;
  int8_t maxPowerDbm;      // regulatory/firmware cap for this region
  float dutyLimit;         // fraction of airtime per hour enforced by firmware
  uint8_t syncWord;        // 0x12 = private LoRa network
  const char* regionName;  // "US915"
  const char* presetName;  // "BALANCED"
};

RadioPlan makePlan(Region r, Preset p, uint8_t channel);
float usChannelMhz(uint8_t ch);  // 0..7
const char* regionName(Region r);
const char* presetName(Preset p);
// Short code both units can compare on screen, e.g. "US-B-915.0".
void planCode(const RadioPlan& plan, char* out, size_t cap);
// Clamp requested TX power to the plan + hardware limits.
int8_t clampPower(const RadioPlan& plan, int requested);

}  // namespace wh
