#!/bin/bash
# Gets the Xcode project of the app ready on a Mac (for xcodebuild archive and TestFlight): the Info.plist for Xcode, the icon, then the
# project itself with XcodeGen from ios/project.yml. FreeType must be in ios/freetype.
# TITLE: the name under the icon (OpenTavern if empty). APP_ICON: a picture in base64 for the icon (a plain one if empty).
set -euo pipefail
cd "$(dirname "$0")/.."
[ -f ios/freetype/include/ft2build.h ] || { echo "FreeType is not in ios/freetype"; exit 1; }

P=ios/Info.xcode.plist                                          # Xcode adds the platform, the SDK and the lowest iOS itself
sed -e 's/@VERSION@/$(MARKETING_VERSION)/' -e 's/@BUILD@/$(CURRENT_PROJECT_VERSION)/' ios/Info.plist > "$P"
for k in CFBundleSupportedPlatforms DTPlatformName DTPlatformVersion DTSDKName MinimumOSVersion UIDeviceFamily; do plutil -remove "$k" "$P"; done
plutil -replace CFBundleIdentifier -string '$(PRODUCT_BUNDLE_IDENTIFIER)' "$P"
plutil -replace CFBundleExecutable -string '$(EXECUTABLE_NAME)' "$P"
plutil -replace CFBundleDisplayName -string "${TITLE:-OpenTavern}" "$P"
plutil -lint "$P"

A=ios/Assets.xcassets; S=$A/AppIcon.appiconset                 # one picture of 1024 points, Xcode makes the other sizes
rm -rf "$A"; mkdir -p "$S"
echo '{"info":{"author":"xcode","version":1}}' > "$A/Contents.json"
echo '{"images":[{"filename":"icon.png","idiom":"universal","platform":"ios","size":"1024x1024"}],"info":{"author":"xcode","version":1}}' > "$S/Contents.json"
T=$(mktemp -d)
if [ -n "${APP_ICON:-}" ]; then
    printf '%s' "$APP_ICON" | python3 -c 'import base64, sys; open(sys.argv[1], "wb").write(base64.b64decode(sys.stdin.read()))' "$T/icon"
    sips -s format png -z 1024 1024 "$T/icon" --out "$T/big.png" > /dev/null
    sips -s format jpeg "$T/big.png" --out "$T/flat.jpg" > /dev/null    # through JPEG: the store refuses an icon that can be see-through
    sips -s format png "$T/flat.jpg" --out "$S/icon.png" > /dev/null
else
    python3 - "$S/icon.png" <<'PY'
import struct, sys, zlib
n = 1024
rows = bytearray()
for y in range(n):
    rows.append(0)
    for x in range(n):
        d = max(abs(x - n // 2), abs(y - n // 2))
        rows += bytes((40, 70, 120) if d < 300 and d > 260 else (18, 22, 34))
chunk = lambda t, b: struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b))
open(sys.argv[1], "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))
PY
fi
rm -rf "$T"
sips -g pixelWidth -g hasAlpha "$S/icon.png" | tail -2

xcodegen generate --spec ios/project.yml
