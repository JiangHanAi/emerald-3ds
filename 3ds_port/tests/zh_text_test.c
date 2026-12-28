/* 简体中文双字节编解码、表有序性与字库切片格式宿主单元测试（纯 C99）。 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_zh_text.h"

static int sFailures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);            \
            ++sFailures;                                                     \
        }                                                                    \
    } while (0)

static void TestLeadAndTrailBoundaries(void)
{
    uint16_t idx = 0u;
    uint8_t pair[2] = {0};

    /* 英文字符、欧文重音（含 'é' = 0x1B）、控制符（0xF7..0xFF）与空格（0x00）均不得命中前缀。 */
    CHECK(!CtrZh_IsLeadByte(0x00u));
    CHECK(!CtrZh_IsLeadByte(0x1Bu)); /* 'é' */
    CHECK(!CtrZh_IsLeadByte(0x37u)); /* CHAR_BARD_WORD_DELIMIT */
    CHECK(!CtrZh_IsLeadByte(0xBBu)); /* 'A' */
    CHECK(!CtrZh_IsLeadByte(0xEFu)); /* '▶' */
    CHECK(!CtrZh_IsLeadByte(0xF0u)); /* ':' */
    CHECK(!CtrZh_IsLeadByte(0xF7u));
    CHECK(!CtrZh_IsLeadByte(0xFEu));
    CHECK(!CtrZh_IsLeadByte(0xFFu));

    CHECK(CtrZh_IsLeadByte(0x38u));
    CHECK(CtrZh_IsLeadByte(0x4Bu));
    CHECK(!CtrZh_IsLeadByte(0x4Cu));

    /* 次字节禁止 0x00 与 0xF7..0xFF，确保字符串截断与控制扫描绝不混淆。 */
    CHECK(!CtrZh_DecodePair(0x38u, 0x00u, &idx));
    CHECK(CtrZh_DecodePair(0x38u, 0x01u, &idx) && idx == 0u);
    CHECK(CtrZh_DecodePair(0x38u, 0xF6u, &idx) && idx == 245u);
    CHECK(!CtrZh_DecodePair(0x38u, 0xF7u, &idx));
    CHECK(!CtrZh_DecodePair(0x38u, 0xFEu, &idx));
    CHECK(!CtrZh_DecodePair(0x38u, 0xFFu, &idx));

    /* 尾页越界下标必须被拦截。 */
    {
        uint32_t lastIdx = CTR_ZH_GLYPH_COUNT - 1u;
        CHECK(CtrZh_IndexToCode((uint16_t)lastIdx, pair));
        CHECK(CtrZh_DecodePair(pair[0], pair[1], &idx) && idx == lastIdx);
        if ((lastIdx % CTR_ZH_PAGE_GLYPHS) + 1u < CTR_ZH_PAGE_GLYPHS)
        {
            CHECK(!CtrZh_DecodePair(pair[0], (uint8_t)(pair[1] + 1u), &idx));
        }
        CHECK(!CtrZh_IndexToCode((uint16_t)CTR_ZH_GLYPH_COUNT, pair));
    }
}

static void TestUnicodeRoundTrip(void)
{
    static const uint32_t samples[] = {
        0x4E2Du, /* 中 */
        0x56FDu, /* 国 */
        0x5B9Du, /* 宝 */
        0x53EFu, /* 可 */
        0x68A6u, /* 梦 */
        0x7EFFu, /* 绿 */
        0x9EFEu, /* 黾（12px 向下采样验证字符） */
        0x9F80u, /* 龀 */
        0xFF0Cu, /* ， */
        0x3001u, /* 、 */
        0x2014u, /* — */
    };

    for (size_t i = 0; i < sizeof(samples) / sizeof(samples[0]); ++i)
    {
        int found = CtrZh_CodepointToIndex(samples[i]);
        uint8_t pair[2] = {0};
        uint16_t decoded = 0u;

        CHECK(found >= 0 && (uint32_t)found < CTR_ZH_GLYPH_COUNT);
        CHECK(CtrZh_EncodeCodepoint(samples[i], pair));
        CHECK(CtrZh_IsPair(pair[0], pair[1]));
        CHECK(pair[1] >= CTR_ZH_TRAIL_MIN && pair[1] <= CTR_ZH_TRAIL_MAX);
        CHECK(CtrZh_DecodePair(pair[0], pair[1], &decoded));
        CHECK((int)decoded == found);
    }

    /* 英文单字节与日文假名不得进入中文索引表（留给原生单字节及 {JPN} 路径）。 */
    CHECK(CtrZh_CodepointToIndex('A') < 0);
    CHECK(CtrZh_CodepointToIndex(0x00E9u) < 0); /* é */
    CHECK(CtrZh_CodepointToIndex(0x3042u) < 0); /* あ */
    CHECK(CtrZh_CodepointToIndex(0x3002u) < 0); /* 。 已在 charmap.txt 占单字节 0xAD */
    CHECK(CtrZh_CodepointToIndex(0x2026u) < 0); /* … 已是单字节 0xB0 */

    /* 验证字号与宽高映射：FONT_SMALL=0, FONT_SMALL_NARROW=8 -> 10x13；其余 -> 12x15。 */
    CHECK(CtrZh_IsSmallFont(0u) && CtrZh_IsSmallFont(8u));
    CHECK(!CtrZh_IsSmallFont(1u) && !CtrZh_IsSmallFont(2u) && !CtrZh_IsSmallFont(7u));
    CHECK(CtrZh_GlyphWidth(0u) == 10u && CtrZh_GlyphHeight(0u) == 13u);
    CHECK(CtrZh_GlyphWidth(1u) == 12u && CtrZh_GlyphHeight(1u) == 15u);
}

static void TestGeneratedHeaderConsistency(void)
{
    static const uint32_t cp[] = { CTR_ZH_CODEPOINTS_INIT };

    CHECK(sizeof(cp) / sizeof(cp[0]) == CTR_ZH_GLYPH_COUNT);
    CHECK(CTR_ZH_SORTED_COUNT <= CTR_ZH_GLYPH_COUNT);
    for (size_t i = 1; i < CTR_ZH_SORTED_COUNT; ++i)
        CHECK(cp[i] > cp[i - 1]);
    for (size_t i = 0; i < CTR_ZH_GLYPH_COUNT; ++i)
        CHECK(CtrZh_CodepointToIndex(cp[i]) == (int)i);
    CHECK(CtrZh_CodepointToIndex(0xFFE5u) == 4031); /* ￥，原字库末尾 */
    CHECK(CtrZh_CodepointToIndex(0x6960u) == 4032); /* 楠 */
}

static void TestLineBreakAndUiTranslation(void)
{
    int idx;

    idx = CtrZh_CodepointToIndex(0xFF0Cu); /* ， */
    CHECK(idx >= 0 && CtrZh_IsNoLineStartGlyph((uint16_t)(CTR_ZH_GLYPH_BASE + idx)));
    idx = CtrZh_CodepointToIndex(0x3001u); /* 、 */
    CHECK(idx >= 0 && CtrZh_IsNoLineStartGlyph((uint16_t)(CTR_ZH_GLYPH_BASE + idx)));
    idx = CtrZh_CodepointToIndex(0xFF09u); /* ） */
    CHECK(idx >= 0 && CtrZh_IsNoLineStartGlyph((uint16_t)(CTR_ZH_GLYPH_BASE + idx)));
    idx = CtrZh_CodepointToIndex(0x4E2Du); /* 中 */
    CHECK(idx >= 0 && !CtrZh_IsNoLineStartGlyph((uint16_t)(CTR_ZH_GLYPH_BASE + idx)));
    CHECK(!CtrZh_IsNoLineStartGlyph((uint16_t)(CTR_ZH_GLYPH_BASE + CTR_ZH_GLYPH_COUNT)));
    CHECK(CtrZh_IsNoLineStartGlyph(0xADu)); /* . / 。 */
    CHECK(CtrZh_IsNoLineStartGlyph(0x5Bu)); /* % */
    CHECK(!CtrZh_IsNoLineStartGlyph(0xBBu)); /* 'A' */

    CHECK(CtrZh_TranslateUi(NULL) == NULL);
    CHECK(strcmp(CtrZh_TranslateUi("GENERAL"), "\xE5\xB8\xB8\xE8\xA7\x84") == 0);
    CHECK(strcmp(CtrZh_TranslateUi("3D POK\xC3\x89MON"), "3D \xE7\xAB\x8B\xE4\xBD\x93\xE5\xAE\x9D\xE5\x8F\xAF\xE6\xA2\xA6") == 0);
    {
        const char *unknown = "__UNTRACKED_KEY__";
        CHECK(CtrZh_TranslateUi(unknown) == unknown);
    }
}

static void TestUtf8DecoderAndErrorStrings(void)
{
    const char *s = "A\xE4\xB8\xAD\xFF\xE6\x96"; /* "A" + "中" + invalid 0xFF + truncated 2-byte */
    static const char *const zhSamples[] = {
        "\xE6\x9C\xAA\xE6\x89\xBE\xE5\x88\xB0\xE6\xB8\xB8\xE6\x88\x8F\xE6\x95\xB0\xE6\x8D\xAE\xE5\x8C\x85", /* 未找到游戏数据包 */
        "\xE6\x8C\x89 START \xE9\x94\xAE\xE9\x80\x80\xE5\x87\xBA", /* 按 START 键退出 */
    };

    CHECK(CtrZh_NextUtf8Codepoint(&s) == 'A');
    CHECK(CtrZh_NextUtf8Codepoint(&s) == 0x4E2Du);
    CHECK(CtrZh_NextUtf8Codepoint(&s) == 0xFFFDu);
    CHECK(CtrZh_NextUtf8Codepoint(&s) == 0xFFFDu);
    CHECK(CtrZh_NextUtf8Codepoint(&s) == 0u);

    for (size_t i = 0; i < sizeof(zhSamples) / sizeof(zhSamples[0]); ++i)
    {
        const char *p = zhSamples[i];
        uint32_t cp;

        while ((cp = CtrZh_NextUtf8Codepoint(&p)) != 0u)
        {
            CHECK(cp != 0xFFFDu);
            if (cp > 0x7Fu)
                CHECK(CtrZh_CodepointToIndex(cp) >= 0);
        }
    }
}

int main(int argc, char **argv)
{
    TestLeadAndTrailBoundaries();
    TestUnicodeRoundTrip();
    TestGeneratedHeaderConsistency();
    TestLineBreakAndUiTranslation();
    TestUtf8DecoderAndErrorStrings();

    if (argc >= 2)
    {
        FILE *fp = fopen(argv[1], "rb");
        uint16_t buf[32];
        int idx = CtrZh_CodepointToIndex(0x4E2Du); /* 中 */
        int nonzero = 0;

        CHECK(fp != NULL);
        if (fp != NULL && idx >= 0)
        {
            CHECK(fseek(fp, (long)idx * (long)CTR_ZH_GLYPH_BYTES, SEEK_SET) == 0);
            CHECK(fread(buf, sizeof(uint16_t), 32, fp) == 32);
            for (int k = 0; k < 32; ++k)
                if (buf[k] != 0u)
                    ++nonzero;
            CHECK(nonzero > 4);
            fclose(fp);
        }
    }

    printf(sFailures ? "zh_text_test: %d FAILED\n" : "PASS zh_text_test\n", sFailures);
    return sFailures != 0;
}
