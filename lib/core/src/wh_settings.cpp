#include "wh_settings.h"

#include <string.h>

#include "wh_geo.h"
#include "wh_radioplan.h"

namespace wh {

void defaultSettings(Settings& s) {
  memset(&s, 0, sizeof s);
  strcpy(s.nick, "WHISPER");
  s.region = (uint8_t)Region::US915;
  s.preset = (uint8_t)Preset::Balanced;
  s.channel = US_DEFAULT_CHANNEL;
  s.txPowerDbm = 20;
  s.beaconSec = 60;
  s.smartBeacon = 1;
  s.units = (uint8_t)Units::Imperial;
  s.tzQuarterHours = -20;  // UTC-5 (US Eastern)
  s.usDst = 1;
  s.theme = (uint8_t)Theme::Green;
  s.scanlines = 1;
  s.brightness = 7;
  s.dimSec = 30;
  s.offMin = 5;
  s.sound = 1;
  s.volume = 6;
  s.keyClick = 1;
  s.sdLog = 1;
  s.capOverride = (uint8_t)CapOverride::Auto;
  s.peerLock = 0;
  s.peerId = 0;
}

template <typename T>
static bool clampField(T& v, T lo, T hi, T def) {
  if (v < lo || v > hi) { v = def; return true; }
  return false;
}

static bool boolField(uint8_t& v) {
  if (v > 1) { v = 1; return true; }
  return false;
}

bool sanitizeSettings(Settings& s) {
  bool ch = false;
  s.nick[MAX_NICK] = 0;
  char tmp[MAX_NICK + 1];
  sanitizeText(s.nick, MAX_NICK, tmp, sizeof tmp);
  if (strcmp(tmp, s.nick) != 0) { strcpy(s.nick, tmp); ch = true; }
  if (!s.nick[0]) { strcpy(s.nick, "WHISPER"); ch = true; }
  s.peerNick[MAX_NICK] = 0;
  sanitizeText(s.peerNick, MAX_NICK, tmp, sizeof tmp);
  if (strcmp(tmp, s.peerNick) != 0) { strcpy(s.peerNick, tmp); ch = true; }
  ch |= clampField<uint8_t>(s.region, 0, (uint8_t)Region::COUNT - 1, 0);
  ch |= clampField<uint8_t>(s.preset, 0, (uint8_t)Preset::COUNT - 1, 1);
  ch |= clampField<uint8_t>(s.channel, 0, US_CHANNELS - 1, US_DEFAULT_CHANNEL);
  ch |= clampField<int8_t>(s.txPowerDbm, -9, 22, 20);
  bool okBeacon = false;
  for (size_t i = 0; i < BEACON_CHOICES_N; i++) okBeacon |= s.beaconSec == BEACON_CHOICES[i];
  if (!okBeacon) { s.beaconSec = 60; ch = true; }
  ch |= boolField(s.smartBeacon);
  ch |= clampField<uint8_t>(s.units, 0, 1, 0);
  ch |= clampField<int8_t>(s.tzQuarterHours, -48, 56, -20);
  ch |= boolField(s.usDst);
  ch |= clampField<uint8_t>(s.theme, 0, (uint8_t)Theme::COUNT - 1, 0);
  ch |= boolField(s.scanlines);
  ch |= clampField<uint8_t>(s.brightness, 1, 10, 7);
  ch |= clampField<uint8_t>(s.dimSec, 0, 240, 30);
  ch |= clampField<uint8_t>(s.offMin, 0, 60, 5);
  ch |= boolField(s.sound);
  ch |= clampField<uint8_t>(s.volume, 1, 10, 6);
  ch |= boolField(s.keyClick);
  ch |= boolField(s.sdLog);
  ch |= clampField<uint8_t>(s.capOverride, 0, (uint8_t)CapOverride::COUNT - 1, 0);
  ch |= boolField(s.peerLock);
  if (s.peerId == 0 && s.peerLock) { s.peerLock = 0; ch = true; }
  return ch;
}

uint16_t crc16Ccitt(const uint8_t* d, size_t n) {
  uint16_t crc = 0xFFFF;
  for (size_t i = 0; i < n; i++) {
    crc ^= (uint16_t)d[i] << 8;
    for (int b = 0; b < 8; b++) crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
  }
  return crc;
}

// Layout v1: ver, len, fields..., crc16(LE) over [0..len)
size_t serializeSettings(const Settings& s, uint8_t* out, size_t cap) {
  if (cap < SETTINGS_BLOB_MAX) return 0;
  size_t o = 2;
  memcpy(out + o, s.nick, MAX_NICK + 1); o += MAX_NICK + 1;
  out[o++] = s.region; out[o++] = s.preset; out[o++] = s.channel; out[o++] = (uint8_t)s.txPowerDbm;
  out[o++] = (uint8_t)s.beaconSec; out[o++] = (uint8_t)(s.beaconSec >> 8);
  out[o++] = s.smartBeacon; out[o++] = s.units; out[o++] = (uint8_t)s.tzQuarterHours; out[o++] = s.usDst;
  out[o++] = s.theme; out[o++] = s.scanlines; out[o++] = s.brightness; out[o++] = s.dimSec; out[o++] = s.offMin;
  out[o++] = s.sound; out[o++] = s.volume; out[o++] = s.keyClick; out[o++] = s.sdLog; out[o++] = s.capOverride;
  out[o++] = s.peerLock;
  for (int i = 0; i < 4; i++) out[o++] = (uint8_t)(s.peerId >> (8 * i));
  memcpy(out + o, s.peerNick, MAX_NICK + 1); o += MAX_NICK + 1;
  out[0] = SETTINGS_VERSION;
  out[1] = (uint8_t)o;
  uint16_t crc = crc16Ccitt(out, o);
  out[o++] = (uint8_t)crc;
  out[o++] = (uint8_t)(crc >> 8);
  return o;
}

bool deserializeSettings(const uint8_t* in, size_t len, Settings& s) {
  Settings t;
  defaultSettings(t);
  if (!in || len < 4 || in[0] != SETTINGS_VERSION) return false;
  size_t body = in[1];
  if (body + 2 != len || body < 2) return false;
  uint16_t crc = (uint16_t)(in[body] | (in[body + 1] << 8));
  if (crc != crc16Ccitt(in, body)) return false;
  size_t o = 2;
  const size_t need = 2 + (MAX_NICK + 1) * 2 + 21 + 4;
  if (body != need) return false;
  memcpy(t.nick, in + o, MAX_NICK + 1); o += MAX_NICK + 1;
  t.region = in[o++]; t.preset = in[o++]; t.channel = in[o++]; t.txPowerDbm = (int8_t)in[o++];
  t.beaconSec = (uint16_t)(in[o] | (in[o + 1] << 8)); o += 2;
  t.smartBeacon = in[o++]; t.units = in[o++]; t.tzQuarterHours = (int8_t)in[o++]; t.usDst = in[o++];
  t.theme = in[o++]; t.scanlines = in[o++]; t.brightness = in[o++]; t.dimSec = in[o++]; t.offMin = in[o++];
  t.sound = in[o++]; t.volume = in[o++]; t.keyClick = in[o++]; t.sdLog = in[o++]; t.capOverride = in[o++];
  t.peerLock = in[o++];
  t.peerId = 0;
  for (int i = 0; i < 4; i++) t.peerId |= (uint32_t)in[o++] << (8 * i);
  memcpy(t.peerNick, in + o, MAX_NICK + 1);
  sanitizeSettings(t);
  s = t;
  return true;
}

}  // namespace wh
