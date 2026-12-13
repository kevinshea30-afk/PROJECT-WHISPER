# Security Policy

## Reporting a vulnerability

**Please do not open a public issue for security problems.**

Report them privately with GitHub's private vulnerability reporting:

1. Go to the [**Security** tab](https://github.com/kevinshea30-afk/PROJECT-WHISPER/security) of this repository.
2. Click **Report a vulnerability**, or use this direct link: <https://github.com/kevinshea30-afk/PROJECT-WHISPER/security/advisories/new>.
3. Describe what you found, how to reproduce it, and what you think the impact is. Please leave out real personal
   data (passphrases, positions, serial numbers).

This is a small personal project maintained in spare time. You can expect an acknowledgement within about a week and a
fix or a clear answer as soon as reasonably possible. Reporters are credited in the release notes unless they prefer not to be.

## Scope

* The cryptography and protocol in `lib/core` (key derivation, AES-GCM framing, nonce construction, replay protection,
  pairing): anything that lets an attacker read, forge, replay or suppress messages, or fake an SOS.
* Parsing of untrusted radio and GNSS data (frame and payload decoders, NMEA parser): crashes, memory corruption.
* The flashing scripts (`scripts/flash.sh`, `scripts/flash-via-pi.sh`): command injection, unsafe use of `sudo` or SSH.

Known and documented limitations (not vulnerabilities): no forward secrecy; the header metadata is visible on air; the
derived key is stored without flash encryption, so physical access to a unit exposes it; weak passphrases can be brute-forced
offline. See *Security design* in the README.

## Supported versions

Only the latest release (and the `main` branch) receives fixes.
