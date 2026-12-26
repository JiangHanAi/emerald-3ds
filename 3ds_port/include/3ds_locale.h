#ifndef CTR_LOCALE_H
#define CTR_LOCALE_H

/* The platform sources (3ds_data.c) build without the game's include
 * directories: there, by path. */
#if defined(__has_include) && !__has_include("constants/global.h")
#include "../../include/constants/global.h"
#else
#include "constants/global.h"
#endif

#ifndef CTR_LANG_PT_BR
#define CTR_LANG_PT_BR 0
#endif

#ifndef CTR_LANG_ZH_CN
#define CTR_LANG_ZH_CN 0
#endif

/* Native UI literals are converted from UTF-8 into the game font encoding.
 * The port's own interface follows the game's language, or Brazilian
 * Portuguese / Simplified Chinese over the English game when built with
 * PORT_LANG=pt_br (CTR_LANG_PT_BR) or PORT_LANG=zh_cn (CTR_LANG_ZH_CN);
 * the game's own texts stay those of its ROM. */
#if CTR_LANG_PT_BR
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (portuguese)
#elif GAME_LANGUAGE == LANGUAGE_SPANISH
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (spanish)
#elif GAME_LANGUAGE == LANGUAGE_FRENCH
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (french)
#elif GAME_LANGUAGE == LANGUAGE_ITALIAN
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (italian)
#elif GAME_LANGUAGE == LANGUAGE_GERMAN
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (german)
#elif GAME_LANGUAGE == LANGUAGE_JAPANESE
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (japanese)
#else
#define CTR_TEXT(english, spanish, french, italian, portuguese, german, japanese) (english)
#endif

/* A text only English and Portuguese have. */
#define CTR_TEXT_PT(english, portuguese) CTR_TEXT(english, english, english, english, portuguese, english, english)
/* The same with a German text. */
#define CTR_TEXT_PT_DE(english, portuguese, german) CTR_TEXT(english, english, english, english, portuguese, german, english)

/* The same with French, Italian and German texts. */
#define CTR_TEXT_FR_IT_PT_DE(english, french, italian, portuguese, german) \
    CTR_TEXT(english, english, french, italian, portuguese, german, english)

/* 仅简体中文构建使用的文本选择宏；Phase 2 起接入原生底部/HUD 文案。 */
#if CTR_LANG_ZH_CN
#define CTR_TEXT_ZH(other, chinese) (chinese)
#else
#define CTR_TEXT_ZH(other, chinese) (other)
#endif

#endif
