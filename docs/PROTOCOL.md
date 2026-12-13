# WHISPER over-the-air protocol (v1)

All integers are little-endian. One LoRa packet carries one frame (max 255 bytes).

## Frame
| Offset | Size | Field |
|---|---|---|
| 0 | 1 | version (high nibble, = 1) · packet type (low nibble) |
| 1 | 2 | network ID (derived from the key) |
| 3 | 4 | source node ID (derived from the ESP32 eFuse MAC) |
| 7 | 4 | destination node ID (`0xFFFFFFFF` = everyone) |
| 11 | 4 | counter (per source, never reused) |
| 15 | 1 | flags (bit 0 = ACK requested) |
| 16 | n | AES-256-GCM ciphertext of the payload (n ≤ 227) |
| 16+n | 12 | GCM tag (96 bit) |

* The 16-byte header is the GCM *associated data*; changing any header bit makes the frame fail authentication.
* Nonce (12 bytes) = source (4) · counter (4) · network ID (2) · version/type (1) · `0x57`.
* Frames for another network ID are dropped before decryption; frames that fail the tag are dropped silently.

## Keys
```
master  = PBKDF2-HMAC-SHA256(passphrase, "WHISPER/v1/kdf", 4096 iterations, 32 bytes)
enc     = HMAC-SHA256(master, "enc")            -> AES-256 key
netId   = first 2 bytes of HMAC-SHA256(master, "net")
keyId   = first 4 bytes of HMAC-SHA256(master, "fpr")   (shown as ABCD-1234)
```

## Packet types and payloads
| Type | Name | Payload | ACK |
|---|---|---|---|
| 1 | HELLO | pairing (1: 0 = none, 1 = searching, 2 = confirm) · nick | no |
| 2 | CHAT | text, 1–160 bytes (printable ASCII / ISO 8859-1) | yes |
| 3 | ACK | acknowledged counter (4) · acknowledged type (1) | – |
| 4 | BEACON | position (18) · nick | no |
| 5 | SOS | position (18) · sequence (2) · active (1) · nick | while active |

**nick** = length (1) + up to 12 characters. **position** (18 bytes): latitude ·1e7 (int32), longitude ·1e7 (int32),
altitude m (int16), course 0.01° (uint16), speed 0.1 km/h (uint16), satellites (1), flags (1: bit0 fix, bit1 course valid),
battery % (1, 255 = unknown), HDOP ·10 (1, 255 = unknown).

## Behaviour
* **Priority**: ACK > pairing HELLO > SOS > chat > boot HELLO > beacon.
* **Chat**: one message in flight at a time (in order, up to 8 queued), 5 attempts. The timeout grows with the airtime of the
  frame plus random back-off. The receiver ACKs duplicates again but shows them only once.
* **SOS**: sent at 0, 5 and 10 s, then every 15 s (30 s once acknowledged); cancel = three frames with active = 0.
* **Beacon**: every N seconds (setting), plus a smart beacon after > 50 m movement, at least 15 s apart.
* **Pairing**: both sides send HELLO(pairing = 1) for up to 60 s; the first valid HELLO from the other side completes
  pairing (answering with HELLO(pairing = 2)) and locks the unit to that node ID.
* **Replay**: 64-entry sliding window per sender; counters at or below the stored floor of the paired peer are rejected
  after a reboot. Own counters are reserved 256 at a time in NVS; a fresh NVS starts at a random counter in [1, 2^30].
* **Airtime budget**: 10 % of each rolling hour; chat and beacons may use 80 % of it, ACKs and SOS all of it.
