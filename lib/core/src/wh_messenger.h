#pragma once
// Whisper protocol engine: hardware independent. The device glue feeds it received frames and the clock,
// and asks it for the next frame to transmit. Implements encrypted chat with ACK/retry, beacons, SOS,
// pairing and replay protection.
#include <stddef.h>
#include <stdint.h>

#include "wh_airtime.h"
#include "wh_crypto.h"
#include "wh_packet.h"

namespace wh {

constexpr int HISTORY_LEN = 32;
constexpr int MAX_ATTEMPTS = 5;
constexpr int OUTBOX_LEN = 8;
constexpr int EVENT_QUEUE = 16;
constexpr int REPLAY_SLOTS = 4;
constexpr uint32_t COUNTER_BLOCK = 256;
constexpr uint32_t PAIR_WINDOW_MS = 60000;

struct CounterStore {
  virtual ~CounterStore() {}
  virtual uint32_t loadReserved() = 0;   // 0 if never stored
  virtual void saveReserved(uint32_t v) = 0;
};

struct ChatEntry {
  enum Dir : uint8_t { Out = 0, In = 1, System = 2 };
  enum Status : uint8_t { Pending = 0, Delivered = 1, Failed = 2, Received = 3, Info = 4 };
  Dir dir = System;
  Status status = Info;
  uint8_t attempts = 0;
  uint32_t counter = 0;
  uint32_t timeMs = 0;
  int64_t utc = 0;
  bool utcValid = false;
  int16_t rssi = 0;
  float snr = 0;
  char text[MAX_TEXT + 1] = {0};
};

struct PeerState {
  bool known = false;
  uint32_t id = 0;
  char nick[MAX_NICK + 1] = {0};
  bool heard = false;
  uint32_t lastHeardMs = 0;
  int16_t rssi = 0;
  float snr = 0;
  bool hasPos = false;
  PosReport pos;
  uint32_t posMs = 0;
  bool sosActive = false;
  uint16_t sosSeq = 0;
  uint32_t sosMs = 0;
  uint32_t rxCount = 0;
};

enum class EventType : uint8_t {
  ChatIn, ChatDelivered, ChatFailed, PeerPosition, PeerHello, SosIn, SosCancelled, SosAcked, PairComplete,
  PairTimeout
};
struct Event {
  EventType type;
  int historyIdx;  // for chat events, index into history (-1 otherwise)
};

struct Stats {
  uint32_t txFrames = 0, rxFrames = 0, rxBadAuth = 0, rxForeignNet = 0, rxReplay = 0, rxDuplicate = 0,
           rxLockedOut = 0, rxMalformed = 0, retries = 0, budgetDeferrals = 0;
};

class Messenger {
 public:
  typedef uint32_t (*RngFn)();

  void begin(uint32_t nodeId, CounterStore* store, RngFn rng);
  void setNick(const char* nick);
  void setKey(const KeyMaterial& km);
  bool hasKey() const { return key_.valid; }
  const KeyMaterial& key() const { return key_; }
  void setLora(const LoraParams& p) { lora_ = p; }
  void setBudget(AirtimeBudget* b) { budget_ = b; }
  void setBeacon(uint16_t intervalSec, bool smart) { beaconSec_ = intervalSec; smartBeacon_ = smart; }
  void setPeerLock(bool lock, uint32_t peerId, const char* peerNick);
  void setPeerReplayFloor(uint32_t floor);   // restore after reboot (paired peer only)
  void setOwnPosition(const PosReport& p, double lat, double lon);  // call whenever GPS updates

  uint32_t nodeId() const { return nodeId_; }

  // --- user actions ---
  bool sendChat(const char* text, uint32_t nowMs, int64_t utc, bool utcValid);
  void startSos(uint32_t nowMs);
  void cancelSos(uint32_t nowMs);
  bool sosActive() const { return sosActive_; }
  bool sosAcked() const { return sosAcked_; }
  uint16_t sosSeq() const { return sosSeq_; }
  uint32_t sosNextMs() const { return sosNextMs_; }
  void startPairing(uint32_t nowMs);
  bool pairing() const { return pairing_; }
  uint32_t pairingEndsMs() const { return pairEndMs_; }
  void clearPeer();
  void acknowledgePeerSos() { peer_.sosActive = false; }

  // --- radio side ---
  // Process one received frame. Returns true if it was a valid Whisper frame for us.
  bool onReceive(const uint8_t* frame, size_t len, int16_t rssi, float snr, uint32_t nowMs, int64_t utc,
                 bool utcValid);
  // If something should be transmitted now, writes it to buf (cap >= MAX_FRAME) and returns its length.
  size_t nextTx(uint32_t nowMs, uint8_t* buf, size_t cap);
  // Milliseconds until nextTx() may have work (for sleeping); 0 = now.
  uint32_t msUntilWork(uint32_t nowMs) const;
  // Note an inbound channel activity (e.g. radio busy) - defers our next transmission a little.
  void deferTx(uint32_t nowMs, uint32_t ms);

  // --- state for UI / logging ---
  bool pollEvent(Event& e);
  int historyCount() const { return histCount_; }
  // i = 0 oldest .. historyCount()-1 newest
  const ChatEntry& history(int i) const;
  int historyIndexOf(int ringIdx) const;  // converts an event historyIdx (ring slot) to 0..count-1, or -1
  void addSystemNote(const char* text, uint32_t nowMs);
  const PeerState& peer() const { return peer_; }
  const Stats& stats() const { return stats_; }
  bool peerFloorDirty() const { return floorDirty_; }
  uint32_t takePeerFloor() { floorDirty_ = false; return peerHigh_; }
  int pendingOutgoing() const;

 private:
  struct OutItem {
    bool used = false;
    uint32_t counter = 0;
    uint8_t frame[MAX_FRAME];
    size_t len = 0;
    uint8_t attempts = 0;
    uint32_t nextTryMs = 0;
    int histSlot = -1;
  };
  struct AckItem { bool used = false; uint32_t dst = 0; uint32_t counter = 0; uint8_t type = 0; uint32_t dueMs = 0; };
  struct ReplaySlot { bool used = false; uint32_t node = 0; ReplayWindow win; uint32_t lastMs = 0; };

  uint32_t nextCounter();
  size_t build(PktType t, uint32_t dst, uint8_t flags, const uint8_t* pl, size_t plLen, uint8_t* buf, size_t cap,
               uint32_t* ctrOut = nullptr);
  int addHistory(const ChatEntry& e);
  void pushEvent(EventType t, int idx = -1);
  ReplaySlot* replayFor(uint32_t node, uint32_t nowMs);
  void queueAck(uint32_t dst, uint32_t ctr, uint8_t type, uint32_t nowMs);
  void notePeer(uint32_t src, int16_t rssi, float snr, uint32_t nowMs);
  bool txAllowed(uint32_t ms, uint32_t nowMs, float frac);
  uint32_t ackTimeoutMs(size_t frameLen, uint8_t attempt);
  uint32_t jitter(uint32_t maxMs) { return rng_ ? rng_() % (maxMs + 1) : maxMs / 2; }
  size_t makePos(uint8_t* out, size_t cap, bool sos, bool active);

  uint32_t nodeId_ = 0;
  char nick_[MAX_NICK + 1] = "WHISPER";
  KeyMaterial key_{};
  LoraParams lora_{};
  AirtimeBudget* budget_ = nullptr;
  CounterStore* store_ = nullptr;
  RngFn rng_ = nullptr;
  uint32_t counter_ = 1, reserved_ = 0;

  ChatEntry hist_[HISTORY_LEN];
  int histHead_ = 0, histCount_ = 0;
  OutItem out_[OUTBOX_LEN];
  uint32_t outSeq_[OUTBOX_LEN] = {0};
  uint32_t outOrder_ = 0;
  AckItem acks_[4];
  ReplaySlot replay_[REPLAY_SLOTS];
  Event events_[EVENT_QUEUE];
  int evHead_ = 0, evCount_ = 0;

  PeerState peer_;
  bool peerLock_ = false;
  uint32_t lockedPeer_ = 0;
  uint32_t peerFloor_ = 0, peerHigh_ = 0;
  bool floorDirty_ = false;

  PosReport ownPos_{};
  double ownLat_ = 0, ownLon_ = 0;
  bool ownFix_ = false;
  double lastBeaconLat_ = 0, lastBeaconLon_ = 0;
  bool lastBeaconHadFix_ = false;
  uint16_t beaconSec_ = 60;
  bool smartBeacon_ = true;
  uint32_t nextBeaconMs_ = 3000;
  uint32_t lastBeaconMs_ = 0;

  bool sosActive_ = false, sosAcked_ = false;
  uint16_t sosSeq_ = 0;
  uint8_t sosSent_ = 0;
  uint32_t sosNextMs_ = 0;
  uint8_t sosCancelLeft_ = 0;
  uint32_t sosCounter_ = 0;

  bool pairing_ = false;
  uint32_t pairEndMs_ = 0, pairNextMs_ = 0;
  uint8_t pairConfirmLeft_ = 0;
  uint32_t pairConfirmDst_ = 0;

  bool helloPending_ = true;
  uint32_t holdoffUntil_ = 0;
  Stats stats_;
};

}  // namespace wh
