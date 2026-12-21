# Emuji Kana

A short hiragana and katakana recognition quiz for Nintendo Switch. GPL-3.0-or-later.

- Rounds of ten questions: kana → romaji, romaji → kana, or mixed; hiragana, katakana or both; the 46 basic kana or all 71 with dakuten and handakuten.
- Kana you miss come back more often. Wrong answers show the right one; the result lists what to review.
- Chart (gojūon table) with the state of each kana: not seen, learning, learned (at least 3 right and 80%).
- Best scores and per-kana statistics are saved in `sdmc:/switch/EmujiKana/kana.sav` (atomic write, checksum).
- Controls: D-pad or left stick, A, B, L/R; or touch. + quits from the menu.

Kana are drawn with Noto Sans JP (SIL OFL 1.1). Texts in it, en, de, es, fr, ja, ko, pt, zh.

Build: `../SwitchKit/build-nro.sh .` (see `../SwitchKit/README.md`).
