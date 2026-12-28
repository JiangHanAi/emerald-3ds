/* 简体中文全拼检索引擎（ZPY1）与双字节命名缓冲区安全编辑宿主单元测试（纯 C99）。 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_zh_ime.h"
#include "3ds_zh_text.h"

static int sFailures;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);            \
            ++sFailures;                                                     \
        }                                                                    \
    } while (0)

static uint8_t *ReadFileAll(const char *path, size_t *sizeOut)
{
    FILE *fp = fopen(path, "rb");
    long sz;
    uint8_t *buf;

    if (fp == NULL)
        return NULL;
    if (fseek(fp, 0, SEEK_END) != 0 || (sz = ftell(fp)) <= 0 || fseek(fp, 0, SEEK_SET) != 0)
    {
        fclose(fp);
        return NULL;
    }
    buf = (uint8_t *)malloc((size_t)sz);
    if (buf == NULL || fread(buf, 1u, (size_t)sz, fp) != (size_t)sz)
    {
        free(buf);
        fclose(fp);
        return NULL;
    }
    fclose(fp);
    *sizeOut = (size_t)sz;
    return buf;
}

static bool ContainsCodepoint(const CtrZhPinyinEntry *list, size_t count, uint32_t cp)
{
    int want = CtrZh_CodepointToIndex(cp);

    if (want < 0)
        return false;
    for (size_t i = 0u; i < count; ++i)
    {
        if ((int)list[i].glyphIndex == want)
            return true;
    }
    return false;
}

static void TestBindValidation(const uint8_t *validBlob, size_t validSize)
{
    CtrZhIme ime;
    uint8_t *corrupt;

    CHECK(!CtrZhIme_Bind(NULL, validBlob, validSize));
    CHECK(!CtrZhIme_Bind(&ime, NULL, validSize));
    CHECK(!CtrZhIme_Bind(&ime, validBlob, 8u));
    CHECK(!CtrZhIme_Bind(&ime, validBlob, validSize - 1u));

    corrupt = (uint8_t *)malloc(validSize + 4u);
    CHECK(corrupt != NULL);
    if (corrupt == NULL)
        return;

    /* 1. 坏魔数拒绝 */
    memcpy(corrupt, validBlob, validSize);
    corrupt[0] = 'X';
    CHECK(!CtrZhIme_Bind(&ime, corrupt, validSize));

    /* 2. 坏版本号拒绝 */
    memcpy(corrupt, validBlob, validSize);
    corrupt[4] = 2u;
    CHECK(!CtrZhIme_Bind(&ime, corrupt, validSize));

    /* 3. 尾部多余字节拒绝 */
    memcpy(corrupt, validBlob, validSize);
    corrupt[validSize] = 0u;
    CHECK(!CtrZhIme_Bind(&ime, corrupt, validSize + 1u));

    /* 4. 音节非严格升序拒绝 */
    memcpy(corrupt, validBlob, validSize);
    corrupt[CTR_ZH_IME_HEADER_SIZE] = 'z';
    CHECK(!CtrZhIme_Bind(&ime, corrupt, validSize));

    /* 5. 非法双字节编码拒绝 */
    memcpy(corrupt, validBlob, validSize);
    corrupt[validSize - CTR_ZH_IME_ENTRY_SIZE] = 0x7Fu;
    CHECK(!CtrZhIme_Bind(&ime, corrupt, validSize));

    /* 6. 合法数据绑定成功 */
    CHECK(CtrZhIme_Bind(&ime, validBlob, validSize));
    CHECK(ime.syllableCount >= 390u && ime.entryCount >= 4000u);

    free(corrupt);
}

static void TestPinyinQueries(const CtrZhIme *ime)
{
    CtrZhPinyinEntry page[32];
    size_t total = 0u;
    size_t got;

    /* 无效拼音必须返回 0。 */
    CHECK(CtrZhIme_Query(ime, "", page, 16u, 0u, &total) == 0u && total == 0u);
    CHECK(CtrZhIme_Query(ime, "PI", page, 16u, 0u, &total) == 0u && total == 0u);
    CHECK(CtrZhIme_Query(ime, "123", page, 16u, 0u, &total) == 0u && total == 0u);
    CHECK(CtrZhIme_Query(ime, "abcdefg", page, 16u, 0u, &total) == 0u && total == 0u);
    CHECK(CtrZhIme_Query(ime, "xyz", page, 16u, 0u, &total) == 0u && total == 0u);

    /* 核心人名与宝可梦高频字必须在首页/前排出现。 */
    got = CtrZhIme_Query(ime, "jiang", page, 21u, 0u, &total);
    CHECK(got > 0u && total >= got && ContainsCodepoint(page, got, 0x6C5Fu)); /* 江 */

    got = CtrZhIme_Query(ime, "han", page, 21u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x5BD2u)); /* 寒 */

    got = CtrZhIme_Query(ime, "pi", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x76AEu)); /* 皮 */

    got = CtrZhIme_Query(ime, "ka", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x5361u)); /* 卡 */

    got = CtrZhIme_Query(ime, "qiu", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x4E18u)); /* 丘 */

    got = CtrZhIme_Query(ime, "lv", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x7EFFu)); /* 绿 */

    got = CtrZhIme_Query(ime, "nv", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x5973u)); /* 女 */

    got = CtrZhIme_Query(ime, "en", page, 14u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x55EFu)); /* 嗯 */

    /* 多音字在两个读音下均可检出。 */
    got = CtrZhIme_Query(ime, "zhong", page, 28u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x91CDu)); /* 重 */
    got = CtrZhIme_Query(ime, "chong", page, 28u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x91CDu)); /* 重 */

    got = CtrZhIme_Query(ime, "chang", page, 28u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x957Fu)); /* 长 */
    got = CtrZhIme_Query(ime, "zhang", page, 28u, 0u, &total);
    CHECK(got > 0u && ContainsCodepoint(page, got, 0x957Fu)); /* 长 */

    /* 精确音节必须排在前缀音节之前，且分页拼接与全量查询完全一致、无重复。 */
    {
        CtrZhPinyinEntry full[21];
        CtrZhPinyinEntry p0[7], p1[7], p2[7];
        size_t tFull = 0u, t0 = 0u, t1 = 0u, t2 = 0u;
        size_t nFull = CtrZhIme_Query(ime, "pi", full, 21u, 0u, &tFull);
        size_t n0 = CtrZhIme_Query(ime, "pi", p0, 7u, 0u, &t0);
        size_t n1 = CtrZhIme_Query(ime, "pi", p1, 7u, 7u, &t1);
        size_t n2 = CtrZhIme_Query(ime, "pi", p2, 7u, 14u, &t2);

        CHECK(tFull == t0 && tFull == t1 && tFull == t2 && tFull > 21u);
        CHECK(nFull == 21u && n0 == 7u && n1 == 7u && n2 == 7u);
        CHECK(memcmp(full, p0, 7u * sizeof(CtrZhPinyinEntry)) == 0);
        CHECK(memcmp(full + 7u, p1, 7u * sizeof(CtrZhPinyinEntry)) == 0);
        CHECK(memcmp(full + 14u, p2, 7u * sizeof(CtrZhPinyinEntry)) == 0);

        for (size_t i = 0u; i < nFull; ++i)
        {
            uint16_t decoded = 0u;
            CHECK(CtrZh_DecodePair(full[i].lead, full[i].trail, &decoded)
                  && decoded == full[i].glyphIndex);
            for (size_t j = i + 1u; j < nFull; ++j)
                CHECK(full[i].glyphIndex != full[j].glyphIndex);
        }

        /* 越界分页安全返回 0 但保留 totalOut。 */
        CHECK(CtrZhIme_Query(ime, "pi", p0, 7u, tFull, &t0) == 0u && t0 == tFull);
    }

    /* 单字母前缀与无精确匹配的声母前缀（如 zh）均能正常返回且无重复。 */
    {
        CtrZhPinyinEntry zhPage[28];
        size_t tZh = 0u;
        size_t nZh = CtrZhIme_Query(ime, "zh", zhPage, 28u, 0u, &tZh);

        CHECK(nZh == 28u && tZh > 100u);
        for (size_t i = 0u; i < nZh; ++i)
            for (size_t j = i + 1u; j < nZh; ++j)
                CHECK(zhPage[i].glyphIndex != zhPage[j].glyphIndex);
    }
}

static void TestBufferEditing(void)
{
    uint8_t buf[16];
    uint8_t jiang[2], han[2], xiao[2], zhi[2];
    uint8_t chA = 0xBBu; /* GBA 'A' */
    uint8_t ch1 = 0xA2u; /* GBA '1' */
    size_t caret;

    CHECK(CtrZh_EncodeCodepoint(0x6C5Fu, jiang)); /* 江 */
    CHECK(CtrZh_EncodeCodepoint(0x5BD2u, han));   /* 寒 */
    CHECK(CtrZh_EncodeCodepoint(0x5C0Fu, xiao));  /* 小 */
    CHECK(CtrZh_EncodeCodepoint(0x667Au, zhi));   /* 智 */

    /* 1. 主角名 7 字节边界：最多 3 汉字 (6B) + 1 单字节 (1B) = 7B */
    memset(buf, CTR_ZH_IME_EOS, sizeof(buf));
    caret = 0u;
    CHECK(CtrZhIme_ByteLen(buf, 7u) == 0u && CtrZhIme_CharCount(buf, 7u) == 0u);
    CHECK(CtrZhIme_CanAppendZh(buf, 7u));
    CHECK(CtrZhIme_WriteAt(buf, 7u, &caret, jiang, 2u) && caret == 2u);
    CHECK(CtrZhIme_WriteAt(buf, 7u, &caret, han, 2u) && caret == 4u);
    CHECK(CtrZhIme_WriteAt(buf, 7u, &caret, xiao, 2u) && caret == 6u);
    CHECK(!CtrZhIme_CanAppendZh(buf, 7u));
    CHECK(CtrZhIme_CanAppendSingle(buf, 7u));
    /* 第 4 个汉字必须拒绝且不破坏缓冲区 */
    CHECK(!CtrZhIme_WriteAt(buf, 7u, &caret, zhi, 2u));
    CHECK(CtrZhIme_ByteLen(buf, 7u) == 6u && CtrZhIme_CharCount(buf, 7u) == 3u && caret == 6u);
    /* 允许追加 1 个单字节字符填满 7B */
    CHECK(CtrZhIme_WriteAt(buf, 7u, &caret, &ch1, 1u) && caret == 7u);
    CHECK(CtrZhIme_ByteLen(buf, 7u) == 7u && CtrZhIme_CharCount(buf, 7u) == 4u);
    CHECK(!CtrZhIme_CanAppendSingle(buf, 7u));
    /* 满载时把最后一个单字节替换为 2 字节汉字必须拒绝 */
    {
        size_t pos6 = 6u;
        CHECK(!CtrZhIme_CanWriteAt(buf, 7u, pos6, 2u));
        CHECK(!CtrZhIme_WriteAt(buf, 7u, &pos6, zhi, 2u));
        CHECK(buf[6] == ch1);
    }

    /* 2. 中英混排边界导航与整字退格："江A寒" = [j0, j1, A, h0, h1] (5B, 3 chars) */
    memset(buf, CTR_ZH_IME_EOS, sizeof(buf));
    caret = 0u;
    CHECK(CtrZhIme_WriteAt(buf, 10u, &caret, jiang, 2u));
    CHECK(CtrZhIme_WriteAt(buf, 10u, &caret, &chA, 1u));
    CHECK(CtrZhIme_WriteAt(buf, 10u, &caret, han, 2u));
    CHECK(caret == 5u && CtrZhIme_ByteLen(buf, 10u) == 5u && CtrZhIme_CharCount(buf, 10u) == 3u);

    CHECK(CtrZhIme_NextCharOffset(buf, 10u, 0u) == 2u);
    CHECK(CtrZhIme_NextCharOffset(buf, 10u, 2u) == 3u);
    CHECK(CtrZhIme_NextCharOffset(buf, 10u, 3u) == 5u);
    CHECK(CtrZhIme_PrevCharOffset(buf, 10u, 5u) == 3u);
    CHECK(CtrZhIme_PrevCharOffset(buf, 10u, 3u) == 2u);
    CHECK(CtrZhIme_PrevCharOffset(buf, 10u, 2u) == 0u);
    /* 落在汉字次字节的偏移必须对齐回前导字节 */
    CHECK(CtrZhIme_SnapCharOffset(buf, 10u, 1u) == 0u);
    CHECK(CtrZhIme_SnapCharOffset(buf, 10u, 4u) == 3u);
    CHECK(CtrZhIme_SnapCharOffset(buf, 10u, 9u) == 5u);

    /* 在中间用 2 字节 "智" 替换 1 字节 'A' -> "江智寒" (6B) */
    caret = 2u;
    CHECK(CtrZhIme_WriteAt(buf, 10u, &caret, zhi, 2u) && caret == 4u);
    CHECK(CtrZhIme_ByteLen(buf, 10u) == 6u && CtrZhIme_CharCount(buf, 10u) == 3u);
    CHECK(buf[0] == jiang[0] && buf[1] == jiang[1]);
    CHECK(buf[2] == zhi[0] && buf[3] == zhi[1]);
    CHECK(buf[4] == han[0] && buf[5] == han[1] && buf[6] == CTR_ZH_IME_EOS);

    /* 在 caret = 4 处执行退格 -> 整字删除 "智" -> "江寒" (4B), caret = 2 */
    CHECK(CtrZhIme_DeleteBefore(buf, 10u, &caret) && caret == 2u);
    CHECK(CtrZhIme_ByteLen(buf, 10u) == 4u && CtrZhIme_CharCount(buf, 10u) == 2u);
    CHECK(buf[0] == jiang[0] && buf[1] == jiang[1] && buf[2] == han[0] && buf[3] == han[1]);

    /* 在末尾连续退格直至清空 */
    caret = 4u;
    CHECK(CtrZhIme_DeleteBefore(buf, 10u, &caret) && caret == 2u && CtrZhIme_ByteLen(buf, 10u) == 2u);
    CHECK(CtrZhIme_DeleteBefore(buf, 10u, &caret) && caret == 0u && CtrZhIme_ByteLen(buf, 10u) == 0u);
    CHECK(!CtrZhIme_DeleteBefore(buf, 10u, &caret));

    /* 3. 防半字截断测试：末尾孤立前导字节必须被安全清掉 */
    memset(buf, CTR_ZH_IME_EOS, sizeof(buf));
    buf[0] = jiang[0];
    buf[1] = jiang[1];
    buf[2] = han[0]; /* 孤立前导字节，无次字节 */
    CHECK(CtrZhIme_SafeTruncate(buf, 7u) == 2u);
    CHECK(buf[0] == jiang[0] && buf[1] == jiang[1] && buf[2] == CTR_ZH_IME_EOS);
}

int main(int argc, char **argv)
{
    uint8_t *blob = NULL;
    size_t blobSize = 0u;
    CtrZhIme ime;

    if (argc < 2)
    {
        printf("usage: %s <zh_pinyin.bin>\n", argv[0]);
        return 2;
    }

    blob = ReadFileAll(argv[1], &blobSize);
    CHECK(blob != NULL && blobSize > CTR_ZH_IME_HEADER_SIZE);
    if (blob != NULL)
    {
        TestBindValidation(blob, blobSize);
        if (CtrZhIme_Bind(&ime, blob, blobSize))
            TestPinyinQueries(&ime);
        free(blob);
    }

    TestBufferEditing();

    if (sFailures != 0)
    {
        printf("FAIL zh_ime_test: %d failure(s)\n", sFailures);
        return 1;
    }
    printf("PASS zh_ime_test\n");
    return 0;
}
