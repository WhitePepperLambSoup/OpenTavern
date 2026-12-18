#!/bin/bash
# Builds the iOS app on a Mac with Xcode: work/ios/<device|simulator>/OpenTavern.app, without the game's files.
# The one for devices is not signed; tools/ios_app.py puts the files made from your own install into it and signs it with your certificate.
# The one for the simulator gets the signature without a key that the simulator needs.
# usage: FREETYPE=<folder with the sources of FreeType 2> bash build_ios.sh [device|simulator]
set -euo pipefail
cd "$(dirname "$0")"
KIND=${1:-device}
FT=${FREETYPE:?say in FREETYPE where the sources of FreeType 2 are}
MIN=15.0
VERSION=0.1.0
case $KIND in
    device) SDK=iphoneos; TARGET=arm64-apple-ios$MIN; PLATFORM=iPhoneOS;;
    simulator) SDK=iphonesimulator; TARGET=arm64-apple-ios$MIN-simulator; PLATFORM=iPhoneSimulator;;
    *) echo "device or simulator"; exit 1;;
esac
CC=(xcrun -sdk $SDK clang -target $TARGET)
CXX=(xcrun -sdk $SDK clang++ -target $TARGET -std=c++17)
O=work/ios/$KIND
A=$O/OpenTavern.app
rm -rf "$O"; mkdir -p "$O/obj" "$A"
FLAGS=(-O2 -g -w -fno-omit-frame-pointer -fsigned-char -I"$FT/include")
N=$(sysctl -n hw.ncpu)
run() { while [ "$(jobs -rp | wc -l)" -ge "$N" ]; do sleep 0.1; done; "$@" & }

for f in autofit/autofit base/ftbase base/ftbitmap base/ftdebug base/ftglyph base/ftinit base/ftmm base/ftsystem cff/cff gzip/ftgzip psaux/psaux pshinter/pshinter psnames/psnames sfnt/sfnt smooth/smooth truetype/truetype; do
    run "${CC[@]}" "${FLAGS[@]}" -DFT2_BUILD_LIBRARY -DFT_CONFIG_OPTION_SYSTEM_ZLIB "-DFT_CONFIG_MODULES_H=<ftmodules.h>" -Iandroid -c "$FT/src/$f.c" -o "$O/obj/ft_${f##*/}.o"
done
for f in galaxy host host_data battle battle_fx brain scene render ui sound game main_ios; do
    run "${CXX[@]}" "${FLAGS[@]}" -c "src/$f.cpp" -o "$O/obj/$f.o"
done
run "${CXX[@]}" -x objective-c++ -fobjc-arc "${FLAGS[@]}" -c ios/Shell.mm -o "$O/obj/Shell.o"
wait
[ "$(ls "$O"/obj/*.o | wc -l)" -eq 29 ] || { echo "not everything was compiled"; exit 1; }       # a part that failed left no .o behind

"${CXX[@]}" "$O"/obj/*.o -o "$A/OpenTavern" -dead_strip -lz \
    -framework UIKit -framework Foundation -framework CoreGraphics -framework OpenGLES -framework QuartzCore -framework AudioToolbox -framework AVFoundation -framework GameController
xcrun dsymutil "$A/OpenTavern" -o "$O/OpenTavern.app.dSYM"
xcrun strip -S "$A/OpenTavern"
SDKVERSION=$(xcrun -sdk $SDK --show-sdk-version)
sed -e "s/@VERSION@/$VERSION/" -e "s/@BUILD@/$(date -u +%Y%m%d.%H%M)/" -e "s/@PLATFORM@/$PLATFORM/" -e "s/@SDK@/$SDK/g" -e "s/@SDKVERSION@/$SDKVERSION/g" -e "s/@MIN@/$MIN/" ios/Info.plist > "$A/Info.plist"
plutil -lint "$A/Info.plist"
printf 'APPL????' > "$A/PkgInfo"
if [ $KIND = simulator ]; then codesign -s - --force --timestamp=none "$A"; fi
echo "$A: $(du -sh "$A" | cut -f1)"
