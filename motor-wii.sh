#!/bin/bash
# El motor de Wii: Dolphin en la versión de Iridia, que no necesita JIT. Es con diferencia el más grande, así que se
# compila una vez y se guarda en MOTOR_WII (Codemagic lo conserva 14 días). Si no cambia nada aquí ni en el parche, se reutiliza.
set -eo pipefail
cd "$(dirname "$0")"
IRIDIA=ab8e8bf
GUARDADO="${MOTOR_WII:-$HOME/motor-wii}"
MINUTOS=${MINUTOS_WII:-85}  # Si tarda más, la app sale sin Wii en vez de perderse entera.
CLAVE=$(cat motores/iridia.patch motor-wii.sh | shasum | cut -d' ' -f1)

echo "== Wii: Dolphin (Iridia)"
if [ "$(cat "$GUARDADO/clave" 2>/dev/null)" != "$CLAVE" ]; then
  echo "No está guardado: hay que compilarlo entero"
  command -v ninja > /dev/null || brew install ninja
  rm -rf fuentes/iridia && mkdir -p fuentes
  GIT_LFS_SKIP_SMUDGE=1 git clone -q --no-checkout https://github.com/IridiaEmu/iridia.git fuentes/iridia
  (
    cd fuentes/iridia
    git config advice.detachedHead false
    GIT_LFS_SKIP_SMUDGE=1 git checkout -q "$IRIDIA"
    for modulo in fmt/fmt imgui/imgui implot/implot glslang/glslang spirv_cross/SPIRV-Cross tinygltf/tinygltf pugixml/pugixml enet/enet \
      xxhash/xxHash bzip2/bzip2 zstd/zstd zlib-ng/zlib-ng minizip-ng/minizip-ng lz4/lz4 libspng/libspng SFML/SFML curl/curl watcher/watcher \
      VulkanMemoryAllocator Vulkan-Headers cpp-optparse/cpp-optparse rcheevos/rcheevos; do
      git submodule update -q --init --depth 1 "Externals/$modulo"
    done
    git apply --whitespace=nowarn ../../motores/iridia.patch
    # El perfil de velocidad de Iridia va en Git LFS. Si no se puede bajar, se compila sin él.
    git lfs pull -I pgo/iridia.profdata > /dev/null 2>&1 || true
    [ "$(wc -c < pgo/iridia.profdata)" -gt 10000 ] || { echo "Sin el perfil de velocidad"; export DOL_PGO=off; }
    python3 - "$MINUTOS" <<'PY' || { tail -60 ../../motor-wii.log; exit 1; }
import os, signal, subprocess, sys
with open('../../motor-wii.log', 'wb') as log:
    build = subprocess.Popen([sys.executable, '-I', 'BuildiOSXCFramework.py', '-p', 'OS64'], stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        sys.exit(build.wait(timeout=int(sys.argv[1]) * 60))
    except subprocess.TimeoutExpired:
        os.killpg(build.pid, signal.SIGKILL)
        print('Se ha pasado del tiempo')
        sys.exit(1)
PY
  )
  pieza=fuentes/iridia/build/xcframework/PVlibDolphin-ios.framework/PVlibDolphin-ios
  [ -f "$pieza" ] || { echo "No se ha creado el motor"; exit 1; }
  rm -rf "$GUARDADO" && mkdir -p "$GUARDADO"
  cp "$pieza" "$GUARDADO/dolphin_libretro.dylib"
  install_name_tool -id "@rpath/dolphin_libretro.dylib" "$GUARDADO/dolphin_libretro.dylib"
  strip -x "$GUARDADO/dolphin_libretro.dylib"
  nm -gU "$GUARDADO/dolphin_libretro.dylib" | grep -q _nexus_wii_input || { echo "Al motor le faltan funciones"; exit 1; }
  # De los datos de Dolphin, solo lo que usa la Wii.
  cp -R fuentes/iridia/Data/Sys "$GUARDADO/Sys"
  (cd "$GUARDADO/Sys" && rm -rf Themes Resources Load Profiles wiitdb-* totaldb.dsy triforce* GameSettings/[GDP]*)
  echo "$CLAVE" > "$GUARDADO/clave"
  rm -rf fuentes/iridia
else
  echo "Ya estaba guardado"
fi
mkdir -p Frameworks && cp "$GUARDADO/dolphin_libretro.dylib" Frameworks/
rm -rf Sys && cp -R "$GUARDADO/Sys" Sys
