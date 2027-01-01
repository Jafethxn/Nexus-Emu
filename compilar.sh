#!/bin/bash
# Crea Nexus-Emu.ipa sin firmar. Necesita un Mac con Xcode y CMake.
set -eo pipefail
cd "$(dirname "$0")"
PPSSPP=0dfe44b313d0b2c54d5ec82a7502b4b6492f6910
VERSION=v0.7.2
rm -rf ppsspp Payload Nexus-Emu.ipa Nexus-Emu-para-firmar.zip
git init -q ppsspp
(
  cd ppsspp
  git remote add origin https://github.com/hrydgard/ppsspp.git
  git fetch -q --depth 1 origin "$PPSSPP" && git checkout -q FETCH_HEAD
  git submodule update --init --recursive --depth 1 --jobs 4
  git apply --whitespace=nowarn ../cambios.patch
  cp -R ../nuevo/. .
  for d in . build-ios; do
    mkdir -p $d
    printf 'const char *PPSSPP_GIT_VERSION = "%s";\n#define PPSSPP_GIT_VERSION_NO_UPDATE 1\n' "$VERSION" > $d/git-version.cpp
  done
  cd build-ios
  xcodebuild -version
  cmake -DCMAKE_TOOLCHAIN_FILE=../cmake/Toolchains/ios.cmake -GXcode ..
  xcodebuild -project PPSSPP.xcodeproj -scheme PPSSPP -sdk iphoneos -configuration Release build \
    CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO > ../../compilacion.log 2>&1 || {
      grep -nE "error:|Undefined symbols|duplicate symbol|^ld: |BUILD FAILED" -A6 ../../compilacion.log | head -80; exit 1; }
)
app=$(find ppsspp/build-ios -type d -name PPSSPP.app -path '*iphoneos*' | head -1)
[ -n "$app" ] || app=$(find ppsspp/build-ios -type d -name PPSSPP.app | head -1)
test -f "$app/PPSSPP" && test -f "$app/assets/nexus/menu.html" && test -f "$app/Info.plist"
./motores.sh 2>&1 | tee motores.log | grep -E '^(==|AVISO)|error:|dylib$' || true
mkdir -p "$app/Frameworks" && cp Frameworks/*.dylib "$app/Frameworks/"
[ ! -d Sys ] || cp -R Sys "$app/"  # Los datos del motor de Wii.
mkdir Payload && cp -R "$app" "Payload/Nexus Emu.app"
zip -qry Nexus-Emu.ipa Payload
# El iPhone intenta instalar una .ipa al tocarla. Dentro de un .zip se descarga como archivo.
zip -q0 Nexus-Emu-para-firmar.zip Nexus-Emu.ipa
ls -la Nexus-Emu.ipa
