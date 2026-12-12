#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BIN="$ROOT/macos-viewer/.build/release/HorizonMac"
APP_NAME="${APP_NAME:-HorizonMac Live}"
BUNDLE_ID="${BUNDLE_ID:-org.oldnewhzmod.horizonmac}"
APP_VERSION="${APP_VERSION:-2.7.7}"
APP="$ROOT/build/${APP_NAME}.app"

if [ ! -x "$BIN" ]; then
    echo "Release binary missing at $BIN. Run: swift build --package-path macos-viewer -c release" >&2
    exit 1
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/HorizonMac"
chmod +x "$APP/Contents/MacOS/HorizonMac"

ICON_SRC="$ROOT/macos-viewer/Assets/AppIcon.icns"
if [ -f "$ICON_SRC" ]; then
    cp "$ICON_SRC" "$APP/Contents/Resources/AppIcon.icns"
fi

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>
    <string>${APP_NAME}</string>
    <key>CFBundleDisplayName</key>
    <string>${APP_NAME}</string>
    <key>CFBundleIdentifier</key>
    <string>${BUNDLE_ID}</string>
    <key>CFBundleVersion</key>
    <string>${APP_VERSION}</string>
    <key>CFBundleShortVersionString</key>
    <string>${APP_VERSION}</string>
    <key>CFBundleExecutable</key>
    <string>HorizonMac</string>
    <key>CFBundleIconFile</key>
    <string>AppIcon</string>
    <key>CFBundlePackageType</key>
    <string>APPL</string>
    <key>LSMinimumSystemVersion</key>
    <string>14.0</string>
    <key>NSHighResolutionCapable</key>
    <true/>
    <key>NSLocalNetworkUsageDescription</key>
    <string>HorizonMac receives wireless screen streams from your Nintendo 3DS over your local Wi-Fi network.</string>
    <key>NSMicrophoneUsageDescription</key>
    <string>HorizonMac uses your selected Line-In or USB audio capture device to play live Nintendo 3DS stereo game audio.</string>
    <key>NSBonjourServices</key>
    <array>
        <string>_hzmod._udp</string>
        <string>_http._tcp</string>
    </array>
</dict>
</plist>
EOF

SIGN_ID="${CODESIGN_IDENTITY:-}"
if [ -z "$SIGN_ID" ]; then
    SIGN_ID=$(security find-identity -v -p codesigning 2>/dev/null \
        | awk -F'"' '/Apple Development:/{print $2; exit}')
fi
if [ -n "$SIGN_ID" ]; then
    codesign --force --deep --sign "$SIGN_ID" "$APP"
    echo "Packaged & signed ($SIGN_ID): $APP"
else
    codesign --force --deep --sign - "$APP"
    echo "WARNING: No Apple Development identity found; ad-hoc signed $APP (macOS Local Network grants may not persist)" >&2
fi
