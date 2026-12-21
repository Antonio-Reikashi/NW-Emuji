# Word Garden (言葉の庭, Giardino di parole)

Word Garden is a calm, original homebrew game for PS Vita (primary target, 960×544) and PSP (480×272). Both are built from the same C source.

Each plant in a night-time Japanese garden is a word:
1. Pick a seed and you see its word card: kanji, kana and meaning.
2. Answer a short quiz: the meaning, then the reading, then "which word?".
3. Each right answer waters the plant: seed → sprout → bud → bloom, with a petal burst.

There are 40 beginner words in 4 beds: nature, colours, seasons and food. The herbarium (図鑑) collects every flower.

GPL-3.0-or-later. All code, text and art are our own; the fonts are OFL. See CREDITS.md.

## Controls

| Input | Action |
|---|---|
| D-pad / left stick | Move |
| Confirm button | Choose. It follows the console setting: ○ or ✕ on Vita (`SCE_SYSTEM_PARAM_ID_ENTER_BUTTON`), `PSP_SYSTEMPARAM_ID_INT_BUTTON_SWAP` on PSP. |
| The other face button | Back |
| L / R | Change flower bed |
| △ | Herbarium |
| START | Menu: resume, herbarium, language, restart the garden |

## Showcase mode (for screenshots)

Showcase mode starts with a garden mostly in bloom, with some plants at other growth stages. It never touches the real save. There are three ways to start it:

**On the title screen:** hold **L+R** for 1 s, or hold **SELECT** for 2 s.

**With a config file:** create `wordgarden.cfg`:
- Vita: `ux0:data/WordGarden/wordgarden.cfg`
- PSP: `ms0:/PSP/SAVEDATA/NWGD00001/wordgarden.cfg`

Example contents:
```
showcase=1          # the full garden
screen=garden       # open directly on: title | garden | card | quiz | bloom | herbarium | menu
lang=it             # it en ja fr de es pt ko zh ar (optional; otherwise the system language)
tour=1              # optional: cycles title → garden → card → quiz → bloom → herbarium by itself
bed=1               # optional: 0 nature, 1 colours, 2 seasons, 3 food
```

**On desktop:** `build/desktop/WordGarden --showcase --screen quiz --lang it [--shot out.bmp --frames 150]`

## Languages

- **Meanings and UI** come in it (source), en, ja, fr, de, es, pt, ko, zh-Hans and ar. The files are `data/words.json` and `data/ui_strings.json`.
- **System language:** the game reads it from the console and falls back to English. Neither console has an Arabic system language, so Arabic is chosen in the in-game menu (Lingua / Language). That choice is saved.
- **Text rendering:** all text is shaped at build time with HarfBuzz/Raqm and stored as pre-rendered atlases. Arabic (RTL, joined forms), Korean and Chinese need no shaping code on the console.

## Build

Requirements:
- vitasdk in `~/vitasdk`, with `vdpm install sdl2`.
- pspdev in `~/pspdev`. Its compiler needs `brew install libmpc`.
- A Python with Pillow (built with raqm), numpy and fontTools, passed to CMake as `WG_PYTHON`.

```sh
export VITASDK=~/vitasdk PSPDEV=~/pspdev PATH=$VITASDK/bin:$PSPDEV/bin:$PATH
python3 tools/make_livearea.py                     # LiveArea / XMB images (committed in livearea/)
cmake -S . -B build/vita -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake -DWG_PYTHON=python3
cmake --build build/vita     # build/vita/WordGarden.vpk + build/vita/NWGD00001/ (unpacked)
psp-cmake -S . -B build/psp -DWG_PYTHON=python3
cmake --build build/psp      # build/psp/pkg/Word Garden/EBOOT.PBP + assets/ (copy the folder to ms0:/PSP/GAME/)
cmake -S . -B build/desktop -DWG_PYTHON=python3 && cmake --build build/desktop   # dev/screenshots
```

Font subsets live in `assets/fonts/`. To rebuild them from the full fonts, run `tools/fetch_fonts.sh`; Noto Sans JP is the one in `OpenVita/EngineBuild/fonts`.

## Nintendo Switch

The Switch version (`switch/`) is built from the same `game.c` with `src/plat_switch.c` and `src/gfx_nx.c` (deko3d, through `../SwitchKit`). The other targets compile exactly as before: every Switch change is behind `__SWITCH__`.

- 1080p in TV mode, 720p in handheld mode, with assets drawn at twice the Vita size.
- Six flower beds (60 words): the four of the other versions plus animals (動物) and town (町), from `data/words_switch.json`.
- Quick review (−): ten questions on the words already in bloom, with a best score.
- Progress view (Y): every bed by growth stage, accuracy, answers, reviews, best review and days studied.
- Touch: tap a plant, a choice, a menu item or a button hint; swipe to change bed.
- Sound: plucked-string effects synthesized at run time (menu: Sound on/off).
- A confirms, B goes back, X opens the herbarium, + opens the menu (with Quit), L/R or ZL/ZR change bed.
- Saves: `sdmc:/switch/WordGarden/garden.sav` (atomic, checksummed); `wordgarden.cfg` in the same folder accepts the showcase options, plus `screen=progress`.

Build: `../SwitchKit/build-nro.sh switch` → `switch/build/WordGarden.nro`. The assets come from `tools/switch_assets.py` (`build_assets.py --switch --scale 2.0`); font subsets go to the build folder, not to `assets/fonts/`.

## Layout

| Path | Contents |
|---|---|
| `src/` | `game.c` (the whole game), `gfx.c` (SDL2 drawing), `plat_vita.c`, `plat_psp.c`, `plat_desktop.c`, the generated `gen_assets.h`; for Switch `game_switch.inc`, `game_switch.h`, `gfx_nx.c`, `plat_switch.c` |
| `tools/` | `art.py` (procedural art), `build_assets.py` (fonts → atlases, sprites, backdrop), `make_livearea.py` |
| `data/` | Word list and UI strings |
| `livearea/` | `icon0`, `pic0`, LiveArea `bg`/`startup`, `template.xml`, PSP `ICON0`/`PIC1` |

Title ID: `NWGD00001`. Saves go to `ux0:data/WordGarden/garden.sav` (Vita) and `ms0:/PSP/SAVEDATA/NWGD00001/garden.sav` (PSP). Writes are atomic and checksummed, and the first run starts cleanly.
