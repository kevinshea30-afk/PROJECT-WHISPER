#!/usr/bin/env bash
# Renders every Whisper screen with the real UI code (PC build) and converts to PNG (1x and 3x).
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
fw="$(cd "$here/../.." && pwd)"
out="${1:-$fw/docs/screenshots}"
mkdir -p "$out"
tmp="$(mktemp -d)"
g++ -std=gnu++17 -O2 -Wall -Wextra -Wshadow -I"$fw/lib/core/src" -I"$fw/lib/ui/src" \
  "$here/render_screens.cpp" "$fw"/lib/core/src/*.cpp "$fw"/lib/ui/src/*.cpp -lmbedcrypto -o "$tmp/render"
"$tmp/render" "$tmp" >/dev/null
python3 - "$tmp" "$out" <<'PY'
import sys, glob, os
from PIL import Image
src, dst = sys.argv[1], sys.argv[2]
for p in sorted(glob.glob(os.path.join(src, "*.ppm"))):
    name = os.path.splitext(os.path.basename(p))[0]
    im = Image.open(p).convert("RGB")
    im.save(os.path.join(dst, name + "@1x.png"))
    im.resize((im.width * 3, im.height * 3), Image.NEAREST).save(os.path.join(dst, name + ".png"))
print("rendered", len(glob.glob(os.path.join(src, "*.ppm"))), "screens to", dst)
PY
rm -rf "$tmp"
