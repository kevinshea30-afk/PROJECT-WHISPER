#!/usr/bin/env bash
# WHISPER remote flasher: copies the firmware to a Raspberry Pi (or any Linux box) over SSH and flashes a
# Cardputer-Adv plugged into that Pi's USB port with esptool. Works over Tailscale SSH or a normal LAN.
#
#   ./flash-via-pi.sh --host HOST --user USER [options]
#
#   --host HOST        Pi hostname or IP, e.g. raspberrypi.local, 192.168.1.50 or a Tailscale MagicDNS name
#   --user USER        SSH user on the Pi, e.g. pi
#   --identity FILE    SSH private key to use (default: your ssh config / agent)
#   --prepare-only     only check the Pi and install esptool into ~/whisper-flash/venv there
#   --keep-settings    upgrade: write the separate bins, keep callsign/key/pairing (NVS)
#   --erase            erase the whole flash before writing (clean install)
#   --port DEV         serial device on the Pi (default: auto-detect the Espressif USB device)
#   -y, --yes          don't ask for confirmation
#
# Example:  ./flash-via-pi.sh --host raspberrypi.local --user pi
#
# What it touches on the Pi: only ~/whisper-flash/ (a Python venv with esptool + the image files).
# It does not install system packages, stop services or change any configuration. esptool's install
# runs with 'nice' so it does not starve anything else running on the Pi.
# A Pi Zero has one USB data port: flash the units one after the other (the script offers to repeat).
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HOST=""; RUSER=""; IDENT=""; PREP=0; KEEP=0; ERASE=0; PORT=""; YES=0

say()  { printf '\033[1;32m==>\033[0m %s\n' "$*"; }
warn() { printf '\033[1;33m!!\033[0m  %s\n' "$*" >&2; }
die()  { printf '\033[1;31mxx\033[0m  %s\n' "$*" >&2; exit 1; }
ask()  { [ "$YES" = 1 ] && return 0; read -r -p "$1 [y/N] " a; [[ "$a" =~ ^[Yy] ]]; }

while [ $# -gt 0 ]; do
  case "$1" in
    --host) HOST="${2:?--host needs a value}"; shift 2 ;;
    --user) RUSER="${2:?--user needs a value}"; shift 2 ;;
    --identity) IDENT="${2:?--identity needs a value}"; shift 2 ;;
    --prepare-only) PREP=1; shift ;;
    --keep-settings) KEEP=1; shift ;;
    --erase) ERASE=1; shift ;;
    --port) PORT="${2:?--port needs a value}"; shift 2 ;;
    -y|--yes) YES=1; shift ;;
    -h|--help) sed -n '2,23p' "$0"; exit 0 ;;
    *) die "unknown option: $1 (see --help)" ;;
  esac
done
[ -n "$HOST" ] && [ -n "$RUSER" ] || die "usage: $0 --host HOST --user USER [options]  (see --help)"
[ "$KEEP" = 1 ] && [ "$ERASE" = 1 ] && die "--keep-settings and --erase contradict each other"
[[ "$PORT" =~ ^(/dev/[A-Za-z0-9_]+)?$ ]] || die "invalid --port"

SSH_OPTS=(-o BatchMode=yes -o ConnectTimeout=15 -o ServerAliveInterval=15)
[ -n "$IDENT" ] && SSH_OPTS+=(-i "$IDENT" -o IdentitiesOnly=yes)
TARGET="$RUSER@$HOST"
rsh() { ssh "${SSH_OPTS[@]}" "$TARGET" "$@"; }

# ---------------------------------------------------------------- images (local)
VER_BIN="$(ls -1 "$HERE"/whisper-v*-merged.bin 2>/dev/null | sort -V | tail -n1 || true)"
[ -n "$VER_BIN" ] || die "no whisper-v*-merged.bin next to this script"
PFX="${VER_BIN%-merged.bin}"
IMAGES=("$VER_BIN" "$PFX-bootloader.bin" "$PFX-partitions.bin" "$PFX-boot_app0.bin" "$PFX-firmware.bin")
for f in "${IMAGES[@]}"; do [ -f "$f" ] || die "missing $f"; done
[ -f "$HERE/SHA256SUMS" ] || die "missing SHA256SUMS"
( cd "$HERE" && sha256sum -c --quiet --ignore-missing SHA256SUMS ) || die "local checksum mismatch"

# ---------------------------------------------------------------- reachability
say "Checking $HOST over SSH"
INFO="$(rsh 'echo "$(uname -m) $(. /etc/os-release 2>/dev/null; echo "$PRETTY_NAME") | python $(python3 -c "import sys;print(sys.version.split()[0])" 2>/dev/null || echo missing) | groups: $(id -nG)"')" \
  || die "cannot SSH to $TARGET (check the host name, that the Pi is on, and that your key is authorised)"
echo "  $INFO"
case "$INFO" in *"python missing"*) die "python3 is not installed on the Pi" ;; esac

# ---------------------------------------------------------------- prepare (idempotent, user-space only)
say "Preparing ~/whisper-flash on the Pi (esptool in a venv)"
rsh 'set -e
D="$HOME/whisper-flash"; mkdir -p "$D/images"
if "$D/venv/bin/esptool.py" version >/dev/null 2>&1; then echo "  esptool already installed: $("$D/venv/bin/esptool.py" version | head -n1)"; exit 0; fi
if ! python3 -c "import venv, ensurepip" >/dev/null 2>&1; then
  echo "  python3-venv is missing on the Pi; install it once with: sudo apt install python3-venv" >&2; exit 3; fi
echo "  installing esptool (a few minutes on a Pi Zero)..."
nice -n 19 python3 -m venv "$D/venv"
nice -n 19 "$D/venv/bin/pip" install --quiet --disable-pip-version-check esptool
echo "  installed: $("$D/venv/bin/esptool.py" version | head -n1)"' || die "Pi preparation failed"
[ "$PREP" = 1 ] && { say "Pi is ready (prepare-only)."; exit 0; }

# ---------------------------------------------------------------- copy + verify
say "Copying firmware images"
scp -q "${SSH_OPTS[@]}" "${IMAGES[@]}" "$HERE/SHA256SUMS" "$TARGET:whisper-flash/images/" || die "copy failed"
rsh 'cd ~/whisper-flash/images && sha256sum -c --quiet --ignore-missing SHA256SUMS' || die "checksum mismatch on the Pi"
echo "  verified on the Pi"

B_MERGED="$(basename "$VER_BIN")"; B_PFX="$(basename "$PFX")"
flash_one() {
  cat <<'TXT'

  On the Cardputer that is going to be flashed:
    1. Slide the power switch OFF (keep the antenna on the LoRa cap).
    2. Press and HOLD the button labelled G0.
    3. While holding G0, plug the USB-C cable into the Cardputer and into the Pi's USB *data* port
       (on a Pi Zero 2 W: the micro-USB port marked USB, not PWR IN; use an OTG adapter/cable).
    4. Release G0. The Cardputer screen stays dark in download mode.

TXT
  read -r -p "  Press Enter once it is plugged into the Pi... " _ || true
  local dev="$PORT"
  if [ -z "$dev" ]; then
    dev="$(rsh 'for i in $(seq 1 20); do
        for p in /dev/ttyACM* /dev/ttyUSB*; do [ -e "$p" ] || continue
          if udevadm info -q property -n "$p" 2>/dev/null | grep -q "^ID_VENDOR_ID=303a"; then echo "$p"; exit 0; fi
        done; sleep 1; done; ls -1 /dev/ttyACM* 2>/dev/null | head -n1' || true)"
  fi
  [ -n "$dev" ] || { warn "no Cardputer serial port appeared on the Pi (check the cable carries data and the port is the USB data port)"; return 1; }
  [[ "$dev" =~ ^/dev/[A-Za-z0-9_]+$ ]] || { warn "unexpected device name: $dev"; return 1; }
  say "Cardputer found on the Pi at $dev"
  local perm
  perm="$(rsh "[ -w '$dev' ] && echo ok || echo no")"
  local sudo=""
  if [ "$perm" != ok ]; then
    warn "$RUSER cannot write $dev on the Pi (normally fixed by: sudo usermod -aG dialout $RUSER, then log in again)."
    if rsh 'sudo -n true' 2>/dev/null; then ask "Use passwordless sudo on the Pi for this flash?" && sudo="sudo" || return 1
    else warn "no passwordless sudo either; add the user to dialout on the Pi and retry"; return 1; fi
  fi
  local ops="--chip esp32s3 --port $dev --baud 460800 --before default_reset --after hard_reset"
  local cmd="cd ~/whisper-flash/images && "
  [ "$ERASE" = 1 ] && cmd+="$sudo ~/whisper-flash/venv/bin/esptool.py $ops erase_flash && "
  if [ "$KEEP" = 1 ]; then
    cmd+="$sudo ~/whisper-flash/venv/bin/esptool.py $ops write_flash -z --flash_mode dio --flash_freq 80m --flash_size 8MB 0x0 $B_PFX-bootloader.bin 0x8000 $B_PFX-partitions.bin 0xe000 $B_PFX-boot_app0.bin 0x10000 $B_PFX-firmware.bin"
    echo "  Will write the separate bins (settings kept)"
  else
    cmd+="$sudo ~/whisper-flash/venv/bin/esptool.py $ops write_flash -z 0x0 $B_MERGED"
    echo "  Will write $B_MERGED @ 0x0 (settings/key/pairing reset)"
  fi
  ask "Proceed?" || return 1
  rsh "$cmd" || { warn "esptool reported an error"; return 1; }
  say "Unit flashed. Unplug it from the Pi, slide its power switch ON (antenna attached) - it boots into WHISPER."
}

while true; do
  flash_one || warn "this unit was not flashed"
  [ "$YES" = 1 ] && break
  ask "Flash another unit (plug it in after unplugging the first)?" || break
done
