# Contributing to WHISPER

Thanks for wanting to help! This is a small hobby project, so contributions of any size are welcome: bug reports
(especially from real hardware), documentation fixes, tests and code.

By taking part you agree to follow the [Code of Conduct](CODE_OF_CONDUCT.md).
Security problems: please follow [SECURITY.md](SECURITY.md) instead of opening an issue.

## Reporting a bug or asking for a feature

Open an [issue](https://github.com/kevinshea30-afk/PROJECT-WHISPER/issues/new/choose) and fill in the template. The more detail the better: host (Cardputer or
Cardputer-Adv), cap (LoRa-1262 / LoRa868), firmware version (SET > ABOUT), the boot log lines and what the SYS screen shows.
**Remove personal data first**: positions from your logs, your passphrase or KEY ID, serial numbers, MAC addresses.

## Working on the code

1. Fork the repository and create a branch from `main`.
2. Make your change, keeping it focused.
3. Run the checks:

```bash
pip install platformio
sudo apt install libmbedtls-dev g++ python3-pil   # PC tests and screenshot renderer
pio run -e cardputer          # firmware must build without new warnings in project code (CI does this)
pio test -e native            # PC unit tests (CI does this)
tools/render/render.sh docs/screenshots   # if you changed the UI
```

* Protocol, crypto or parsing changes belong in `lib/core` and need unit tests in `test/test_core`.
* Changing the frame format or key derivation breaks compatibility with units running older firmware. Bump the protocol
  version and say so clearly in the pull request.
* UI changes: re-render the screenshots and include the updated PNGs. Keep everything readable at 240×135.
* Radio changes must stay within the documented legal limits (see *Radio and legal* in the README).
* Never commit real passphrases, positions, MAC addresses or serial numbers. Use the public demo values in the tests.

4. Open a pull request and fill in the template. CI must be green before merging.

## License

Contributions are released under the project's [MIT License](LICENSE).
