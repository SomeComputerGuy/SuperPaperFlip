#!/bin/bash
set -e
if [ $# != 3 ]; then echo "usage: package.sh BUILD OUT VERSION" >&2; exit 2; fi
SRC=$(cd "$(dirname "$0")/../.." && pwd -P)
BUILD=$(cd "$1" && pwd -P)
VERSION=$3
ART=$SRC/android/app/src/main/res/drawable-nodpi
mkdir -p "$2"
OUT=$(cd "$2" && pwd -P)
read -r CPU < <(lipo -archs "$BUILD/superpaperflip")
NAME=superpaperflip-macos-$CPU-$VERSION
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
APP="$WORK/app/SuperPaperFlip.app"
IN="$APP/Contents"
umask 022
mkdir -p "$IN/MacOS" "$IN/Frameworks" "$IN/Resources" "$WORK/superpaperflip.iconset"
cp "$BUILD/superpaperflip" "$IN/MacOS/"
lipo "$BUILD/libMoltenVK.dylib" -thin "$CPU" -output "$IN/Frameworks/libMoltenVK.dylib"
strip -S -x "$IN/MacOS/superpaperflip"
cp "$BUILD/licenses.txt" "$IN/Resources/"
swift "$SRC/tools/macos/icon.swift" "$ART" "$WORK/superpaperflip.iconset"
iconutil -c icns -o "$IN/Resources/superpaperflip.icns" "$WORK/superpaperflip.iconset"
NUMBER=${VERSION#v}
SYSTEM=$(sed -n 's/^CMAKE_OSX_DEPLOYMENT_TARGET:[A-Z]*=//p' "$BUILD/CMakeCache.txt")
sed -e "s/@VERSION@/${NUMBER%%-*}/" -e "s/@SYSTEM@/$SYSTEM/" "$SRC/tools/macos/Info.plist" > "$IN/Info.plist"
plutil -lint "$IN/Info.plist"
chmod -R u+w,go-w "$APP"
for lib in "$IN"/Frameworks/*.dylib; do codesign --force --sign - --timestamp=none "$lib"; done
codesign --force --sign - --timestamp=none "$APP"
codesign --verify --deep --strict "$APP"
python3 "$SRC/tools/release/guard.py" --abi "macos-$CPU" "$WORK/app"
if otool -L "$IN/MacOS/superpaperflip" "$IN"/Frameworks/*.dylib | grep '^	' | grep -vE '^	(@rpath/|/usr/lib/|/System/Library/)'; then echo "a library from the build machine is needed" >&2; exit 1; fi
rm -f "$OUT/$NAME.zip"
cp "$SRC/recomplauncher.json" "$WORK/app/"
ditto -c -k --norsrc --noextattr "$WORK/app" "$OUT/$NAME.zip"
python3 "$SRC/tools/release/guard.py" --abi "macos-$CPU" "$OUT/$NAME.zip"
