/*
 * 简体中文版含英文贴图运行时重绘（由 3ds_icons_ptbr.c 在 CTR_LANG_ZH_CN=1 时包含）。
 *
 * 在从数据包读取 4bpp 贴图后（ReadPayload -> Port_TransformAsset），保留原图边框、
 * 底色与调色板，擦除英文像素并复用内置 10px/12px 中文字库（Port_ChineseGlyph）
 * 与原版拉丁字库（Port_LatinGlyph）绘制对应简体中文标签。
 * 覆盖：17 属性牌子、5 华丽大赛类别、华丽大赛结算标题、招式标签、图鉴、领航员、
 * 电脑盒子、训练家卡片、商店零花钱、战斗及队伍异常状态（HP 原样保留）。
 */

#include <stdbool.h>
#include <stdint.h>
#include "3ds_zh_text.h"
#include "3ds_zh_status.h"
#include "3ds_title_zh.inc"

const unsigned char *Port_ChineseGlyph(bool small, uint16_t index);

#define ZH_SHEET_W 16
#define ZH_INK 0xF
#define ZH_SHADOW 0xE
#define ZH_NO_SHADOW 0x10

enum { ZH_FONT_SMALL = 1, ZH_FONT_NARROW = 2, ZH_FONT_SHORT = 3, ZH_FONT_NORMAL = 4 };

static int sZhTilesWide = ZH_SHEET_W;

static unsigned ZhSheetPixel(const unsigned char *tiles, int x, int y)
{
    const unsigned char *tile = tiles + ((y / 8) * sZhTilesWide + x / 8) * 32;
    unsigned char byte = tile[(y % 8) * 4 + (x % 8) / 2];
    return (x & 1) ? (unsigned)(byte >> 4) : (unsigned)(byte & 0xF);
}

static void ZhSetPixel(unsigned char *tiles, int x, int y, unsigned value)
{
    unsigned char *tile = tiles + ((y / 8) * sZhTilesWide + x / 8) * 32;
    unsigned char *byte = &tile[(y % 8) * 4 + (x % 8) / 2];
    *byte = (x & 1) ? (unsigned char)((*byte & 0x0F) | (value << 4))
                    : (unsigned char)((*byte & 0xF0) | value);
}

static unsigned ZhGlyphPixel(const unsigned char *glyph, int x, int y)
{
    unsigned char byte = glyph[((y / 8) * 2 + x / 8) * 16 + (y % 8) * 2 + ((x % 8) < 4)];
    return (unsigned)((byte >> (6 - 2 * (x % 4))) & 3);
}

static uint32_t ZhNextUtf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t cp;

    if (p[0] < 0x80u)
    {
        *s += 1;
        return p[0];
    }
    if ((p[0] & 0xE0u) == 0xC0u && p[1])
    {
        cp = ((uint32_t)(p[0] & 0x1Fu) << 6) | (uint32_t)(p[1] & 0x3Fu);
        *s += 2;
        return cp;
    }
    if ((p[0] & 0xF0u) == 0xE0u && p[1] && p[2])
    {
        cp = ((uint32_t)(p[0] & 0x0Fu) << 12) | ((uint32_t)(p[1] & 0x3Fu) << 6) | (uint32_t)(p[2] & 0x3Fu);
        *s += 3;
        return cp;
    }
    *s += 1;
    return '?';
}

static int ZhAsciiToGameCode(uint32_t cp)
{
    if (cp >= 'A' && cp <= 'Z') return 0xBB + (int)(cp - 'A');
    if (cp >= 'a' && cp <= 'z') return 0xD5 + (int)(cp - 'a');
    if (cp >= '0' && cp <= '9') return 0xA1 + (int)(cp - '0');
    if (cp == ' ') return 0x00;
    if (cp == '.') return 0xAD;
    return -1;
}

/* 查询单个 UTF-8 字符的 2bpp 字形与绘制宽度；中文返回 10px/12px 字库，ASCII 走原版字库。 */
static const unsigned char *ZhLookupGlyph(uint32_t cp, bool small, int *advOut, int *inkTopOut, int *inkBotOut)
{
    if (cp >= 0x80u)
    {
        int idx = CtrZh_CodepointToIndex(cp);
        const unsigned char *g;
        if (idx < 0)
            return NULL;
        g = Port_ChineseGlyph(small, (uint16_t)idx);
        if (g == NULL)
            return NULL;
        *advOut = small ? 10 : 12;
        *inkTopOut = 3;
        *inkBotOut = small ? 12 : 14;
        return g;
    }
    {
        int code = ZhAsciiToGameCode(cp);
        int w = 0;
        const unsigned char *g;
        if (code < 0)
            return NULL;
        g = Port_LatinGlyph(small ? ZH_FONT_SMALL : ZH_FONT_NORMAL, (unsigned char)code, &w);
        if (g == NULL)
            return NULL;
        *advOut = w;
        *inkTopOut = 2;
        *inkBotOut = 12;
        return g;
    }
}

static int ZhMeasureText(const char *text, bool small, int tight)
{
    const char *p = text;
    int total = 0, count = 0;

    while (*p)
    {
        int adv = 0, t = 0, b = 0;
        uint32_t cp = ZhNextUtf8(&p);
        if (ZhLookupGlyph(cp, small, &adv, &t, &b) != NULL)
        {
            total += adv;
            count++;
        }
    }
    if (count > 1 && tight > 0)
        total -= (count - 1) * tight;
    return total;
}

/* 17 种属性（menu_info.4bpp 对应图块编号）。 */
static const struct
{
    unsigned short tile;
    const char *name;
} sZhMenuTypeNames[] = {
    {0x20, "一般"}, {0x64, "格斗"}, {0x60, "飞行"}, {0x80, "毒"},   {0x48, "地面"},
    {0x44, "岩石"}, {0x6C, "虫"},   {0x68, "幽灵"}, {0x88, "钢"},   {0x24, "火"},
    {0x28, "水"},   {0x2C, "草"},   {0x40, "电"},   {0x84, "超能"}, {0x4C, "冰"},
    {0xA0, "龙"},   {0x8C, "恶"},
};

/* 详情页与下屏属性/华丽大赛类别贴图（graphics/types/move_types.4bpp，按 TYPE_* + 5 类华丽大赛排序）。 */
static const char *const sZhSummaryTypeNames[] = {
    "一般", "格斗", "飞行", "毒",   "地面", "岩石", "虫",   "幽灵", "钢",   NULL,
    "火",   "水",   "草",   "电",   "超能", "冰",   "龙",   "恶",
    "帅气", "美丽", "可爱", "聪明", "强壮",
};

static void ZhDrawTypeNameAt(unsigned char *tiles, int x0, int y0, int first, int last, int top, const char *name)
{
    unsigned rowBg[16];
    int total, x, y, pass;
    const char *p;

    for (y = 0; y < 16; y++)
        rowBg[y] = 0;
    for (y = first; y < last; y++)
    {
        for (x = 31; x > 0; x--)
        {
            unsigned v = ZhSheetPixel(tiles, x0 + x, y0 + y);
            if (v != ZH_INK && v != ZH_SHADOW && v != 0)
            {
                rowBg[y] = v;
                break;
            }
        }
        for (x = 0; x < 32; x++)
        {
            unsigned v = ZhSheetPixel(tiles, x0 + x, y0 + y);
            if (v == ZH_INK || v == ZH_SHADOW)
                ZhSetPixel(tiles, x0 + x, y0 + y, rowBg[y]);
        }
    }

    total = ZhMeasureText(name, true, 1);
    for (pass = 2; pass >= 1; pass--)
    {
        x = x0 + (32 - total) / 2;
        p = name;
        while (*p)
        {
            int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
            uint32_t cp = ZhNextUtf8(&p);
            const unsigned char *g = ZhLookupGlyph(cp, true, &adv, &inkTop, &inkBot);
            if (g == NULL)
                continue;
            for (gy = inkTop; gy <= inkBot && gy < 16; gy++)
                for (gx = 0; gx < adv && gx < 16; gx++)
                {
                    int px = x + gx;
                    int py = y0 + top + (gy - inkTop);
                    if (ZhGlyphPixel(g, gx, gy) == (unsigned)pass
                     && px >= x0 + 1 && px < x0 + 31
                     && py >= y0 + first && py < y0 + last)
                        ZhSetPixel(tiles, px, py, pass == 1 ? ZH_INK : ZH_SHADOW);
                }
            x += adv - 1;
        }
    }
}

/* menu_info.4bpp 招式详情栏 42x12 标签（白字深色描边）。 */
static const struct
{
    unsigned short tile;
    const char *name;
} sZhMenuLabels[] = {
    {0xA8, "属性"}, {0xC0, "威力"}, {0xC8, "命中"}, {0xE0, "PP"}, {0xE8, "效果"},
};

#define ZH_LABEL_W 42
#define ZH_LABEL_H 12

static void ZhDrawMenuLabel(unsigned char *tiles, unsigned tile, const char *name)
{
    int x0 = (int)(tile % ZH_SHEET_W) * 8;
    int y0 = (int)(tile / ZH_SHEET_W) * 8;
    unsigned char inked[ZH_LABEL_H][ZH_LABEL_W];
    int total, x, y;
    const char *p;

    for (y = 0; y < ZH_LABEL_H; y++)
        for (x = 0; x < ZH_LABEL_W; x++)
        {
            if (y >= 4 && y <= 8)
            {
                if (ZhSheetPixel(tiles, x0 + x, y0 + y) != 0)
                    ZhSetPixel(tiles, x0 + x, y0 + y, ZH_SHADOW);
            }
            else
            {
                ZhSetPixel(tiles, x0 + x, y0 + y, 0);
            }
        }

    memset(inked, 0, sizeof(inked));
    total = ZhMeasureText(name, true, 0);
    x = (ZH_LABEL_W - total) / 2;
    p = name;
    while (*p)
    {
        int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
        uint32_t cp = ZhNextUtf8(&p);
        const unsigned char *g = ZhLookupGlyph(cp, true, &adv, &inkTop, &inkBot);
        if (g == NULL)
            continue;
        for (gy = inkTop; gy < inkBot && gy < 16; gy++)
            for (gx = 0; gx < adv && gx < 16; gx++)
            {
                int lx = x + gx;
                int ly = 1 + (gy - inkTop);
                if (ZhGlyphPixel(g, gx, gy) == 1 && lx >= 1 && lx < ZH_LABEL_W - 1 && ly >= 1 && ly < ZH_LABEL_H - 1)
                    inked[ly][lx] = 1;
            }
        x += adv;
    }

    for (y = 0; y < ZH_LABEL_H; y++)
        for (x = 0; x < ZH_LABEL_W; x++)
        {
            int dx, dy;
            if (!inked[y][x])
                continue;
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++)
                {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && ny >= 0 && nx < ZH_LABEL_W && ny < ZH_LABEL_H && !inked[ny][nx])
                        ZhSetPixel(tiles, x0 + nx, y0 + ny, ZH_SHADOW);
                }
        }
    for (y = 0; y < ZH_LABEL_H; y++)
        for (x = 0; x < ZH_LABEL_W; x++)
            if (inked[y][x])
                ZhSetPixel(tiles, x0 + x, y0 + y, ZH_INK);
}

struct ZhGameLabel
{
    unsigned char x, y, width, height;
    unsigned char ink, shadow;
    unsigned char centred;
    unsigned char small;
    const char *text;
};

static void ZhDrawGameLabel(unsigned char *tiles, const struct ZhGameLabel *label)
{
    bool small = (label->small != 0);
    int tight = 0, total, x, y, topY, inkH, pass;
    const char *p;

    for (y = label->y; y < label->y + label->height; y++)
    {
        unsigned char row[256];
        for (x = 0; x < label->width; x++)
            row[x] = (unsigned char)ZhSheetPixel(tiles, label->x + x, y);
        for (x = 0; x < label->width; x++)
        {
            int d;
            if (row[x] != label->ink && row[x] != label->shadow)
                continue;
            for (d = 1; d < label->width; d++)
            {
                if (x - d >= 0 && row[x - d] != label->ink && row[x - d] != label->shadow)
                {
                    ZhSetPixel(tiles, label->x + x, y, row[x - d]);
                    break;
                }
                if (x + d < label->width && row[x + d] != label->ink && row[x + d] != label->shadow)
                {
                    ZhSetPixel(tiles, label->x + x, y, row[x + d]);
                    break;
                }
            }
        }
    }

    if (!small && (label->height < 12 || ZhMeasureText(label->text, false, 0) > label->width))
        small = true;
    total = ZhMeasureText(label->text, small, 0);
    if (total > label->width)
    {
        tight = 1;
        total = ZhMeasureText(label->text, small, 1);
    }

    inkH = small ? 9 : 11;
    topY = label->y + (label->height - inkH) / 2;
    if (topY < label->y)
        topY = label->y;

    for (pass = 2; pass >= 1; pass--)
    {
        if (pass == 2 && label->shadow == ZH_NO_SHADOW)
            continue;
        x = label->x + (label->centred ? (label->width - total) / 2 : 0);
        p = label->text;
        while (*p)
        {
            int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
            uint32_t cp = ZhNextUtf8(&p);
            const unsigned char *g = ZhLookupGlyph(cp, small, &adv, &inkTop, &inkBot);
            if (g == NULL)
                continue;
            for (gy = inkTop; gy <= inkBot && gy < 16; gy++)
                for (gx = 0; gx < adv && gx < 16; gx++)
                {
                    int px = x + gx;
                    int py = topY + (gy - inkTop);
                    if (ZhGlyphPixel(g, gx, gy) == (unsigned)pass
                     && px >= label->x && px < label->x + label->width
                     && py >= label->y && py < label->y + label->height)
                        ZhSetPixel(tiles, px, py, pass == 1 ? label->ink : label->shadow);
                }
            x += adv - tight;
        }
    }
}

/* 华丽大赛结算页标题（contest/results_screen/tiles.4bpp，每块 40x16，底色 8、字色 1、阴影 9）。 */
static const struct
{
    unsigned char x, y;
    const char *text;
} sZhContestTitles[] = {
    {88, 48, "等级"},
    {0, 16, "普通"}, {40, 16, "超级"}, {80, 16, "高级"}, {80, 0, "大师"},
    {0, 96, "帅气"}, {40, 96, "美丽"}, {80, 96, "可爱"}, {0, 112, "聪明"}, {40, 112, "强壮"},
};

static void ZhDrawContestTitle(unsigned char *tiles, int x0, int y0, const char *text)
{
    int x, y, total, pass;
    const char *p;

    for (y = 0; y < 16; y++)
        for (x = 0; x < 40; x++)
            ZhSetPixel(tiles, x0 + x, y0 + y, 0x8);

    total = ZhMeasureText(text, false, 0);
    for (pass = 2; pass >= 1; pass--)
    {
        x = x0 + (40 - total) / 2;
        p = text;
        while (*p)
        {
            int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
            uint32_t cp = ZhNextUtf8(&p);
            const unsigned char *g = ZhLookupGlyph(cp, false, &adv, &inkTop, &inkBot);
            if (g == NULL)
                continue;
            for (gy = inkTop; gy <= inkBot && gy < 16; gy++)
                for (gx = 0; gx < adv && gx < 16; gx++)
                {
                    int px = x + gx;
                    int py = y0 + 2 + (gy - inkTop);
                    if (ZhGlyphPixel(g, gx, gy) == (unsigned)pass
                     && px >= x0 && px < x0 + 40 && py >= y0 && py < y0 + 16)
                        ZhSetPixel(tiles, px, py, pass == 1 ? 0x1 : 0x9);
                }
            x += adv;
        }
    }
}

static void ZhFillBox(unsigned char *tiles, int x0, int y0, int x1, int y1, unsigned value)
{
    int x, y;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            ZhSetPixel(tiles, x, y, value);
}

/* 商店零花钱标牌（graphics/shop/money.4bpp，32x16）。 */
static void ZhDrawMoneyLabel(unsigned char *tiles)
{
    static const unsigned char sRowInk[9] = {0xE, 0xE, 0xE, 0xC, 0xC, 0xC, 0xD, 0xD, 0xD};
    unsigned char inked[16][32];
    const char *p = "零花钱";
    int total, x, y;

    ZhFillBox(tiles, 0, 2, 31, 13, 0x0);
    memset(inked, 0, sizeof(inked));
    total = ZhMeasureText(p, true, 1);
    x = (32 - total) / 2;
    while (*p)
    {
        int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
        uint32_t cp = ZhNextUtf8(&p);
        const unsigned char *g = ZhLookupGlyph(cp, true, &adv, &inkTop, &inkBot);
        if (g == NULL)
            continue;
        for (gy = inkTop; gy < inkBot && gy < 16; gy++)
            for (gx = 0; gx < adv && gx < 16; gx++)
            {
                int px = x + gx;
                int py = 3 + (gy - inkTop);
                if (ZhGlyphPixel(g, gx, gy) == 1 && px >= 1 && px < 31 && py >= 2 && py < 13)
                    inked[py][px] = 1;
            }
        x += adv - 1;
    }
    for (y = 2; y < 14; y++)
        for (x = 0; x < 32; x++)
        {
            int dx, dy;
            if (!inked[y][x])
                continue;
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++)
                {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < 32 && ny >= 0 && ny < 16 && !inked[ny][nx])
                        ZhSetPixel(tiles, nx, ny, 0x6);
                }
        }
    for (y = 2; y < 14; y++)
        for (x = 0; x < 32; x++)
            if (inked[y][x])
            {
                int r = y - 3;
                if (r < 0) r = 0;
                if (r > 8) r = 8;
                ZhSetPixel(tiles, x, y, sRowInk[r]);
            }
}

/* 精灵条块与二维网格互转（复用于图鉴、领航员、电脑盒子）。 */
static void ZhSpritesToGrid(unsigned char *grid, const unsigned char *sprites,
                            int spriteW, int spriteH, int count, int toGrid)
{
    int r, c;
    for (r = 0; r < spriteH; r++)
        for (c = 0; c < spriteW * count; c++)
        {
            unsigned char *g = grid + (r * spriteW * count + c) * 32;
            unsigned char *t = (unsigned char *)sprites
                             + ((c / spriteW) * spriteW * spriteH + r * spriteW + c % spriteW) * 32;
            if (toGrid)
                memcpy(g, t, 32);
            else
                memcpy(t, g, 32);
        }
}

static const struct
{
    unsigned char count, top[9], bottom[9];
} sZhStorageStrips[] = {
    {9, {76, 77, 78, 79, 112, 113, 114, 115, 116}, {92, 93, 94, 95, 128, 129, 130, 131, 132}},
    {9, {117, 118, 119, 120, 121, 122, 123, 124, 125}, {133, 134, 135, 136, 137, 138, 139, 140, 141}},
    {4, {73, 74, 75, 105}, {89, 90, 91, 106}},
    {9, {40, 41, 42, 43, 44, 45, 46, 47, 102}, {56, 57, 58, 59, 60, 61, 62, 63, 103}},
    {9, {1, 2, 3, 4, 5, 6, 7, 8, 9}, {17, 18, 19, 20, 21, 22, 23, 24, 25}},
};

static const struct ZhGameLabel sZhStorageLabels[] = {
    {4, 3, 64, 11, 0xE, 0x9, 1, 1, "关闭盒子"},
    {4, 3, 64, 11, 0x9, ZH_NO_SHADOW, 1, 1, "关闭盒子"},
    {1, 3, 30, 10, 0x8, 0x7, 1, 1, "返回"},
    {4, 3, 64, 11, 0x8, 0x7, 1, 1, "队伍"},
};

static void ZhStripToGrid(unsigned char *grid, unsigned char *sheet, int strip, int toGrid)
{
    int c, r;
    for (r = 0; r < 2; r++)
        for (c = 0; c < sZhStorageStrips[strip].count; c++)
        {
            unsigned char *t = sheet + (r ? sZhStorageStrips[strip].bottom : sZhStorageStrips[strip].top)[c] * 32;
            unsigned char *g = grid + (r * sZhStorageStrips[strip].count + c) * 32;
            if (toGrid)
                memcpy(g, t, 32);
            else
                memcpy(t, g, 32);
        }
}

static void ZhDrawStorageDataTitle(unsigned char *grid)
{
    static const unsigned char sRowInk[9] = {0xE, 0xE, 0xE, 0xA, 0xA, 0xA, 0x5, 0x5, 0x5};
    unsigned char inked[16][72];
    const char *p = "宝可梦数据";
    int total, x, y;

    ZhFillBox(grid, 5, 3, 61, 13, 0x2);
    memset(inked, 0, sizeof(inked));
    total = ZhMeasureText(p, true, 0);
    x = 5 + (57 - total) / 2;
    while (*p)
    {
        int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
        uint32_t cp = ZhNextUtf8(&p);
        const unsigned char *g = ZhLookupGlyph(cp, true, &adv, &inkTop, &inkBot);
        if (g == NULL)
            continue;
        for (gy = inkTop; gy < inkBot && gy < 16; gy++)
            for (gx = 0; gx < adv && gx < 16; gx++)
            {
                int px = x + gx;
                int py = 4 + (gy - inkTop);
                if (ZhGlyphPixel(g, gx, gy) == 1 && px >= 5 && px <= 61 && py >= 3 && py <= 13)
                    inked[py][px] = 1;
            }
        x += adv;
    }
    for (y = 3; y <= 13; y++)
        for (x = 5; x <= 61; x++)
        {
            int dx, dy;
            if (!inked[y][x])
                continue;
            for (dy = -1; dy <= 1; dy++)
                for (dx = -1; dx <= 1; dx++)
                {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 5 && nx <= 61 && ny >= 3 && ny <= 13 && !inked[ny][nx])
                        ZhSetPixel(grid, nx, ny, 0x3);
                }
        }
    for (y = 3; y <= 13; y++)
        for (x = 5; x <= 61; x++)
            if (inked[y][x])
            {
                int r = y - 4;
                if (r < 0) r = 0;
                if (r > 8) r = 8;
                ZhSetPixel(grid, x, y, sRowInk[r]);
            }
}

static const struct ZhGameLabel sZhPokedexMenuLabels[] = {
    {16, 17, 24, 14, 0xF, 0xD, 1, 1, "分布"},
    {48, 17, 40, 14, 0xF, 0xD, 1, 1, "叫声"},
    {88, 17, 40, 14, 0xF, 0xD, 1, 1, "大小"},
    {18, 34, 38, 13, 0x9, 0x5, 0, 1, "返回"},
    {64, 34, 40, 13, 0xF, 0x2, 1, 1, "返回"},
    {0, 48, 72, 16, 0x9, 0x5, 0, 0, "返回列表"},
    {0, 64, 72, 16, 0x9, 0x5, 0, 0, "列表顶部"},
    {0, 80, 72, 16, 0x9, 0x5, 0, 0, "列表底部"},
    {0, 96, 88, 16, 0x9, 0x5, 0, 0, "返回图鉴"},
    {0, 112, 88, 16, 0x9, 0x5, 0, 0, "关闭图鉴"},
};

static const struct ZhGameLabel sZhPokedexSearchLabels[] = {
    {0, 16, 40, 16, 0x4, 0xB, 1, 1, "模式"},
    {40, 16, 40, 16, 0x4, 0xB, 1, 1, "排序"},
    {80, 16, 40, 16, 0x4, 0xB, 1, 1, "名称"},
    {0, 32, 40, 16, 0x4, 0xB, 1, 1, "颜色"},
    {40, 32, 40, 16, 0x4, 0xB, 1, 1, "属性"},
    {80, 32, 40, 16, 0x4, 0x9, 1, 1, "返回"},
    {0, 48, 40, 16, 0x4, 0x9, 1, 1, "确定"},
    {40, 48, 40, 16, 0x4, 0x9, 1, 1, "切换"},
    {80, 48, 40, 16, 0x4, 0x9, 1, 1, "搜索"},
};

static const struct
{
    unsigned short tile;
    unsigned char tilesWide;
    struct ZhGameLabel label;
} sZhPokedexListSprites[] = {
    {40, 4, {0, 0, 32, 16, 0x1, 0xF, 1, 1, "搜索"}},
    {64, 8, {6, 4, 52, 11, 0x1, 0xF, 1, 1, "见过"}},
    {96, 8, {5, 4, 53, 11, 0x1, 0xF, 1, 1, "捕获"}},
};

static const struct ZhGameLabel sZhAreaUnknownLabel = {6, 6, 76, 20, 0x1, 0x2, 1, 0, "栖息地未知"};

static const struct ZhGameLabel sZhTrainerCardLabels[] = {
    {0, 67, 88, 10, 0xF, ZH_NO_SHADOW, 1, 1, "训练家卡片"},
    {48, 0, 43, 10, 0x1, ZH_NO_SHADOW, 1, 1, "徽章"},
};

static const struct ZhGameLabel sZhPokenavOptionLabels[] = {
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "丰缘地图"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "状态"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "对战呼叫"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "奖章"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "关闭"},
    {16, 0, 112, 16, 0x1, 0x2, 0, 0, "队伍"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "搜索"},
    {8, 1, 120, 14, 0x1, 0x2, 0, 0, "帅气"},
    {8, 1, 120, 14, 0x1, 0x2, 0, 0, "美丽"},
    {8, 1, 120, 14, 0x1, 0x2, 0, 0, "可爱"},
    {8, 1, 120, 14, 0x1, 0x2, 0, 0, "聪明"},
    {8, 1, 120, 14, 0x1, 0x2, 0, 0, "强壮"},
    {16, 1, 112, 14, 0x1, 0x2, 0, 0, "返回"},
};

static const struct
{
    const char *file;
    unsigned char isMain;
    struct ZhGameLabel label;
} sZhPokenavHeaders[] = {
    {"left_headers/main_menu.4bpp",  1, {0, 5, 86, 14, 0x1, 0x2, 1, 0, "主菜单"}},
    {"left_headers/condition.4bpp",  1, {0, 5, 86, 14, 0x1, 0x2, 1, 0, "状态"}},
    {"left_headers/match_call.4bpp", 1, {0, 5, 86, 14, 0x1, 0x2, 1, 0, "对战呼叫"}},
    {"left_headers/ribbons.4bpp",    1, {0, 5, 86, 14, 0x1, 0x2, 1, 0, "奖章"}},
    {"left_headers/beauty.4bpp",     0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "美丽"}},
    {"left_headers/cool.4bpp",       0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "帅气"}},
    {"left_headers/cute.4bpp",       0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "可爱"}},
    {"left_headers/smart.4bpp",      0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "聪明"}},
    {"left_headers/tough.4bpp",      0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "强壮"}},
    {"left_headers/party.4bpp",      0, {0, 0, 62, 16, 0x1, 0x2, 1, 0, "队伍"}},
    {"left_headers/search.4bpp",     0, {0, 1, 62, 14, 0x1, 0x2, 1, 0, "搜索"}},
};

static const struct ZhGameLabel sZhHoennMapHeaders[] = {
    {1, 5, 54, 14, 0x1, 0x2, 1, 0, "地图"},
    {1, 5, 54, 14, 0x1, 0x2, 1, 0, "全景"},
    {1, 5, 54, 14, 0x1, 0x2, 1, 0, "放大"},
};

/* 开始界面 PRESS START 横条（graphics/title_screen/press_start.4bpp，tile 1..20 共 160x8 像素）：
 * 复用原图 START 像素（x=83..124），前后配 6px 高精调像素汉字绘制「按 START 开始」。 */
static int ZhStartLinear(int l, int y, int *sx, int *sy)
{
    int tile = 1 + l / 8;
    *sx = (tile % ZH_SHEET_W) * 8 + l % 8;
    *sy = (tile / ZH_SHEET_W) * 8 + y;
    return tile <= 20;
}

static void ZhDrawTinyGlyph(unsigned char line[8][160], int x0, const char *const rows[6], int w)
{
    static const unsigned char sInk[6] = {5, 5, 4, 4, 3, 3};
    int r, c, dx, dy;

    for (r = 0; r < 6; r++)
        for (c = 0; c < w; c++)
            if (rows[r][c] == '#')
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++)
                    {
                        int nx = x0 + c + dx, ny = 1 + r + dy;
                        if (nx >= 0 && nx < 160 && ny >= 0 && ny < 8 && line[ny][nx] == 0)
                            line[ny][nx] = 1;
                    }
    for (r = 0; r < 6; r++)
        for (c = 0; c < w; c++)
            if (rows[r][c] == '#')
            {
                int nx = x0 + c, ny = 1 + r;
                if (nx >= 0 && nx < 160 && ny >= 0 && ny < 8)
                    line[ny][nx] = sInk[r];
            }
}

static void ZhDrawPressStart(unsigned char *tiles)
{
    static const char *const sAn[6] = {
        ".#...#..", "###.###.", ".#.#...#", "##..###.", ".#..#.#.", ".#.#..#."
    };
    static const char *const sKai[6] = {
        ".#####.", "..#.#..", "#######", "..#.#..", ".#..#..", "#...#.."
    };
    static const char *const sShi[6] = {
        ".#...#..", "###.#.#.", ".#.#...#", "#.#.####", ".#..#..#", "#.#.####"
    };
    unsigned char source[8][128], line[8][160];
    int x, y, l, sx, sy;

    for (y = 0; y < 8; y++)
        for (x = 0; x < 128; x++)
            source[y][x] = (unsigned char)ZhSheetPixel(tiles, x, y);
    memset(line, 0, sizeof(line));

    /* 居中排布：原版 PRESS START 视觉中心为 71.5（抵消 START_BANNER_X 偏右 8px），
     * 按(8) + 4 + START(42) + 4 + 开(7) + 2 + 始(8) = 75px，起点 l = 34（中心 71.5）。 */
    ZhDrawTinyGlyph(line, 34, sAn, 8);
    for (x = 83; x <= 124; x++)
        for (y = 0; y < 8; y++)
        {
            unsigned v = source[y][x];
            int at = 46 + (x - 83);
            if (v != 0 && at < 160 && (line[y][at] == 0 || line[y][at] == 1))
                line[y][at] = (unsigned char)v;
        }
    ZhDrawTinyGlyph(line, 92, sKai, 7);
    ZhDrawTinyGlyph(line, 101, sShi, 8);

    for (l = 0; l < 160; l++)
        for (y = 0; y < 8; y++)
            if (ZhStartLinear(l, y, &sx, &sy))
                ZhSetPixel(tiles, sx, sy, line[y][l]);
}

/* 详情页横幅标题（graphics/summary_screen/tiles.4bpp，16 tile 宽，每条 8px 高，字色 2、阴影 6）。 */
static const struct
{
    unsigned short tile;
    unsigned char tiles;
    const char *name;
} sZhSummaryTitles[] = {
    {128, 8, "信息"}, {144, 9, "特性"}, {176, 9, "状态"}, {224, 9, "训练家备忘"},
    {192, 8, "招式"}, {202, 6, "效果"}, {208, 10, "说明"},
    {137, 7, "道具"}, {153, 7, "奖章"}, {169, 7, "能力"}, {185, 7, "经验"},
};

static void ZhDrawSummaryTitle(unsigned char *tiles, unsigned tile, int width, const char *name)
{
    int x0 = (int)(tile % ZH_SHEET_W) * 8;
    int y0 = (int)(tile / ZH_SHEET_W) * 8;
    unsigned char inked[8][80];
    int x, y;
    const char *p;

    for (y = 0; y < 8; y++)
    {
        unsigned count[16] = {0}, bg = 0;
        for (x = 0; x < width; x++)
            count[ZhSheetPixel(tiles, x0 + x, y0 + y)]++;
        count[0x2] = count[0x6] = 0;
        for (x = 1; x < 16; x++)
            if (count[x] > count[bg])
                bg = (unsigned)x;
        for (x = 0; x < width; x++)
        {
            unsigned v = ZhSheetPixel(tiles, x0 + x, y0 + y);
            if (v == 0x2 || v == 0x6)
                ZhSetPixel(tiles, x0 + x, y0 + y, bg);
        }
    }

    memset(inked, 0, sizeof(inked));
    x = 2;
    p = name;
    while (*p)
    {
        int adv = 0, inkTop = 0, inkBot = 0, gx, gy;
        uint32_t cp = ZhNextUtf8(&p);
        const unsigned char *g = ZhLookupGlyph(cp, true, &adv, &inkTop, &inkBot);
        if (g == NULL)
            continue;
        for (gy = 0; gy < 8; gy++)
        {
            int srcY = inkTop + (gy < 4 ? gy : gy + 1);
            for (gx = 0; gx < adv && gx < 16; gx++)
                if (x + gx < width - 1 && ZhGlyphPixel(g, gx, srcY) == 1)
                    inked[gy][x + gx] = 1;
        }
        x += adv;
    }

    for (y = 0; y < 8; y++)
        for (x = 0; x < width; x++)
        {
            if (!inked[y][x])
                continue;
            if (x + 1 < width && !inked[y][x + 1])
                ZhSetPixel(tiles, x0 + x + 1, y0 + y, 0x6);
            if (y + 1 < 8 && !inked[y + 1][x])
                ZhSetPixel(tiles, x0 + x, y0 + y + 1, 0x6);
            ZhSetPixel(tiles, x0 + x, y0 + y, 0x2);
        }
}

/* Two 9x9 glyphs have to fit the original six-row, 20x8 pill.
 * Area-weighted sampling keeps thin strokes, without touching its border,
 * outside tiles, battler-specific colour, or the preceding HP artwork. */
static bool ZhStatusPixel(const uint8_t *mask, unsigned glyph, int dx, int dy)
{
    int weight = 0;
    for (int sy = 0; sy < 9; ++sy)
        for (int sx = 0; sx < 9; ++sx)
        {
            int x0 = sx * 8 > dx * 9 ? sx * 8 : dx * 9;
            int x1 = (sx + 1) * 8 < (dx + 1) * 9 ? (sx + 1) * 8 : (dx + 1) * 9;
            int y0 = sy * 6 > dy * 9 ? sy * 6 : dy * 9;
            int y1 = (sy + 1) * 6 < (dy + 1) * 9 ? (sy + 1) * 6 : (dy + 1) * 9;
            if (x1 > x0 && y1 > y0 && mask[sy * CTR_ZH_STATUS_WIDTH + glyph * 10 + sx])
                weight += (x1 - x0) * (y1 - y0);
        }
    return weight >= 32;
}

static void ZhDrawStatusBadge(unsigned char *tiles, int x0, int y0, unsigned status)
{
    uint8_t mask[CTR_ZH_STATUS_WIDTH * CTR_ZH_STATUS_HEIGHT];
    /* Missing font must leave the original badge intact. */
    if (!CtrZhStatusMask(status, Port_ChineseGlyph, mask))
        return;
    /* The Pokérus row's original letters touch the bottom border and
     * sometimes cover the usual background sample. Use the interior's
     * dominant ground colour per row and clear its trailing ink too. */
    for (int y = 1; y <= (status == 5 ? 7 : 6); ++y)
    {
        unsigned counts[16] = {0}, bg = 0;
        for (int x = 1; x <= 18; ++x)
        {
            unsigned color = ZhSheetPixel(tiles, x0 + x, y0 + y);
            if (color != 0 && color != 2)
                ++counts[color];
        }
        for (unsigned c = 1; c < 16; ++c)
            if (counts[c] > counts[bg])
                bg = c;
        if (bg == 0)
            continue;
        for (int x = 1; x <= 18; ++x)
            if (ZhSheetPixel(tiles, x0 + x, y0 + y) == 2)
                ZhSetPixel(tiles, x0 + x, y0 + y, bg);
        if (y > 6)
            continue;
        for (unsigned g = 0; g < 2; ++g)
            for (int x = 0; x < 8; ++x)
                if (ZhStatusPixel(mask, g, x, y - 1))
                    ZhSetPixel(tiles, x0 + 2 + (int)g * 9 + x, y0 + y, 2);
    }
}

static int ZhEndsWith(const char *path, const char *suffix)
{
    size_t n = strlen(path), m = strlen(suffix);
    return n >= m && strcmp(path + n - m, suffix) == 0;
}

void Port_TransformAsset(const char *path, unsigned char *data, unsigned size)
{
    unsigned i;

    if (ZhEndsWith(path, "title_screen/pokemon_logo.8bpp") && size >= 16384u)
    {
        ZhUnlzTo(sZhTitleLogoLz, sizeof(sZhTitleLogoLz), data, size);
    }
    else if (ZhEndsWith(path, "title_screen/emerald_version.8bpp") && size >= 4096u)
    {
        ZhUnlzTo(sZhTitleVersionLz, sizeof(sZhTitleVersionLz), data, size);
    }
    else if (ZhEndsWith(path, "title_screen/press_start.4bpp") && size >= 21u * 32u)
    {
        ZhDrawPressStart(data);
    }
    else if (ZhEndsWith(path, "summary_screen/tiles.4bpp") && size >= 128u * 120u / 2u)
    {
        for (i = 0; i < sizeof(sZhSummaryTitles) / sizeof(sZhSummaryTitles[0]); i++)
            ZhDrawSummaryTitle(data, sZhSummaryTitles[i].tile, sZhSummaryTitles[i].tiles * 8, sZhSummaryTitles[i].name);
    }
    else if (ZhEndsWith(path, "types/move_types.4bpp")
     && size >= sizeof(sZhSummaryTypeNames) / sizeof(sZhSummaryTypeNames[0]) * 256u)
    {
        sZhTilesWide = 4;
        for (i = 0; i < sizeof(sZhSummaryTypeNames) / sizeof(sZhSummaryTypeNames[0]); i++)
            if (sZhSummaryTypeNames[i] != NULL)
                ZhDrawTypeNameAt(data + i * 256u, 0, 0, 3, 13, 3, sZhSummaryTypeNames[i]);
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (ZhEndsWith(path, "interface/menu_info.4bpp") && size >= 128u * 128u / 2u)
    {
        for (i = 0; i < sizeof(sZhMenuTypeNames) / sizeof(sZhMenuTypeNames[0]); i++)
        {
            int x0 = (int)(sZhMenuTypeNames[i].tile % ZH_SHEET_W) * 8;
            int y0 = (int)(sZhMenuTypeNames[i].tile / ZH_SHEET_W) * 8;
            ZhDrawTypeNameAt(data, x0, y0, 0, 12, 1, sZhMenuTypeNames[i].name);
        }
        for (i = 0; i < sizeof(sZhMenuLabels) / sizeof(sZhMenuLabels[0]); i++)
            ZhDrawMenuLabel(data, sZhMenuLabels[i].tile, sZhMenuLabels[i].name);
    }
    else if (ZhEndsWith(path, "contest/results_screen/tiles.4bpp") && size >= 256u * 32u)
    {
        for (i = 0; i < sizeof(sZhContestTitles) / sizeof(sZhContestTitles[0]); i++)
            ZhDrawContestTitle(data, sZhContestTitles[i].x, sZhContestTitles[i].y, sZhContestTitles[i].text);
    }
    else if (ZhEndsWith(path, "pokedex/menu.4bpp") && size >= 128u * 128u / 2u)
    {
        for (i = 0; i < sizeof(sZhPokedexMenuLabels) / sizeof(sZhPokedexMenuLabels[0]); i++)
            ZhDrawGameLabel(data, &sZhPokedexMenuLabels[i]);
    }
    else if (ZhEndsWith(path, "pokedex/search_menu.4bpp") && size >= 128u * 64u / 2u)
    {
        for (i = 0; i < sizeof(sZhPokedexSearchLabels) / sizeof(sZhPokedexSearchLabels[0]); i++)
            ZhDrawGameLabel(data, &sZhPokedexSearchLabels[i]);
    }
    else if (ZhEndsWith(path, "pokedex/interface.4bpp") && size >= 200u * 32u)
    {
        for (i = 0; i < sizeof(sZhPokedexListSprites) / sizeof(sZhPokedexListSprites[0]); i++)
        {
            sZhTilesWide = sZhPokedexListSprites[i].tilesWide;
            ZhDrawGameLabel(data + sZhPokedexListSprites[i].tile * 32u, &sZhPokedexListSprites[i].label);
        }
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (ZhEndsWith(path, "pokedex/area_unknown.4bpp") && size >= 3u * 16u * 32u)
    {
        unsigned char grid[3 * 16 * 32];
        ZhSpritesToGrid(grid, data, 4, 4, 3, 1);
        sZhTilesWide = 12;
        ZhDrawGameLabel(grid, &sZhAreaUnknownLabel);
        sZhTilesWide = ZH_SHEET_W;
        ZhSpritesToGrid(grid, data, 4, 4, 3, 0);
    }
    else if (ZhEndsWith(path, "pokenav/options/options.4bpp")
          && size >= sizeof(sZhPokenavOptionLabels) / sizeof(sZhPokenavOptionLabels[0]) * 32u * 32u)
    {
        unsigned char grid[32 * 32];
        for (i = 0; i < sizeof(sZhPokenavOptionLabels) / sizeof(sZhPokenavOptionLabels[0]); i++)
        {
            ZhSpritesToGrid(grid, data + i * 32u * 32u, 4, 2, 4, 1);
            ZhDrawGameLabel(grid, &sZhPokenavOptionLabels[i]);
            ZhSpritesToGrid(grid, data + i * 32u * 32u, 4, 2, 4, 0);
        }
    }
    else if (ZhEndsWith(path, "left_headers/hoenn_map.4bpp") && size >= 3u * 32u * 32u)
    {
        sZhTilesWide = 8;
        for (i = 0; i < 3; i++)
            ZhDrawGameLabel(data + i * 32u * 32u, &sZhHoennMapHeaders[i]);
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (strstr(path, "pokenav/left_headers/") != NULL)
    {
        unsigned char grid[64 * 32];
        for (i = 0; i < sizeof(sZhPokenavHeaders) / sizeof(sZhPokenavHeaders[0]); i++)
        {
            int isMain = sZhPokenavHeaders[i].isMain;
            if (!ZhEndsWith(path, sZhPokenavHeaders[i].file) || size < (isMain ? 64u : 32u) * 32u)
                continue;
            ZhSpritesToGrid(grid, data, isMain ? 8 : 4, isMain ? 4 : 2, isMain ? 2 : 4, 1);
            ZhDrawGameLabel(grid, &sZhPokenavHeaders[i].label);
            ZhSpritesToGrid(grid, data, isMain ? 8 : 4, isMain ? 4 : 2, isMain ? 2 : 4, 0);
        }
    }
    else if (ZhEndsWith(path, "__gHealthboxElementsGfxTable.bin") && size >= 116u * 32u)
    {
        /* Original GBA fallback covers all four battlers, not just the first.
         * Each five-status group contains 15 tiles. HP tiles 1-2 stay HP. */
        static const unsigned bases[] = {21, 71, 86, 101};
        sZhTilesWide = 3;
        for (unsigned b = 0; b < sizeof(bases) / sizeof(bases[0]); ++b)
            for (i = 0; i < 5; ++i)
                ZhDrawStatusBadge(data + bases[b] * 32u, 0, (int)i * 8, i);
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (ZhEndsWith(path, "interface/status_icons.4bpp") && size >= 7u * 4u * 32u)
    {
        /* The 20x8 pill occupies the middle of the 32x8 party/summary row. */
        sZhTilesWide = 4;
        for (i = 0; i < CTR_ZH_STATUS_COUNT; ++i)
            ZhDrawStatusBadge(data, 6, (int)i * 8, i);
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (ZhEndsWith(path, "shop/money.4bpp") && size >= 8u * 32u)
    {
        sZhTilesWide = 4;
        ZhDrawMoneyLabel(data);
        sZhTilesWide = ZH_SHEET_W;
    }
    else if (ZhEndsWith(path, "trainer_card/tiles.4bpp") && strstr(path, "frlg") == NULL && size >= 160u * 32u)
    {
        ZhFillBox(data, 0, 67, 87, 76, 0xD);
        for (i = 0; i < sizeof(sZhTrainerCardLabels) / sizeof(sZhTrainerCardLabels[0]); i++)
            ZhDrawGameLabel(data, &sZhTrainerCardLabels[i]);
    }
    else if (ZhEndsWith(path, "pokemon_storage/menu.4bpp") && size >= 142u * 32u)
    {
        unsigned char grid[2 * 9 * 32];
        for (i = 0; i < sizeof(sZhStorageStrips) / sizeof(sZhStorageStrips[0]); i++)
        {
            ZhStripToGrid(grid, data, (int)i, 1);
            sZhTilesWide = sZhStorageStrips[i].count;
            if (i < sizeof(sZhStorageLabels) / sizeof(sZhStorageLabels[0]))
                ZhDrawGameLabel(grid, &sZhStorageLabels[i]);
            else
                ZhDrawStorageDataTitle(grid);
            sZhTilesWide = ZH_SHEET_W;
            ZhStripToGrid(grid, data, (int)i, 0);
        }
    }
}
