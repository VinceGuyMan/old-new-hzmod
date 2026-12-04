#!/bin/sh
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
BIN="$ROOT/macos-viewer/.build/release/HorizonMac"
APP="$ROOT/build/HorizonMac.app"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$BIN" "$APP/Contents/MacOS/HorizonMac"
chmod +x "$APP/Contents/MacOS/HorizonMac"

cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key>
    <string>HorizonMac</string>
    <key>CFBundleDisplayName</key>
    <string>HorizonMac</string>
    <key>CFBundleIdentifier</key>
    <string>dev.hzmod2026.horizonmac</string>
    <key>CFBundleVersion</key>
    <string>2.6.0</string>
    <key>CFBundleShortVersionString</key>
    <string>2.6.0</string>
    <key>CFBundleExecutable</key>
    <string>HorizonMac</string>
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
codesign --force --deep --sign - "$APP"
echo "Packaged & ad-hoc signed macOS app bundle: $APP"
