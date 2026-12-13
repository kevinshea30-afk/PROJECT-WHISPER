# WHISPER v1.0.1

[![License: MIT](https://img.shields.io/github/license/kevinshea30-afk/PROJECT-WHISPER)](LICENSE) [![Latest release](https://img.shields.io/github/v/release/kevinshea30-afk/PROJECT-WHISPER)](https://github.com/kevinshea30-afk/PROJECT-WHISPER/releases/latest) ![Platform: ESP32-S3](https://img.shields.io/badge/platform-ESP32--S3-blue) [![CI](https://github.com/kevinshea30-afk/PROJECT-WHISPER/actions/workflows/ci.yml/badge.svg)](https://github.com/kevinshea30-afk/PROJECT-WHISPER/actions/workflows/ci.yml) ![Status: awaiting hardware test](https://img.shields.io/badge/status-v1.0.1%20first%20hardware%20feedback%20applied-yellow)

**Encrypted off-grid LoRa messenger, GPS buddy beacon and SOS beacon** for two (or more) **M5Stack Cardputer-Adv**
units fitted with the **M5Stack Cap LoRa-1262** or **Cap LoRa868** (SX1262 LoRa + GNSS). No phone, no internet, no
cell network: type on the Cardputer keyboard, see your partner's distance and direction, and raise a loud SOS alarm
on the other unit with your position. All in a retro green-phosphor terminal UI.

<p align="center">
  <img src="docs/screenshots/green-00-boot.png" width="32%" alt="Boot log"> <img src="docs/screenshots/green-01-chat.png" width="32%" alt="Chat"> <img src="docs/screenshots/green-02-nav.png" width="32%" alt="Navigation">
  <img src="docs/screenshots/green-10-sos-alarm-a.png" width="32%" alt="Incoming SOS alarm"> <img src="docs/screenshots/amber-03-gps.png" width="32%" alt="GPS (amber theme)"> <img src="docs/screenshots/white-05-settings.png" width="32%" alt="Settings (white theme)">
</p>

*Screens are rendered off-device by the real UI code (`tools/render/render.sh`) at 3x. The demo position is a public
landmark (Grand Canyon Village), not anyone's location.*

> [!WARNING]
> **Never power a unit on without its antenna attached.** Transmitting into an open antenna port can damage the
> SX1262's power amplifier. Whisper transmits within seconds of booting (hello and beacons).

> [!NOTE]
> v1.0.1 compiles cleanly, passes 41 automated tests (crypto, framing, protocol, NMEA, geo and more) and every screen has
> been rendered and checked. Hardware testing has started: v1.0.0 was flashed on a Cardputer-Adv + Cap LoRa-1262, where it
> booted but drew the UI in portrait; v1.0.1 fixes that. Radio, GPS, SD and the other features are not confirmed on hardware
> yet. See [Known limitations](#known-limitations).

## Contents
* [Features](#features) · [Hardware](#hardware) · [Install](#install) · [First-time setup](#first-time-setup)
* [Using Whisper](#using-whisper) (keys, screens, chat, navigation, SOS, logs, settings)
* [Radio and legal](#radio-and-legal) · [Security design](#security-design) · [How it works](#how-it-works)
* [Building from source](#building-from-source) · [Known limitations](#known-limitations)

## Features
* **Keyboard chat** up to 160 characters, delivered in order with ACKs and up to 5 tries (back-off scaled to airtime). Duplicates are
  dropped, and a lost ACK is re-sent. Status per message: sending spinner, ✓ delivered, ✗ not delivered. 32-message history.
* **GPS buddy beacon**: distance and bearing to the other unit, a compass relative to your own course (or true north
  when you stand still), last heard, RSSI/SNR, their battery and sats, your own fix, satellites, HDOP and battery.
  Timed beacons (15 s to 10 min, or off) plus a *smart beacon* when you move more than 50 m.
* **SOS**: hold **Ctrl+Alt+S for 2 s**. It repeats with your position (at 0, 5 and 10 s, then every 15 s; every 30 s once
  acknowledged) until you cancel the same way. The receiving unit takes over the screen with a flashing alarm, a loud alarm
  tone (even when sound is switched off), distance and bearing to the sender. Any key silences it; NAV then points at them.
* **Encryption**: AES-256-GCM with a key derived from a shared passphrase (PBKDF2-HMAC-SHA256, 4096 rounds), a 16-bit
  network ID, per-frame counters with replay protection that survives reboots, and *pairing* that locks a unit to its partner.
* **Hardware auto-detect** at boot: host (Cardputer / Cardputer-Adv), LoRa cap variant (LoRa-1262 via its PI4IOE5V6408
  I/O expander, otherwise LoRa868), an SX1262 self-test with noise floor, GNSS and microSD. Manual override in settings.
* **Regions and presets**: US915 (default, 902–928 MHz), US915-N (narrowband, experimental) and EU868, each with
  LONG / BALANCED / FAST presets, 8 US channels, TX power limits per region and a 10 %/hour airtime budget.
* **microSD logging** (optional): `chat.csv`, `pos.csv` and a daily GPX track that stays valid after every point. Without a
  card everything keeps working.
* **Retro terminal UI**: green P1 phosphor (default), amber P3 or white P4, X11 bitmap fonts, box-drawing frames, a blinking
  block cursor, optional scanlines, a boot log ("SX1262 SELF-TEST ... OK"), and retro chirps for messages, delivery, pairing and SOS.
* **Settings in NVS** (flash): callsign, key, region, preset, channel, power, beacon, units, time zone with US DST, theme,
  brightness, screen dim/off timers, sound, logging, cap override. The passphrase itself is never stored.

## Hardware
| Part | Notes |
|---|---|
| **M5Stack Cardputer-Adv** (Stamp-S3A, ESP32-S3FN8, 8 MB flash) | Required for LoRa: the caps plug into its 14-pin EXT **Cap-Bus**. |
| **M5Stack Cap LoRa-1262** or **Cap LoRa868** | SX1262 LoRa + GNSS (NMEA). The LoRa-1262 adds a PI4IOE5V6408 I/O expander whose P0 enables the RF switch. |
| Antenna | Supplied with the cap. **Tuned for 868 MHz**, so at 915 MHz expect noticeably reduced range (mismatch loss). A 915 MHz antenna improves US range. |
| microSD card (optional) | FAT32. Logging only. |

The original **Cardputer** (non-Adv) has no Cap-Bus, and its keyboard matrix uses the same GPIOs as the cap. Whisper still
boots on it (UI, settings and help) but reports *NO CAP BUS* and never drives those pins.

### Pin map
| Function | GPIO |
|---|---|
| SX1262 NSS / DIO1 (IRQ) / RST / BUSY | G5 / G4 / G3 / G6 |
| SPI SCK / MOSI / MISO (shared with microSD, SD CS = G12) | G40 / G14 / G39 |
| GNSS host RX / TX, NMEA 115200 8N1 | G15 / G13 |
| Internal I2C SDA / SCL (keyboard TCA8418 @0x34, PI4IOE5V6408 @0x43) | G8 / G9 |
| Display ST7789V2 BL / RST / RS / DAT / SCK / CS | G38 / G33 / G34 / G35 / G36 / G37 |
| Speaker I2S (ES8311 codec) BCK / WS / DATA | G41 / G43 / G42 |
| Battery ADC | G10 |

SX1262 settings from M5Stack's example: TCXO 3.0 V, LDO regulator, DIO2 as RF switch, 140 mA current limit.
Sources: M5Stack docs for [Cap LoRa-1262](https://docs.m5stack.com/en/cap/Cap_LoRa-1262), [Cap LoRa868](https://docs.m5stack.com/en/cap/Cap_LoRa868),
[Cardputer-Adv](https://docs.m5stack.com/en/core/Cardputer-Adv) and the [Cap LoRa Arduino example](https://docs.m5stack.com/en/arduino/projects/cap/cap_lora868),
plus the M5Unified source (board detection, PI4IOE5V6408 driver).

### How variant detection works
1. **Host**: M5Unified's `M5.getBoard()` tells Cardputer from Cardputer-Adv.
2. **Expander probe** (Adv only): read register 0x01 of I2C address **0x43** on the internal bus. A reply with manufacturer
   bits `101` means a **PI4IOE5V6408**, so the cap is a **LoRa-1262**. Whisper then sets P0 as an output, disables its
   high-impedance mode and drives it **high** to enable the RF switch, exactly like M5Stack's example.
3. No expander means **LoRa868** (or no cap). The **SX1262 self-test** settles it: RadioLib resets the chip and checks it
   answers over SPI, then Whisper measures the RX noise floor. Failure means "no cap / not detected".
4. **Override**: SET > LORA CAP = AUTO / 1262 / 868 / NONE (applied at the next boot).

The boot log and the SYS screen show the host, the cap, the expander result, the RF switch state and the self-test result.

## Install
Download the [latest release](https://github.com/kevinshea30-afk/PROJECT-WHISPER/releases/latest). Full step-by-step instructions are in **[INSTALL.md](INSTALL.md)**.

**Ubuntu / Debian, one command** (installs esptool for your user if needed, finds the port, handles the `dialout` group):
```bash
chmod +x flash.sh && ./flash.sh
```
**Through a Raspberry Pi** (e.g. a Pi that stays plugged in somewhere, reachable over SSH or Tailscale):
```bash
./flash-via-pi.sh --host raspberrypi.local --user pi
```
**Download mode**: power switch OFF → hold **G0** → plug in USB-C → release G0.

| Image | Offset |
|---|---|
| `whisper-v1.0.1-merged.bin` (everything; also resets settings) | 0x0 |
| `…-bootloader.bin` / `…-partitions.bin` / `…-boot_app0.bin` / `…-firmware.bin` | 0x0 / 0x8000 / 0xe000 / 0x10000 |

## First-time setup
Do this on **both** units:
1. Attach the antenna, switch on. Watch the boot log: host, cap, `SX1262 SELF-TEST OK`, GNSS, microSD.
2. **SET > CALLSIGN**: a short name (up to 12 characters), e.g. `ALPHA` / `BRAVO`.
3. **SET > SHARED KEY**: the **same passphrase** on both units (8–63 characters; a long random phrase is best). Both units
   must then show the same **KEY ID** (e.g. `7F3A-91C2`).
4. Check **REGION / PRESET / CHANNEL** match (defaults: US915, BALANCED, channel 4 = 915.0 MHz).
5. **SET > PAIR**, press **Enter on both units within 60 s**. They find each other and lock to each other (*PEER LOCK*).
6. Send a test message. Go outside to get a GPS fix (first fix can take a few minutes).

## Using Whisper
### Keys
| Key | Action |
|---|---|
| **Tab** / **Shift+Tab** | Next / previous screen |
| **Fn+1 … Fn+6** | Jump to CHAT, NAV, GPS, SYS, SET, HELP |
| **Fn+;** / **Fn+.** | Up / down (scroll, move in settings) |
| **Fn+,** / **Fn+/** | Left / right (change a setting) |
| **Enter** | Send / select / confirm |
| **Fn+`** or the **G0** button | Back / escape |
| **Ctrl+Alt+S** (hold 2 s) | Start SOS, or cancel your SOS |
| Any key | Silence an incoming SOS alarm (and wake the screen) |

### Screens
| # | Screen | What it shows |
|---|---|---|
| 1 | **CHAT** | Conversation with delivery marks, RSSI of received messages, input line with a blinking block cursor |
| 2 | **NAV** | Big compass arrow to your partner (relative to your course when moving), distance, bearing, last heard, RSSI/SNR, their battery |
| 3 | **GPS** | Your fix: lat/lon, altitude, speed, course, satellites used/in view, HDOP, UTC and local time |
| 4 | **SYS** | Host and cap, SX1262 self-test and noise floor, radio plan, KEY ID and network ID, node ID, microSD, airtime used, dropped-frame counters, uptime, firmware version |
| 5 | **SET** | All settings (see below) |
| 6 | **HELP** | Quick reference |

The top bar shows the screen tabs, GPS satellites, link bars (partner signal and recency), battery and a clock; the bottom bar shows hints, toasts and SOS banners.

<p align="center">
  <img src="docs/screenshots/green-04-sys.png" width="32%" alt="SYS"> <img src="docs/screenshots/green-08-pair.png" width="32%" alt="Pairing"> <img src="docs/screenshots/green-09-sos-hold.png" width="32%" alt="SOS hold">
</p>

### SOS
* **Send**: hold Ctrl+Alt+S; a progress bar fills for 2 s, then SOS starts. Your unit sends an SOS frame with your
  position at once, again after 5 and 10 s, then every 15 s (every 30 s after the other unit acknowledges). The bottom bar
  shows `SOS TX #n` and whether it was acknowledged.
* **Cancel**: hold Ctrl+Alt+S again. A cancel frame is sent three times.
* **Receive**: full-screen flashing alarm with the sender's distance and bearing and a loud repeating alarm, which plays at full volume
  even with sound switched off. Any key silences it and opens NAV, which keeps pointing at the sender.
  The alarm stops by itself if the sender cancels.

### Logs (microSD)
| File | Content |
|---|---|
| `/whisper/chat.csv` | Every message in and out (time, direction, callsign, status, RSSI, SNR, text) and system events (SOS, pairing, key change) |
| `/whisper/pos.csv` | Your position once a minute and every position report from your partner, with distance and bearing |
| `/whisper/track-YYYYMMDD.gpx` | Your track (a point every 10 s when you moved 10 m, at least once a minute), valid GPX after every point |

Each line is written and the file closed immediately, so pulling the card or a flat battery loses at most one line. No
card, or a write error, simply pauses logging (SYS shows the state; *SELF TEST* re-mounts the card).

### Settings
CALLSIGN · SHARED KEY · PAIR · PEER LOCK · REGION · PRESET · CHANNEL · TX POWER · BEACON · SMART BCN · UNITS (imperial/metric) ·
UTC OFFSET · US DST · THEME (green/amber/white) · SCANLINES · BRIGHTNESS · DIM AFTER · SCREEN OFF · SOUND · VOLUME · KEY CLICK ·
SD LOGGING · LORA CAP (auto/1262/868/none, at next boot) · SELF TEST · FACTORY RESET · ABOUT

Defaults: callsign WHISPER, US915 BALANCED channel 4, 20 dBm, beacon 60 s + smart beacon, imperial, UTC−5 with US DST,
green theme with scanlines, dim after 30 s, screen off after 5 min, sound on.

**Low-power behaviour**: CPU at 160 MHz, the screen only redraws changed strips (10 fps max), the backlight dims and then
switches off when idle (any key wakes it; the waking key isn't typed). Incoming messages and SOS wake the screen. The radio
stays in receive so nothing is missed.

## Radio and legal
| Region | Frequency | Bandwidth | LONG / BALANCED / FAST | Max power | Notes |
|---|---|---|---|---|---|
| **US915** (default) | 903.0 + 3.0·n MHz, n = 0–7 (default 915.0) | 500 kHz | SF12 / SF11 / SF9 | 22 dBm | Digital modulation (DTS) |
| US915-N | same channels | 125 kHz | SF11 / SF10 / SF8 | 14 dBm | Experimental, see below |
| EU868 | 869.525 MHz | 125 kHz | SF11 / SF10 / SF8 | 22 dBm | 869.4–869.65 MHz sub-band, 10 % duty |

All: coding rate 4/5, 16-symbol preamble, CRC, explicit header, private sync word 0x12. Typical airtime of a 60-character
message: about 0.45 s (US BALANCED), 0.85 s (US LONG), 0.14 s (US FAST); about 2 s at EU868 BALANCED. Every region is limited to 10 % airtime per hour
by the firmware; ACKs and SOS may use the full budget, chat and beacons 80 % of it.

* **US (FCC Part 15)**: no licence needed. A single fixed channel only qualifies under §15.247 as a *digital
  modulation* system, which needs a 6 dB bandwidth of at least 500 kHz. That is why the US default uses 500 kHz rather
  than the more common 125 kHz. TX power is capped at 22 dBm (well under the 30 dBm limit) and the power spectral density
  stays under 8 dBm/3 kHz. **US915-N** (125 kHz) gives better sensitivity but does not hop frequencies, so it is offered only as an
  experimental, low-power (14 dBm) option; use it at your own risk.
* **EU**: 869.525 MHz with 10 % duty cycle (ETSI EN 300 220, sub-band 869.40–869.65 MHz, 500 mW ERP).
* **Not amateur radio**: Whisper encrypts everything, which amateur (ham) rules prohibit. Use it under the licence-free rules
  above, not under a ham licence.
* You are responsible for using the right region for your country and a suitable antenna.

## Security design
* **Key**: PBKDF2-HMAC-SHA256 (4096 iterations, fixed salt `WHISPER/v1/kdf`) turns the passphrase into a master key.
  HMAC-derived sub-keys: the AES-256 key, a 16-bit **network ID** and a 4-byte **KEY ID** fingerprint for comparing units.
  Only the derived values are stored; the passphrase is never saved and its input buffer is zeroed after use.
* **Frames**: 16-byte header (version/type, network ID, source, destination, counter, flags) sent in the clear and
  authenticated as AES-GCM associated data; payload encrypted with **AES-256-GCM**, 96-bit tag. Nonce = source ID | counter |
  network ID | type. Frames with a wrong key, a forged or modified header, or an unknown network are dropped silently.
* **Replay protection**: 64-frame sliding window per sender. Counters are reserved in blocks of 256 in flash so they never
  repeat after a reboot. The partner's highest counter is stored too. A fresh unit (first boot, factory reset or full reflash)
  starts at a random counter, so re-entering the same passphrase can practically never reuse a nonce.
* **Pairing** (60 s window, both units) locks each unit to its partner's node ID. Frames from other nodes with the same key
  are then ignored. Pairing also re-baselines the partner's replay state, so a reflashed unit can be paired again.
* **Limits**: no forward secrecy (anyone who learns the passphrase can decrypt recorded traffic); the header (network ID,
  node IDs, counter, packet type) and frame sizes and timing are visible to anyone listening; the derived key sits
  unencrypted in the ESP32-S3 flash (flash encryption is not enabled), so someone holding a unit can extract it. A weak
  passphrase can be brute-forced offline from captured frames. **Use a long random passphrase.**

Details of the frame formats are in [docs/PROTOCOL.md](docs/PROTOCOL.md).

## How it works
* `lib/core`: hardware-independent and unit-tested on the PC: crypto (mbedTLS), frame codecs and replay window,
  the protocol engine (`wh_messenger`: ACK/retry, ordering, SOS, pairing, beacons, airtime budget), NMEA parser, geo
  maths, LoRa time-on-air, radio plans, time/DST, CSV/GPX formatting, settings serialization, sound patterns.
* `lib/ui`: the retro UI. It draws into its own 240×135 RGB565 framebuffer with X11 *misc-fixed* bitmap fonts (public domain),
  so the device and the PC screenshot renderer produce identical pixels.
* `src/`: device glue (M5Unified / M5Cardputer, RadioLib SX1262 driver, GNSS UART, microSD, NVS, keyboard, speaker, backlight).

## Building from source
```bash
pip install platformio
pio run -e cardputer                 # firmware (.pio/build/cardputer/firmware.bin)
sudo apt install libmbedtls-dev      # once, for the PC tests and the renderer
pio test -e native                   # 41 unit tests on the PC
tools/render/render.sh docs/screenshots   # re-render the screenshots (needs g++, python3-pil)
tools/make_release.sh out            # bins + merged image + SHA256SUMS + the flash scripts
```
The flashing scripts live in `scripts/` (`flash.sh`, `flash-via-pi.sh`) and are attached to every release.
Pinned versions: espressif32 6.9.0 (Arduino core 2.0.17), M5Unified 0.3.1, M5GFX 0.3.1, M5Cardputer 1.1.1, RadioLib 7.8.1.
The one remaining compiler warning comes from inside RadioLib (a note about USB-CDC debug output) and is harmless.

## Known limitations
* **Hardware testing is only beginning.** v1.0.0 booted on a Cardputer-Adv + Cap LoRa-1262 and showed the portrait-display
  bug fixed in v1.0.1. The radio link, GNSS, keyboard, speaker, SD logging and cap detection still need confirming on
  devices. Expect further v1.0.x fixes.
* The self-test checks that the SX1262 answers and measures the noise floor. It can't check the transmit path or the
  antenna; a range test with two units is the real test.
* The supplied antenna is tuned for 868 MHz; US range will be shorter than in Europe.
* Two-unit design: chat and pairing target one partner. More units on the same key will all see beacons and SOS, but the
  NAV screen tracks one partner.
* No listen-before-talk; collisions are handled by ACK/retry with random back-off.
* A full flash with the merged image erases the settings (callsign, key, pairing). Use `flash.sh --keep-settings` to upgrade.

## License
[MIT](LICENSE) © 2026 Kevin Shea. Fonts: X11 misc-fixed (public domain). Libraries keep their own licences
(M5Unified/M5GFX/M5Cardputer: MIT, RadioLib: MIT, mbedTLS: Apache-2.0 via the ESP32 core).

Part of [PROJECT ISIS](https://github.com/kevinshea30-afk/PROJECT-ISIS).
