# Changelog

All notable changes to WHISPER are listed here. The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/)
and versions follow [Semantic Versioning](https://semver.org/).

## [1.0.1] - 2026-12-13
### Fixed
* Display was in portrait on real hardware (reported on a Cardputer-Adv + Cap LoRa-1262): the 240x135 UI appeared rotated
  90 degrees in a strip on the right side of the screen. v1.0.0 called `M5.Display.setRotation(1)`, following the older
  M5Cardputer examples, but the pinned M5GFX describes the Cardputer panels as 135x240 with offset_rotation 1, so rotation 0
  is already landscape. Whisper now selects whichever rotation gives a landscape screen, on the Cardputer-Adv and the
  original Cardputer alike. Boot log, screens, SOS alarm and backlight use the same framebuffer path, so all are fixed.

## [1.0.0] - 2026-12-13
First release. Built and unit-tested; **not yet tested on real hardware**.

### Added
* Encrypted keyboard chat (AES-256-GCM, PBKDF2 passphrase key, KEY ID fingerprint) with ACKs, 5 retries, in-order delivery,
  duplicate suppression and a 32-message history.
* GPS buddy beacon with distance, bearing, a course-relative compass, last heard, RSSI/SNR, partner battery and satellites;
  timed and smart (movement) beacons.
* SOS: hold Ctrl+Alt+S for 2 s; repeating position frames; receiver alarm (full volume, flashing screen, distance and
  bearing); cancel the same way.
* Pairing with peer lock; replay protection that survives reboots; random counter start on a fresh unit; pairing re-baselines
  replay state after a reflash.
* Hardware auto-detection: Cardputer vs Cardputer-Adv, Cap LoRa-1262 (PI4IOE5V6408 at 0x43, P0 drives the RF switch) vs Cap
  LoRa868, SX1262 self-test with noise floor; manual override.
* Radio plans: US915 (500 kHz, 8 channels, default 915.0 MHz), US915-N (125 kHz, experimental), EU868 (869.525 MHz);
  LONG / BALANCED / FAST presets; per-region power caps; 10 %/hour airtime budget.
* microSD logging: chat.csv, pos.csv, daily GPX track (always valid); works without a card.
* Retro terminal UI: green / amber / white phosphor themes, bitmap fonts, box-drawing frames, block cursor, scanlines,
  boot log, retro sound effects; six screens plus pairing, key entry and SOS overlays.
* Settings in NVS, backlight dim/off, help screen, factory reset.
* 41 PC unit tests (RFC/NIST crypto vectors, framing, protocol loopback simulations, NMEA, geo, airtime, time/DST, logs).
* Off-device screenshot renderer, release script, `flash.sh` (Ubuntu) and `flash-via-pi.sh` (remote flashing over SSH).

[1.0.1]: https://github.com/kevinshea30-afk/PROJECT-WHISPER/releases/tag/v1.0.1
[1.0.0]: https://github.com/kevinshea30-afk/PROJECT-WHISPER/releases/tag/v1.0.0
