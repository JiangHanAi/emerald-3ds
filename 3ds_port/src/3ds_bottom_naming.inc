/* Part of 3ds_bottom_ui.c: the naming screen's keyboard (included after 3ds_bottom_game.inc). */

#include "3ds_naming_kana.h"

/* ------------------------------------------------------------------------ */
/* The naming screen                                                        */
/* ------------------------------------------------------------------------ */

/*
 * The keyboard of the player's name, a Pokémon's nickname, a box's name and
 * Walda's phrase (naming_screen.c): over the whole screen, with the
 * player's or the Pokémon's own picture. What the keys write, the question,
 * the limits and the pages are the game's (CtrNamingView); a tap is the
 * event the key would give (CtrNaming_NativeTap).
 */
enum
{
    HIT_NAME_KEY = 0,           /* + row * NAME_KEY_COLS + column */
    HIT_NAME_TAB = HIT_ROW,     /* + 0..2: the pages in the order shown */
    HIT_NAME_BACK = HIT_ROW + 4,
    HIT_NAME_OK,
    HIT_NAME_MSG,
    HIT_NAME_CELL = HIT_ACTION, /* + the text's character cell */
};

#define NAME_KEY_COLS CTR_NAMING_COLS
_Static_assert(CTR_NAMING_ROWS * NAME_KEY_COLS <= HIT_NAME_TAB, "naming key hits must fit below tab hits");
#define NAME_PORTRAIT_X 8
#define NAME_PORTRAIT_Y 16
#define NAME_PORTRAIT_S 76
#define NAME_TITLE_X 90
#define NAME_TITLE_W 222
#define NAME_TITLE_H 26
#define NAME_ENTRY_Y 48
#define NAME_ENTRY_H 44
#define NAME_TABS_Y 98
#define NAME_TABS_H 18
#define NAME_KEYS_Y 121
#define NAME_KEY_H 23
#define NAME_KEY_GAP 3
#define NAME_KEYS_X 8
#define NAME_KEYS_W 230
#define NAME_BUTTONS_X 246
#define NAME_BUTTONS_W 66

/* The pages as the tabs show them: the game's page numbers (0 symbols, 1 upper, 2 lower). */
#define NAME_TABS 3
static const u8 sNameTabPages[NAME_TABS] = {1, 2, 0};
_Static_assert(CTR_NAMING_ROWS * NAME_KEY_COLS + CTR_NAMING_TEXT + NAME_TABS + 2 <= ARRAY_COUNT(sHits),
               "hit regions must fit the widest naming screen, including DEL and OK");

#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
/* 简体中文全拼键盘独立命中 ID（避开原 HIT_NAME_KEY 0..0x4F、TAB 0x50..0x52、BACK/OK/MSG 0x54..0x56、CELL 0x60..0x6F）。 */
#define HIT_NAME_ZH_TAB    0x57u
#define HIT_NAME_ZH_PREV   0x70u
#define HIT_NAME_ZH_NEXT   0x71u
#define HIT_NAME_ZH_CLEAR  0x72u
#define HIT_NAME_ZH_SPACE  0x73u
#define HIT_NAME_ZH_CAND   0x80u /* + 0..6: 7 个候选字槽位 */
#define HIT_NAME_ZH_LETTER 0x90u /* + 0..25: A..Z 字母键 */

#define ZH_BAR_Y      120
#define ZH_BAR_H      24
#define ZH_PY_X       8
#define ZH_PY_W       50
#define ZH_PREV_X     60
#define ZH_PREV_W     19
#define ZH_CAND_X0    81
#define ZH_CAND_W     28
#define ZH_CAND_STEP  30
#define ZH_NEXT_X     291
#define ZH_NEXT_W     21
#define ZH_KEY_Y0     147
#define ZH_KEY_W      22
#define ZH_KEY_H      23
#define ZH_KEY_STEP_X 24
#define ZH_KEY_STEP_Y 25
#define ZH_BTN_X      250
#define ZH_BTN_W      62
#define ZH_BTN_H      35
#define ZH_BTN_OK_Y   185

static const u8 *NamePair(u8 lead, u8 trail)
{
    static u8 text[3];

    text[0] = lead;
    text[1] = trail;
    text[2] = EOS;
    return text;
}
#endif

/* The page the game's own page button turns to: the next of its one-way cycle. */
static u8 NameNextPage(u8 page)
{
    return (page + 1) % NAME_TABS;
}

/* The tab that shows a page. */
static u8 NameTabOfPage(u8 page)
{
    for (u8 i = 0; i < NAME_TABS; ++i)
        if (sNameTabPages[i] == page)
            return i;
    return 0;
}

static const u8 *NameOne(u8 ch)
{
    static u8 text[2];

    text[0] = ch;
    text[1] = EOS;
    return text;
}

static const u8 *NameTabLabel(u8 page)
{
    switch (page)
    {
    case 1: return Ascii(CTR_TEXT("ABC", "ABC", "ABC", "ABC", "ABC", "ABC", "ア"));
    case 2: return Ascii(CTR_TEXT("abc", "abc", "abc", "abc", "abc", "abc", "あ"));
    }
    return Ascii(CTR_TEXT("123 !?", "123 !?", "123 !?", "123 !?", "123 !?", "123 !?", "1 ?"));
}

/* The player's or Pokémon's picture on its cream panel; the box and Walda's father have no picture of their own. */
static void DrawNamePortrait(const ViewState *s)
{
    const struct CtrNamingView *v = &s->nm;
    int oy = Plate(NAME_PORTRAIT_X, NAME_PORTRAIT_Y, NAME_PORTRAIT_S, NAME_PORTRAIT_S, sCreamPlate, PLATE_STATE_NORMAL);
    int px = NAME_PORTRAIT_X + (NAME_PORTRAIT_S - 64) / 2, py = oy + (NAME_PORTRAIT_S - 64) / 2 - 2;

    switch (v->use)
    {
    case NAMING_SCREEN_PLAYER:
    {
        int g = v->species == FEMALE ? 1 : 0;

        if (sRes.trainerPic[g])
            DrawSprite(sRes.trainerPic[g], 8, 8, px, py, sRes.trainerPicPal[g].c);
        break;
    }
    case NAMING_SCREEN_CAUGHT_MON:
    case NAMING_SCREEN_NICKNAME:
    {
        int slot = v->species ? FrontPic(v->species, v->shiny) : -1;

        if (!DrawGen5PortraitForm(v->species, CtrGen5_ResolveForm(MenuGen5National(v->species),v->personality,0u,v->deoxysSpeed), v->shiny, px, py, 64) && slot >= 0)
            DrawSprite(sFronts[slot].tiles, 8, 8, px, py, sFronts[slot].pal.c);
        break;
    }
    case NAMING_SCREEN_BOX:
        FillRect(px + 8, py + 14, 48, 36, PackRgb(22, 28, 38));
        FillRect(px + 10, py + 16, 44, 32, PackRgb(122, 176, 240));
        FillRect(px + 10, py + 16, 44, 9, PackRgb(168, 208, 255));
        FillRect(px + 24, py + 32, 16, 5, PackRgb(252, 245, 234));
        break;
    default:
        /* Walda's father, as the game shows him: a man's silhouette. */
        FillRect(px + 22, py + 10, 20, 20, PackRgb(244, 208, 168));
        FillRect(px + 14, py + 32, 36, 28, PackRgb(106, 138, 208));
        break;
    }
}

/* "3/7": the characters in the text and how many it takes. */
static const u8 *NameCount(const struct CtrNamingView *v)
{
    static u8 text[12];
    u8 *end;
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    u8 max = v->maxChars < CTR_NAMING_TEXT ? v->maxChars : CTR_NAMING_TEXT;
    u8 n = (u8)CtrZhIme_ByteLen(v->text, max);

    end = ConvertIntToDecimalStringN(text, n, STR_CONV_MODE_LEFT_ALIGN, 2);
    *end++ = CHAR_SLASH;
    end = ConvertIntToDecimalStringN(end, v->maxChars, STR_CONV_MODE_LEFT_ALIGN, 2);
    *end++ = CHAR_B;
    *end = EOS;
#else
    u8 n = 0;

    for (u8 i = 0; i < v->maxChars && i < CTR_NAMING_TEXT; ++i)
        if (v->text[i] != EOS)
            ++n;
    end = ConvertIntToDecimalStringN(text, n, STR_CONV_MODE_LEFT_ALIGN, 2);
    *end++ = CHAR_SLASH;
    ConvertIntToDecimalStringN(end, v->maxChars, STR_CONV_MODE_LEFT_ALIGN, 2);
#endif
    return text;
}

static void DrawNameTitle(const ViewState *s)
{
    const struct CtrNamingView *v = &s->nm;
    int oy = Plate(NAME_TITLE_X, NAME_PORTRAIT_Y, NAME_TITLE_W, NAME_TITLE_H, sEmerald, PLATE_STATE_NORMAL);
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    int badgeX = NAME_TITLE_X + NAME_TITLE_W - 50, badgeW = 44;
    int end = TextIn(v->title, NAME_TITLE_X, oy, NAME_TITLE_W - 54, NAME_TITLE_H, &sNormal, 'l', STYLE_WHITE, 8);

    if ((v->use == NAMING_SCREEN_CAUGHT_MON || v->use == NAMING_SCREEN_NICKNAME) && end < badgeX - 10)
        GenderSign(end + 3, TextY(oy, NAME_TITLE_H, &sSmall), v->gender);
    FillRect(badgeX, oy + 5, badgeW, NAME_TITLE_H - 10, PackRgb(16, 56, 44));
    TextIn(NameCount(v), badgeX, oy, badgeW, NAME_TITLE_H, &sSmall, 'c', STYLE_WHITE, 0);
#else
    int end = TextIn(v->title, NAME_TITLE_X, oy, NAME_TITLE_W - 48, NAME_TITLE_H, &sNormal, 'l', STYLE_WHITE, 8);

    if ((v->use == NAMING_SCREEN_CAUGHT_MON || v->use == NAMING_SCREEN_NICKNAME) && end < NAME_TITLE_X + NAME_TITLE_W - 52)
        GenderSign(end + 3, TextY(oy, NAME_TITLE_H, &sSmall), v->gender);
    FillRect(NAME_TITLE_X + NAME_TITLE_W - 46, oy + 5, 38, NAME_TITLE_H - 10, PackRgb(16, 56, 44));
    TextIn(NameCount(v), NAME_TITLE_X + NAME_TITLE_W - 46, oy, 38, NAME_TITLE_H, &sSmall, 'c', STYLE_WHITE, 0);
#endif
}

/* The text: a cell for each character it can take, the one the next key writes in marked. */
static void DrawNameEntry(const ViewState *s, bool8 hit)
{
    const struct CtrNamingView *v = &s->nm;
    int oy = Plate(NAME_TITLE_X, NAME_ENTRY_Y, NAME_TITLE_W, NAME_ENTRY_H, sCreamPlate, PLATE_STATE_NORMAL);
    int max = v->maxChars < CTR_NAMING_TEXT ? v->maxChars : CTR_NAMING_TEXT;
    int cw = (NAME_TITLE_W - 16) / (max ? max : 1), x0;
    u16 line = PackRgb(150, 140, 126), caret = PackRgb(255, 120, 40);

    if (cw > 26)
        cw = 26;
    x0 = NAME_TITLE_X + (NAME_TITLE_W - cw * max) / 2;
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    {
        int len = (int)CtrZhIme_ByteLen(v->text, (size_t)max);
        int snapCaret = (int)CtrZhIme_SnapCharOffset(v->text, (size_t)max, v->caret);

        for (int i = 0; i < max; )
        {
            bool8 isZh = (i + 1 < len && CtrZh_IsPair(v->text[i], v->text[i + 1]));
            int span = isZh ? 2 : 1;
            int cellW = cw * span;
            int cx = x0 + i * cw, cy = oy + 6;
            bool8 active = (i == snapCaret) || (v->caret >= len && i == len);

            if (isZh)
                TextIn(NamePair(v->text[i], v->text[i + 1]), cx, cy, cellW, 22, &sNormal, 'c', STYLE_INK, 0);
            else if (i < len && v->text[i] != EOS)
                TextIn(NameOne(v->text[i]), cx, cy, cellW, 22, &sNormal, 'c', STYLE_INK, 0);
            FillRect(cx + 2, oy + NAME_ENTRY_H - 14, cellW - 4, active ? 3 : 2, active ? caret : line);
            if (active)
                FillRect(cx + cellW / 2 - 2, oy + 4, 5, 2, caret);
            if (hit)
                AddHit(cx, NAME_ENTRY_Y, cellW, NAME_ENTRY_H, (u8)(HIT_NAME_CELL + i));
            i += span;
        }
    }
#else
    for (int i = 0; i < max; ++i)
    {
        int cx = x0 + i * cw, cy = oy + 6;

        if (v->text[i] != EOS)
            TextIn(NameOne(v->text[i]), cx, cy, cw, 22, &sNormal, 'c', STYLE_INK, 0);
        FillRect(cx + 2, oy + NAME_ENTRY_H - 14, cw - 4, i == v->caret ? 3 : 2, i == v->caret ? caret : line);
        if (i == v->caret)
            FillRect(cx + cw / 2 - 2, oy + 4, 5, 2, caret);
        if (hit)
            AddHit(cx, NAME_ENTRY_Y, cw, NAME_ENTRY_H, HIT_NAME_CELL + i);
    }
#endif
}

/*
 * The tabs: the page shown is lit. The game's cursor on its page button (the
 * buttons' column, first row) is on the tab of the page that button turns to.
 * `live`: the keys take taps and show a press and the cursor; `hit`: they have
 * their zones (also while the keyboard is busy, for a part redraw to find them).
 */
static void DrawNameTabs(const ViewState *s, bool8 live, bool8 hit)
{
    const struct CtrNamingView *v = &s->nm;
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    int total = NAME_TABS + 1;
    int gap = 4, w = (304 - (total - 1) * gap) / total;
    int x0 = 8 + (304 - (total * w + (total - 1) * gap)) / 2;
    bool8 zhOn = s->zhIme.active != 0;
    bool8 onPageButton = live && !zhOn && v->cursorX == v->cols && v->cursorY == 0;

    {
        bool8 pressed = live && s->pressed == HIT_NAME_ZH_TAB;
        int oy = Plate(x0, NAME_TABS_Y, w, NAME_TABS_H, zhOn || pressed ? sEmerald : sCreamPlate,
                       pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);

        TextIn(Ascii("拼音"), x0, oy, w, NAME_TABS_H, &sSmall, 'c', zhOn || pressed ? STYLE_WHITE : STYLE_INK, 2);
        if (hit)
            AddHit(x0, NAME_TABS_Y, w, NAME_TABS_H, HIT_NAME_ZH_TAB);
    }
    for (int i = 0; i < NAME_TABS; ++i)
    {
        int x = x0 + (i + 1) * (w + gap), oy;
        bool8 on = !zhOn && v->page == sNameTabPages[i], pressed = live && s->pressed == HIT_NAME_TAB + i;
        bool8 focus = onPageButton && sNameTabPages[i] == NameNextPage(v->page);

        oy = Plate(x, NAME_TABS_Y, w, NAME_TABS_H, on || pressed ? sEmerald : sCreamPlate,
                   pressed ? PLATE_STATE_PRESSED : focus ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL);
        TextIn(NameTabLabel(sNameTabPages[i]), x, oy, w, NAME_TABS_H, &sSmall, 'c', on || pressed ? STYLE_WHITE : STYLE_INK, 2);
        if (hit)
            AddHit(x, NAME_TABS_Y, w, NAME_TABS_H, HIT_NAME_TAB + i);
    }
#else
    int gap = 4, w = (304 - (NAME_TABS - 1) * gap) / NAME_TABS, x0 = 8 + (304 - (NAME_TABS * w + (NAME_TABS - 1) * gap)) / 2;
    bool8 onPageButton = live && v->cursorX == v->cols && v->cursorY == 0;

    for (int i = 0; i < NAME_TABS; ++i)
    {
        int x = x0 + i * (w + gap), oy;
        bool8 on = v->page == sNameTabPages[i], pressed = live && s->pressed == HIT_NAME_TAB + i;
        bool8 focus = onPageButton && sNameTabPages[i] == NameNextPage(v->page);

        oy = Plate(x, NAME_TABS_Y, w, NAME_TABS_H, on || pressed ? sEmerald : sCreamPlate,
                   pressed ? PLATE_STATE_PRESSED : focus ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL);
        TextIn(NameTabLabel(sNameTabPages[i]), x, oy, w, NAME_TABS_H, &sSmall, 'c', on || pressed ? STYLE_WHITE : STYLE_INK, 2);
        if (hit)
            AddHit(x, NAME_TABS_Y, w, NAME_TABS_H, HIT_NAME_TAB + i);
    }
#endif
}

/* The keys of the page, in groups of columns as the game lays them out, centred in the room the buttons leave. */
static void DrawNameKeys(const ViewState *s, bool8 live, bool8 hit)
{
    const struct CtrNamingView *v = &s->nm;
    int cols = v->cols;
    struct CtrNamingKeys keys;

    CtrNaming_LayoutKeys(v->spacer, v->gapAfter, cols, NAME_KEYS_X, NAME_KEYS_W, &keys);
    for (int r = 0; r < CTR_NAMING_ROWS; ++r)
    {
        int y = NAME_KEYS_Y + r * (NAME_KEY_H + NAME_KEY_GAP);

        for (int c = 0; c < cols; ++c)
        {
            u8 ch = v->keys[r][c], id = HIT_NAME_KEY + r * NAME_KEY_COLS + c;
            bool8 pressed = live && s->pressed == id, focus = live && v->cursorX == c && v->cursorY == r, blank = ch == CHAR_SPACE;
            int oy, x = keys.x[c];

            /* A column with no key, or a place the game's text gives no character. */
            if (x < 0 || ch == EOS)
                continue;
            oy = Plate(x, y, keys.width, NAME_KEY_H, pressed ? sEmerald : blank ? sGroupOff : sCreamPlate,
                       pressed ? PLATE_STATE_PRESSED : focus ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL);
            if (blank)
                FillRect(x + (keys.width - 10) / 2, oy + NAME_KEY_H - 8, 10, 2, PackRgb(150, 156, 166));
            else if (CtrNaming_IsKanaMark(ch))
            {
                int cx = x + keys.width / 2, cy = oy + NAME_KEY_H / 2;
                u16 ink = pressed ? PackRgb(255, 255, 255) : PackRgb(31, 49, 47);

                if (ch == CTR_NAMING_DAKUTEN)
                {
                    for (int i = 0; i < 3; ++i)
                    {
                        FillRect(cx - 5 + i, cy - 2 + i, 2, 2, ink);
                        FillRect(cx + i, cy - 2 + i, 2, 2, ink);
                    }
                }
                else
                {
                    FillRect(cx - 2, cy - 3, 4, 1, ink);
                    FillRect(cx - 3, cy - 2, 1, 4, ink);
                    FillRect(cx + 2, cy - 2, 1, 4, ink);
                    FillRect(cx - 2, cy + 2, 4, 1, ink);
                }
            }
            else
                TextIn(NameOne(ch), x, oy, keys.width, NAME_KEY_H, &sNormal, 'c',
                       pressed ? STYLE_WHITE : ch == CHAR_MALE ? STYLE_MALE : ch == CHAR_FEMALE ? STYLE_FEMALE : STYLE_INK, 0);
            if (hit)
                AddHit(x, y, keys.width, NAME_KEY_H, id);
        }
    }
}

static void DrawNameButtons(const ViewState *s, bool8 live, bool8 hit)
{
    const struct CtrNamingView *v = &s->nm;
    int h = 2 * NAME_KEY_H + NAME_KEY_GAP, oy;
    bool8 onButtons = live && v->cursorX == v->cols;

    oy = Plate(NAME_BUTTONS_X, NAME_KEYS_Y, NAME_BUTTONS_W, h, sRedPlate,
               live && s->pressed == HIT_NAME_BACK ? PLATE_STATE_PRESSED : onButtons && v->cursorY == 1 ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL);
    TextIn(Ascii(CTR_TEXT("DEL", "BORRAR", "EFFACER", "CANC.", "APAGAR", "LÖSCHEN", "けす")), NAME_BUTTONS_X, oy,
           NAME_BUTTONS_W, h, &sSmall, 'c', STYLE_WHITE, 2);
    oy = Plate(NAME_BUTTONS_X, NAME_KEYS_Y + 2 * (NAME_KEY_H + NAME_KEY_GAP), NAME_BUTTONS_W, h, sEmerald,
               live && s->pressed == HIT_NAME_OK ? PLATE_STATE_PRESSED : onButtons && v->cursorY == 2 ? PLATE_STATE_FOCUS : PLATE_STATE_NORMAL);
    TextIn(Ascii("OK"), NAME_BUTTONS_X, oy, NAME_BUTTONS_W, h, &sNormal, 'c', STYLE_WHITE, 2);
    if (hit)
    {
        AddHit(NAME_BUTTONS_X, NAME_KEYS_Y, NAME_BUTTONS_W, h, HIT_NAME_BACK);
        AddHit(NAME_BUTTONS_X, NAME_KEYS_Y + 2 * (NAME_KEY_H + NAME_KEY_GAP), NAME_BUTTONS_W, h, HIT_NAME_OK);
    }
}

/* No dock on these screens: its band gives way to the backdrop carried on under
 * the picture, and the screen ends in a strip of its own, lower. */
static void NameBackdrop(void)
{
    int y0 = sClipY0 > MENU_BAND_Y ? sClipY0 : MENU_BAND_Y;

    /* Plates made ahead (WarmScreens) draw nothing: the canvas is the shown screen's. */
    if (sPlateWarm)
        return;
    /* The band's own rows, drawn without the dock (menu.bin's second element),
     * in the part being drawn: its rows are the ones that belong there, so no
     * part of the backdrop is drawn twice and its lattice stays in step. */
    if (y0 < sClipY1)
        for (int x = sClipX0; x < sClipX1; ++x)
            memcpy(sDst + x * H + (H - sClipY1), sMenuBand + x * MENU_BAND_ROWS + (H - sClipY1),
                   (sClipY1 - y0) * sizeof(u16));
    FillRect(0, H - 16, W, 16, PackRgb(18, 52, 40));
    FillRect(0, H - 16, W, 1, PackRgb(160, 224, 184));
}

/*
 * The keys take taps, show a press and the cursor, only in KEYS. Busy (a page
 * turning, the cursor on its way to OK, the screen coming in or going out)
 * draws them as they will be with their zones: the change to KEYS is the cursor
 * and nothing else, a part of the screen (NamingDirty); NamingTap lets no tap
 * through meanwhile.
 */
/*
 * Nothing to touch here: a screen of the game's that runs on the top screen alone, or one of those drawn
 * here between two of its questions. The backdrop every such screen has, darkened, so it reads as not in
 * use; it brightens where there is something to answer. Drawn when the screen changes, never each frame.
 */
static void IdleBackdrop(void)
{
    NameBackdrop();
    ShadeRect(0, 0, W, H);
}

#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
static void DrawZhImeBar(const ViewState *s, bool8 live, bool8 hit)
{
    const ZhImeView *zh = &s->zhIme;
    bool8 pyPressed = live && s->pressed == HIT_NAME_ZH_CLEAR && zh->pyLen > 0;
    int oy;

    /* 左侧拼音/容量提示框（有拼音时点击清空）。 */
    if (zh->pyLen > 0)
    {
        oy = Plate(ZH_PY_X, ZH_BAR_Y, ZH_PY_W, ZH_BAR_H, pyPressed ? sEmerald : sCreamPlate,
                   pyPressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii(zh->py), ZH_PY_X, oy, ZH_PY_W, ZH_BAR_H, &sSmall, 'c',
               pyPressed ? STYLE_WHITE : STYLE_INK, 1);
        if (hit)
            AddHit(ZH_PY_X, ZH_BAR_Y, ZH_PY_W, ZH_BAR_H, HIT_NAME_ZH_CLEAR);
    }
    else
    {
        const char *tip = zh->candValid ? "拼音" : (zh->canSingle ? "仅余1B" : "已满");
        u8 style = zh->candValid ? STYLE_GRAY : STYLE_RED;

        oy = Plate(ZH_PY_X, ZH_BAR_Y, ZH_PY_W, ZH_BAR_H, sGroupOff, PLATE_STATE_NORMAL);
        TextIn(Ascii(tip), ZH_PY_X, oy, ZH_PY_W, ZH_BAR_H, &sSmall, 'c', style, 1);
    }

    /* 上一页 '<' 按钮。 */
    {
        bool8 prevOn = zh->candValid && zh->page > 0;
        bool8 pressed = live && prevOn && s->pressed == HIT_NAME_ZH_PREV;

        oy = Plate(ZH_PREV_X, ZH_BAR_Y, ZH_PREV_W, ZH_BAR_H,
                   pressed ? sEmerald : prevOn ? sCreamPlate : sGroupOff,
                   pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii("<"), ZH_PREV_X, oy, ZH_PREV_W, ZH_BAR_H, &sSmall, 'c',
               pressed ? STYLE_WHITE : prevOn ? STYLE_INK : STYLE_GRAY, 0);
        if (hit)
            AddHit(ZH_PREV_X, ZH_BAR_Y, ZH_PREV_W, ZH_BAR_H, HIT_NAME_ZH_PREV);
    }

    /* 候选字栏（每页最多 7 个汉字；无匹配或缺失词库时给出清晰提示）。 */
    if (zh->pyLen > 0 && zh->candCount == 0)
    {
        const char *emptyTip = zh->ready ? "无匹配" : "词库缺失";

        oy = Plate(ZH_CAND_X0, ZH_BAR_Y, 208, ZH_BAR_H, sGroupOff, PLATE_STATE_NORMAL);
        TextIn(Ascii(emptyTip), ZH_CAND_X0, oy, 208, ZH_BAR_H, &sSmall, 'c', STYLE_GRAY, 2);
    }
    else
    {
        for (u8 i = 0; i < ZH_IME_CAND_PER_PAGE; ++i)
        {
            int x = ZH_CAND_X0 + i * ZH_CAND_STEP;

            if (i < zh->candCount)
            {
                u8 id = (u8)(HIT_NAME_ZH_CAND + i);
                bool8 canPick = zh->candValid != 0;
                bool8 pressed = live && canPick && s->pressed == id;

                oy = Plate(x, ZH_BAR_Y, ZH_CAND_W, ZH_BAR_H,
                           pressed ? sEmerald : canPick ? sCreamPlate : sGroupOff,
                           pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
                TextIn(NamePair(zh->cand[i].lead, zh->cand[i].trail), x, oy, ZH_CAND_W, ZH_BAR_H,
                       &sNormal, 'c', pressed ? STYLE_WHITE : canPick ? STYLE_INK : STYLE_GRAY, 0);
                if (hit)
                    AddHit(x, ZH_BAR_Y, ZH_CAND_W, ZH_BAR_H, id);
            }
            else
                Plate(x, ZH_BAR_Y, ZH_CAND_W, ZH_BAR_H, sGroupOff, PLATE_STATE_NORMAL);
        }
    }

    /* 下一页 '>' 按钮。 */
    {
        bool8 nextOn = zh->candValid && (zh->page + 1 < zh->totalPages);
        bool8 pressed = live && nextOn && s->pressed == HIT_NAME_ZH_NEXT;

        oy = Plate(ZH_NEXT_X, ZH_BAR_Y, ZH_NEXT_W, ZH_BAR_H,
                   pressed ? sEmerald : nextOn ? sCreamPlate : sGroupOff,
                   pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii(">"), ZH_NEXT_X, oy, ZH_NEXT_W, ZH_BAR_H, &sSmall, 'c',
               pressed ? STYLE_WHITE : nextOn ? STYLE_INK : STYLE_GRAY, 0);
        if (hit)
            AddHit(ZH_NEXT_X, ZH_BAR_Y, ZH_NEXT_W, ZH_BAR_H, HIT_NAME_ZH_NEXT);
    }
}

static void DrawZhImeKeys(const ViewState *s, bool8 live, bool8 hit)
{
    static const char *const kRows[3] = { "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
    static const u8 kRowX[3] = { 8, 20, 8 };
    bool8 full = s->zhIme.pyLen >= CTR_ZH_IME_MAX_PINYIN;

    for (int r = 0; r < 3; ++r)
    {
        int y = ZH_KEY_Y0 + r * ZH_KEY_STEP_Y;

        for (int i = 0; kRows[r][i] != '\0'; ++i)
        {
            u8 idx = (u8)(kRows[r][i] - 'A');
            u8 id = (u8)(HIT_NAME_ZH_LETTER + idx);
            int x = kRowX[r] + i * ZH_KEY_STEP_X;
            bool8 pressed = live && !full && s->pressed == id;
            int oy = Plate(x, y, ZH_KEY_W, ZH_KEY_H,
                           pressed ? sEmerald : full ? sGroupOff : sCreamPlate,
                           pressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);

            TextIn(NameOne((u8)(CHAR_A + idx)), x, oy, ZH_KEY_W, ZH_KEY_H, &sNormal, 'c',
                   pressed ? STYLE_WHITE : full ? STYLE_GRAY : STYLE_INK, 0);
            if (hit)
                AddHit(x, y, ZH_KEY_W, ZH_KEY_H, id);
        }
    }

    /* 底行右侧：空格与清空拼音。 */
    {
        int y = ZH_KEY_Y0 + 2 * ZH_KEY_STEP_Y;
        bool8 spPressed = live && s->pressed == HIT_NAME_ZH_SPACE;
        bool8 clOn = s->zhIme.pyLen > 0;
        bool8 clPressed = live && clOn && s->pressed == HIT_NAME_ZH_CLEAR;
        int oy;

        oy = Plate(176, y, 34, ZH_KEY_H, spPressed ? sEmerald : sCreamPlate,
                   spPressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii("空格"), 176, oy, 34, ZH_KEY_H, &sSmall, 'c', spPressed ? STYLE_WHITE : STYLE_INK, 0);
        if (hit)
            AddHit(176, y, 34, ZH_KEY_H, HIT_NAME_ZH_SPACE);

        oy = Plate(212, y, 34, ZH_KEY_H, clPressed ? sEmerald : clOn ? sCreamPlate : sGroupOff,
                   clPressed ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
        TextIn(Ascii("清空"), 212, oy, 34, ZH_KEY_H, &sSmall, 'c',
               clPressed ? STYLE_WHITE : clOn ? STYLE_INK : STYLE_GRAY, 0);
        if (hit)
            AddHit(212, y, 34, ZH_KEY_H, HIT_NAME_ZH_CLEAR);
    }
}

static void DrawZhImeButtons(const ViewState *s, bool8 live, bool8 hit)
{
    int oy;

    oy = Plate(ZH_BTN_X, ZH_KEY_Y0, ZH_BTN_W, ZH_BTN_H, sRedPlate,
               live && s->pressed == HIT_NAME_BACK ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii("退格"), ZH_BTN_X, oy, ZH_BTN_W, ZH_BTN_H, &sSmall, 'c', STYLE_WHITE, 2);
    oy = Plate(ZH_BTN_X, ZH_BTN_OK_Y, ZH_BTN_W, ZH_BTN_H, sEmerald,
               live && s->pressed == HIT_NAME_OK ? PLATE_STATE_PRESSED : PLATE_STATE_NORMAL);
    TextIn(Ascii("确定"), ZH_BTN_X, oy, ZH_BTN_W, ZH_BTN_H, &sNormal, 'c', STYLE_WHITE, 2);
    if (hit)
    {
        AddHit(ZH_BTN_X, ZH_KEY_Y0, ZH_BTN_W, ZH_BTN_H, HIT_NAME_BACK);
        AddHit(ZH_BTN_X, ZH_BTN_OK_Y, ZH_BTN_W, ZH_BTN_H, HIT_NAME_OK);
    }
}

static void ZhImeSendSpace(const struct CtrNamingView *v)
{
    for (int r = 0; r < CTR_NAMING_ROWS; ++r)
        for (int c = 0; c < v->cols; ++c)
            if (v->keys[r][c] == CHAR_SPACE)
            {
                CtrNaming_NativeTap(CTR_NAMING_TAP_KEY, (u8)c, (u8)(r | (v->page << 4)));
                return;
            }
}
#endif

static void DrawGameNaming(const ViewState *s)
{
    const struct CtrNamingView *v = &s->nm;
    bool8 live = v->state == CTR_NAMING_VIEW_KEYS;
    bool8 hit = live || v->state == CTR_NAMING_VIEW_BUSY;

    /* Not made yet (its question is not printed): as any screen with nothing to touch. */
    if (v->state == CTR_NAMING_VIEW_NONE)
    {
        IdleBackdrop();
        return;
    }
    NameBackdrop();
    DrawNamePortrait(s);
    DrawNameTitle(s);
    DrawNameEntry(s, hit);
    DrawNameTabs(s, live, hit);
    if (v->state == CTR_NAMING_VIEW_MESSAGE)
    {
        /* "Sent to the PC": the keyboard gives way to what the game says; a tap goes on. */
        int oy = Plate(8, NAME_KEYS_Y - 4, 304, 100, sCreamPlate, PLATE_STATE_NORMAL);

        TextLines(v->msg, 20, oy + 10, 280, 16, 4, &sNormal, STYLE_INK, TRUE);
        AddHit(8, NAME_KEYS_Y - 4, 304, 100, HIT_NAME_MSG);
        return;
    }
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    if (s->zhIme.active)
    {
        DrawZhImeBar(s, live, hit);
        DrawZhImeKeys(s, live, hit);
        DrawZhImeButtons(s, live, hit);
        return;
    }
#endif
    DrawNameKeys(s, live, hit);
    DrawNameButtons(s, live, hit);
}

/* A tap on a zone, as the event it is for the game. */
static void NamingTap(u8 id)
{
    /* Busy keys have their zones, for the part redraw, and take no tap. */
    if (sShown.nm.state == CTR_NAMING_VIEW_BUSY || sShown.nm.state == CTR_NAMING_VIEW_NONE)
        return;
#if defined(CTR_LANG_ZH_CN) && CTR_LANG_ZH_CN
    if (id == HIT_NAME_ZH_TAB)
    {
        if (!sZhIme.active)
        {
            sZhIme.active = TRUE;
            PlaySE(SE_SELECT);
        }
        return;
    }
    if (id >= HIT_NAME_TAB && id < HIT_NAME_TAB + NAME_TABS)
    {
        u8 target = sNameTabPages[id - HIT_NAME_TAB];

        sZhIme.active = FALSE;
        ZhIme_ClearPinyin();
        if (target != sShown.nm.page)
            CtrNaming_NativeTap(CTR_NAMING_TAP_PAGE, target, 0);
        else
            PlaySE(SE_SELECT);
        return;
    }
    if (id == HIT_NAME_MSG)
    {
        CtrNaming_NativeTap(CTR_NAMING_TAP_MESSAGE, 0, 0);
        return;
    }
    if (id >= HIT_NAME_CELL && id < HIT_NAME_CELL + CTR_NAMING_TEXT)
    {
        CtrNaming_NativeTap(CTR_NAMING_TAP_CELL, (u8)(id - HIT_NAME_CELL), 0);
        return;
    }
    if (sShown.zhIme.active)
    {
        if (id >= HIT_NAME_ZH_LETTER && id < HIT_NAME_ZH_LETTER + 26u)
        {
            if (sZhIme.pyLen < CTR_ZH_IME_MAX_PINYIN)
            {
                sZhIme.py[sZhIme.pyLen++] = (char)('a' + (id - HIT_NAME_ZH_LETTER));
                sZhIme.py[sZhIme.pyLen] = '\0';
                sZhIme.page = 0u;
                PlaySE(SE_SELECT);
            }
            return;
        }
        if (id >= HIT_NAME_ZH_CAND && id < HIT_NAME_ZH_CAND + ZH_IME_CAND_PER_PAGE)
        {
            u8 slot = (u8)(id - HIT_NAME_ZH_CAND);

            if (sShown.zhIme.candValid && slot < sShown.zhIme.candCount)
            {
                CtrZhPinyinEntry e = sShown.zhIme.cand[slot];

                ZhIme_ClearPinyin();
                CtrNaming_NativeTap(CTR_NAMING_TAP_ZH_PAIR, e.lead, e.trail);
            }
            return;
        }
        if (id == HIT_NAME_ZH_PREV)
        {
            if (sShown.zhIme.candValid && sZhIme.page > 0u)
            {
                --sZhIme.page;
                PlaySE(SE_SELECT);
            }
            return;
        }
        if (id == HIT_NAME_ZH_NEXT)
        {
            if (sShown.zhIme.candValid && sZhIme.page + 1u < sShown.zhIme.totalPages)
            {
                ++sZhIme.page;
                PlaySE(SE_SELECT);
            }
            return;
        }
        if (id == HIT_NAME_ZH_CLEAR)
        {
            if (sZhIme.pyLen > 0u)
            {
                ZhIme_ClearPinyin();
                PlaySE(SE_BALL);
            }
            return;
        }
        if (id == HIT_NAME_ZH_SPACE)
        {
            ZhIme_ClearPinyin();
            ZhImeSendSpace(&sShown.nm);
            return;
        }
        if (id == HIT_NAME_BACK)
        {
            if (sZhIme.pyLen > 0u)
            {
                sZhIme.py[--sZhIme.pyLen] = '\0';
                sZhIme.page = 0u;
                PlaySE(SE_BALL);
            }
            else
                CtrNaming_NativeTap(CTR_NAMING_TAP_BACK, 0, 0);
            return;
        }
        if (id == HIT_NAME_OK)
        {
            ZhIme_ClearPinyin();
            CtrNaming_NativeTap(CTR_NAMING_TAP_OK, 0, 0);
            return;
        }
        return;
    }
#endif
    if (id < HIT_NAME_KEY + CTR_NAMING_ROWS * NAME_KEY_COLS)
        CtrNaming_NativeTap(CTR_NAMING_TAP_KEY, id % NAME_KEY_COLS, id / NAME_KEY_COLS | sShown.nm.page << 4);
    else if (id >= HIT_NAME_TAB && id < HIT_NAME_TAB + NAME_TABS)
        CtrNaming_NativeTap(CTR_NAMING_TAP_PAGE, sNameTabPages[id - HIT_NAME_TAB], 0);
    else if (id == HIT_NAME_BACK)
        CtrNaming_NativeTap(CTR_NAMING_TAP_BACK, 0, 0);
    else if (id == HIT_NAME_OK)
        CtrNaming_NativeTap(CTR_NAMING_TAP_OK, 0, 0);
    else if (id == HIT_NAME_MSG)
        CtrNaming_NativeTap(CTR_NAMING_TAP_MESSAGE, 0, 0);
    else if (id >= HIT_NAME_CELL && id < HIT_NAME_CELL + CTR_NAMING_TEXT)
        CtrNaming_NativeTap(CTR_NAMING_TAP_CELL, id - HIT_NAME_CELL, 0);
}
