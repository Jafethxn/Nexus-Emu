# Nexus Emu

Emulador para iPhone con un menú tipo consola. Hecho por **Jafeth**.

TikTok: [@itskroxz](https://www.tiktok.com/@itskroxz)

| Consola | Estado | Necesita |
|---|---|---|
| PSP | Funciona (PPSSPP) | Nada más |
| PS1 | Funciona (PCSX-ReARMed) | Nada más. La BIOS es opcional |
| NES | Funciona (FCEUmm) | Nada más |
| Super Nintendo | Funciona (bsnes) | Nada más |
| Nintendo 64 | Funciona (Mupen64Plus-Next) | Nada más |
| Wii | Funciona (Dolphin, en la versión de Iridia) | Nada más |
| Game Boy, Color y Advance | Funciona (mGBA) | Nada más |
| Nintendo DS | Funciona (melonDS) | Nada más |

## Instalar

1. Descarga `Nexus-Emu.ipa` desde **Releases**.
2. Fírmala e instálala con tu propio Apple ID o certificado. La IPA viene sin firmar.
3. Abre la app, toca **+** y elige tu juego. Nexus Emu detecta de qué consola es.

Formatos: `.iso`, `.cso`, `.chd`, `.pbp`, `.cue` con `.bin`, `.nes`, `.sfc`, `.smc`, `.z64`, `.n64`, `.v64`, `.gb`, `.gbc`, `.gba`, `.nds`, `.iso`, `.wbfs`, `.rvz`, `.wia`, `.gcz`, `.ciso`, `.wad` y `.dol` de Wii, y lo mismo dentro de un `.zip` o `.7z`. Usa copias de tus propios juegos: aquí no se incluyen ni se enlazan juegos, BIOS ni firmware.

## Cómo está hecho

Nexus Emu es una versión modificada de [PPSSPP](https://github.com/hrydgard/ppsspp).

- `cambios.patch`: lo que se cambia en los archivos de PPSSPP.
- `nuevo/`: archivos propios. El menú está en `nuevo/assets/nexus`.
- `motores.sh` y `motores/`: descargan y compilan los demás motores, cada uno en su versión exacta.
- `motor-wii.sh`: compila el motor de Wii una vez y lo guarda, porque tarda mucho más que los demás.
- `.github/workflows/ipa.yml`: descarga PPSSPP en la versión exacta, aplica lo anterior y compila la IPA.

## Licencia

La app completa va con GPL 3.0 (ver `LICENSE-GPL3.txt`), porque bsnes y melonDS la usan. El código propio y PPSSPP son GPL 2.0 o posterior (ver `LICENSE`). PCSX-ReARMed, FCEUmm y Mupen64Plus-Next (con GLideN64) y [Dolphin](https://github.com/dolphin-emu/dolphin) en la versión de [Iridia](https://github.com/IridiaEmu/iridia) son GPL 2.0 o posterior, y mGBA, MPL 2.0. Cada motor es de sus autores y colaboradores. PPSSPP es de Henrik Rydgård y colaboradores. Fuente Montserrat: licencia OFL.

PSP y PlayStation son marcas de Sony. NES, Super Nintendo, Nintendo 64, Wii, Game Boy y Nintendo DS lo son de Nintendo. Nexus Emu no tiene relación con ellas ni con el proyecto PPSSPP.
