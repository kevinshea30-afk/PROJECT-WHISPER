#include "wh_packet.h"

#include <string.h>

namespace wh {

static inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
static inline uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t get32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool validType(uint8_t t) { return t >= (uint8_t)PktType::Hello && t <= (uint8_t)PktType::Sos; }

void encodeHeader(const Header& h, uint8_t out[HEADER_LEN]) {
  out[0] = (uint8_t)((h.version << 4) | ((uint8_t)h.type & 0x0F));
  put16(out + 1, h.netId);
  put32(out + 3, h.src);
  put32(out + 7, h.dst);
  put32(out + 11, h.counter);
  out[15] = h.flags;
}

bool decodeHeader(const uint8_t* in, size_t len, Header& h) {
  if (!in || len < HEADER_LEN) return false;
  uint8_t ver = in[0] >> 4, type = in[0] & 0x0F;
  if (ver != PROTO_VERSION || !validType(type)) return false;
  h.version = ver;
  h.type = (PktType)type;
  h.netId = get16(in + 1);
  h.src = get32(in + 3);
  h.dst = get32(in + 7);
  h.counter = get32(in + 11);
  h.flags = in[15];
  return true;
}

void makeNonce(const Header& h, uint8_t nonce[NONCE_LEN]) {
  put32(nonce, h.src);
  put32(nonce + 4, h.counter);
  put16(nonce + 8, h.netId);
  nonce[10] = (uint8_t)((h.version << 4) | ((uint8_t)h.type & 0x0F));
  nonce[11] = 0x57;  // 'W'
}

size_t sealFrame(const Header& h, const uint8_t* payload, size_t payloadLen, const uint8_t key[KEY_LEN],
                 uint8_t* frame, size_t frameCap) {
  size_t total = HEADER_LEN + payloadLen + TAG_LEN;
  if (payloadLen > MAX_PAYLOAD || total > frameCap || !validType((uint8_t)h.type)) return 0;
  encodeHeader(h, frame);
  uint8_t nonce[NONCE_LEN];
  makeNonce(h, nonce);
  if (!aeadSeal(key, nonce, frame, HEADER_LEN, payload, payloadLen, frame + HEADER_LEN,
                frame + HEADER_LEN + payloadLen))
    return 0;
  return total;
}

int openFrame(const uint8_t* frame, size_t frameLen, const uint8_t key[KEY_LEN], Header& h, uint8_t* payload,
              size_t payloadCap) {
  if (frameLen < HEADER_LEN + TAG_LEN || frameLen > MAX_FRAME) return -1;
  if (!decodeHeader(frame, frameLen, h)) return -1;
  size_t n = frameLen - HEADER_LEN - TAG_LEN;
  if (n > payloadCap) return -1;
  uint8_t nonce[NONCE_LEN];
  makeNonce(h, nonce);
  if (!aeadOpen(key, nonce, frame, HEADER_LEN, frame + HEADER_LEN, n, frame + HEADER_LEN + n, payload)) return -1;
  return (int)n;
}

// ---------------- payloads ----------------
void sanitizeText(const char* in, size_t inLen, char* out, size_t cap) {
  size_t o = 0;
  if (cap == 0) return;
  for (size_t i = 0; i < inLen && in[i] && o + 1 < cap; i++) {
    uint8_t c = (uint8_t)in[i];
    if ((c >= 0x20 && c <= 0x7E) || c >= 0xA0) out[o++] = (char)c;
  }
  out[o] = 0;
}

size_t encodePos(const PosReport& p, uint8_t* o) {
  put32(o, (uint32_t)p.latE7);
  put32(o + 4, (uint32_t)p.lonE7);
  put16(o + 8, (uint16_t)p.altM);
  put16(o + 10, p.courseCdeg);
  put16(o + 12, p.speedDkmh);
  o[14] = p.sats;
  o[15] = p.flags;
  o[16] = p.battPct;
  o[17] = p.hdopX10;
  return POS_LEN;
}

bool decodePos(const uint8_t* in, size_t len, PosReport& p) {
  if (len < POS_LEN) return false;
  p.latE7 = (int32_t)get32(in);
  p.lonE7 = (int32_t)get32(in + 4);
  p.altM = (int16_t)get16(in + 8);
  p.courseCdeg = get16(in + 10);
  p.speedDkmh = get16(in + 12);
  p.sats = in[14];
  p.flags = in[15];
  p.battPct = in[16];
  p.hdopX10 = in[17];
  if (p.latE7 < -900000000 || p.latE7 > 900000000) return false;
  if (p.lonE7 < -1800000000 || p.lonE7 > 1800000000) return false;
  if (p.courseCdeg >= 36000) p.courseCdeg = 0, p.flags &= (uint8_t)~POS_COURSE;
  return true;
}

static size_t putNick(const char* nick, uint8_t* out, size_t cap) {
  size_t n = strnlen(nick, MAX_NICK);
  if (cap < n + 1) return 0;
  out[0] = (uint8_t)n;
  memcpy(out + 1, nick, n);
  return n + 1;
}

static bool getNick(const uint8_t* in, size_t len, char* nick) {
  if (len < 1) return false;
  size_t n = in[0];
  if (n > MAX_NICK || len < n + 1) return false;
  sanitizeText((const char*)in + 1, n, nick, MAX_NICK + 1);
  return true;
}

size_t encodeHello(const HelloMsg& m, uint8_t* out, size_t cap) {
  if (cap < 1) return 0;
  out[0] = m.pairing;
  size_t n = putNick(m.nick, out + 1, cap - 1);
  return n ? n + 1 : 0;
}
bool decodeHello(const uint8_t* in, size_t len, HelloMsg& m) {
  if (len < 2) return false;
  m.pairing = in[0];
  return getNick(in + 1, len - 1, m.nick);
}

size_t encodeChat(const ChatMsg& m, uint8_t* out, size_t cap) {
  size_t n = strnlen(m.text, MAX_TEXT);
  if (n == 0 || n > cap) return 0;
  memcpy(out, m.text, n);
  return n;
}
bool decodeChat(const uint8_t* in, size_t len, ChatMsg& m) {
  if (len == 0 || len > MAX_TEXT) return false;
  sanitizeText((const char*)in, len, m.text, sizeof m.text);
  return m.text[0] != 0;
}

size_t encodeAck(const AckMsg& m, uint8_t* out, size_t cap) {
  if (cap < 5) return 0;
  put32(out, m.ackCounter);
  out[4] = m.ackType;
  return 5;
}
bool decodeAck(const uint8_t* in, size_t len, AckMsg& m) {
  if (len != 5) return false;
  m.ackCounter = get32(in);
  m.ackType = in[4];
  return true;
}

size_t encodeBeacon(const BeaconMsg& m, uint8_t* out, size_t cap) {
  if (cap < POS_LEN + 1) return 0;
  size_t n = encodePos(m.pos, out);
  size_t k = putNick(m.nick, out + n, cap - n);
  return k ? n + k : 0;
}
bool decodeBeacon(const uint8_t* in, size_t len, BeaconMsg& m) {
  if (!decodePos(in, len, m.pos)) return false;
  return getNick(in + POS_LEN, len - POS_LEN, m.nick);
}

size_t encodeSos(const SosMsg& m, uint8_t* out, size_t cap) {
  if (cap < POS_LEN + 4) return 0;
  size_t n = encodePos(m.pos, out);
  put16(out + n, m.seq);
  out[n + 2] = m.active;
  size_t k = putNick(m.nick, out + n + 3, cap - n - 3);
  return k ? n + 3 + k : 0;
}
bool decodeSos(const uint8_t* in, size_t len, SosMsg& m) {
  if (len < POS_LEN + 4 || !decodePos(in, len, m.pos)) return false;
  m.seq = get16(in + POS_LEN);
  m.active = in[POS_LEN + 2] ? 1 : 0;
  return getNick(in + POS_LEN + 3, len - POS_LEN - 3, m.nick);
}

// ---------------- replay window ----------------
ReplayWindow::Result ReplayWindow::check(uint32_t ctr) const {
  if (ctr <= floor_ && floor_ != 0) return Result::TooOld;
  if (!init_) return Result::Fresh;
  if (ctr > highest_) return Result::Fresh;
  uint32_t diff = highest_ - ctr;
  if (diff >= 64) return Result::TooOld;
  return (bitmap_ >> diff) & 1u ? Result::Duplicate : Result::Fresh;
}

void ReplayWindow::accept(uint32_t ctr) {
  if (!init_) {
    init_ = true;
    highest_ = ctr;
    bitmap_ = 1;
    return;
  }
  if (ctr > highest_) {
    uint32_t shift = ctr - highest_;
    bitmap_ = shift >= 64 ? 0 : (bitmap_ << shift);
    bitmap_ |= 1;
    highest_ = ctr;
  } else {
    uint32_t diff = highest_ - ctr;
    if (diff < 64) bitmap_ |= (uint64_t)1 << diff;
  }
}

}  // namespace wh
