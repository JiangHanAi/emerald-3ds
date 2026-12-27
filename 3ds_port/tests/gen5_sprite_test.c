/* 五代动态战斗精灵 (.g5s) 纯 C 解码与 PICA200 Morton 纹理槽位写入宿主单元测试。 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_gen5_sprite.h"
#include "3ds_video.h"

static int sFailures;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);            \
            ++sFailures;                                                     \
        }                                                                    \
    } while (0)

static void Put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void Put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t BuildSyntheticG5S(uint8_t *out, uint32_t outCap,
                                  const uint8_t *frame0Raw,
                                  const uint8_t *frame1Payload, uint32_t frame1Size, uint8_t frame1Codec,
                                  const uint8_t *frame2Payload, uint32_t frame2Size, uint8_t frame2Codec)
{
    const uint16_t palette[4] = {0x0000u, 0xF801u, 0x07C1u, 0x003Fu};
    const uint32_t metaBytes = CTR_GEN5_HEADER_BYTES + 4u * 2u + 3u * CTR_GEN5_FRAME_ENTRY_BYTES;
    const uint32_t off0 = metaBytes;
    const uint32_t off1 = off0 + CTR_GEN5_PIXELS;
    const uint32_t off2 = off1 + frame1Size;
    const uint32_t total = off2 + frame2Size;

    if (total > outCap)
        return 0;

    memset(out, 0, total);
    memcpy(out, CTR_GEN5_MAGIC, 4);
    Put16(out + 4, CTR_GEN5_VERSION);
    Put16(out + 6, CTR_GEN5_DIM);
    Put16(out + 8, CTR_GEN5_DIM);
    Put16(out + 10, 3u);
    out[12] = 8u;
    out[13] = CTR_GEN5_FLAG_BACK | CTR_GEN5_FLAG_SHINY;
    Put16(out + 14, 4u);
    Put16(out + 16, 386u);
    out[18] = 2u;
    out[19] = 120u;
    Put32(out + 20, 150u);

    for (unsigned c = 0; c < 4u; ++c)
        Put16(out + CTR_GEN5_HEADER_BYTES + c * 2u, palette[c]);

    uint8_t *t = out + CTR_GEN5_HEADER_BYTES + 4u * 2u;
    Put32(t + 0, off0);
    Put32(t + 4, CTR_GEN5_PIXELS);
    Put16(t + 8, 50u);
    t[10] = CTR_GEN5_CODEC_RAW;

    Put32(t + 12, off1);
    Put32(t + 16, frame1Size);
    Put16(t + 20, 40u);
    t[22] = frame1Codec;

    Put32(t + 24, off2);
    Put32(t + 28, frame2Size);
    Put16(t + 32, 60u);
    t[34] = frame2Codec;

    memcpy(out + off0, frame0Raw, CTR_GEN5_PIXELS);
    memcpy(out + off1, frame1Payload, frame1Size);
    memcpy(out + off2, frame2Payload, frame2Size);
    return total;
}

static void TestFormatting(void)
{
    char buf[96];
    char smallBuf[24];
    char smallPath[60];

    CHECK(CtrGen5_FormatFilename(buf, sizeof(buf), 25u, 0u, false, false));
    CHECK(strcmp(buf, "0025_00_front_normal.g5s") == 0);

    CHECK(CtrGen5_FormatFilename(buf, sizeof(buf), 201u, 27u, true, true));
    CHECK(strcmp(buf, "0201_27_back_shiny.g5s") == 0);

    CHECK(CtrGen5_FormatFilename(buf, sizeof(buf), 1000u, 0u, false, false));
    CHECK(strcmp(buf, "1000_00_front_normal.g5s") == 0);

    CHECK(CtrGen5_FormatFilename(buf, sizeof(buf), 1025u, 0u, true, false));
    CHECK(strcmp(buf, "1025_00_back_normal.g5s") == 0);

    CHECK(CtrGen5_FormatFilename(buf, sizeof(buf), 9999u, 99u, true, true));
    CHECK(strcmp(buf, "9999_99_back_shiny.g5s") == 0);

    CHECK(CtrGen5_FormatPath(buf, sizeof(buf), 25u, 0u, false, false));
    CHECK(strcmp(buf, "sdmc:/3ds/emerald3ds/gen5_sprites/0000/0025_00_front_normal.g5s") == 0);

    CHECK(CtrGen5_FormatPath(buf, sizeof(buf), 386u, 3u, true, false));
    CHECK(strcmp(buf, "sdmc:/3ds/emerald3ds/gen5_sprites/0300/0386_03_back_normal.g5s") == 0);

    CHECK(CtrGen5_FormatPath(buf, sizeof(buf), 1000u, 0u, false, false));
    CHECK(strcmp(buf, "sdmc:/3ds/emerald3ds/gen5_sprites/1000/1000_00_front_normal.g5s") == 0);

    CHECK(CtrGen5_FormatPath(buf, sizeof(buf), 1025u, 0u, false, true));
    CHECK(strcmp(buf, "sdmc:/3ds/emerald3ds/gen5_sprites/1000/1025_00_front_shiny.g5s") == 0);

    CHECK(!CtrGen5_FormatFilename(smallBuf, sizeof(smallBuf), 25u, 0u, false, false));
    CHECK(!CtrGen5_FormatPath(smallPath, sizeof(smallPath), 1025u, 0u, false, false));
    CHECK(!CtrGen5_FormatFilename(buf, sizeof(buf), 0u, 0u, false, false));
    CHECK(!CtrGen5_FormatFilename(buf, sizeof(buf), 10000u, 0u, false, false));
    CHECK(!CtrGen5_FormatFilename(buf, sizeof(buf), 1u, 100u, false, false));
}

static void TestSyntheticCodecsAndMorton(void)
{
    static uint8_t frame0[CTR_GEN5_PIXELS];
    static uint8_t frame1Expected[CTR_GEN5_PIXELS];
    static uint8_t frame2Expected[CTR_GEN5_PIXELS];
    static uint8_t scratch[CTR_GEN5_PIXELS];
    static uint16_t atlas[CTR_GEN5_ATLAS_DIM * CTR_GEN5_ATLAS_DIM];
    static uint8_t fileBuf[65536];

    /* 构造第 0 帧（RAW）：大部分透明，带一条基线颜色像素。 */
    memset(frame0, 0, sizeof(frame0));
    frame0[119u * CTR_GEN5_DIM + 64u] = 1u;
    frame0[0u * CTR_GEN5_DIM + 1u] = 2u;

    /* 构造第 1 帧（RLE）：前 129 字节重复 0x00，后 3 字节字面量，再重复 0x03 填满。 */
    memset(frame1Expected, 3, sizeof(frame1Expected));
    memset(frame1Expected, 0, 129);
    frame1Expected[129] = 1u;
    frame1Expected[130] = 2u;
    frame1Expected[131] = 1u;

    uint8_t rleStream[512];
    uint32_t rleLen = 0;
    rleStream[rleLen++] = 0x80u + (129u - 2u);
    rleStream[rleLen++] = 0u;
    rleStream[rleLen++] = 2u; /* 3 literals */
    rleStream[rleLen++] = 1u;
    rleStream[rleLen++] = 2u;
    rleStream[rleLen++] = 1u;
    uint32_t rem = CTR_GEN5_PIXELS - 132u;
    while (rem > 0u)
    {
        uint32_t chunk = rem > 129u ? 129u : rem;
        rleStream[rleLen++] = (uint8_t)(0x80u + (chunk - 2u));
        rleStream[rleLen++] = 3u;
        rem -= chunk;
    }

    /* 构造第 2 帧（LZ4 block）：写入 17 字节不重叠文字（测试扩展 lit_len >= 15），
     * 然后用 offset=1 重叠复制到 16380 字节，最后 4 字节字面量收尾。 */
    memset(frame2Expected, 2, sizeof(frame2Expected));
    for (unsigned i = 0; i < 17u; ++i)
        frame2Expected[i] = (uint8_t)(i % 3u + 1u);
    frame2Expected[16] = 2u; /* offset=1 复制的种子 */
    frame2Expected[CTR_GEN5_PIXELS - 4u] = 1u;
    frame2Expected[CTR_GEN5_PIXELS - 3u] = 0u;
    frame2Expected[CTR_GEN5_PIXELS - 2u] = 3u;
    frame2Expected[CTR_GEN5_PIXELS - 1u] = 1u;

    /* 构造合法 LZ4 raw block：
     *   seq0: litLen=17 (token=0xFF, extra_lit=2), matchLen = 16384-17-4 = 16363 -> adj = 16359 */
    uint8_t lz4Stream[128];
    uint32_t lz4Len = 0;
    lz4Stream[lz4Len++] = 0xFFu;
    lz4Stream[lz4Len++] = 17u - 15u;
    memcpy(lz4Stream + lz4Len, frame2Expected, 17u);
    lz4Len += 17u;
    Put16(lz4Stream + lz4Len, 1u);
    lz4Len += 2u;
    uint32_t adjMatch = (CTR_GEN5_PIXELS - 17u - 4u) - 4u - 15u;
    while (adjMatch >= 255u)
    {
        lz4Stream[lz4Len++] = 255u;
        adjMatch -= 255u;
    }
    lz4Stream[lz4Len++] = (uint8_t)adjMatch;
    lz4Stream[lz4Len++] = 0x40u; /* 末尾 4 个 literals */
    memcpy(lz4Stream + lz4Len, frame2Expected + CTR_GEN5_PIXELS - 4u, 4u);
    lz4Len += 4u;

    uint32_t fileSize = BuildSyntheticG5S(fileBuf, sizeof(fileBuf), frame0,
                                          rleStream, rleLen, CTR_GEN5_CODEC_RLE,
                                          lz4Stream, lz4Len, CTR_GEN5_CODEC_LZ4);
    CHECK(fileSize > 0u);

    CtrGen5Header hdr;
    uint16_t pal[CTR_GEN5_MAX_COLORS];
    CtrGen5FrameInfo frames[8];
    CHECK(CtrGen5_ParseHeader(fileBuf, fileSize, &hdr));
    CHECK(hdr.speciesId == 386u && hdr.formId == 2u && hdr.baselineY == 120u);
    CHECK(hdr.flags == (CTR_GEN5_FLAG_BACK | CTR_GEN5_FLAG_SHINY));
    CHECK(CtrGen5_ParseMetadata(fileBuf, fileSize, fileSize, &hdr, pal, frames, 8u));
    CHECK(hdr.totalDurationMs == 150u);

    /* 验证时间轴映射。 */
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 0u, hdr.totalDurationMs) == 0u);
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 49u, hdr.totalDurationMs) == 0u);
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 50u, hdr.totalDurationMs) == 1u);
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 89u, hdr.totalDurationMs) == 1u);
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 90u, hdr.totalDurationMs) == 2u);
    CHECK(CtrGen5_FrameAtTime(frames, hdr.frameCount, 150u, hdr.totalDurationMs) == 0u);

    /* 写入 256x256 纹理槽位 3 (128, 128)，确认邻居槽位不被破坏且 Morton 索引准确。 */
    memset(atlas, 0x55, sizeof(atlas));
    CHECK(CtrGen5_DecodeFrameFromFile(fileBuf, fileSize, &hdr, pal, &frames[0],
                                      scratch, atlas, CTR_GEN5_ATLAS_DIM, 128u, 128u));
    CHECK(atlas[CtrVideo_Texel(0u, 0u, CTR_GEN5_ATLAS_DIM)] == 0x5555u);
    CHECK(atlas[CtrVideo_Texel(127u, 127u, CTR_GEN5_ATLAS_DIM)] == 0x5555u);
    CHECK(atlas[CtrVideo_Texel(128u + 1u, 128u + 0u, CTR_GEN5_ATLAS_DIM)] == 0x07C1u);
    CHECK(atlas[CtrVideo_Texel(128u + 64u, 128u + 119u, CTR_GEN5_ATLAS_DIM)] == 0xF801u);
    CHECK(atlas[CtrVideo_Texel(128u + 5u, 128u + 5u, CTR_GEN5_ATLAS_DIM)] == 0x0000u);

    CHECK(CtrGen5_DecodeFrameFromFile(fileBuf, fileSize, &hdr, pal, &frames[1],
                                      scratch, atlas, CTR_GEN5_ATLAS_DIM, 0u, 128u));
    CHECK(memcmp(scratch, frame1Expected, CTR_GEN5_PIXELS) == 0);
    CHECK(atlas[CtrVideo_Texel(0u + 130u % 128u, 128u + 130u / 128u, CTR_GEN5_ATLAS_DIM)] == 0x07C1u);

    CHECK(CtrGen5_DecodeFrameFromFile(fileBuf, fileSize, &hdr, pal, &frames[2],
                                      scratch, atlas, CTR_GEN5_ATLAS_DIM, 128u, 0u));
    CHECK(memcmp(scratch, frame2Expected, CTR_GEN5_PIXELS) == 0);
    CHECK(atlas[CtrVideo_Texel(128u + 127u, 127u, CTR_GEN5_ATLAS_DIM)] == 0xF801u);

    /* 异常/畸形输入边界测试。 */
    CHECK(!CtrGen5_ParseHeader(fileBuf, 23u, &hdr));
    fileBuf[0] = 'X';
    CHECK(!CtrGen5_ParseHeader(fileBuf, fileSize, &hdr));
    fileBuf[0] = 'G';
    /* 预留性别位合法，未定义位（bit 3+）必须拒绝。 */
    fileBuf[13] = CTR_GEN5_FLAG_BACK | CTR_GEN5_FLAG_SHINY | CTR_GEN5_FLAG_FEMALE;
    CHECK(CtrGen5_ParseHeader(fileBuf, fileSize, &hdr));
    CHECK((hdr.flags & CTR_GEN5_FLAG_FEMALE) != 0u);
    fileBuf[13] = (uint8_t)(1u << 3);
    CHECK(!CtrGen5_ParseHeader(fileBuf, fileSize, &hdr));
    fileBuf[13] = CTR_GEN5_FLAG_BACK | CTR_GEN5_FLAG_SHINY;
    Put16(fileBuf + CTR_GEN5_HEADER_BYTES, 0x8001u); /* 非透明索引 0 */
    CHECK(!CtrGen5_ParseMetadata(fileBuf, fileSize, fileSize, &hdr, pal, frames, 8u));
    Put16(fileBuf + CTR_GEN5_HEADER_BYTES, 0x0000u);
    CHECK(!CtrGen5_ParseMetadata(fileBuf, fileSize, fileSize - 1u, &hdr, pal, frames, 8u));

    /* 非法 LZ4 offset=0 和截断流必须失败。 */
    {
        uint8_t badLz4[] = {0x10u, 0xAAu, 0x00u, 0x00u};
        CHECK(!CtrGen5_DecompressFrame(badLz4, sizeof(badLz4), CTR_GEN5_CODEC_LZ4,
                                       scratch, CTR_GEN5_PIXELS));
        CHECK(!CtrGen5_DecompressFrame(lz4Stream, lz4Len - 1u, CTR_GEN5_CODEC_LZ4,
                                       scratch, CTR_GEN5_PIXELS));
        CHECK(!CtrGen5_DecompressFrame(rleStream, rleLen - 1u, CTR_GEN5_CODEC_RLE,
                                       scratch, CTR_GEN5_PIXELS));
    }
}

static int VerifyExternalG5SFile(const char *path)
{
    FILE *fp = fopen(path, "rb");
    uint8_t *data;
    long size;
    CtrGen5Header hdr;
    uint16_t pal[CTR_GEN5_MAX_COLORS];
    CtrGen5FrameInfo frames[CTR_GEN5_MAX_FRAMES];
    static uint8_t scratch[CTR_GEN5_PIXELS];
    static uint16_t atlas[CTR_GEN5_ATLAS_DIM * CTR_GEN5_ATLAS_DIM];

    if (fp == NULL)
    {
        printf("FAIL: cannot open %s\n", path);
        return 1;
    }
    if (fseek(fp, 0, SEEK_END) != 0 || (size = ftell(fp)) <= 0 || fseek(fp, 0, SEEK_SET) != 0)
    {
        fclose(fp);
        printf("FAIL: seek failed on %s\n", path);
        return 1;
    }
    data = malloc((size_t)size);
    if (data == NULL || fread(data, 1, (size_t)size, fp) != (size_t)size)
    {
        fclose(fp);
        free(data);
        printf("FAIL: read failed on %s\n", path);
        return 1;
    }
    fclose(fp);

    CHECK(CtrGen5_ParseMetadata(data, (uint32_t)size, (uint32_t)size, &hdr, pal, frames, CTR_GEN5_MAX_FRAMES));
    for (unsigned f = 0; f < hdr.frameCount; ++f)
        CHECK(CtrGen5_DecodeFrameFromFile(data, (uint32_t)size, &hdr, pal, &frames[f],
                                          scratch, atlas, CTR_GEN5_ATLAS_DIM,
                                          (f % 2u) * CTR_GEN5_DIM, ((f / 2u) % 2u) * CTR_GEN5_DIM));
    free(data);
    return 0;
}

static void TestBattleHelpers(void)
{
    static uint8_t buf[CTR_GEN5_GBA_FRAME_BYTES];
    static uint8_t vram[CTR_GEN5_GBA_FRAME_BYTES];
    static uint8_t otherPic[CTR_GEN5_GBA_FRAME_BYTES];
    uint32_t skip[4] = {0};
    int matched[CTR_GEN5_SLOTS];

    /* 形态映射校验：未知图腾 28 种形态（含 !/? ）、飘浮泡泡 4 种、代欧奇希斯 0/3。 */
    CHECK(CtrGen5_ResolveForm(201u, 0x00000000u, 0u, false) == 0u);
    CHECK(CtrGen5_ResolveForm(201u, 0x03030303u, 0u, false) == 255u % 28u);
    CHECK(CtrGen5_ResolveForm(201u, 0x01020300u, 0u, false) == (((1u << 6) | (2u << 4) | (3u << 2) | 0u) % 28u));
    CHECK(CtrGen5_ResolveForm(351u, 0u, 2u, false) == 2u);
    CHECK(CtrGen5_ResolveForm(351u, 0u, 7u, false) == 3u);
    CHECK(CtrGen5_ResolveForm(386u, 0u, 0u, false) == 0u);
    CHECK(CtrGen5_ResolveForm(386u, 0u, 0u, true) == 3u);
    CHECK(CtrGen5_ResolveForm(25u, 0x12345678u, 3u, true) == 0u);

    /* OBJ VRAM 边界护栏：最大允许读取 32 KiB 内的完整 64x64 贴图（tileNum <= 960）。 */
    CHECK(CtrGen5_TileBaseValid(0u));
    CHECK(CtrGen5_TileBaseValid(960u));
    CHECK(!CtrGen5_TileBaseValid(961u));

    /* OAM 绘制门控：不限制 3D 滑块（2D 与体素同路径），仅放行非雾效/非粒子且命中 skip 的 OAM。 */
    skip[1] = 1u << 5; /* OAM 37 */
    CHECK(CtrGen5_DrawEligible(37u, 1u, skip, false, false, false));
    CHECK(!CtrGen5_DrawEligible(37u, 0u, skip, false, false, false));
    CHECK(!CtrGen5_DrawEligible(38u, 1u, skip, false, false, false));
    CHECK(!CtrGen5_DrawEligible(37u, 1u, skip, true, false, false));
    CHECK(!CtrGen5_DrawEligible(37u, 1u, skip, false, true, false));
    CHECK(!CtrGen5_DrawEligible(37u, 1u, skip, false, false, true));
    CHECK(!CtrGen5_DrawEligible(128u, 1u, skip, false, false, false));

    /* 冲突 OAM 消歧：两个战位若指向同一 OAM 必须双双取消替换，互不抢占。 */
    matched[0] = 4; matched[1] = 9; matched[2] = -1; matched[3] = 12;
    CHECK(CtrGen5_DropAmbiguousOam(matched, CTR_GEN5_SLOTS) == 0u);
    CHECK(matched[0] == 4 && matched[1] == 9);
    matched[2] = 9;
    CHECK(CtrGen5_DropAmbiguousOam(matched, CTR_GEN5_SLOTS) == ((1u << 1) | (1u << 2)));
    CHECK(matched[0] == 4 && matched[1] == -1 && matched[2] == -1 && matched[3] == 12);

    /* 轮廓一致性与濒死尾部裁剪检测。 */
    memset(buf, 0, sizeof(buf));
    memset(otherPic, 0, sizeof(otherPic));
    for (unsigned i = 0u; i < 1024u; ++i)
    {
        buf[i] = 0x21u;
        otherPic[i] = 0xF5u; /* 颜色索引不同但透明度轮廓完全一致（兼容晃晃斑） */
    }
    CHECK(CtrGen5_SilhouetteMatches(buf, otherPic));
    otherPic[100] = 0x05u; /* 高 4bit 变成透明，轮廓不再一致（类似替身玩偶/训练家） */
    CHECK(!CtrGen5_SilhouetteMatches(buf, otherPic));

    memcpy(vram, buf, sizeof(vram));
    CHECK(CtrGen5_CutOf(vram, buf) == 0u);
    memset(vram + 1536u, 0, 512u); /* 隐藏尾部 2 个 tile 行（512 字节） */
    buf[1700] = 0x33u; /* 让最后一行非零，模拟整图有实体而 VRAM 被向下裁剪 */
    memcpy(vram, buf, 1536u);
    memset(vram + 1536u, 0, 512u);
    CHECK(CtrGen5_CutOf(vram, buf) == 512u);
    vram[1700] = 0x01u; /* 尾部未清零不应误判为裁剪 */
    CHECK(CtrGen5_CutOf(vram, buf) == 0u);

    /* GBA 64x64 4bpp 脚底锚点扫描 + 前后视图缩放与大体型上限钳制。 */
    {
        static uint8_t gbaBox[CTR_GEN5_GBA_FRAME_BYTES];
        static uint8_t g5Indices[CTR_GEN5_PIXELS];
        float cx = 0.0f, by = 0.0f;

        memset(gbaBox, 0, sizeof(gbaBox));
        /* 空图元回退默认锚点 (32, 56) */
        CtrGen5_GbaBounds(gbaBox, &cx, &by);
        CHECK(cx == 32.0f && by == 56.0f);

        /* 在 (x=16, y=14) 与 (x=47, y=49) 放像素：centerX=(16+47+1)/2=32, bottomY=50 */
        /* tile(2,1) row 6 col 0 -> x=16, y=14 */
        gbaBox[(1u * 8u + 2u) * 32u + 6u * 4u + 0u] = 0x01u;
        /* tile(5,6) row 1 col 7 -> x=47, y=49 */
        gbaBox[(6u * 8u + 5u) * 32u + 1u * 4u + 3u] = 0x20u;
        CtrGen5_GbaBounds(gbaBox, &cx, &by);
        CHECK(cx == 32.0f && by == 50.0f);

        memset(g5Indices, 0, sizeof(g5Indices));
        CHECK(CtrGen5_SpriteHeight(g5Indices) == 64u);
        g5Indices[20u * CTR_GEN5_DIM + 64u] = 1u;
        g5Indices[65u * CTR_GEN5_DIM + 64u] = 2u;
        CHECK(CtrGen5_SpriteHeight(g5Indices) == 46u);

        CHECK(CtrGen5_ComputeScale(46u, false) > 0.84f && CtrGen5_ComputeScale(46u, false) < 0.86f);
        CHECK(CtrGen5_ComputeScale(46u, true) > 1.14f && CtrGen5_ComputeScale(46u, true) < 1.16f);
        /* 巨型精灵触发上限钳制（正面 <= 76px，背面 <= 84px）且不低于下限 */
        CHECK(CtrGen5_ComputeScale(110u, false) * 110.0f <= 76.1f);
        CHECK(CtrGen5_ComputeScale(110u, true) * 110.0f <= 84.1f);
        CHECK(CtrGen5_ComputeScale(200u, false) >= 0.55f);
        CHECK(CtrGen5_ComputeScale(200u, true) >= 0.65f);

        /* 己方背面全身体型自适应沉降（2.5..9.0 px）。 */
        {
            uint8_t minX = 0u, maxX = 0u, minY = 0u, maxY = 0u;
            CtrGen5_SpriteBounds(g5Indices, &minX, &maxX, &minY, &maxY);
            CHECK(minX == 64u && maxX == 64u && minY == 20u && maxY == 65u);

            float dropSmall = CtrGen5_BackDropY(23u, 1.15f);
            float dropTorchic = CtrGen5_BackDropY(42u, 1.15f);
            float dropHuge = CtrGen5_BackDropY(93u, CtrGen5_ComputeScale(93u, true));
            CHECK(dropSmall >= 2.5f && dropSmall < dropTorchic);
            CHECK(dropTorchic > 4.5f && dropTorchic < 5.5f);
            CHECK(dropHuge > dropTorchic && dropHuge <= 9.0f);
            CHECK(CtrGen5_BackDropY(1u, 1.0f) == 2.5f);
            CHECK(CtrGen5_BackDropY(200u, 1.0f) == 9.0f);
        }
    }

    /* 单槽调色板混色检测：原色无混色、受击闪白、异常状态紫/红着色与全白闪动。 */
    {
        uint16_t unfaded[16];
        uint16_t faded[16];
        uint16_t color = 0u;
        float blend = 0.0f;

        for (unsigned i = 0u; i < 16u; ++i)
            unfaded[i] = (uint16_t)(((i * 2u) & 31u) | (((i * 3u) & 31u) << 5) | (((31u - i * 2u) & 31u) << 10));
        memcpy(faded, unfaded, sizeof(faded));
        CHECK(!CtrGen5_DetectPaletteTint(unfaded, faded, &color, &blend));
        CHECK(blend == 0.0f);

        /* 模拟 GBA BlendPalette(to = 0x7FFF 白, y = 8) */
        for (unsigned i = 1u; i < 16u; ++i)
        {
            int r = unfaded[i] & 31, g = (unfaded[i] >> 5) & 31, b = (unfaded[i] >> 10) & 31;
            r += ((31 - r) * 8) >> 4;
            g += ((31 - g) * 8) >> 4;
            b += ((31 - b) * 8) >> 4;
            faded[i] = (uint16_t)(r | (g << 5) | (b << 10));
        }
        CHECK(CtrGen5_DetectPaletteTint(unfaded, faded, &color, &blend));
        CHECK(color == 0x7FFFu && blend > 0.49f && blend < 0.51f);

        /* 模拟中毒紫色混色 (R=24, G=4, B=26, y=10) */
        for (unsigned i = 1u; i < 16u; ++i)
        {
            int r = unfaded[i] & 31, g = (unfaded[i] >> 5) & 31, b = (unfaded[i] >> 10) & 31;
            r += ((24 - r) * 10) >> 4;
            g += ((4 - g) * 10) >> 4;
            b += ((26 - b) * 10) >> 4;
            faded[i] = (uint16_t)(r | (g << 5) | (b << 10));
        }
        CHECK(CtrGen5_DetectPaletteTint(unfaded, faded, &color, &blend));
        CHECK(color == (uint16_t)(24u | (4u << 5) | (26u << 10)));
        CHECK(blend > 0.62f && blend < 0.63f);
    }

    /* 图鉴 2x 视窗缩放与高度钳制（防止超高神兽头顶超出上边框）。 */
    {
        float normal = CtrGen5_ComputeDexScale(60u, 120u, 60u);
        float tall = CtrGen5_ComputeDexScale(110u, 120u, 10u);

        CHECK(normal > 1.69f && normal < 1.71f);
        CHECK((120.0f - 10.0f) * tall <= 128.01f);
        CHECK(tall < 1.20f && tall > 1.10f);
    }
}

int main(int argc, char **argv)
{
    TestFormatting();
    TestSyntheticCodecsAndMorton();
    TestBattleHelpers();
    for (int i = 1; i < argc; ++i)
        if (VerifyExternalG5SFile(argv[i]) != 0)
            ++sFailures;
    printf(sFailures ? "gen5_sprite_test: %d FAILED\n" : "PASS gen5_sprite_test\n", sFailures);
    return sFailures != 0;
}
