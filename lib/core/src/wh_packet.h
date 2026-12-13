#pragma once
// Whisper over-the-air frame format (all integers little-endian).
//
//   offset size  field
//   0      1     version (hi nibble, =1) | type (lo nibble)
//   1      2     network id (derived from key)
//   3      4     source node id
//   7      4     destination node id (0xFFFFFFFF = any)
//   11     4     message counter (per source, never reused)
//   15     1     flags (bit0 = ACK requested)
//   16     n     AES-256-GCM ciphertext of the payload
//   16+n   12    GCM tag
//
// The 16-byte header is authenticated as AAD. Nonce = src(4) | counter(4) | netId(2) | verType(1) | 0x57.
#include <stddef.h>
#include <stdint.h>

#include "wh_crypto.h"

namespace wh {

constexpr uint8_t PROTO_VERSION = 1;
constexpr size_t HEADER_LEN = 16;
constexpr size_t MAX_FRAME = 255;  // SX1262 max payload
constexpr size_t MAX_PAYLOAD = MAX_FRAME - HEADER_LEN - TAG_LEN;  // 227
constexpr size_t MAX_TEXT = 160;   // chat characters per message
constexpr size_t MAX_NICK = 12;
constexpr uint32_t BROADCAST = 0xFFFFFFFFu;

enum class PktType : uint8_t {
  Hello = 1,   // nick + pairing intent
  Chat = 2,    // text (ACK requested)
  Ack = 3,     // acknowledges a counter
  Beacon = 4,  // position report + nick
  Sos = 5,     // position report + SOS state (ACK requested while active)
};

enum : uint8_t { FLAG_ACK_REQ = 0x01 };

struct Header {
  uint8_t version = PROTO_VERSION;
  PktType type = PktType::Hello;
  uint16_t netId = 0;
  uint32_t src = 0;
  uint32_t dst = BROADCAST;
  uint32_t counter = 0;
  uint8_t flags = 0;
};

void encodeHeader(const Header& h, uint8_t out[HEADER_LEN]);
bool decodeHeader(const uint8_t* in, size_t len, Header& h);  // false if too short / wrong version / bad type
void makeNonce(const Header& h, uint8_t nonce[NONCE_LEN]);

// Seal: header + payload -> frame. Returns frame length or 0 on error.
size_t sealFrame(const Header& h, const uint8_t* payload, size_t payloadLen, const uint8_t key[KEY_LEN],
                 uint8_t* frame, size_t frameCap);
// Open: verifies tag. Returns payload length (>=0) or -1 if frame is malformed/forged.
int openFrame(const uint8_t* frame, size_t frameLen, const uint8_t key[KEY_LEN], Header& h, uint8_t* payload,
              size_t payloadCap);

// ---- Payloads ----
struct PosReport {
  int32_t latE7 = 0;      // degrees * 1e7
  int32_t lonE7 = 0;
  int16_t altM = 0;       // metres MSL
  uint16_t courseCdeg = 0;// course over ground, centi-degrees 0..35999
  uint16_t speedDkmh = 0; // speed, 0.1 km/h
  uint8_t sats = 0;
  uint8_t flags = 0;      // POS_* bits
  uint8_t battPct = 0;    // 0..100, 255 = unknown
  uint8_t hdopX10 = 0;    // HDOP * 10, 255 = unknown
};
enum : uint8_t { POS_FIX = 0x01, POS_COURSE = 0x02 };
constexpr size_t POS_LEN = 18;

struct HelloMsg { char nick[MAX_NICK + 1] = {0}; uint8_t pairing = 0; };
struct ChatMsg { char text[MAX_TEXT + 1] = {0}; };
struct AckMsg { uint32_t ackCounter = 0; uint8_t ackType = 0; };
struct BeaconMsg { PosReport pos; char nick[MAX_NICK + 1] = {0}; };
struct SosMsg { PosReport pos; uint16_t seq = 0; uint8_t active = 1; char nick[MAX_NICK + 1] = {0}; };

size_t encodePos(const PosReport& p, uint8_t* out);
bool decodePos(const uint8_t* in, size_t len, PosReport& p);

size_t encodeHello(const HelloMsg& m, uint8_t* out, size_t cap);
bool decodeHello(const uint8_t* in, size_t len, HelloMsg& m);
size_t encodeChat(const ChatMsg& m, uint8_t* out, size_t cap);
bool decodeChat(const uint8_t* in, size_t len, ChatMsg& m);
size_t encodeAck(const AckMsg& m, uint8_t* out, size_t cap);
bool decodeAck(const uint8_t* in, size_t len, AckMsg& m);
size_t encodeBeacon(const BeaconMsg& m, uint8_t* out, size_t cap);
bool decodeBeacon(const uint8_t* in, size_t len, BeaconMsg& m);
size_t encodeSos(const SosMsg& m, uint8_t* out, size_t cap);
bool decodeSos(const uint8_t* in, size_t len, SosMsg& m);

// Copy printable ASCII only (0x20..0x7E, plus ISO8859-1 0xA0..0xFF), truncating to cap-1 chars.
void sanitizeText(const char* in, size_t inLen, char* out, size_t cap);

// ---- Replay protection: 64-entry sliding window per sender (RFC 4303 style). ----
class ReplayWindow {
 public:
  enum class Result { Fresh, Duplicate, TooOld };
  void reset() { highest_ = 0; bitmap_ = 0; init_ = false; floor_ = 0; }
  // Counters <= floor are always rejected (used to restore state after reboot).
  void setFloor(uint32_t floor) { floor_ = floor; }
  Result check(uint32_t ctr) const;
  void accept(uint32_t ctr);
  uint32_t highest() const { return highest_; }
  bool initialized() const { return init_; }

 private:
  uint32_t highest_ = 0;
  uint64_t bitmap_ = 0;  // bit i => highest_-i seen
  bool init_ = false;
  uint32_t floor_ = 0;
};

}  // namespace wh
