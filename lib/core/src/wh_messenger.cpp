#include "wh_messenger.h"

#include <string.h>

#include "wh_geo.h"

namespace wh {

static inline bool due(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

void Messenger::begin(uint32_t nodeId, CounterStore* store, RngFn rng) {
  nodeId_ = nodeId;
  store_ = store;
  rng_ = rng;
  uint32_t r = store_ ? store_->loadReserved() : 0;
  // A fresh store (first boot, factory reset or a full reflash that wiped NVS) starts at a random point in
  // [1, 2^30] so re-entering the same passphrase can practically never reuse an AES-GCM nonce (src|counter).
  counter_ = r ? r : (rng_ ? 1 + (rng_() & 0x3FFFFFFFu) : 1);
  reserved_ = counter_ + COUNTER_BLOCK;
  if (store_) store_->saveReserved(reserved_);
  nextBeaconMs_ = 4000 + jitter(3000);
}

void Messenger::setNick(const char* nick) { sanitizeText(nick, MAX_NICK, nick_, sizeof nick_); }

void Messenger::setKey(const KeyMaterial& km) {
  key_ = km;
  // A new key means a new network: forget replay state.
  for (auto& s : replay_) s = ReplaySlot();
}

void Messenger::setPeerLock(bool lock, uint32_t peerId, const char* peerNick) {
  peerLock_ = lock && peerId != 0;
  lockedPeer_ = peerLock_ ? peerId : 0;
  if (peerLock_) {
    if (peer_.id != peerId) {
      peer_ = PeerState();
      peer_.id = peerId;
    }
    peer_.known = true;
    if (peerNick && peerNick[0] && !peer_.nick[0]) sanitizeText(peerNick, MAX_NICK, peer_.nick, sizeof peer_.nick);
  }
}

void Messenger::setPeerReplayFloor(uint32_t floor) {
  peerFloor_ = floor;
  peerHigh_ = floor;
  for (auto& s : replay_)
    if (s.used && s.node == lockedPeer_) s.win.setFloor(floor);
}

void Messenger::setOwnPosition(const PosReport& p, double lat, double lon) {
  ownPos_ = p;
  ownFix_ = (p.flags & POS_FIX) != 0;
  ownLat_ = lat;
  ownLon_ = lon;
}

void Messenger::clearPeer() {
  peer_ = PeerState();
  peerLock_ = false;
  lockedPeer_ = 0;
  peerFloor_ = peerHigh_ = 0;
}

uint32_t Messenger::nextCounter() {
  if (counter_ >= reserved_) {
    reserved_ = counter_ + COUNTER_BLOCK;
    if (store_) store_->saveReserved(reserved_);
  }
  return counter_++;
}

size_t Messenger::build(PktType t, uint32_t dst, uint8_t flags, const uint8_t* pl, size_t plLen, uint8_t* buf,
                        size_t cap, uint32_t* ctrOut) {
  Header h;
  h.type = t;
  h.netId = key_.netId;
  h.src = nodeId_;
  h.dst = dst;
  h.counter = nextCounter();
  h.flags = flags;
  if (ctrOut) *ctrOut = h.counter;
  return sealFrame(h, pl, plLen, key_.enc, buf, cap);
}

int Messenger::addHistory(const ChatEntry& e) {
  int slot = histHead_;
  for (auto& o : out_)
    if (o.used && o.histSlot == slot) o.histSlot = -1;
  hist_[slot] = e;
  histHead_ = (histHead_ + 1) % HISTORY_LEN;
  if (histCount_ < HISTORY_LEN) histCount_++;
  return slot;
}

const ChatEntry& Messenger::history(int i) const {
  int oldest = (histHead_ - histCount_ + HISTORY_LEN) % HISTORY_LEN;
  return hist_[(oldest + i) % HISTORY_LEN];
}

int Messenger::historyIndexOf(int ringIdx) const {
  if (ringIdx < 0 || ringIdx >= HISTORY_LEN) return -1;
  int oldest = (histHead_ - histCount_ + HISTORY_LEN) % HISTORY_LEN;
  int idx = (ringIdx - oldest + HISTORY_LEN) % HISTORY_LEN;
  return idx < histCount_ ? idx : -1;
}

void Messenger::addSystemNote(const char* text, uint32_t nowMs) {
  ChatEntry e;
  e.dir = ChatEntry::System;
  e.status = ChatEntry::Info;
  e.timeMs = nowMs;
  sanitizeText(text, MAX_TEXT, e.text, sizeof e.text);
  addHistory(e);
}

void Messenger::pushEvent(EventType t, int idx) {
  if (evCount_ == EVENT_QUEUE) {  // drop oldest
    evHead_ = (evHead_ + 1) % EVENT_QUEUE;
    evCount_--;
  }
  events_[(evHead_ + evCount_) % EVENT_QUEUE] = Event{t, idx};
  evCount_++;
}

bool Messenger::pollEvent(Event& e) {
  if (!evCount_) return false;
  e = events_[evHead_];
  evHead_ = (evHead_ + 1) % EVENT_QUEUE;
  evCount_--;
  return true;
}

int Messenger::pendingOutgoing() const {
  int n = 0;
  for (auto& o : out_) n += o.used ? 1 : 0;
  return n;
}

bool Messenger::sendChat(const char* text, uint32_t now, int64_t utc, bool utcValid) {
  if (!key_.valid || !text) return false;
  ChatMsg m;
  sanitizeText(text, MAX_TEXT, m.text, sizeof m.text);
  if (!m.text[0]) return false;
  OutItem* slot = nullptr;
  int slotIdx = -1;
  for (int i = 0; i < OUTBOX_LEN; i++)
    if (!out_[i].used) { slot = &out_[i]; slotIdx = i; break; }
  if (!slot) return false;
  uint8_t pl[MAX_PAYLOAD];
  size_t n = encodeChat(m, pl, sizeof pl);
  uint32_t dst = peerLock_ ? lockedPeer_ : BROADCAST;
  uint32_t ctr = 0;
  size_t len = build(PktType::Chat, dst, FLAG_ACK_REQ, pl, n, slot->frame, sizeof slot->frame, &ctr);
  if (!len) return false;
  slot->used = true;
  slot->counter = ctr;
  slot->len = len;
  slot->attempts = 0;
  slot->nextTryMs = now;
  outSeq_[slotIdx] = ++outOrder_;
  ChatEntry e;
  e.dir = ChatEntry::Out;
  e.status = ChatEntry::Pending;
  e.counter = ctr;
  e.timeMs = now;
  e.utc = utc;
  e.utcValid = utcValid;
  memcpy(e.text, m.text, sizeof e.text);
  slot->histSlot = addHistory(e);
  return true;
}

void Messenger::startSos(uint32_t now) {
  if (sosActive_) return;
  sosActive_ = true;
  sosAcked_ = false;
  sosSent_ = 0;
  sosCancelLeft_ = 0;
  sosNextMs_ = now;
}

void Messenger::cancelSos(uint32_t now) {
  if (!sosActive_) return;
  sosActive_ = false;
  sosCancelLeft_ = 3;
  sosNextMs_ = now;
}

void Messenger::startPairing(uint32_t now) {
  pairing_ = true;
  pairEndMs_ = now + PAIR_WINDOW_MS;
  pairNextMs_ = now;
}

void Messenger::deferTx(uint32_t now, uint32_t ms) { holdoffUntil_ = now + ms; }

Messenger::ReplaySlot* Messenger::replayFor(uint32_t node, uint32_t now) {
  ReplaySlot* victim = nullptr;
  for (auto& s : replay_) {
    if (s.used && s.node == node) { s.lastMs = now; return &s; }
  }
  for (auto& s : replay_) {
    if (!s.used) { victim = &s; break; }
    if (s.node == lockedPeer_) continue;  // never evict the paired peer
    if (!victim || (int32_t)(s.lastMs - victim->lastMs) < 0) victim = &s;
  }
  if (!victim) victim = &replay_[0];
  *victim = ReplaySlot();
  victim->used = true;
  victim->node = node;
  victim->lastMs = now;
  if (node == lockedPeer_ && peerFloor_) victim->win.setFloor(peerFloor_);
  return victim;
}

void Messenger::queueAck(uint32_t dst, uint32_t ctr, uint8_t type, uint32_t now) {
  AckItem* free = nullptr;
  for (auto& a : acks_) {
    if (a.used && a.dst == dst && a.counter == ctr) return;
    if (!a.used && !free) free = &a;
  }
  if (!free) {
    free = &acks_[0];
    for (auto& a : acks_)
      if ((int32_t)(a.dueMs - free->dueMs) < 0) free = &a;
  }
  free->used = true;
  free->dst = dst;
  free->counter = ctr;
  free->type = type;
  free->dueMs = now + 120 + jitter(100);
}

void Messenger::notePeer(uint32_t src, int16_t rssi, float snr, uint32_t now) {
  if (peerLock_ && src != lockedPeer_) return;
  if (peer_.id != src) {
    peer_ = PeerState();
    peer_.id = src;
  }
  peer_.known = true;
  peer_.heard = true;
  peer_.lastHeardMs = now;
  peer_.rssi = rssi;
  peer_.snr = snr;
  peer_.rxCount++;
}

bool Messenger::onReceive(const uint8_t* frame, size_t len, int16_t rssi, float snr, uint32_t now, int64_t utc,
                          bool utcValid) {
  stats_.rxFrames++;
  Header h;
  if (!decodeHeader(frame, len, h)) { stats_.rxMalformed++; return false; }
  if (!key_.valid || h.netId != key_.netId) { stats_.rxForeignNet++; return false; }
  if (h.src == nodeId_) { stats_.rxMalformed++; return false; }
  uint8_t pl[MAX_PAYLOAD];
  int n = openFrame(frame, len, key_.enc, h, pl, sizeof pl);
  if (n < 0) { stats_.rxBadAuth++; return false; }
  if (h.dst != BROADCAST && h.dst != nodeId_) return false;
  bool pairingHello = pairing_ && h.type == PktType::Hello;
  if (peerLock_ && h.src != lockedPeer_ && !pairingHello) { stats_.rxLockedOut++; return false; }

  ReplaySlot* rs = replayFor(h.src, now);
  if (pairingHello) {
    // User-initiated pairing (60 s window) re-baselines that sender's replay state, so a unit that was
    // reflashed/factory reset (new counter range) can be paired again without the other unit rebooting.
    HelloMsg pm;
    if (decodeHello(pl, (size_t)n, pm) && (pm.pairing == 1 || pm.pairing == 2)) rs->win = ReplayWindow();
  }
  ReplayWindow::Result rr = rs->win.check(h.counter);
  if (rr == ReplayWindow::Result::TooOld) { stats_.rxReplay++; return false; }
  if (rr == ReplayWindow::Result::Duplicate) {
    stats_.rxDuplicate++;
    if (h.flags & FLAG_ACK_REQ) queueAck(h.src, h.counter, (uint8_t)h.type, now);  // our ACK was lost
    return true;
  }
  rs->win.accept(h.counter);
  if (h.src == lockedPeer_ && h.counter > peerHigh_) {
    bool important = h.type != PktType::Beacon || (h.counter - peerFloor_) >= 16;
    peerHigh_ = h.counter;
    if (important) { floorDirty_ = true; peerFloor_ = peerHigh_; }
  }

  switch (h.type) {
    case PktType::Chat: {
      ChatMsg m;
      if (!decodeChat(pl, (size_t)n, m)) { stats_.rxMalformed++; return false; }
      notePeer(h.src, rssi, snr, now);
      ChatEntry e;
      e.dir = ChatEntry::In;
      e.status = ChatEntry::Received;
      e.counter = h.counter;
      e.timeMs = now;
      e.utc = utc;
      e.utcValid = utcValid;
      e.rssi = rssi;
      e.snr = snr;
      memcpy(e.text, m.text, sizeof e.text);
      int slot = addHistory(e);
      if (h.flags & FLAG_ACK_REQ) queueAck(h.src, h.counter, (uint8_t)h.type, now);
      pushEvent(EventType::ChatIn, slot);
      return true;
    }
    case PktType::Ack: {
      AckMsg a;
      if (!decodeAck(pl, (size_t)n, a)) { stats_.rxMalformed++; return false; }
      notePeer(h.src, rssi, snr, now);
      if (a.ackType == (uint8_t)PktType::Chat) {
        for (auto& o : out_) {
          if (o.used && o.counter == a.ackCounter) {
            if (o.histSlot >= 0) {
              hist_[o.histSlot].status = ChatEntry::Delivered;
              hist_[o.histSlot].attempts = o.attempts;
            }
            pushEvent(EventType::ChatDelivered, o.histSlot);
            o.used = false;
            // let the next queued message go out promptly
            for (auto& q : out_)
              if (q.used && q.attempts == 0) q.nextTryMs = now + 50;
            break;
          }
        }
      } else if (a.ackType == (uint8_t)PktType::Sos) {
        if (sosActive_ && !sosAcked_) {
          sosAcked_ = true;
          pushEvent(EventType::SosAcked);
        }
      }
      return true;
    }
    case PktType::Beacon: {
      BeaconMsg b;
      if (!decodeBeacon(pl, (size_t)n, b)) { stats_.rxMalformed++; return false; }
      notePeer(h.src, rssi, snr, now);
      if (peer_.id == h.src) {
        if (b.nick[0]) memcpy(peer_.nick, b.nick, sizeof peer_.nick);
        if (b.pos.flags & POS_FIX) {
          peer_.hasPos = true;
          peer_.posMs = now;
        }
        // keep last good coordinates but always refresh status fields
        PosReport keep = peer_.pos;
        peer_.pos = b.pos;
        if (!(b.pos.flags & POS_FIX) && peer_.hasPos) {
          peer_.pos.latE7 = keep.latE7;
          peer_.pos.lonE7 = keep.lonE7;
          peer_.pos.altM = keep.altM;
        }
      }
      pushEvent(EventType::PeerPosition);
      return true;
    }
    case PktType::Sos: {
      SosMsg s;
      if (!decodeSos(pl, (size_t)n, s)) { stats_.rxMalformed++; return false; }
      notePeer(h.src, rssi, snr, now);
      if (peer_.id == h.src) {
        if (s.nick[0]) memcpy(peer_.nick, s.nick, sizeof peer_.nick);
        if (s.pos.flags & POS_FIX) {
          peer_.pos = s.pos;
          peer_.hasPos = true;
          peer_.posMs = now;
        }
        if (s.active) {
          bool was = peer_.sosActive;
          peer_.sosActive = true;
          peer_.sosSeq = s.seq;
          peer_.sosMs = now;
          if (!was) pushEvent(EventType::SosIn);
        } else if (peer_.sosActive) {
          peer_.sosActive = false;
          pushEvent(EventType::SosCancelled);
        }
      }
      if (s.active && (h.flags & FLAG_ACK_REQ)) queueAck(h.src, h.counter, (uint8_t)h.type, now);
      return true;
    }
    case PktType::Hello: {
      HelloMsg m;
      if (!decodeHello(pl, (size_t)n, m)) { stats_.rxMalformed++; return false; }
      if (pairing_ && (m.pairing == 1 || m.pairing == 2)) {
        pairing_ = false;
        peerLock_ = true;
        lockedPeer_ = h.src;
        peerFloor_ = peerHigh_ = h.counter;
        peer_ = PeerState();
        peer_.id = h.src;
        memcpy(peer_.nick, m.nick, sizeof peer_.nick);
        notePeer(h.src, rssi, snr, now);
        if (m.pairing == 1) {  // they are still searching: confirm directly
          pairConfirmLeft_ = 2;
          pairConfirmDst_ = h.src;
        }
        floorDirty_ = true;
        pushEvent(EventType::PairComplete);
        return true;
      }
      notePeer(h.src, rssi, snr, now);
      if (peer_.id == h.src && m.nick[0]) memcpy(peer_.nick, m.nick, sizeof peer_.nick);
      pushEvent(EventType::PeerHello);
      return true;
    }
  }
  return false;
}

bool Messenger::txAllowed(uint32_t ms, uint32_t now, float frac) {
  if (!budget_) return true;
  if (budget_->allow(ms, now, frac)) return true;
  stats_.budgetDeferrals++;
  return false;
}

uint32_t Messenger::ackTimeoutMs(size_t frameLen, uint8_t attempt) {
  double data = timeOnAirMs(lora_, frameLen);
  double ack = timeOnAirMs(lora_, HEADER_LEN + 5 + TAG_LEN);
  double base = data + ack + 700.0;  // ACK delay (<=220 ms) + radio turnarounds + processing
  double factor = 1.0 + 0.5 * (attempt > 0 ? attempt - 1 : 0);
  return (uint32_t)(base * factor) + jitter((uint32_t)data + 300);
}

size_t Messenger::makePos(uint8_t* out, size_t cap, bool sos, bool active) {
  if (sos) {
    SosMsg m;
    m.pos = ownPos_;
    m.seq = sosSeq_;
    m.active = active ? 1 : 0;
    memcpy(m.nick, nick_, sizeof m.nick);
    return encodeSos(m, out, cap);
  }
  BeaconMsg m;
  m.pos = ownPos_;
  memcpy(m.nick, nick_, sizeof m.nick);
  return encodeBeacon(m, out, cap);
}

size_t Messenger::nextTx(uint32_t now, uint8_t* buf, size_t cap) {
  if (!key_.valid || cap < MAX_FRAME) return 0;
  if (!due(now, holdoffUntil_)) return 0;
  uint8_t pl[MAX_PAYLOAD];
  size_t len = 0;

  // 1. ACKs (highest priority; the peer is waiting)
  AckItem* ack = nullptr;
  for (auto& a : acks_)
    if (a.used && due(now, a.dueMs) && (!ack || (int32_t)(a.dueMs - ack->dueMs) < 0)) ack = &a;
  if (ack) {
    AckMsg m;
    m.ackCounter = ack->counter;
    m.ackType = ack->type;
    size_t n = encodeAck(m, pl, sizeof pl);
    uint32_t toa = (uint32_t)timeOnAirMs(lora_, HEADER_LEN + n + TAG_LEN);
    if (txAllowed(toa, now, 1.0f)) {
      len = build(PktType::Ack, ack->dst, 0, pl, n, buf, cap);
      ack->used = false;
      if (len) goto sent;
    }
  }

  // 2. Pairing
  if (pairConfirmLeft_) {
    HelloMsg m;
    memcpy(m.nick, nick_, sizeof m.nick);
    m.pairing = 2;
    size_t n = encodeHello(m, pl, sizeof pl);
    pairConfirmLeft_--;
    len = build(PktType::Hello, pairConfirmDst_, 0, pl, n, buf, cap);
    if (len) { holdoffUntil_ = now; goto sent; }
  }
  if (pairing_) {
    if (due(now, pairEndMs_)) {
      pairing_ = false;
      pushEvent(EventType::PairTimeout);
    } else if (due(now, pairNextMs_)) {
      HelloMsg m;
      memcpy(m.nick, nick_, sizeof m.nick);
      m.pairing = 1;
      size_t n = encodeHello(m, pl, sizeof pl);
      pairNextMs_ = now + 2000 + jitter(1500);
      len = build(PktType::Hello, BROADCAST, 0, pl, n, buf, cap);
      if (len) goto sent;
    }
  }

  // 3. SOS
  if ((sosActive_ || sosCancelLeft_) && due(now, sosNextMs_)) {
    bool active = sosActive_;
    if (active) sosSeq_++;
    size_t n = makePos(pl, sizeof pl, true, active);
    uint32_t toa = (uint32_t)timeOnAirMs(lora_, HEADER_LEN + n + TAG_LEN);
    if (txAllowed(toa, now, 1.0f)) {
      uint32_t ctr = 0;
      len = build(PktType::Sos, BROADCAST, active ? FLAG_ACK_REQ : 0, pl, n, buf, cap, &ctr);
      if (active) {
        sosCounter_ = ctr;
        sosSent_++;
        uint32_t gap = sosSent_ < 3 ? 5000 : (sosAcked_ ? 30000 : 15000);
        sosNextMs_ = now + gap + jitter(1000);
      } else {
        sosCancelLeft_--;
        sosNextMs_ = now + 3000 + jitter(500);
      }
      if (len) goto sent;
    } else {
      sosNextMs_ = now + 2000;
    }
  }

  // 4. Chat (stop-and-wait, in order)
  {
    int head = -1;
    for (int i = 0; i < OUTBOX_LEN; i++)
      if (out_[i].used && (head < 0 || (int32_t)(outSeq_[i] - outSeq_[head]) < 0)) head = i;
    if (head >= 0 && due(now, out_[head].nextTryMs)) {
      OutItem& o = out_[head];
      if (o.attempts >= MAX_ATTEMPTS) {
        if (o.histSlot >= 0) {
          hist_[o.histSlot].status = ChatEntry::Failed;
          hist_[o.histSlot].attempts = o.attempts;
        }
        pushEvent(EventType::ChatFailed, o.histSlot);
        o.used = false;
        // next message (if any) goes on the next call
      } else {
        uint32_t toa = (uint32_t)timeOnAirMs(lora_, o.len);
        if (txAllowed(toa, now, 0.8f)) {
          if (o.attempts) stats_.retries++;
          o.attempts++;
          if (o.histSlot >= 0) hist_[o.histSlot].attempts = o.attempts;
          o.nextTryMs = now + ackTimeoutMs(o.len, o.attempts);
          memcpy(buf, o.frame, o.len);
          len = o.len;
          goto sent;
        } else {
          o.nextTryMs = now + 5000;
        }
      }
    }
  }

  // 5. Hello at boot
  if (helloPending_) {
    HelloMsg m;
    memcpy(m.nick, nick_, sizeof m.nick);
    size_t n = encodeHello(m, pl, sizeof pl);
    helloPending_ = false;
    len = build(PktType::Hello, BROADCAST, 0, pl, n, buf, cap);
    if (len) goto sent;
  }

  // 6. Beacon
  {
    bool timeDue = beaconSec_ > 0 && due(now, nextBeaconMs_);
    bool smartDue = false;
    if (smartBeacon_ && ownFix_ && (uint32_t)(now - lastBeaconMs_) >= 15000) {
      if (!lastBeaconHadFix_) smartDue = true;  // first fix: tell the peer right away
      else smartDue = distanceM(ownLat_, ownLon_, lastBeaconLat_, lastBeaconLon_) > 50.0;
    }
    if (timeDue || smartDue) {
      size_t n = makePos(pl, sizeof pl, false, false);
      uint32_t toa = (uint32_t)timeOnAirMs(lora_, HEADER_LEN + n + TAG_LEN);
      uint32_t interval = (beaconSec_ ? beaconSec_ : 600) * 1000u;
      if (txAllowed(toa, now, 0.8f)) {
        len = build(PktType::Beacon, BROADCAST, 0, pl, n, buf, cap);
        lastBeaconMs_ = now;
        lastBeaconHadFix_ = ownFix_;
        lastBeaconLat_ = ownLat_;
        lastBeaconLon_ = ownLon_;
        nextBeaconMs_ = now + interval - interval / 10 + jitter(interval / 5);
        if (len) goto sent;
      } else {
        nextBeaconMs_ = now + 10000;
      }
    }
  }
  return 0;

sent:
  stats_.txFrames++;
  if (budget_) budget_->record((uint32_t)timeOnAirMs(lora_, len), now);
  return len;
}

uint32_t Messenger::msUntilWork(uint32_t now) const {
  if (!key_.valid) return 1000;
  uint32_t best = 1000;
  auto consider = [&](uint32_t t) {
    int32_t d = (int32_t)(t - now);
    uint32_t v = d <= 0 ? 0 : (uint32_t)d;
    if (v < best) best = v;
  };
  for (auto& a : acks_)
    if (a.used) consider(a.dueMs);
  if (pairing_ || pairConfirmLeft_) consider(pairConfirmLeft_ ? now : pairNextMs_);
  if (sosActive_ || sosCancelLeft_) consider(sosNextMs_);
  for (auto& o : out_)
    if (o.used) consider(o.nextTryMs);
  if (helloPending_) consider(now);
  if (beaconSec_) consider(nextBeaconMs_);
  return best;
}

}  // namespace wh
