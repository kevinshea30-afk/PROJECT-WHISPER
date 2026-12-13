#!/usr/bin/env bash
# Builds the firmware and collects release binaries + SHA256SUMS into an output directory.
#   tools/make_release.sh [OUT_DIR]      (default: ./release-bins)
# Needs PlatformIO (pio) on PATH or PIO=/path/to/pio.
set -euo pipefail
cd "$(dirname "$0")/.."
PIO="${PIO:-pio}"
OUT="${1:-release-bins}"
VER="$(sed -n 's/.*-DWHISPER_VERSION=\\"\([0-9.]*\)\\".*/\1/p' platformio.ini | head -n1)"
[ -n "$VER" ] || { echo "cannot read WHISPER_VERSION from platformio.ini" >&2; exit 1; }
"$PIO" run -e cardputer
B=.pio/build/cardputer
PKG="${PLATFORMIO_CORE_DIR:-$HOME/.platformio}/packages"
BOOT_APP0="$PKG/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
ESPTOOL="$PKG/tool-esptoolpy/esptool.py"
PY="$(command -v python3)"
[ -f "$BOOT_APP0" ] || { echo "boot_app0.bin not found at $BOOT_APP0" >&2; exit 1; }
[ -f "$ESPTOOL" ] || { echo "esptool.py not found at $ESPTOOL" >&2; exit 1; }
mkdir -p "$OUT"
P="$OUT/whisper-v$VER"
cp "$B/bootloader.bin" "$P-bootloader.bin"     # 0x0
cp "$B/partitions.bin" "$P-partitions.bin"     # 0x8000
cp "$BOOT_APP0"        "$P-boot_app0.bin"      # 0xe000
cp "$B/firmware.bin"   "$P-firmware.bin"       # 0x10000
# PlatformIO flashes Arduino ESP32-S3 images as DIO (the bootloader switches to QIO itself).
"$PY" "$ESPTOOL" --chip esp32s3 merge_bin -o "$P-merged.bin" \
  --flash_mode dio --flash_freq 80m --flash_size 8MB \
  0x0 "$P-bootloader.bin" 0x8000 "$P-partitions.bin" 0xe000 "$P-boot_app0.bin" 0x10000 "$P-firmware.bin"
for f in scripts/flash.sh scripts/flash-via-pi.sh; do [ -f "$f" ] && cp "$f" "$OUT/"; done
( cd "$OUT" && files=(whisper-v"$VER"-*.bin)
  for s in flash.sh flash-via-pi.sh; do [ -f "$s" ] && files+=("$s"); done
  sha256sum "${files[@]}" > SHA256SUMS && cat SHA256SUMS )
echo "Release binaries in $OUT"
