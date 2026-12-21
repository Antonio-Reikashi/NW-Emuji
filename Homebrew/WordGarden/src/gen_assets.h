#ifndef WG_GEN_ASSETS_H
#define WG_GEN_ASSETS_H
#define WORD_COUNT 40
#define THEME_COUNT 4
#define LANG_COUNT 10
enum { LANG_IT, LANG_EN, LANG_JA, LANG_FR, LANG_DE, LANG_ES, LANG_PT, LANG_KO, LANG_ZH, LANG_AR };
static const char *const LANG_CODES[LANG_COUNT] = {"it", "en", "ja", "fr", "de", "es", "pt", "ko", "zh", "ar"};
enum { STR_APP_NAME, STR_TAGLINE, STR_START, STR_GARDEN, STR_HERBARIUM, STR_CHOOSE, STR_BACK, STR_MENU, STR_BED, STR_STUDY, STR_REVIEW, STR_CONT, STR_NEW_WORD, STR_Q_MEANING, STR_Q_READING, STR_Q_WORD, STR_CORRECT, STR_WRONG, STR_GREW, STR_BLOOMED, STR_ST0, STR_ST1, STR_ST2, STR_ST3, STR_IN_BLOOM, STR_LOCKED, STR_RESUME, STR_LANGUAGE, STR_AUTO, STR_RESTART, STR_RESTART_Q, STR_YES, STR_NO, STR_TH_NATURE, STR_TH_COLOURS, STR_TH_SEASONS, STR_TH_FOOD, STR_SAVED, STR_COUNT };
enum { UI_H1, UI_BODY, UI_SMALL };
enum { MEAN_BIG, MEAN_CHOICE, MEAN_SMALL };
enum { KANJI_HUGE, KANJI_LABEL, KANJI_CELL };
enum { KANA_BIG, KANA_SMALL };
enum { NUM_H1, NUM_BODY, NUM_SMALL };
#define TXT_UI(s, st) ((s) * 3 + (st))
#define TXT_MEAN(w, st) (114 + (w) * 3 + (st))
#define JP_KANJI(w, st) ((w) * 3 + (st))
#define JP_KANA(w, st) (120 + (w) * 2 + (st))
#define JP_THEME(t) (200 + (t) * 2)
#define JP_THEMEKANA(t) (201 + (t) * 2)
#define JP_TITLE 208
#define JP_TITLE_SMALL 209
#define JP_TITLE_KANA 210
#define JP_BRAND 211
#define JP_HOMEBREW 212
#define JP_CHEV_L 213
#define JP_CHEV_R 214
#define JP_NUM(st, d) (215 + (st) * 11 + (d))
#define JP_LANGNAME(l) (248 + (l))
enum { SPR_GLOW, SPR_DISC, SPR_RING, SPR_RIPPLE, SPR_SPARK, SPR_RRECT, SPR_RRECT_LINE, SPR_PETAL, SPR_LEAF, SPR_STEM, SPR_FLOWER0, SPR_FLOWER1, SPR_FLOWER2, SPR_FLOWER3, SPR_CENTER, SPR_BUD, SPR_SEPAL, SPR_MOUND, SPR_SEED, SPR_DROP, SPR_RAY, SPR_SHADOW, SPR_SEAL_24237, SPR_SEAL_28982, SPR_SEAL_33394, SPR_SEAL_23395, SPR_SEAL_39135, SPR_SEAL_37969, SPR_BTN_CIRCLE, SPR_BTN_CROSS, SPR_BTN_TRIANGLE, SPR_BTN_SQUARE, SPR_BTN_DPAD, SPR_BTN_START, SPR_BTN_SELECT, SPR_BTN_L, SPR_BTN_R, SPR_COUNT };
#define SPR_SEAL_GARDEN SPR_SEAL_24237
#define SPR_SEAL_HERBARIUM SPR_SEAL_37969
static const int THEME_SEAL[THEME_COUNT] = {SPR_SEAL_28982, SPR_SEAL_33394, SPR_SEAL_23395, SPR_SEAL_39135};
typedef struct { unsigned char theme, shape, r, g, b, nkanji; } WordInfo;
static const WordInfo WORDS[WORD_COUNT] = {
  {0, 0, 0xF6, 0xB8, 0xC8, 1},
  {0, 3, 0x9F, 0xD8, 0xA8, 1},
  {0, 2, 0xB7, 0xA6, 0xF0, 1},
  {0, 1, 0x8E, 0xC9, 0xF2, 1},
  {0, 0, 0xA6, 0xD0, 0xFF, 1},
  {0, 3, 0xF3, 0xE3, 0xB4, 1},
  {0, 1, 0xFF, 0xE9, 0xA8, 1},
  {0, 2, 0x9D, 0xB8, 0xE8, 1},
  {0, 0, 0xC9, 0xF0, 0xE4, 1},
  {0, 3, 0x8F, 0xE0, 0xC8, 1},
  {1, 2, 0xE8, 0x55, 0x4A, 1},
  {1, 0, 0x4F, 0x8F, 0xE6, 1},
  {1, 3, 0xF7, 0xF2, 0xEB, 1},
  {1, 1, 0x6B, 0x5A, 0x8C, 1},
  {1, 0, 0x7C, 0xCB, 0x8A, 1},
  {1, 1, 0xF5, 0xD3, 0x5C, 2},
  {1, 2, 0xA7, 0x7B, 0xE0, 1},
  {1, 3, 0xC4, 0x8A, 0x5C, 2},
  {1, 1, 0xEB, 0xCC, 0x97, 2},
  {1, 0, 0xFA, 0xBA, 0xC9, 2},
  {2, 0, 0xFA, 0xBA, 0xC9, 1},
  {2, 1, 0xFF, 0x9C, 0x7A, 1},
  {2, 3, 0xE9, 0x92, 0x5A, 1},
  {2, 2, 0xDD, 0xEB, 0xFF, 1},
  {2, 0, 0xFF, 0xD1, 0xDC, 1},
  {2, 1, 0xF2, 0xF7, 0xFF, 1},
  {2, 3, 0xE2, 0x58, 0x3E, 2},
  {2, 1, 0xFF, 0xB3, 0x5C, 2},
  {2, 2, 0x9D, 0xAA, 0xFF, 2},
  {2, 0, 0xF3, 0xE3, 0xB4, 2},
  {3, 1, 0xF7, 0xF2, 0xEB, 1},
  {3, 3, 0xA9, 0xD8, 0x9A, 1},
  {3, 2, 0xA6, 0xD0, 0xFF, 1},
  {3, 0, 0x8E, 0xC9, 0xF2, 1},
  {3, 1, 0xE9, 0x8A, 0x8A, 1},
  {3, 2, 0xFF, 0xE9, 0xA8, 1},
  {3, 3, 0x7C, 0xCB, 0x8A, 2},
  {3, 0, 0xFF, 0xB3, 0x5C, 2},
  {3, 1, 0xE8, 0x55, 0x4A, 2},
  {3, 2, 0xFA, 0xBA, 0xC9, 2},
};
#define LAYOUT_BACK_Y 256
#define LAYOUT_FRONT_Y 446
static const int LAYOUT_COLS[5] = {96, 288, 480, 672, 864};
#define LAYOUT_PSP_BACK_Y 216
#define LAYOUT_PSP_FRONT_Y 428
#define LAYOUT_POND_TOP 300
#define LAYOUT_POND_BOT 414
#define LAYOUT_MOON_X 700
#define LAYOUT_MOON_Y 92
#define LAYOUT_LANTERN_X 192
#define LAYOUT_LANTERN_Y 300
#endif
