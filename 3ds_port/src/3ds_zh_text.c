/*
 * 简体中文双字节编码、Unicode 查表与字宽计算实现（纯 C99、不依赖 3DS SDK）。
 * 同时供游戏编译单元（text.c / string_util.c）、原生 3DS 渲染层及宿主单测共享。
 */

#include "3ds_zh_text.h"

static const uint8_t sLeadBytes[CTR_ZH_LEAD_COUNT] = {
    CTR_ZH_LEAD_BYTES_INIT
};

static const int8_t sLeadPage[256] = {
    CTR_ZH_LEAD_PAGE_INIT
};

static const uint32_t sCodepoints[CTR_ZH_GLYPH_COUNT] = {
    CTR_ZH_CODEPOINTS_INIT
};

bool CtrZh_IsLeadByte(uint8_t byte)
{
    return sLeadPage[byte] >= 0;
}

bool CtrZh_DecodePair(uint8_t lead, uint8_t trail, uint16_t *glyphIndexOut)
{
    int8_t page = sLeadPage[lead];
    uint32_t idx;

    if (page < 0 || trail < CTR_ZH_TRAIL_MIN || trail > CTR_ZH_TRAIL_MAX)
        return false;
    idx = (uint32_t)page * CTR_ZH_PAGE_GLYPHS + (uint32_t)(trail - CTR_ZH_TRAIL_MIN);
    if (idx >= CTR_ZH_GLYPH_COUNT)
        return false;
    if (glyphIndexOut != NULL)
        *glyphIndexOut = (uint16_t)idx;
    return true;
}

bool CtrZh_IsPair(uint8_t lead, uint8_t trail)
{
    return CtrZh_DecodePair(lead, trail, NULL);
}

int CtrZh_CodepointToIndex(uint32_t codepoint)
{
    uint32_t lo = 0u;
    uint32_t hi = CTR_ZH_SORTED_COUNT;

    while (lo < hi)
    {
        uint32_t mid = lo + (hi - lo) / 2u;
        uint32_t val = sCodepoints[mid];

        if (val == codepoint)
            return (int)mid;
        if (val < codepoint)
            lo = mid + 1u;
        else
            hi = mid;
    }
    /* 新字追加在有序区之后，避免旧存档中的字形索引偏移。 */
    for (uint32_t i = CTR_ZH_SORTED_COUNT; i < CTR_ZH_GLYPH_COUNT; ++i)
    {
        if (sCodepoints[i] == codepoint)
            return (int)i;
    }
    return -1;
}

bool CtrZh_IndexToCode(uint16_t glyphIndex, uint8_t out[2])
{
    uint32_t page;
    uint32_t off;

    if (out == NULL || (uint32_t)glyphIndex >= CTR_ZH_GLYPH_COUNT)
        return false;
    page = (uint32_t)glyphIndex / CTR_ZH_PAGE_GLYPHS;
    off = (uint32_t)glyphIndex % CTR_ZH_PAGE_GLYPHS;
    if (page >= CTR_ZH_LEAD_COUNT)
        return false;
    out[0] = sLeadBytes[page];
    out[1] = (uint8_t)(CTR_ZH_TRAIL_MIN + off);
    return true;
}

bool CtrZh_EncodeCodepoint(uint32_t codepoint, uint8_t out[2])
{
    int idx = CtrZh_CodepointToIndex(codepoint);

    if (idx < 0)
        return false;
    return CtrZh_IndexToCode((uint16_t)idx, out);
}

bool CtrZh_IsSmallFont(unsigned fontId)
{
    /* pret/pokeemerald include/text.h: FONT_SMALL = 0, FONT_SMALL_NARROW = 8 */
    return fontId == 0u || fontId == 8u;
}

unsigned CtrZh_GlyphWidth(unsigned fontId)
{
    return CtrZh_IsSmallFont(fontId) ? CTR_ZH_SMALL_WIDTH : CTR_ZH_NORMAL_WIDTH;
}

unsigned CtrZh_GlyphHeight(unsigned fontId)
{
    return CtrZh_IsSmallFont(fontId) ? CTR_ZH_SMALL_HEIGHT : CTR_ZH_NORMAL_HEIGHT;
}

bool CtrZh_IsNoLineStartGlyph(uint16_t glyphId)
{
    if (glyphId >= CTR_ZH_GLYPH_BASE)
    {
        uint32_t idx = glyphId - CTR_ZH_GLYPH_BASE;

        if (idx >= CTR_ZH_GLYPH_COUNT)
            return false;
        switch (sCodepoints[idx])
        {
        case 0xFF0Cu: /* ， */
        case 0x3001u: /* 、 */
        case 0xFF1Au: /* ： */
        case 0xFF1Bu: /* ； */
        case 0xFF09u: /* ） */
        case 0x3011u: /* 】 */
        case 0x300Bu: /* 》 */
        case 0x300Du: /* 」 */
        case 0x300Fu: /* 』 */
        case 0xFF05u: /* ％ */
            return true;
        default:
            return false;
        }
    }
    switch (glyphId)
    {
    case 0x36u: /* ; */
    case 0x5Bu: /* % */
    case 0x5Du: /* ) */
    case 0xABu: /* ! / ！ */
    case 0xACu: /* ? / ？ */
    case 0xADu: /* . / 。 */
    case 0xB0u: /* … */
    case 0xB2u: /* ” */
    case 0xB4u: /* ’ */
    case 0xB8u: /* , */
    case 0xF0u: /* : */
        return true;
    default:
        return false;
    }
}

uint32_t CtrZh_NextUtf8Codepoint(const char **cursor)
{
    const unsigned char *p;
    uint32_t c;
    unsigned extra;

    if (cursor == NULL || *cursor == NULL || **cursor == '\0')
        return 0u;
    p = (const unsigned char *)*cursor;
    c = *p++;
    extra = (c >= 0xC2u && c <= 0xDFu) ? 1u :
            (c >= 0xE0u && c <= 0xEFu) ? 2u :
            (c >= 0xF0u && c <= 0xF4u) ? 3u : 0u;
    if (extra == 0u)
    {
        *cursor = (const char *)p;
        return c < 0x80u ? c : 0xFFFDu;
    }
    {
        uint32_t value = c & ((1u << (6u - extra)) - 1u);
        uint32_t minVal = extra == 1u ? 0x80u : extra == 2u ? 0x800u : 0x10000u;
        unsigned i;

        for (i = 0u; i < extra && p[i] != '\0' && (p[i] & 0xC0u) == 0x80u; ++i)
            value = (value << 6u) | (p[i] & 0x3Fu);
        if (i == extra)
        {
            p += extra;
            *cursor = (const char *)p;
            if (value < minVal || (value >= 0xD800u && value <= 0xDFFFu) || value > 0x10FFFFu)
                return 0xFFFDu;
            return value;
        }
        *cursor = (const char *)(p + i);
        return 0xFFFDu;
    }
}
