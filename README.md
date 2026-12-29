# Nexus Emu

Emulador para iPhone con un menú tipo consola. Hecho por **Jafeth.xn** y **ItsKroxz**.

| Consola | Estado | Necesita |
|---|---|---|
| PSP | Funciona (PPSSPP) | Nada más |
| PS1 | En camino | Nada más. La BIOS será opcional |
| PS Vita | En camino | JIT y el firmware oficial |

## Instalar

1. Descarga `Nexus-Emu.ipa` desde **Releases**.
2. Fírmala e instálala con tu propio Apple ID o certificado. La IPA viene sin firmar.
3. Abre la app, toca **+** y elige tu juego. Nexus Emu detecta de qué consola es.

Formatos de PSP: `.iso`, `.cso`, `.chd`, `.pbp` y `.zip`. Usa copias de tus propios juegos: aquí no se incluyen ni se enlazan juegos, BIOS ni firmware.

## Cómo está hecho

Nexus Emu es una versión modificada de [PPSSPP](https://github.com/hrydgard/ppsspp).

- `cambios.patch`: lo que se cambia en los archivos de PPSSPP.
- `nuevo/`: archivos propios. El menú está en `nuevo/assets/nexus`.
- `.github/workflows/ipa.yml`: descarga PPSSPP en la versión exacta, aplica lo anterior y compila la IPA.

## Licencia

GPL 2.0 o posterior, la misma que PPSSPP (ver `LICENSE`). PPSSPP es de Henrik Rydgård y colaboradores. Fuente Montserrat: licencia OFL.

PSP, PS Vita y PlayStation son marcas de Sony. Nexus Emu no tiene relación con Sony ni con el proyecto PPSSPP.
