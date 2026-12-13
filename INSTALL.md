# Installing WHISPER

You need: an **M5Stack Cardputer-Adv** with a **Cap LoRa-1262** or **Cap LoRa868** (antenna attached!), a USB-C
**data** cable, and the files from the [latest release](https://github.com/kevinshea30-afk/PROJECT-WHISPER/releases/latest):
`whisper-v1.0.1-merged.bin`, the four separate `.bin` files, `SHA256SUMS`, `flash.sh` and `flash-via-pi.sh`.
Put them all in one folder.

> [!WARNING]
> Never switch a unit on without its antenna. Whisper starts transmitting a few seconds after boot.

## Download mode (needed for every method)
1. Slide the Cardputer's **power switch OFF**.
2. Press and **hold the G0 button**.
3. While holding G0, **plug the USB-C cable** into the Cardputer (other end into the computer or Pi).
4. **Release G0**. The screen stays dark; that is normal.

## Method A: Ubuntu / Debian computer (`flash.sh`)
```bash
cd ~/Downloads/whisper            # the folder with the release files
chmod +x flash.sh
./flash.sh
```
The script:
1. verifies the files against `SHA256SUMS`;
2. uses an existing esptool v4+, or installs one **for your user only** (with `pipx` if you have it, otherwise a Python
   venv in `~/.local/share/whisper-flash/venv`; if `python3-venv` is missing it offers `sudo apt install python3-venv`);
3. prints the download-mode steps, waits for you, and finds the new `/dev/ttyACM*` port (Espressif USB ID `303a`);
4. if your user can't open the port, it offers to add you to the **dialout** group (`sudo usermod -aG dialout $USER`,
   takes effect after logging out and in) and to flash this once with `sudo`;
5. flashes `whisper-v1.0.1-merged.bin` at `0x0` and resets the board.

Options: `--port /dev/ttyACM0`, `--keep-settings` (upgrade without losing callsign/key/pairing), `--erase` (wipe all flash first),
`--yes` (no questions), `--help`.

Then unplug, **attach the antenna**, switch on. Repeat for the second unit.

## Method B: through a Raspberry Pi (`flash-via-pi.sh`)
Useful when the Cardputers are next to a Pi rather than your computer. Run the script on any Linux machine with SSH access
to the Pi (key-based login), for example over Tailscale:
```bash
chmod +x flash-via-pi.sh
./flash-via-pi.sh --host raspberrypi.local --user pi              # LAN example
./flash-via-pi.sh --host mypi.example-tailnet.ts.net --user pi    # Tailscale MagicDNS example
./flash-via-pi.sh --host mypi.local --user pi --prepare-only      # only set up the Pi
```
What it does:
1. checks SSH to the Pi and that Python 3 is there;
2. creates `~/whisper-flash/venv` on the Pi and installs esptool into it (at low CPU priority; nothing else on the Pi is
   touched: no system packages, no services, no configuration);
3. copies the images to `~/whisper-flash/images` and verifies the checksums **on the Pi**;
4. asks you to plug a Cardputer **in download mode** into the Pi's USB data port, finds it, and flashes it;
5. offers to flash the next unit. A Pi Zero has only one USB data port, so the units go one after the other.

On a **Pi Zero 2 W** use the micro-USB port marked **USB** (not PWR IN) with a micro-USB-OTG to USB-C cable or adapter.
If the Pi user isn't in the `dialout` group, the script says so and can use passwordless `sudo` if available.
Options: `--identity ~/.ssh/key`, `--keep-settings`, `--erase`, `--port /dev/ttyACM0`, `--yes`.

## Method C: by hand with esptool (any OS)
```bash
pip install esptool
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash -z 0x0 whisper-v1.0.1-merged.bin
# or, keeping settings:
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash -z --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0 whisper-v1.0.1-bootloader.bin 0x8000 whisper-v1.0.1-partitions.bin \
  0xe000 whisper-v1.0.1-boot_app0.bin 0x10000 whisper-v1.0.1-firmware.bin
```
On Windows the port is `COM3` or similar; on macOS `/dev/cu.usbmodem…`. A browser flasher based on esptool-js
(Chrome/Edge, Web Serial) also works: write the merged image at offset `0x0`.

## After flashing
* The merged image also wipes the **settings area**: set **CALLSIGN** and **SHARED KEY** again and **PAIR** both units
  (see the README, *First-time setup*). `--keep-settings` avoids that for upgrades.
* Check the boot log: `CAP LORA-1262` (or `LORA868`), `RF SWITCH (P0) ON` (LoRa-1262), `SX1262 SELF-TEST OK`.

## Troubleshooting
| Problem | Fix |
|---|---|
| No `/dev/ttyACM*` appears | Use a cable that carries data; repeat download mode (switch OFF, hold G0 while plugging in). |
| `Permission denied` on the port | `sudo usermod -aG dialout $USER`, then log out and in (or let the script flash once with sudo). |
| `port is busy` / random disconnects | `sudo systemctl stop ModemManager` while flashing. |
| Screen stays dark after flashing | It's still in download mode: unplug, switch ON, or press reset. |
| `SX1262 SELF-TEST FAIL` | Reseat the cap (power off first). If it's a LoRa-1262 showing `LORA868`, the expander wasn't found: check the cap is fully seated. You can force the type in SET > LORA CAP. |
| `NO CAP BUS` | That's an original Cardputer. LoRa needs the Cardputer-Adv. |
| GNSS `NO DATA` | Wait a few seconds after boot, check the cap is seated. Get a fix outdoors with a clear sky view. |
| The two units don't hear each other | Same **KEY ID**, region, preset and channel on both? Antennas on? Run **PAIR** on both within 60 s. |
| Messages stopped after reflashing one unit | Re-pair both units (SET > PAIR on both). |
