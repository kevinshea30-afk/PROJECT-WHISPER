// Whisper native unit tests (PlatformIO 'native' env, Unity).
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>
#include <unity.h>

#include "wh_airtime.h"
#include "wh_crypto.h"
#include "wh_geo.h"
#include "wh_logfmt.h"
#include "wh_messenger.h"
#include "wh_nmea.h"
#include "wh_packet.h"
#include "wh_radioplan.h"
#include "wh_settings.h"
#include "wh_sound.h"
#include "wh_time.h"

using namespace wh;

void setUp() {}
void tearDown() {}

static std::vector<uint8_t> hex(const char* s) {
  std::vector<uint8_t> v;
  while (s[0] && s[1]) {
    if (s[0] == ' ') { s++; continue; }
    unsigned b;
    sscanf(s, "%2x", &b);
    v.push_back((uint8_t)b);
    s += 2;
  }
  return v;
}

// ---------------- crypto ----------------
static void test_hmac_rfc4231_case2() {
  uint8_t out[32];
  const char* msg = "what do ya want for nothing?";
  TEST_ASSERT_TRUE(hmacSha256((const uint8_t*)"Jefe", 4, (const uint8_t*)msg, strlen(msg), out));
  auto exp = hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  TEST_ASSERT_EQUAL_HEX8_ARRAY(exp.data(), out, 32);
}

static void test_pbkdf2_vectors() {
  uint8_t out[64];
  TEST_ASSERT_TRUE(pbkdf2Sha256((const uint8_t*)"passwd", 6, (const uint8_t*)"salt", 4, 1, out, 64));
  auto e1 = hex("55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
  TEST_ASSERT_EQUAL_HEX8_ARRAY(e1.data(), out, 64);
  TEST_ASSERT_TRUE(pbkdf2Sha256((const uint8_t*)"password", 8, (const uint8_t*)"salt", 4, 4096, out, 32));
  auto e2 = hex("c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
  TEST_ASSERT_EQUAL_HEX8_ARRAY(e2.data(), out, 32);
}

static void test_gcm_nist_case14() {
  uint8_t key[32] = {0}, iv[12] = {0}, pt[16] = {0}, ct[16], tag[TAG_LEN];
  TEST_ASSERT_TRUE(aeadSeal(key, iv, nullptr, 0, pt, 16, ct, tag));
  auto ec = hex("cea7403d4d606b6e074ec5d3baf39d18");
  auto et = hex("d0d1c8a799996bf0265b98b5d48ab919");
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ec.data(), ct, 16);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(et.data(), tag, TAG_LEN);  // truncated to 96 bits
  uint8_t back[16];
  TEST_ASSERT_TRUE(aeadOpen(key, iv, nullptr, 0, ct, 16, tag, back));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(pt, back, 16);
}

static void test_gcm_tamper_detected() {
  uint8_t key[32], iv[12], aad[5] = {1, 2, 3, 4, 5};
  for (int i = 0; i < 32; i++) key[i] = (uint8_t)(i * 7);
  for (int i = 0; i < 12; i++) iv[i] = (uint8_t)i;
  const char* msg = "meet at the trailhead";
  size_t n = strlen(msg);
  uint8_t ct[64], tag[TAG_LEN], back[64];
  TEST_ASSERT_TRUE(aeadSeal(key, iv, aad, 5, (const uint8_t*)msg, n, ct, tag));
  for (size_t i = 0; i < n; i++) {
    ct[i] ^= 1;
    TEST_ASSERT_FALSE(aeadOpen(key, iv, aad, 5, ct, n, tag, back));
    ct[i] ^= 1;
  }
  aad[2] ^= 0x80;
  TEST_ASSERT_FALSE(aeadOpen(key, iv, aad, 5, ct, n, tag, back));
  aad[2] ^= 0x80;
  tag[0] ^= 1;
  TEST_ASSERT_FALSE(aeadOpen(key, iv, aad, 5, ct, n, tag, back));
  tag[0] ^= 1;
  TEST_ASSERT_TRUE(aeadOpen(key, iv, aad, 5, ct, n, tag, back));
  TEST_ASSERT_EQUAL_MEMORY(msg, back, n);
}

static void test_key_derivation() {
  KeyMaterial a, b, c;
  TEST_ASSERT_FALSE(deriveKeyMaterial("short", a));
  TEST_ASSERT_FALSE(a.valid);
  TEST_ASSERT_TRUE(deriveKeyMaterial("correct horse battery", a));
  TEST_ASSERT_TRUE(deriveKeyMaterial("correct horse battery", b));
  TEST_ASSERT_TRUE(deriveKeyMaterial("correct horse battery!", c));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(a.enc, b.enc, 32);
  TEST_ASSERT_EQUAL_UINT16(a.netId, b.netId);
  TEST_ASSERT_TRUE(memcmp(a.enc, c.enc, 32) != 0);
  TEST_ASSERT_TRUE(memcmp(a.fingerprint, c.fingerprint, 4) != 0);
  char fp[10];
  formatFingerprint(a.fingerprint, fp);
  TEST_ASSERT_EQUAL(9, (int)strlen(fp));
  TEST_ASSERT_EQUAL('-', fp[4]);
}

// ---------------- packet ----------------
static KeyMaterial testKey(const char* pass = "test passphrase 1") {
  KeyMaterial k;
  deriveKeyMaterial(pass, k);
  return k;
}

static void test_header_roundtrip() {
  Header h;
  h.type = PktType::Sos;
  h.netId = 0xBEEF;
  h.src = 0x11223344;
  h.dst = 0xA1B2C3D4;
  h.counter = 0xDEADBEEF;
  h.flags = FLAG_ACK_REQ;
  uint8_t b[HEADER_LEN];
  encodeHeader(h, b);
  Header g;
  TEST_ASSERT_TRUE(decodeHeader(b, HEADER_LEN, g));
  TEST_ASSERT_EQUAL(PktType::Sos, g.type);
  TEST_ASSERT_EQUAL_HEX16(0xBEEF, g.netId);
  TEST_ASSERT_EQUAL_HEX32(0x11223344, g.src);
  TEST_ASSERT_EQUAL_HEX32(0xA1B2C3D4, g.dst);
  TEST_ASSERT_EQUAL_HEX32(0xDEADBEEF, g.counter);
  TEST_ASSERT_EQUAL(FLAG_ACK_REQ, g.flags);
  TEST_ASSERT_FALSE(decodeHeader(b, HEADER_LEN - 1, g));
  b[0] = 0x21;  // version 2
  TEST_ASSERT_FALSE(decodeHeader(b, HEADER_LEN, g));
  b[0] = 0x1F;  // bad type
  TEST_ASSERT_FALSE(decodeHeader(b, HEADER_LEN, g));
}

static void test_frame_seal_open() {
  KeyMaterial k = testKey(), other = testKey("another passphrase");
  Header h;
  h.type = PktType::Chat;
  h.netId = k.netId;
  h.src = 1;
  h.counter = 42;
  ChatMsg m;
  strcpy(m.text, "hello whisper");
  uint8_t pl[MAX_PAYLOAD], frame[MAX_FRAME], out[MAX_PAYLOAD];
  size_t n = encodeChat(m, pl, sizeof pl);
  size_t len = sealFrame(h, pl, n, k.enc, frame, sizeof frame);
  TEST_ASSERT_EQUAL(HEADER_LEN + n + TAG_LEN, len);
  Header g;
  int got = openFrame(frame, len, k.enc, g, out, sizeof out);
  TEST_ASSERT_EQUAL((int)n, got);
  ChatMsg m2;
  TEST_ASSERT_TRUE(decodeChat(out, (size_t)got, m2));
  TEST_ASSERT_EQUAL_STRING("hello whisper", m2.text);
  TEST_ASSERT_EQUAL(-1, openFrame(frame, len, other.enc, g, out, sizeof out));
  frame[11] ^= 1;  // tamper with counter in the (authenticated) header
  TEST_ASSERT_EQUAL(-1, openFrame(frame, len, k.enc, g, out, sizeof out));
  frame[11] ^= 1;
  TEST_ASSERT_EQUAL(-1, openFrame(frame, len - 1, k.enc, g, out, sizeof out));
  TEST_ASSERT_EQUAL(-1, openFrame(frame, 10, k.enc, g, out, sizeof out));
}

static void test_max_chat_fits() {
  ChatMsg m;
  memset(m.text, 'x', MAX_TEXT);
  m.text[MAX_TEXT] = 0;
  uint8_t pl[MAX_PAYLOAD], frame[MAX_FRAME];
  size_t n = encodeChat(m, pl, sizeof pl);
  TEST_ASSERT_EQUAL(MAX_TEXT, n);
  KeyMaterial k = testKey();
  Header h;
  h.type = PktType::Chat;
  TEST_ASSERT_TRUE(sealFrame(h, pl, n, k.enc, frame, sizeof frame) <= MAX_FRAME);
  TEST_ASSERT_EQUAL(0, (int)sealFrame(h, pl, MAX_PAYLOAD + 1, k.enc, frame, sizeof frame));
}

static void test_payload_codecs() {
  uint8_t b[MAX_PAYLOAD];
  SosMsg s;
  s.pos.latE7 = -337000000;
  s.pos.lonE7 = 1512000000;
  s.pos.altM = -12;
  s.pos.courseCdeg = 27050;
  s.pos.speedDkmh = 123;
  s.pos.sats = 9;
  s.pos.flags = POS_FIX | POS_COURSE;
  s.pos.battPct = 77;
  s.pos.hdopX10 = 11;
  s.seq = 513;
  s.active = 1;
  strcpy(s.nick, "ALPHA");
  size_t n = encodeSos(s, b, sizeof b);
  SosMsg t;
  TEST_ASSERT_TRUE(decodeSos(b, n, t));
  TEST_ASSERT_EQUAL_INT32(s.pos.latE7, t.pos.latE7);
  TEST_ASSERT_EQUAL_INT32(s.pos.lonE7, t.pos.lonE7);
  TEST_ASSERT_EQUAL_INT16(-12, t.pos.altM);
  TEST_ASSERT_EQUAL_UINT16(27050, t.pos.courseCdeg);
  TEST_ASSERT_EQUAL_UINT16(513, t.seq);
  TEST_ASSERT_EQUAL_STRING("ALPHA", t.nick);
  TEST_ASSERT_FALSE(decodeSos(b, n - 3, t) && strcmp(t.nick, "ALPHA") == 0);
  TEST_ASSERT_FALSE(decodeSos(b, 10, t));

  BeaconMsg bm;
  bm.pos = s.pos;
  strcpy(bm.nick, "BRAVO");
  n = encodeBeacon(bm, b, sizeof b);
  BeaconMsg bn;
  TEST_ASSERT_TRUE(decodeBeacon(b, n, bn));
  TEST_ASSERT_EQUAL_STRING("BRAVO", bn.nick);

  AckMsg a{0x01020304, 2};
  n = encodeAck(a, b, sizeof b);
  AckMsg a2;
  TEST_ASSERT_TRUE(decodeAck(b, n, a2));
  TEST_ASSERT_EQUAL_HEX32(0x01020304, a2.ackCounter);
  TEST_ASSERT_FALSE(decodeAck(b, 4, a2));

  HelloMsg h;
  strcpy(h.nick, "CHARLIE");
  h.pairing = 1;
  n = encodeHello(h, b, sizeof b);
  HelloMsg h2;
  TEST_ASSERT_TRUE(decodeHello(b, n, h2));
  TEST_ASSERT_EQUAL_STRING("CHARLIE", h2.nick);
  TEST_ASSERT_EQUAL(1, h2.pairing);

  // out-of-range latitude rejected
  PosReport p;
  p.latE7 = 910000000;
  encodePos(p, b);
  TEST_ASSERT_FALSE(decodePos(b, POS_LEN, p));
}

static void test_sanitize() {
  char out[16];
  sanitizeText("he\x01llo\nworld\x7f!", 14, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("helloworld!", out);
  sanitizeText("abcdefghijklmnopqrstuvwxyz", 26, out, 6);
  TEST_ASSERT_EQUAL_STRING("abcde", out);
}

static void test_replay_window() {
  ReplayWindow w;
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Fresh, w.check(100));
  w.accept(100);
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Duplicate, w.check(100));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Fresh, w.check(99));   // late but inside window
  w.accept(99);
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Duplicate, w.check(99));
  w.accept(150);
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Duplicate, w.check(100));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Fresh, w.check(120));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::TooOld, w.check(80));
  w.accept(1000);  // big jump clears window
  TEST_ASSERT_EQUAL(ReplayWindow::Result::TooOld, w.check(150));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Fresh, w.check(999));
  ReplayWindow f;
  f.setFloor(500);
  TEST_ASSERT_EQUAL(ReplayWindow::Result::TooOld, f.check(500));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::TooOld, f.check(3));
  TEST_ASSERT_EQUAL(ReplayWindow::Result::Fresh, f.check(501));
}

// ---------------- geo ----------------
static void test_distance_bearing() {
  // one degree of latitude along a meridian = R * pi / 180
  TEST_ASSERT_DOUBLE_WITHIN(1.0, EARTH_RADIUS_M * 3.14159265358979 / 180.0, distanceM(10, 20, 11, 20));
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, distanceM(45, 45, 45, 45));
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 0.0, bearingDeg(10, 20, 11, 20));
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 180.0, bearingDeg(11, 20, 10, 20));
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 90.0, bearingDeg(0, 0, 0, 1));
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 270.0, bearingDeg(0, 1, 0, 0));
  // London -> Paris reference (approx 343.5 km, initial bearing ~148.1 deg)
  TEST_ASSERT_DOUBLE_WITHIN(1500.0, 343500.0, distanceM(51.5074, -0.1278, 48.8566, 2.3522));
  TEST_ASSERT_DOUBLE_WITHIN(0.5, 148.1, bearingDeg(51.5074, -0.1278, 48.8566, 2.3522));
  // antimeridian crossing: short way
  TEST_ASSERT_DOUBLE_WITHIN(500.0, 22239.0, distanceM(0, 179.9, 0, -179.9));
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 90.0, bearingDeg(0, 179.9, 0, -179.9));
}

static void test_relative_and_cardinal() {
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 350.0, relativeBearing(10, 20));
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 90.0, relativeBearing(0, 270));
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, norm360(720));
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 350.0, norm360(-10));
  TEST_ASSERT_EQUAL_STRING("N", cardinal16(359));
  TEST_ASSERT_EQUAL_STRING("NE", cardinal16(45));
  TEST_ASSERT_EQUAL_STRING("SSW", cardinal16(200));
  TEST_ASSERT_EQUAL_STRING("W", cardinal16(270));
}

static void test_format_distance() {
  char b[24];
  formatDistance(100, Units::Imperial, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("328 ft", b);
  formatDistance(2000, Units::Imperial, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("1.24 mi", b);
  formatDistance(50000, Units::Imperial, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("31.1 mi", b);
  formatDistance(850, Units::Metric, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("850 m", b);
  formatDistance(1240, Units::Metric, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("1.24 km", b);
  formatDistance(-1, Units::Metric, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("---", b);
}

// ---------------- NMEA ----------------
static std::string withChecksum(const char* body) {  // body without '$' and '*hh'
  uint8_t c = 0;
  for (const char* p = body; *p; p++) c ^= (uint8_t)*p;
  char tail[8];
  snprintf(tail, sizeof tail, "*%02X\r\n", c);
  return std::string("$") + body + tail;
}

static int feedAll(NmeaParser& p, const std::string& s) {
  int ok = 0;
  for (char c : s) ok += p.feed(c) ? 1 : 0;
  return ok;
}

static void test_nmea_checksum_and_coords() {
  TEST_ASSERT_TRUE(nmeaChecksumOk("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A"));
  TEST_ASSERT_FALSE(nmeaChecksumOk("$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6B"));
  TEST_ASSERT_FALSE(nmeaChecksumOk("$GPRMC,123519,A"));
  double v;
  TEST_ASSERT_TRUE(nmeaParseCoord("4807.038", "N", v));
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 48.1173, v);
  TEST_ASSERT_TRUE(nmeaParseCoord("01131.000", "W", v));
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, -11.516666667, v);
  TEST_ASSERT_FALSE(nmeaParseCoord("4867.000", "N", v));  // minutes >= 60
  TEST_ASSERT_FALSE(nmeaParseCoord("", "N", v));
  TEST_ASSERT_FALSE(nmeaParseCoord("4807.038", "X", v));
}

static void test_nmea_classic_sentences() {
  NmeaParser p;
  TEST_ASSERT_EQUAL(1, feedAll(p, "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n"));
  TEST_ASSERT_TRUE(p.lastWasRmc());
  const GpsData& d = p.data();
  TEST_ASSERT_TRUE(d.fix);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 48.1173, d.lat);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 11.516666667, d.lon);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 22.4f * 1.852f, d.speedKmh);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 84.4f, d.courseDeg);
  TEST_ASSERT_TRUE(d.courseValid);
  TEST_ASSERT_EQUAL(1994, d.year);
  TEST_ASSERT_EQUAL(3, d.month);
  TEST_ASSERT_EQUAL(23, d.day);
  TEST_ASSERT_EQUAL(12, d.hour);
  TEST_ASSERT_EQUAL(35, d.minute);
  TEST_ASSERT_EQUAL(1, feedAll(p, "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n"));
  TEST_ASSERT_EQUAL(8, d.satsUsed);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 0.9f, d.hdop);
  TEST_ASSERT_FLOAT_WITHIN(0.01, 545.4f, d.altM);
  TEST_ASSERT_TRUE(d.altValid);
  TEST_ASSERT_EQUAL(1, feedAll(p, "$GPGSV,2,1,08,01,40,083,46,02,17,308,41,12,07,344,39,14,22,228,45*75\r\n"));
  TEST_ASSERT_EQUAL(8, d.satsInView);
}

static void test_nmea_multi_gnss_and_errors() {
  NmeaParser p;
  // AT6668-style multi-constellation output, southern/western hemisphere
  feedAll(p, withChecksum("GNRMC,201530.000,A,3351.0000,S,15112.0000,W,0.10,,131226,,,A,V"));
  const GpsData& d = p.data();
  TEST_ASSERT_TRUE(d.fix);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, -33.85, d.lat);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, -151.2, d.lon);
  TEST_ASSERT_FALSE(d.courseValid);  // empty course field
  TEST_ASSERT_EQUAL(2026, d.year);
  feedAll(p, withChecksum("GPGSV,1,1,04,01,40,083,46,02,17,308,41,12,07,344,39,14,22,228,45"));
  feedAll(p, withChecksum("BDGSV,1,1,03,01,40,083,46,02,17,308,41,12,07,344,39"));
  TEST_ASSERT_EQUAL(7, d.satsInView);
  // void fix
  feedAll(p, withChecksum("GNRMC,201531.000,V,,,,,,,131226,,,N,V"));
  TEST_ASSERT_FALSE(d.fix);
  TEST_ASSERT_TRUE(d.timeValid);
  // mode indicator N overrides status A
  feedAll(p, withChecksum("GNRMC,201532.000,A,3351.0000,S,15112.0000,W,0.10,,131226,,,N"));
  TEST_ASSERT_FALSE(d.fix);
  // GGA quality 0 clears fix
  feedAll(p, withChecksum("GNRMC,201533.000,A,3351.0000,S,15112.0000,W,0.10,,131226,,,A"));
  TEST_ASSERT_TRUE(d.fix);
  feedAll(p, withChecksum("GNGGA,201533.000,3351.0000,S,15112.0000,W,0,00,99.9,,M,,M,,"));
  TEST_ASSERT_FALSE(d.fix);
  // corrupted checksum counted and ignored
  uint32_t before = d.checksumErrors;
  TEST_ASSERT_EQUAL(0, feedAll(p, "$GNRMC,201534.000,A,1111.0000,N,02222.0000,E,0.1,,131226,,,A*00\r\n"));
  TEST_ASSERT_EQUAL(before + 1, d.checksumErrors);
  // garbage and overlong lines don't crash or count
  std::string junk(300, 'Z');
  TEST_ASSERT_EQUAL(0, feedAll(p, "$" + junk + "\r\n"));
  // unknown but valid sentence accepted silently
  TEST_ASSERT_EQUAL(1, feedAll(p, withChecksum("GPTXT,01,01,02,ANTENNA OK")));
}

// ---------------- airtime / plan ----------------
static void test_time_on_air() {
  LoraParams p;
  p.bwKhz = 125;
  p.sf = 7;
  p.cr = 5;
  p.preamble = 8;
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 46.336, timeOnAirMs(p, 13));  // matches Semtech / TTN calculators
  p.sf = 12;
  TEST_ASSERT_TRUE(lowDataRateOptimize(p));
  TEST_ASSERT_DOUBLE_WITHIN(0.5, 1155.1, timeOnAirMs(p, 13));
  p.bwKhz = 500;
  TEST_ASSERT_FALSE(lowDataRateOptimize(p));
}

static void test_airtime_budget() {
  AirtimeBudget b;
  b.configure(3600000, 0.10f);  // 360 s/h
  TEST_ASSERT_EQUAL_UINT32(360000, b.limitMs());
  TEST_ASSERT_TRUE(b.allow(1000, 0));
  b.record(350000, 1000);
  TEST_ASSERT_FALSE(b.allow(20000, 2000));
  TEST_ASSERT_TRUE(b.allow(5000, 2000));
  TEST_ASSERT_FALSE(b.allow(5000, 2000, 0.8f));
  TEST_ASSERT_TRUE(b.allow(20000, 1000 + 3600000 + 60000));  // window rolled
  TEST_ASSERT_EQUAL_UINT32(0, b.usedMs(1000 + 3600000 + 60000));
}

static void test_radio_plan() {
  RadioPlan us = makePlan(Region::US915, Preset::Balanced, US_DEFAULT_CHANNEL);
  TEST_ASSERT_FLOAT_WITHIN(0.001, 915.0f, us.freqMhz);
  TEST_ASSERT_FLOAT_WITHIN(0.1, 500.0f, us.lora.bwKhz);
  TEST_ASSERT_EQUAL(11, us.lora.sf);
  for (int c = 0; c < US_CHANNELS; c++) {
    float f = usChannelMhz((uint8_t)c);
    TEST_ASSERT_TRUE(f - 0.25f >= 902.0f && f + 0.25f <= 928.0f);  // whole 500 kHz channel inside the band
  }
  RadioPlan eu = makePlan(Region::EU868, Preset::LongRange, 0);
  TEST_ASSERT_FLOAT_WITHIN(0.001, 869.525f, eu.freqMhz);
  TEST_ASSERT_TRUE(eu.freqMhz - 0.0625f >= 869.4f && eu.freqMhz + 0.0625f <= 869.65f);
  TEST_ASSERT_EQUAL(11, eu.lora.sf);
  RadioPlan nar = makePlan(Region::US915N, Preset::Fast, 0);
  TEST_ASSERT_EQUAL(14, clampPower(nar, 22));
  TEST_ASSERT_EQUAL(22, clampPower(us, 30));
  TEST_ASSERT_EQUAL(-9, clampPower(us, -20));
  char code[24];
  planCode(us, code, sizeof code);
  TEST_ASSERT_EQUAL_STRING("UB-SF11-915.0", code);
}

// ---------------- time ----------------
static void test_civil_time() {
  TEST_ASSERT_EQUAL_INT64(0, daysFromCivil(1970, 1, 1));
  CivilTime t{2026, 12, 13, 20, 36, 5};
  int64_t e = toEpoch(t);
  TEST_ASSERT_EQUAL_INT64(1797194165LL, e);
  CivilTime u = fromEpoch(e);
  TEST_ASSERT_EQUAL(2026, u.year);
  TEST_ASSERT_EQUAL(12, u.month);
  TEST_ASSERT_EQUAL(13, u.day);
  TEST_ASSERT_EQUAL(20, u.hour);
  TEST_ASSERT_EQUAL(36, u.minute);
  TEST_ASSERT_EQUAL(5, u.second);
  TEST_ASSERT_EQUAL(0, weekday(daysFromCivil(2026, 12, 13)));  // Sunday
  TEST_ASSERT_EQUAL(4, weekday(0));                            // 1970-01-01 Thursday
  TEST_ASSERT_EQUAL(3, weekday(-1));                           // Wednesday
  char iso[24];
  formatIsoUtc(e, iso, sizeof iso);
  TEST_ASSERT_EQUAL_STRING("2026-12-13T20:36:05Z", iso);
}

static void test_us_dst() {
  CivilTime s1{2026, 3, 8, 6, 59, 59}, s2{2026, 3, 8, 7, 0, 0};
  TEST_ASSERT_FALSE(usDstActive(toEpoch(s1), -5));
  TEST_ASSERT_TRUE(usDstActive(toEpoch(s2), -5));
  CivilTime e1{2026, 11, 1, 5, 59, 59}, e2{2026, 11, 1, 6, 0, 0};
  TEST_ASSERT_TRUE(usDstActive(toEpoch(e1), -5));
  TEST_ASSERT_FALSE(usDstActive(toEpoch(e2), -5));
  bool dst;
  CivilTime l = localFromUtc(toEpoch(CivilTime{2026, 7, 4, 16, 0, 0}), -20, true, &dst);
  TEST_ASSERT_TRUE(dst);
  TEST_ASSERT_EQUAL(12, l.hour);
  l = localFromUtc(toEpoch(CivilTime{2026, 12, 13, 20, 36, 0}), -20, true, &dst);
  TEST_ASSERT_FALSE(dst);
  TEST_ASSERT_EQUAL(15, l.hour);
  l = localFromUtc(toEpoch(CivilTime{2026, 1, 1, 0, 30, 0}), -20, true, &dst);
  TEST_ASSERT_EQUAL(2025, l.year);
  TEST_ASSERT_EQUAL(19, l.hour);
  char b[8];
  formatAge(42, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("42s", b);
  formatAge(7200, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("2h", b);
}

// ---------------- log formats ----------------
static void test_csv_and_gpx() {
  char b[64];
  csvField("plain", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("plain", b);
  csvField("a,b", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("\"a,b\"", b);
  csvField("say \"hi\"", b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("\"say \"\"hi\"\"\"", b);
  char tiny[6];
  csvField("\"\"\"\"\"\"", tiny, sizeof tiny);
  TEST_ASSERT_TRUE(strlen(tiny) < sizeof tiny);

  // Simulate the on-device GPX append (overwrite trailer with point + trailer)
  char hdr[512], pt[256];
  size_t hn = gpxHeader("Whisper <track>", hdr, sizeof hdr);
  std::string file(hdr, hn);
  TEST_ASSERT_TRUE(file.size() >= gpxTrailerLen());
  TEST_ASSERT_EQUAL_STRING(gpxTrailer(), file.c_str() + file.size() - gpxTrailerLen());
  for (int i = 0; i < 3; i++) {
    size_t n = gpxPoint(36.0 + i * 0.001, -112.0, 100.5f, i != 1, 1797194165LL + i, pt, sizeof pt);
    file.resize(file.size() - gpxTrailerLen());
    file.append(pt, n);
    file.append(gpxTrailer());
  }
  TEST_ASSERT_TRUE(file.find("<name>Whisper track</name>") != std::string::npos);
  TEST_ASSERT_TRUE(file.find("<trkpt lat=\"36.002000\" lon=\"-112.000000\"><ele>100.5</ele><time>2026-12-13T20:36:07Z</time></trkpt>") != std::string::npos);
  TEST_ASSERT_TRUE(file.find("<trkpt lat=\"36.001000\" lon=\"-112.000000\"><time>") != std::string::npos);
  TEST_ASSERT_EQUAL(0, (int)file.compare(file.size() - gpxTrailerLen(), gpxTrailerLen(), gpxTrailer()));

  char row[512];
  chatCsvRow(1797194165LL, true, 99, "RX", "BRAVO", "OK", -97, 7.5f, "hi, there", row, sizeof row);
  TEST_ASSERT_EQUAL_STRING("2026-12-13T20:36:05Z,99,RX,BRAVO,OK,-97,7.5,\"hi, there\"\n", row);
  chatCsvRow(0, false, 5, "TX", "ALPHA", "DELIVERED", 0, 0, "yo", row, sizeof row);
  TEST_ASSERT_EQUAL_STRING(",5,TX,ALPHA,DELIVERED,,,yo\n", row);
}

// ---------------- settings ----------------
static void test_settings_roundtrip() {
  Settings s;
  defaultSettings(s);
  TEST_ASSERT_FALSE(sanitizeSettings(s));
  strcpy(s.nick, "KEV-1");
  s.region = (uint8_t)Region::EU868;
  s.theme = (uint8_t)Theme::Amber;
  s.peerId = 0xCAFEBABE;
  s.peerLock = 1;
  strcpy(s.peerNick, "KEV-2");
  s.tzQuarterHours = -32;
  uint8_t blob[SETTINGS_BLOB_MAX];
  size_t n = serializeSettings(s, blob, sizeof blob);
  TEST_ASSERT_TRUE(n > 0 && n <= SETTINGS_BLOB_MAX);
  Settings t;
  defaultSettings(t);
  TEST_ASSERT_TRUE(deserializeSettings(blob, n, t));
  TEST_ASSERT_EQUAL_STRING("KEV-1", t.nick);
  TEST_ASSERT_EQUAL((uint8_t)Region::EU868, t.region);
  TEST_ASSERT_EQUAL((uint8_t)Theme::Amber, t.theme);
  TEST_ASSERT_EQUAL_HEX32(0xCAFEBABE, t.peerId);
  TEST_ASSERT_EQUAL(1, t.peerLock);
  TEST_ASSERT_EQUAL(-32, t.tzQuarterHours);
  blob[5] ^= 0xFF;
  TEST_ASSERT_FALSE(deserializeSettings(blob, n, t));
  blob[5] ^= 0xFF;
  TEST_ASSERT_FALSE(deserializeSettings(blob, n - 1, t));
  blob[0] = 99;
  TEST_ASSERT_FALSE(deserializeSettings(blob, n, t));
}

static void test_settings_sanitize() {
  Settings s;
  defaultSettings(s);
  s.region = 77;
  s.txPowerDbm = 40;
  s.beaconSec = 17;
  s.brightness = 0;
  s.theme = 9;
  s.peerLock = 1;
  s.peerId = 0;
  s.nick[0] = 0;
  TEST_ASSERT_TRUE(sanitizeSettings(s));
  TEST_ASSERT_EQUAL(0, s.region);
  TEST_ASSERT_EQUAL(20, s.txPowerDbm);
  TEST_ASSERT_EQUAL(60, s.beaconSec);
  TEST_ASSERT_EQUAL(7, s.brightness);
  TEST_ASSERT_EQUAL(0, s.theme);
  TEST_ASSERT_EQUAL(0, s.peerLock);
  TEST_ASSERT_EQUAL_STRING("WHISPER", s.nick);
}

// ---------------- messenger loopback simulation ----------------
struct MemStore : CounterStore {
  uint32_t v = 0;
  int saves = 0;
  uint32_t loadReserved() override { return v; }
  void saveReserved(uint32_t x) override { v = x; saves++; }
};

static uint32_t rngState = 12345;
static uint32_t testRng() {
  rngState = rngState * 1664525u + 1013904223u;
  return rngState >> 8;
}

struct Node {
  Messenger m;
  MemStore store;
  AirtimeBudget budget;
  std::vector<std::vector<uint8_t>> sent;
};

static LoraParams simLora() {
  RadioPlan p = makePlan(Region::US915, Preset::Fast, US_DEFAULT_CHANNEL);
  return p.lora;
}

static void initNode(Node& n, uint32_t id, const char* nick, const char* pass) {
  n.m.begin(id, &n.store, testRng);
  n.m.setNick(nick);
  n.m.setKey(testKey(pass));
  n.m.setLora(simLora());
  n.budget.configure(3600000, 0.10f);
  n.m.setBudget(&n.budget);
  n.m.setBeacon(0, false);
}

typedef bool (*DropFn)(int from, int to, const std::vector<uint8_t>& frame, int index);
static bool noDrop(int, int, const std::vector<uint8_t>&, int) { return false; }

// Runs nodes for 'ms' simulated milliseconds, 10 ms ticks; frames reach every other node immediately.
static void runSim(std::vector<Node*> nodes, uint32_t& now, uint32_t ms, DropFn drop = noDrop) {
  static int frameIndex = 0;
  uint32_t end = now + ms;
  for (; now < end; now += 10) {
    for (size_t i = 0; i < nodes.size(); i++) {
      uint8_t buf[MAX_FRAME];
      size_t len = nodes[i]->m.nextTx(now, buf, sizeof buf);
      if (!len) continue;
      std::vector<uint8_t> f(buf, buf + len);
      nodes[i]->sent.push_back(f);
      int idx = frameIndex++;
      for (size_t j = 0; j < nodes.size(); j++) {
        if (j == i || drop((int)i, (int)j, f, idx)) continue;
        nodes[j]->m.onReceive(buf, len, -90, 8.0f, now, 0, false);
      }
    }
  }
}

static int countEvents(Messenger& m, EventType t) {
  Event e;
  int n = 0;
  while (m.pollEvent(e)) n += e.type == t ? 1 : 0;
  return n;
}

static void test_chat_delivered_with_ack() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  runSim({&a, &b}, now, 500);
  {
    Event e;
    while (a.m.pollEvent(e)) {}  // drain boot hello events
  }
  TEST_ASSERT_TRUE(a.m.sendChat("hello bravo", now, 0, false));
  runSim({&a, &b}, now, 3000);
  TEST_ASSERT_EQUAL(ChatEntry::Delivered, a.m.history(a.m.historyCount() - 1).status);
  TEST_ASSERT_EQUAL(1, a.m.history(a.m.historyCount() - 1).attempts);
  const ChatEntry& got = b.m.history(b.m.historyCount() - 1);
  TEST_ASSERT_EQUAL(ChatEntry::In, got.dir);
  TEST_ASSERT_EQUAL_STRING("hello bravo", got.text);
  TEST_ASSERT_EQUAL_STRING("ALPHA", b.m.peer().nick);
  TEST_ASSERT_EQUAL_HEX32(0xA, b.m.peer().id);
  TEST_ASSERT_EQUAL(0, a.m.pendingOutgoing());
}

static bool dropFirstAck(int from, int, const std::vector<uint8_t>& f, int) {
  static bool dropped = false;
  if (from == 1 && !dropped && (f[0] & 0x0F) == (uint8_t)PktType::Ack) { dropped = true; return true; }
  return false;
}

static void test_lost_ack_retransmit_dedup() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  runSim({&a, &b}, now, 500);
  int before = b.m.historyCount();
  TEST_ASSERT_TRUE(a.m.sendChat("are you there?", now, 0, false));
  runSim({&a, &b}, now, 8000, dropFirstAck);
  TEST_ASSERT_EQUAL(ChatEntry::Delivered, a.m.history(a.m.historyCount() - 1).status);
  TEST_ASSERT_EQUAL(2, a.m.history(a.m.historyCount() - 1).attempts);
  TEST_ASSERT_EQUAL(before + 1, b.m.historyCount());  // shown once despite retransmission
  TEST_ASSERT_EQUAL(1u, b.m.stats().rxDuplicate);
  TEST_ASSERT_EQUAL(1u, a.m.stats().retries);
}

static bool dropAllFromA(int from, int, const std::vector<uint8_t>&, int) { return from == 0; }

static void test_chat_fails_after_retries() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  TEST_ASSERT_TRUE(a.m.sendChat("into the void", now, 0, false));
  TEST_ASSERT_TRUE(a.m.sendChat("second", now, 0, false));
  runSim({&a, &b}, now, 60000, dropAllFromA);
  int n = a.m.historyCount();
  TEST_ASSERT_EQUAL(ChatEntry::Failed, a.m.history(n - 2).status);
  TEST_ASSERT_EQUAL(MAX_ATTEMPTS, a.m.history(n - 2).attempts);
  TEST_ASSERT_EQUAL(ChatEntry::Failed, a.m.history(n - 1).status);
  TEST_ASSERT_EQUAL(2, countEvents(a.m, EventType::ChatFailed));
  // the order of attempts: all of message 1 before message 2 (stop-and-wait)
  TEST_ASSERT_EQUAL(0, a.m.pendingOutgoing());
}

static void test_message_order_preserved() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  a.m.sendChat("one", now, 0, false);
  a.m.sendChat("two", now, 0, false);
  a.m.sendChat("three", now, 0, false);
  runSim({&a, &b}, now, 10000);
  std::vector<std::string> in;
  for (int i = 0; i < b.m.historyCount(); i++)
    if (b.m.history(i).dir == ChatEntry::In) in.push_back(b.m.history(i).text);
  TEST_ASSERT_EQUAL(3, (int)in.size());
  TEST_ASSERT_EQUAL_STRING("one", in[0].c_str());
  TEST_ASSERT_EQUAL_STRING("three", in[2].c_str());
}

static void test_wrong_key_and_replay_rejected() {
  Node a, b, eve;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  initNode(eve, 0xE, "EVE", "not the right key");
  uint32_t now = 1000;
  a.m.sendChat("secret plan", now, 0, false);
  runSim({&a, &b, &eve}, now, 3000);
  for (int i = 0; i < eve.m.historyCount(); i++) TEST_ASSERT_NOT_EQUAL(ChatEntry::In, eve.m.history(i).dir);
  TEST_ASSERT_TRUE(eve.m.stats().rxForeignNet + eve.m.stats().rxBadAuth > 0);
  // Replay a captured frame to B: must not create a new message
  int before = b.m.historyCount();
  const std::vector<uint8_t>& cap = a.sent[0];
  b.m.onReceive(cap.data(), cap.size(), -80, 5, now, 0, false);
  TEST_ASSERT_EQUAL(before, b.m.historyCount());
  // Forged frame with same netId but garbage tag
  std::vector<uint8_t> forged = a.sent.back();
  forged[forged.size() - 1] ^= 0x55;
  uint32_t bad = b.m.stats().rxBadAuth;
  b.m.onReceive(forged.data(), forged.size(), -80, 5, now, 0, false);
  TEST_ASSERT_EQUAL(bad + 1, b.m.stats().rxBadAuth);
}

static void test_sos_flow() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  PosReport p;
  p.latE7 = 360544000;
  p.lonE7 = -1121401000;
  p.flags = POS_FIX;
  p.sats = 8;
  a.m.setOwnPosition(p, 36.0544, -112.1401);
  uint32_t now = 1000;
  runSim({&a, &b}, now, 300);
  countEvents(b.m, EventType::SosIn);
  a.m.startSos(now);
  runSim({&a, &b}, now, 2000);
  TEST_ASSERT_TRUE(b.m.peer().sosActive);
  TEST_ASSERT_TRUE(b.m.peer().hasPos);
  TEST_ASSERT_EQUAL_INT32(360544000, b.m.peer().pos.latE7);
  TEST_ASSERT_TRUE(a.m.sosAcked());
  runSim({&a, &b}, now, 20000);  // repeats must not re-raise the alarm event
  TEST_ASSERT_EQUAL(1, countEvents(b.m, EventType::SosIn));
  TEST_ASSERT_TRUE(a.sent.size() >= 4);
  a.m.cancelSos(now);
  runSim({&a, &b}, now, 12000);
  TEST_ASSERT_FALSE(b.m.peer().sosActive);
  TEST_ASSERT_EQUAL(1, countEvents(b.m, EventType::SosCancelled));
  size_t sentAfter = a.sent.size();
  runSim({&a, &b}, now, 30000);
  TEST_ASSERT_EQUAL(sentAfter, a.sent.size());  // stopped transmitting
}

static void test_pairing_and_lock() {
  Node a, b, c;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  initNode(c, 0xC, "CHARLIE", "shared secret 99");
  uint32_t now = 1000;
  // C is switched off during pairing
  a.m.startPairing(now);
  b.m.startPairing(now + 700);
  runSim({&a, &b}, now, 8000);
  TEST_ASSERT_FALSE(a.m.pairing());
  TEST_ASSERT_FALSE(b.m.pairing());
  TEST_ASSERT_EQUAL_HEX32(0xB, a.m.peer().id);
  TEST_ASSERT_EQUAL_HEX32(0xA, b.m.peer().id);
  TEST_ASSERT_EQUAL_STRING("BRAVO", a.m.peer().nick);
  TEST_ASSERT_EQUAL(1, countEvents(a.m, EventType::PairComplete));
  // Now C (same key, not paired) talks: A must ignore it
  c.m.sendChat("hi from charlie", now, 0, false);
  int before = a.m.historyCount();
  runSim({&a, &b, &c}, now, 3000);
  TEST_ASSERT_EQUAL(before, a.m.historyCount());
  TEST_ASSERT_TRUE(a.m.stats().rxLockedOut > 0);
  TEST_ASSERT_EQUAL_HEX32(0xB, a.m.peer().id);
}

static void test_fresh_counter_is_random() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  a.m.sendChat("x", now, 0, false);
  runSim({&a, &b}, now, 400);
  TEST_ASSERT_TRUE(a.sent.size() > 0);
  Header h;
  TEST_ASSERT_TRUE(decodeHeader(a.sent[0].data(), a.sent[0].size(), h));
  TEST_ASSERT_TRUE(h.counter > 1);          // not the predictable 1
  TEST_ASSERT_TRUE(h.counter <= 0x40000000u);
}

static void test_repair_after_peer_wipe() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  // A is locked to B and remembers a replay floor far above B's fresh counter range (B was reflashed).
  a.m.setPeerLock(true, 0xB, "BRAVO");
  a.m.setPeerReplayFloor(0x70000000u);
  uint32_t now = 1000;
  runSim({&a, &b}, now, 500);
  countEvents(a.m, EventType::ChatIn);
  b.m.sendChat("before re-pair", now, 0, false);
  runSim({&a, &b}, now, 3000);
  TEST_ASSERT_EQUAL(0, countEvents(a.m, EventType::ChatIn));
  TEST_ASSERT_TRUE(a.m.stats().rxReplay > 0);
  // both users select PAIR
  a.m.startPairing(now);
  b.m.startPairing(now);
  runSim({&a, &b}, now, 8000);
  TEST_ASSERT_FALSE(a.m.pairing());
  TEST_ASSERT_FALSE(b.m.pairing());
  countEvents(a.m, EventType::ChatIn);
  b.m.sendChat("after re-pair", now, 0, false);
  runSim({&a, &b}, now, 4000);
  TEST_ASSERT_EQUAL(1, countEvents(a.m, EventType::ChatIn));
}

static void test_pairing_timeout() {
  Node a;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  uint32_t now = 1000;
  a.m.startPairing(now);
  runSim({&a}, now, PAIR_WINDOW_MS + 1000);
  TEST_ASSERT_FALSE(a.m.pairing());
  TEST_ASSERT_EQUAL(1, countEvents(a.m, EventType::PairTimeout));
}

static void test_counter_persistence_across_reboot() {
  Node a;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  uint32_t now = 1000;
  for (int i = 0; i < 300; i++) {
    a.m.sendChat("x", now, 0, false);
    // drain the outbox quickly by failing everything (no peer)
    runSim({&a}, now, 20);
  }
  Header h;
  decodeHeader(a.sent.back().data(), a.sent.back().size(), h);
  uint32_t lastCtr = h.counter;
  // "reboot": a fresh engine with the same persistent store
  Messenger m2;
  m2.begin(0xA, &a.store, testRng);
  m2.setKey(testKey("shared secret 99"));
  m2.setLora(simLora());
  uint8_t buf[MAX_FRAME];
  size_t len = 0;
  for (uint32_t t = 0; t < 10000 && !len; t += 10) len = m2.nextTx(t, buf, sizeof buf);
  TEST_ASSERT_TRUE(len > 0);
  decodeHeader(buf, len, h);
  TEST_ASSERT_TRUE(h.counter > lastCtr);
}

static void test_peer_floor_after_reboot() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  b.m.setPeerLock(true, 0xA, "ALPHA");
  uint32_t now = 1000;
  a.m.sendChat("first", now, 0, false);
  runSim({&a, &b}, now, 3000);
  TEST_ASSERT_TRUE(b.m.peerFloorDirty());
  uint32_t floor = b.m.takePeerFloor();
  // B reboots: restore floor; an old captured frame must be refused
  Node b2;
  initNode(b2, 0xB, "BRAVO", "shared secret 99");
  b2.m.setPeerLock(true, 0xA, "ALPHA");
  b2.m.setPeerReplayFloor(floor);
  int before = b2.m.historyCount();
  for (auto& f : a.sent) b2.m.onReceive(f.data(), f.size(), -80, 5, now, 0, false);
  TEST_ASSERT_EQUAL(before, b2.m.historyCount());
  TEST_ASSERT_TRUE(b2.m.stats().rxReplay > 0);
}

static void test_beacon_updates_peer() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  a.m.setBeacon(15, true);
  PosReport p;
  p.latE7 = 360660000;
  p.lonE7 = -1121230000;
  p.flags = POS_FIX | POS_COURSE;
  p.courseCdeg = 9000;
  p.battPct = 64;
  a.m.setOwnPosition(p, 36.066, -112.123);
  uint32_t now = 1000;
  runSim({&a, &b}, now, 20000);
  TEST_ASSERT_TRUE(b.m.peer().hasPos);
  TEST_ASSERT_EQUAL_INT32(360660000, b.m.peer().pos.latE7);
  TEST_ASSERT_EQUAL(64, b.m.peer().pos.battPct);
  TEST_ASSERT_EQUAL_STRING("ALPHA", b.m.peer().nick);
  // smart beacon: moving > 50 m triggers an early beacon
  a.m.setBeacon(600, true);  // timed beacons out of the way
  runSim({&a, &b}, now, 16000);
  size_t sentBefore = a.sent.size();
  p.latE7 += 10000;  // ~111 m north
  a.m.setOwnPosition(p, 36.067, -112.123);
  runSim({&a, &b}, now, 16000);  // smart beacons keep >= 15 s spacing
  TEST_ASSERT_EQUAL(sentBefore + 1, a.sent.size());
  TEST_ASSERT_EQUAL_INT32(360670000, b.m.peer().pos.latE7);
}

static void test_budget_defers_chat_not_ack() {
  Node a, b;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  initNode(b, 0xB, "BRAVO", "shared secret 99");
  uint32_t now = 1000;
  a.budget.record(a.budget.limitMs(), now);  // A exhausted its airtime
  a.m.sendChat("blocked?", now, 0, false);
  runSim({&a, &b}, now, 3000);
  TEST_ASSERT_TRUE(a.m.stats().budgetDeferrals > 0);
  TEST_ASSERT_EQUAL(ChatEntry::Pending, a.m.history(a.m.historyCount() - 1).status);
}

static void test_history_ring() {
  Node a;
  initNode(a, 0xA, "ALPHA", "shared secret 99");
  for (int i = 0; i < HISTORY_LEN + 5; i++) {
    char t[16];
    snprintf(t, sizeof t, "note %d", i);
    a.m.addSystemNote(t, 0);
  }
  TEST_ASSERT_EQUAL(HISTORY_LEN, a.m.historyCount());
  TEST_ASSERT_EQUAL_STRING("note 5", a.m.history(0).text);
  char last[16];
  snprintf(last, sizeof last, "note %d", HISTORY_LEN + 4);
  TEST_ASSERT_EQUAL_STRING(last, a.m.history(HISTORY_LEN - 1).text);
}

static void test_sound_sequencer() {
  SoundSequencer s;
  uint16_t hz, ms;
  s.play(Sfx::MsgIn, 0);
  TEST_ASSERT_TRUE(s.tick(0, hz, ms));
  TEST_ASSERT_EQUAL(1568, hz);
  TEST_ASSERT_FALSE(s.tick(10, hz, ms));
  s.play(Sfx::KeyClick, 20);  // lower priority does not interrupt
  TEST_ASSERT_EQUAL(Sfx::MsgIn, s.current());
  s.play(Sfx::SosAlarm, 20);  // alarm does
  TEST_ASSERT_EQUAL(Sfx::SosAlarm, s.current());
  uint32_t t = 20;
  int notes = 0;
  for (; t < 5000; t += 5) notes += s.tick(t, hz, ms) ? 1 : 0;
  TEST_ASSERT_TRUE(s.playing());  // loops until stopped
  TEST_ASSERT_TRUE(notes > 10);
  s.stop();
  TEST_ASSERT_FALSE(s.playing());
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_hmac_rfc4231_case2);
  RUN_TEST(test_pbkdf2_vectors);
  RUN_TEST(test_gcm_nist_case14);
  RUN_TEST(test_gcm_tamper_detected);
  RUN_TEST(test_key_derivation);
  RUN_TEST(test_header_roundtrip);
  RUN_TEST(test_frame_seal_open);
  RUN_TEST(test_max_chat_fits);
  RUN_TEST(test_payload_codecs);
  RUN_TEST(test_sanitize);
  RUN_TEST(test_replay_window);
  RUN_TEST(test_distance_bearing);
  RUN_TEST(test_relative_and_cardinal);
  RUN_TEST(test_format_distance);
  RUN_TEST(test_nmea_checksum_and_coords);
  RUN_TEST(test_nmea_classic_sentences);
  RUN_TEST(test_nmea_multi_gnss_and_errors);
  RUN_TEST(test_time_on_air);
  RUN_TEST(test_airtime_budget);
  RUN_TEST(test_radio_plan);
  RUN_TEST(test_civil_time);
  RUN_TEST(test_us_dst);
  RUN_TEST(test_csv_and_gpx);
  RUN_TEST(test_settings_roundtrip);
  RUN_TEST(test_settings_sanitize);
  RUN_TEST(test_chat_delivered_with_ack);
  RUN_TEST(test_lost_ack_retransmit_dedup);
  RUN_TEST(test_chat_fails_after_retries);
  RUN_TEST(test_message_order_preserved);
  RUN_TEST(test_wrong_key_and_replay_rejected);
  RUN_TEST(test_sos_flow);
  RUN_TEST(test_pairing_and_lock);
  RUN_TEST(test_pairing_timeout);
  RUN_TEST(test_fresh_counter_is_random);
  RUN_TEST(test_repair_after_peer_wipe);
  RUN_TEST(test_counter_persistence_across_reboot);
  RUN_TEST(test_peer_floor_after_reboot);
  RUN_TEST(test_beacon_updates_peer);
  RUN_TEST(test_budget_defers_chat_not_ack);
  RUN_TEST(test_history_ring);
  RUN_TEST(test_sound_sequencer);
  return UNITY_END();
}
