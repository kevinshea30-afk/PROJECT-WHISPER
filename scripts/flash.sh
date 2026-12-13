#!/usr/bin/env bash
# WHISPER firmware flasher for Ubuntu / Debian desktops (written for Ubuntu 22.04 / 24.04).
# Flashes the merged image (bootloader + partitions + app) to an M5Stack Cardputer-Adv over USB-C.
#
#   ./flash.sh                     # auto-detect the port, flash the merged .bin from this folder
#   ./flash.sh --port /dev/ttyACM0 # use a specific port
#   ./flash.sh --keep-settings     # upgrade: flash the separate bins, keep callsign/key/pairing (NVS)
#   ./flash.sh --erase             # erase the whole flash first (clean install)
#   ./flash.sh --bin FILE          # flash a different merged image at 0x0
#   ./flash.sh --yes               # don't ask for confirmation
#
# The merged image fills 0x0..end with data, which also blanks the settings area (NVS at 0x9000): after a
# merged flash you set your callsign/shared key again and re-pair both units. Use --keep-settings to upgrade.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PORT=""; BIN=""; ERASE=0; KEEP=0; YES=0; BAUD=921600
VENV="${XDG_DATA_HOME:-$HOME/.local/share}/whisper-flash/venv"

say()  { printf '\033[1;32m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }
ask()  { [ "$YES" = 1 ] && return 0; read -r -p "$1 [y/N] " a; [[ "$a" =~ ^[Yy] ]]; }

while [ $# -gt 0 ]; do
  case "$1" in
    --port) PORT="${2:?--port needs a value}"; shift 2 ;;
    --bin) BIN="${2:?--bin needs a value}"; shift 2 ;;
    --erase) ERASE=1; shift ;;
    --keep-settings) KEEP=1; shift ;;
    --baud) BAUD="${2:?--baud needs a value}"; shift 2 ;;
    -y|--yes) YES=1; shift ;;
    -h|--help) sed -n '2,15p' "$0"; exit 0 ;;
    *) die "unknown option: $1 (see --help)" ;;
  esac
done
[ "$KEEP" = 1 ] && [ "$ERASE" = 1 ] && die "--keep-settings and --erase contradict each other"

# ---------------------------------------------------------------- images
if [ "$KEEP" = 1 ]; then
  APP="$(ls -1 "$HERE"/whisper-v*-firmware.bin 2>/dev/null | sort -V | tail -n1 || true)"
  [ -n "$APP" ] || die "no whisper-v*-firmware.bin next to this script"
  PFX="${APP%-firmware.bin}"
  for part in bootloader partitions boot_app0; do
    [ -f "$PFX-$part.bin" ] || die "missing $PFX-$part.bin"
  done
  FILES=("$PFX-bootloader.bin" "$PFX-partitions.bin" "$PFX-boot_app0.bin" "$APP")
else
  if [ -z "$BIN" ]; then
    BIN="$(ls -1 "$HERE"/whisper-v*-merged.bin 2>/dev/null | sort -V | tail -n1 || true)"
    [ -n "$BIN" ] || die "no whisper-v*-merged.bin next to this script (or pass --bin FILE)"
  fi
  [ -f "$BIN" ] || die "file not found: $BIN"
  FILES=("$BIN")
fi

if [ -f "$HERE/SHA256SUMS" ]; then
  say "Verifying checksums"
  ( cd "$HERE" && for f in "${FILES[@]}"; do
      b="$(basename "$f")"
      if grep -q " $b\$" SHA256SUMS; then grep " $b\$" SHA256SUMS | sha256sum -c --quiet - || exit 1
      else echo "  (no checksum listed for $b)"; fi
    done ) || die "checksum mismatch - re-download the release"
  echo "  OK"
fi

# ---------------------------------------------------------------- esptool
ESPTOOL=""
find_esptool() {
  for c in "$VENV/bin/esptool.py" "$(command -v esptool.py 2>/dev/null || true)" "$(command -v esptool 2>/dev/null || true)" "$HOME/.local/bin/esptool.py"; do
    if [ -n "$c" ] && [ -x "$c" ] && "$c" version >/dev/null 2>&1; then
      local major; major="$("$c" version 2>/dev/null | grep -oE '[0-9]+\.[0-9]+' | head -n1 | cut -d. -f1)"
      if [ "${major:-0}" -ge 4 ]; then ESPTOOL="$c"; return 0; fi
    fi
  done
  return 1
}
if ! find_esptool; then
  say "esptool (v4+) not found - installing it for your user (no system packages are changed)"
  if command -v pipx >/dev/null 2>&1; then
    pipx install esptool || pipx upgrade esptool || true
    export PATH="$HOME/.local/bin:$PATH"
  fi
  if ! find_esptool; then
    if ! python3 -m venv --help >/dev/null 2>&1 || ! python3 -c 'import ensurepip' >/dev/null 2>&1; then
      warn "Python venv support is missing. Install it once with:  sudo apt install python3-venv"
      ask "Run that now with sudo?" && sudo apt-get update && sudo apt-get install -y python3-venv || die "need python3-venv or pipx"
    fi
    mkdir -p "$(dirname "$VENV")"
    python3 -m venv "$VENV"
    "$VENV/bin/pip" install --quiet --upgrade pip esptool
    find_esptool || die "esptool install failed"
  fi
fi
say "Using $("$ESPTOOL" version 2>/dev/null | head -n1) ($ESPTOOL)"

# ---------------------------------------------------------------- download mode + port
list_ports() { ls -1 /dev/ttyACM* /dev/ttyUSB* 2>/dev/null || true; }
cat <<'TXT'

  Put the Cardputer in DOWNLOAD MODE:
    1. Slide the power switch OFF (and keep the antenna attached to the LoRa cap).
    2. Press and HOLD the button labelled G0.
    3. While holding G0, plug the USB-C cable into the Cardputer and this computer.
    4. Release G0. The screen stays dark - that is normal in download mode.
  (Download mode does not need the power switch on; USB powers the chip.)

TXT
if [ -z "$PORT" ]; then
  BEFORE="$(list_ports)"
  if [ -n "$BEFORE" ]; then
    echo "  Already present: $(echo $BEFORE)"
  fi
  read -r -p "  Press Enter once the Cardputer is plugged in in download mode... " _ || true
  for _ in $(seq 1 30); do
    NOW="$(list_ports)"
    NEW="$(comm -13 <(echo "$BEFORE" | sort) <(echo "$NOW" | sort) | head -n1)"
    if [ -n "$NEW" ]; then PORT="$NEW"; break; fi
    # Espressif USB-Serial/JTAG has USB vendor id 303a
    for p in /dev/ttyACM*; do
      [ -e "$p" ] || continue
      if udevadm info -q property -n "$p" 2>/dev/null | grep -q '^ID_VENDOR_ID=303a'; then PORT="$p"; break; fi
    done
    [ -n "$PORT" ] && break
    sleep 1
  done
  [ -n "$PORT" ] || die "no Cardputer serial port found (/dev/ttyACM*). Try another USB-C cable (must carry data) and repeat the download-mode steps."
fi
[ -e "$PORT" ] || die "port $PORT does not exist"
say "Port: $PORT"

# ---------------------------------------------------------------- permissions
SUDO=""
if [ ! -w "$PORT" ]; then
  if id -nG "$USER" | grep -qw dialout; then
    warn "You are in the 'dialout' group but this login session predates it (log out and back in to fix permanently)."
  else
    warn "Your user is not in the 'dialout' group, so it cannot open $PORT."
    if ask "Add $USER to dialout now (sudo usermod -aG dialout $USER)? Takes effect after you log out/in."; then
      sudo usermod -aG dialout "$USER"
    fi
  fi
  if ask "Flash this time using sudo?"; then SUDO="sudo"; else die "cannot open $PORT without permission"; fi
fi
if systemctl is-active --quiet ModemManager 2>/dev/null; then
  warn "ModemManager is running; if flashing fails with 'port busy', run: sudo systemctl stop ModemManager"
fi

# ---------------------------------------------------------------- flash
echo
if [ "$KEEP" = 1 ]; then
  echo "  Will write: bootloader@0x0, partitions@0x8000, boot_app0@0xe000, app@0x10000 (settings kept)"
else
  echo "  Will write: $(basename "$BIN") @ 0x0 (settings/key/pairing reset)"
fi
[ "$ERASE" = 1 ] && echo "  Will ERASE the entire flash first"
ask "Proceed?" || die "aborted"

ET=()
[ -n "$SUDO" ] && ET=(sudo)
ET+=("$ESPTOOL" --chip esp32s3 --port "$PORT" --baud "$BAUD" --before default_reset --after hard_reset)
if [ "$ERASE" = 1 ]; then
  say "Erasing flash"
  "${ET[@]}" erase_flash
fi
say "Flashing"
if [ "$KEEP" = 1 ]; then
  "${ET[@]}" write_flash -z --flash_mode dio --flash_freq 80m --flash_size 8MB \
    0x0 "${FILES[0]}" 0x8000 "${FILES[1]}" 0xe000 "${FILES[2]}" 0x10000 "${FILES[3]}"
else
  "${ET[@]}" write_flash -z 0x0 "$BIN"
fi

cat <<'TXT'

  Done. If the screen stays dark: unplug USB, slide the power switch ON (antenna attached!),
  or press the reset button. You should see the green WHISPER boot log.

TXT
