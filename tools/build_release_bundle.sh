#!/bin/sh
set -eu

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
VERSION="${APP_VERSION:-2.7.7}"
REL_DIR="$ROOT/build/release/v${VERSION}"

echo "=== [1/5] Building 3DS Sysmodule & Loaders ==="
make -C "$ROOT/sysmodule" all
make -C "$ROOT/loader" all

echo "=== [2/5] Running C Codec Tests ==="
cmake -S "$ROOT/tests" -B "$ROOT/build/tests" >/dev/null
cmake --build "$ROOT/build/tests" >/dev/null
ctest --test-dir "$ROOT/build/tests" --output-on-failure

echo "=== [3/5] Running Swift Tests & Building HorizonMac Release ==="
swift test --package-path "$ROOT/macos-viewer"
swift build --package-path "$ROOT/macos-viewer" -c release

echo "=== [4/5] Packaging HorizonMac Live.app ==="
CODESIGN_IDENTITY="${CODESIGN_IDENTITY:--}" APP_VERSION="$VERSION" "$ROOT/tools/package_macos_app.sh"

echo "=== [5/5] Assembling Release Bundle: $REL_DIR ==="
rm -rf "$REL_DIR"
mkdir -p "$REL_DIR"

cp "$ROOT/build/cia/HzMod2026.cia" "$REL_DIR/"
cp "$ROOT/build/cia/HzLoad2026.cia" "$REL_DIR/"
cp "$ROOT/build/cia/HzLoad2026_HIMEM.cia" "$REL_DIR/"
cp "$ROOT/universal-updater/icon_48x48.png" "$REL_DIR/"
cp "$ROOT/universal-updater/appinfo.json" "$REL_DIR/"

(
    cd "$ROOT/build"
    ditto -c -k --sequesterRsrc --keepParent "HorizonMac Live.app" "$REL_DIR/HorizonMac-Live-macOS-arm64.zip"
)

(
    cd "$REL_DIR"
    shasum -a 256 HzMod2026.cia HzLoad2026.cia HzLoad2026_HIMEM.cia HorizonMac-Live-macOS-arm64.zip icon_48x48.png > SHA256SUMS.txt
)

echo "=== Release Bundle Ready ==="
ls -lh "$REL_DIR"
cat "$REL_DIR/SHA256SUMS.txt"
