# SwitchKit

Small shared layer for our Nintendo Switch homebrew programs (Emuji Controller Lab, Emuji Kana, Word Garden). GPL-3.0-or-later.

- `source/nxk_gfx.c`: deko3d sprite batcher (textured quads, alpha and additive blending, clipping), 720p in handheld mode and 1080p in TV mode, atlas loader (`WGA1`, optionally zlib-compressed as `WGZ1`).
- `source/nxk_sys.c`: controllers, touch screen (taps and swipes), motion sensors, vibration, system language, atomic saves under `sdmc:/switch/<program>/`.
- `source/nxk_audio.c`: audout mixer with simple synthesized voices (sine, triangle, square, noise, plucked string).
- `shaders/`: the two GLSL shaders, compiled with `uam` at build time.
- `tools/nxkassets.py`: text, glyph and sprite atlases and the NRO icon, built with Pillow (Raqm) from the OFL fonts.
- `build-nro.sh <program folder>`: builds one program from its `nro.conf`.

## Requirements

- devkitPro with devkitA64, libnx, deko3d, uam and switch-tools (`nacptool`, `elf2nro`), and the zlib portlib. `DEVKITPRO` defaults to `/Volumes/HBLabWork/dkproot/opt/devkitpro`.
- A Python 3 with Pillow (built with Raqm), numpy and fontTools, passed as `NXK_PYTHON`.
- Fonts: Noto Sans JP from `OpenVita/EngineBuild/fonts`, Noto Sans KR/SC from `WordGarden/third_party/fonts` (SIL OFL 1.1).

## Build

```sh
export NXK_PYTHON=/path/to/python
Homebrew/SwitchKit/build-nro.sh Homebrew/EmujiControllerLab   # build/EmujiControllerLab.nro
Homebrew/SwitchKit/build-nro.sh Homebrew/EmujiKana             # build/EmujiKana.nro
Homebrew/SwitchKit/build-nro.sh Homebrew/WordGarden/switch     # switch/build/WordGarden.nro
```

`OUT=<dir>` changes the output folder. The build is reproducible: the same sources and tools give the same NRO bytes, whatever the output folder.

The NRO files are copied to `OpenPS2/Resources/Demos/Switch/`. The app copies them once into `Documents/Games/Switch/`.
