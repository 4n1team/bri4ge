#!/bin/bash
# Build bri4ge_1.1.sis from source for Symbian^3 / Anna / Belle.
#
# Requirements (Linux):
#   - a Symbian Qt 4.7 SDK with the GCCE compiler, makesis and signsis on PATH;
#   - your own signing certificate and RSA key (self-signed is fine):
#       openssl genrsa -traditional -out mykey.key 2048
#       openssl req -x509 -sha1 -new -key mykey.key -days 3650 -subj "/CN=My Name" -out mycert.cer
#
# Usage:
#   SYMBIAN_SDK=/path/to/sdk SIGN_CERT=mycert.cer SIGN_KEY=mykey.key ./build_sis.sh
# Optional: SYMBIAN_ENV=/path/to/env.sh  BUILD_DIR=./build
#   QMAKE_ARGS="QMAKE_LINK=/path/to/linker-wrapper"  if your SDK needs one
#   SKIN_DIR=/path/to/dir  files that replace the plain screen and icon (screen.*, icon.svg)
set -euo pipefail
cd "$(dirname "$0")"
: "${SYMBIAN_SDK:?set SYMBIAN_SDK to the SDK root (the folder with mkspecs/ and epoc32/)}"
: "${SIGN_CERT:?set SIGN_CERT to your signing certificate}"
: "${SIGN_KEY:?set SIGN_KEY to your RSA private key}"
SIGN_CERT=$(realpath "$SIGN_CERT"); SIGN_KEY=$(realpath "$SIGN_KEY")
[ -n "${SYMBIAN_ENV:-}" ] && . "$SYMBIAN_ENV"
OUT=$PWD/sis
B=${BUILD_DIR:-$PWD/build}
mkdir -p "$B" "$OUT"
cp phone/*.cpp phone/*.h phone/bri4ge.pro "$B/"
cp phone/icon.svg "$B/"
[ -n "${SKIN_DIR:-}" ] && cp "$SKIN_DIR"/*.cpp "$SKIN_DIR"/*.h "$SKIN_DIR"/*.svg "$B/"
mv "$B/icon.svg" "$B/BRI4GE_icon.svg"
cd "$B"
qmake -spec "$SYMBIAN_SDK/mkspecs/symbian-gcce" ICON=BRI4GE_icon.svg ${QMAKE_ARGS:-} bri4ge.pro
# Symbian caches application icons by file name, so a new icon needs a new name.
sed -i 's/BRI4GE\.mif/BRI4GE_11.mif/g' Makefile BRI4GE.rss
rm -f BRI4GE.exe BRI4GE.rsc
make
test -f BRI4GE.exe
{
  echo '&EN'
  echo '#{"BRIΔGE"},(0xE0D8B21D),1,1,0'
  echo '%{"BRIΔGE"}'
  echo ':"BRIΔGE"'
  echo '[0x20022E6D],0,0,0,{"Symbian^3"}'
  echo '(0x2001E61C),4,7,3,{"Qt"}'
  echo '"BRI4GE.exe"-"!:\sys\bin\BRI4GE.exe"'
  echo '"BRI4GE.rsc"-"!:\resource\apps\BRI4GE.rsc"'
  echo '"BRI4GE_11.mif"-"!:\resource\apps\BRI4GE_11.mif"'
  echo '"BRI4GE_reg.rsc"-"!:\private\10003a3f\import\apps\BRI4GE_reg.rsc"'
} > app_utf8.pkg
iconv -f UTF-8 -t UTF-16 app_utf8.pkg > app.pkg
makesis app.pkg unsigned.sis
signsis unsigned.sis "$OUT/bri4ge_1.1.sis" "$SIGN_CERT" "$SIGN_KEY"
sha256sum "$OUT/bri4ge_1.1.sis"
