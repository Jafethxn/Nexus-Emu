#!/bin/bash
# Compila los motores que no son PPSSPP, cada uno como una pieza suelta (.dylib) para Frameworks/.
# Todos son software libre. La interfaz común es libretro. Necesita un Mac con Xcode y CMake.
set -eo pipefail
cd "$(dirname "$0")"
MIN=15.0
export IOSSDK="${IOSSDK:-$(xcrun --sdk iphoneos --show-sdk-path)}"
JOBS=$(sysctl -n hw.ncpu 2>/dev/null || nproc)

# Sin argumentos los hace todos. Si uno falla, la app sale igual con los demás y avisa al abrir un juego de esa consola.
if [ -z "$1" ]; then
  rm -rf fuentes Frameworks && mkdir fuentes Frameworks
  for motor in ps1 nes snes n64 nds gb; do
    bash motores.sh $motor || echo "AVISO: el motor de $motor no se ha podido compilar"
  done
  bash motor-wii.sh || echo "AVISO: el motor de wii no se ha podido compilar"
  ls -la Frameworks
  exit 0
fi

traer() {  # carpeta, repositorio, versión
  git init -q "fuentes/$1"
  (
    cd "fuentes/$1"
    git remote add origin "https://github.com/$2.git"
    git fetch -q --depth 1 origin "$3" && git checkout -q FETCH_HEAD
    [ ! -f .gitmodules ] || git submodule update -q --init --recursive --depth 1
    [ ! -f "../../motores/$1.patch" ] || git apply --whitespace=nowarn "../../motores/$1.patch"
    # Piden iOS 5 u 8, que Xcode ya no admite.
    find . -maxdepth 1 -name 'Makefile*' | while read -r f; do
      sed "s/-miphoneos-version-min=[0-9.]*/-miphoneos-version-min=$MIN/g" "$f" > "$f.nuevo" && mv "$f.nuevo" "$f"
    done
  )
}
guardar() {  # archivo, nombre
  [ -f "$1" ] || { echo "No se ha creado $2"; exit 1; }
  cp "$1" "Frameworks/$2.dylib"
  install_name_tool -id "@rpath/$2.dylib" "Frameworks/$2.dylib"
  strip -x "Frameworks/$2.dylib"
}

case "$1" in
ps1)
  echo "== PS1: PCSX-ReARMed"
  traer pcsx_rearmed libretro/pcsx_rearmed e18c57469424764a191275868fa292da5899cb42
  make -C fuentes/pcsx_rearmed -f Makefile.libretro -j"$JOBS" platform=ios-arm64 DYNAREC=0
  guardar fuentes/pcsx_rearmed/pcsx_rearmed_libretro_ios.dylib pcsx_rearmed_libretro
  ;;
nes)
  echo "== NES: FCEUmm"
  traer libretro-fceumm libretro/libretro-fceumm 87b5e80c9a1c9c4cc4b5ebd9cf4443ca358b257a
  make -C fuentes/libretro-fceumm -f Makefile.libretro -j"$JOBS" platform=ios-arm64
  guardar fuentes/libretro-fceumm/fceumm_libretro_ios.dylib fceumm_libretro
  ;;
snes)
  echo "== Super Nintendo: bsnes"
  traer bsnes-libretro libretro/bsnes-libretro 8bed8ea19c7b052daba8dd78cb456d29a4718988
  make -C fuentes/bsnes-libretro -j"$JOBS" platform=ios-arm64
  guardar fuentes/bsnes-libretro/bsnes_libretro_ios.dylib bsnes_libretro
  ;;
n64)
  echo "== Nintendo 64: Mupen64Plus-Next"
  traer mupen64plus-libretro-nx libretro/mupen64plus-libretro-nx 8623e490a8773fcb6c10f424cebbdb0ac44e88ea
  make -C fuentes/mupen64plus-libretro-nx -j"$JOBS" platform=ios-arm64 HAVE_PARALLEL_RSP=0 HAVE_PARALLEL_RDP=0
  guardar fuentes/mupen64plus-libretro-nx/mupen64plus_next_libretro_ios.dylib mupen64plus_next_libretro
  ;;
nds)
  echo "== Nintendo DS: melonDS"
  traer melonDS libretro/melonDS e67278ed388452bce6d41b54180d26065fd65e21
  make -C fuentes/melonDS -j"$JOBS" platform=ios-arm64
  guardar fuentes/melonDS/melonds_libretro_ios.dylib melonds_libretro
  ;;
gb)
  echo "== Game Boy y GBA: mGBA"
  traer mgba libretro/mgba 0756cfb071bf1031b60777cfa02efa360a015c32
  cmake -S fuentes/mgba -B fuentes/mgba/b -G "Unix Makefiles" ${CMAKE_IOS:--DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos} \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=$MIN -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_LIBRETRO=ON -DSKIP_LIBRARY=ON -DBUILD_QT=OFF -DBUILD_SDL=OFF -DBUILD_LTO=OFF -DENABLE_SCRIPTING=OFF -DUSE_LUA=OFF -DUSE_JSON_C=OFF -DUSE_ZLIB=OFF -DUSE_PNG=OFF -DUSE_MINIZIP=OFF -DUSE_LIBZIP=OFF -DUSE_SQLITE3=OFF -DUSE_ELF=OFF -DUSE_EPOXY=OFF -DUSE_FREETYPE=OFF -DUSE_LZMA=OFF -DUSE_EDITLINE=OFF -DUSE_FFMPEG=OFF
  cmake --build fuentes/mgba/b --target mgba_libretro -j"$JOBS"
  guardar "$(find fuentes/mgba/b -name 'mgba_libretro*.dylib' | head -1)" mgba_libretro
  ;;
esac
