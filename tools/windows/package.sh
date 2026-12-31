#!/bin/bash
set -e
if [ $# != 3 ] || [ -z "$LLVM_MINGW" ]; then echo "usage: LLVM_MINGW=FOLDER package.sh BUILD OUT VERSION" >&2; exit 2; fi
SRC=$(readlink -f "$(dirname "$0")/../..")
BUILD=$(readlink -f "$1")
VERSION=$3
mkdir -p "$2"
OUT=$(readlink -f "$2")
ABI=windows-${WINDOWS_ARCH:-x86_64}
NAME=superpaperflip-$ABI-$VERSION
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
APP=$WORK/$NAME
umask 022
mkdir "$APP"
"$LLVM_MINGW/bin/llvm-strip" --strip-all -o "$APP/SuperPaperFlip.exe" "$BUILD/SuperPaperFlip.exe"
install -m 644 "$BUILD/licenses.txt" "$SRC/recomplauncher.json" "$APP/"
python3 "$SRC/tools/release/guard.py" --abi "$ABI" "$APP"
DATE=${SOURCE_DATE_EPOCH:-$(git -C "$SRC" log -1 --format=%ct 2>/dev/null || date +%s)}
rm -f "$OUT/$NAME.zip"
python3 -I - "$APP" "$OUT/$NAME.zip" "$DATE" <<'EOF'
import os, sys, time, zipfile
folder, out, date = sys.argv[1], sys.argv[2], time.gmtime(int(sys.argv[3]))[:6]
with zipfile.ZipFile(out, "w") as z:
    for name in sorted(os.listdir(folder)):
        info = zipfile.ZipInfo(os.path.basename(folder) + "/" + name, date)
        info.external_attr = 0o644 << 16
        with open(os.path.join(folder, name), "rb") as f:
            z.writestr(info, f.read(), zipfile.ZIP_DEFLATED, 9)
EOF
