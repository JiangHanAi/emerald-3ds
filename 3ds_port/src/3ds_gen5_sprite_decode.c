/*
 * 五代动态战斗精灵 (.g5s) 的纯 C99 解析与帧解码实现。
 * 供主机测试（make verify）及原生 PICA200 纹理槽位管理器共同使用，不依赖任何 3DS SDK 头文件。
 */

#include <stdio.h>
#include <string.h>

#include "3ds_gen5_sprite.h"
#include "3ds_video.h"

static uint16_t Read16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t Read32(const uint8_t *p)
{
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

bool CtrGen5_ParseHeader(const uint8_t *buf, uint32_t size, CtrGen5Header *out)
{
    CtrGen5Header h;

    if (buf == NULL || size < CTR_GEN5_HEADER_BYTES || memcmp(buf, CTR_GEN5_MAGIC, 4) != 0)
        return false;
    h.version = Read16(buf + 4);
    h.width = Read16(buf + 6);
    h.height = Read16(buf + 8);
    h.frameCount = Read16(buf + 10);
    h.bpp = buf[12];
    h.flags = buf[13];
    h.paletteColors = Read16(buf + 14);
    h.speciesId = Read16(buf + 16);
    h.formId = buf[18];
    h.baselineY = buf[19];
    h.totalDurationMs = Read32(buf + 20);

    if (h.version != CTR_GEN5_VERSION
        || h.width != CTR_GEN5_DIM
        || h.height != CTR_GEN5_DIM
        || h.bpp != 8u
        || h.frameCount == 0u || h.frameCount > CTR_GEN5_MAX_FRAMES
        || h.paletteColors == 0u || h.paletteColors > CTR_GEN5_MAX_COLORS
        || h.baselineY == 0u || h.baselineY > CTR_GEN5_DIM
        || (h.flags & ~(CTR_GEN5_FLAG_BACK | CTR_GEN5_FLAG_SHINY | CTR_GEN5_FLAG_FEMALE)) != 0u)
        return false;

    if (out != NULL)
        *out = h;
    return true;
}

uint32_t CtrGen5_MetadataBytes(const CtrGen5Header *hdr)
{
    uint64_t total;

    if (hdr == NULL || hdr->frameCount == 0u || hdr->frameCount > CTR_GEN5_MAX_FRAMES
        || hdr->paletteColors == 0u || hdr->paletteColors > CTR_GEN5_MAX_COLORS)
        return 0;
    total = (uint64_t)CTR_GEN5_HEADER_BYTES
          + (uint64_t)hdr->paletteColors * 2u
          + (uint64_t)hdr->frameCount * CTR_GEN5_FRAME_ENTRY_BYTES;
    if (total > UINT32_MAX)
        return 0;
    return (uint32_t)total;
}

bool CtrGen5_ParseMetadata(const uint8_t *buf, uint32_t bufSize, uint32_t fileSize,
                           CtrGen5Header *hdrOut, uint16_t paletteOut[CTR_GEN5_MAX_COLORS],
                           CtrGen5FrameInfo *framesOut, unsigned maxFrames)
{
    CtrGen5Header h;
    uint32_t metaBytes, palOff, tableOff;
    uint64_t sumDelay = 0;

    if (!CtrGen5_ParseHeader(buf, bufSize, &h))
        return false;
    if (fileSize < bufSize)
        return false;
    metaBytes = CtrGen5_MetadataBytes(&h);
    if (metaBytes == 0 || bufSize < metaBytes || fileSize < metaBytes)
        return false;
    if (framesOut != NULL && maxFrames < h.frameCount)
        return false;

    palOff = CTR_GEN5_HEADER_BYTES;
    /* 强制要求索引 0 为透明（0x0000），未使用的调色板槽位清零。 */
    if (Read16(buf + palOff) != 0u)
        return false;
    if (paletteOut != NULL)
    {
        memset(paletteOut, 0, sizeof(uint16_t) * CTR_GEN5_MAX_COLORS);
        for (unsigned c = 0; c < h.paletteColors; ++c)
            paletteOut[c] = Read16(buf + palOff + c * 2u);
    }

    tableOff = palOff + (uint32_t)h.paletteColors * 2u;
    for (unsigned i = 0; i < h.frameCount; ++i)
    {
        const uint8_t *e = buf + tableOff + i * CTR_GEN5_FRAME_ENTRY_BYTES;
        uint32_t offset = Read32(e);
        uint32_t packed = Read32(e + 4);
        uint16_t delay = Read16(e + 8);
        uint8_t codec = e[10];
        uint8_t reserved = e[11];

        if (reserved != 0u || delay == 0u || codec > CTR_GEN5_CODEC_LZ4)
            return false;
        if (packed == 0u || offset < metaBytes || offset > fileSize || packed > fileSize - offset)
            return false;
        if (codec == CTR_GEN5_CODEC_RAW && packed != CTR_GEN5_PIXELS)
            return false;
        sumDelay += delay;
        if (framesOut != NULL)
        {
            framesOut[i].offset = offset;
            framesOut[i].packedSize = packed;
            framesOut[i].delayMs = delay;
            framesOut[i].codec = codec;
        }
    }

    if (h.totalDurationMs != 0u && (uint64_t)h.totalDurationMs != sumDelay)
        return false;
    if (hdrOut != NULL)
    {
        if (h.totalDurationMs == 0u && sumDelay <= UINT32_MAX)
            h.totalDurationMs = (uint32_t)sumDelay;
        *hdrOut = h;
    }
    return true;
}

static bool DecompressRle(const uint8_t *src, uint32_t srcSize, uint8_t *dst, uint32_t dstPixels)
{
    uint32_t in = 0, out = 0;

    while (in < srcSize)
    {
        uint8_t ctrl = src[in++];

        if (ctrl < 0x80u)
        {
            uint32_t count = (uint32_t)ctrl + 1u;

            if (count > srcSize - in || count > dstPixels - out)
                return false;
            memcpy(dst + out, src + in, count);
            in += count;
            out += count;
        }
        else
        {
            uint32_t count = (uint32_t)(ctrl - 0x80u) + 2u;
            uint8_t value;

            if (in >= srcSize || count > dstPixels - out)
                return false;
            value = src[in++];
            memset(dst + out, value, count);
            out += count;
        }
    }
    return out == dstPixels;
}

static bool ReadLz4Length(const uint8_t *src, uint32_t srcSize, uint32_t *inPos, uint32_t *len)
{
    uint8_t extra = 255u;

    while (extra == 255u)
    {
        if (*inPos >= srcSize)
            return false;
        extra = src[(*inPos)++];
        if (*len > UINT32_MAX - extra)
            return false;
        *len += extra;
    }
    return true;
}

static bool DecompressLz4(const uint8_t *src, uint32_t srcSize, uint8_t *dst, uint32_t dstPixels)
{
    uint32_t in = 0, out = 0;

    while (in < srcSize)
    {
        uint8_t token = src[in++];
        uint32_t litLen = (uint32_t)(token >> 4);
        uint32_t matchLen, offset;

        if (litLen == 15u && !ReadLz4Length(src, srcSize, &in, &litLen))
            return false;
        if (litLen > srcSize - in || litLen > dstPixels - out)
            return false;
        if (litLen != 0u)
        {
            memcpy(dst + out, src + in, litLen);
            in += litLen;
            out += litLen;
        }
        /* 标准 LZ4 block 末段只包含 literals，无 match offset。 */
        if (in == srcSize)
            break;
        if (srcSize - in < 2u)
            return false;
        offset = Read16(src + in);
        in += 2u;
        if (offset == 0u || offset > out)
            return false;
        matchLen = (uint32_t)(token & 0x0Fu) + 4u;
        if ((token & 0x0Fu) == 15u && !ReadLz4Length(src, srcSize, &in, &matchLen))
            return false;
        if (matchLen > dstPixels - out)
            return false;
        /* 逐字节拷贝以正确处理 offset < matchLen 的重叠复制（例如 offset=1 的填充）。 */
        for (uint32_t i = 0; i < matchLen; ++i)
        {
            dst[out] = dst[out - offset];
            ++out;
        }
    }
    return out == dstPixels;
}

bool CtrGen5_DecompressFrame(const uint8_t *src, uint32_t srcSize, uint8_t codec,
                             uint8_t *dstIndices, uint32_t dstPixels)
{
    if (src == NULL || dstIndices == NULL || dstPixels == 0u)
        return false;
    switch (codec)
    {
    case CTR_GEN5_CODEC_RAW:
        if (srcSize != dstPixels)
            return false;
        memcpy(dstIndices, src, dstPixels);
        return true;
    case CTR_GEN5_CODEC_RLE:
        return DecompressRle(src, srcSize, dstIndices, dstPixels);
    case CTR_GEN5_CODEC_LZ4:
        return DecompressLz4(src, srcSize, dstIndices, dstPixels);
    default:
        return false;
    }
}

void CtrGen5_ComposeTile(const uint8_t *indices, const uint16_t palette[CTR_GEN5_MAX_COLORS],
                         uint16_t *texture, unsigned texWidth, unsigned tileX, unsigned tileY)
{
    if (indices == NULL || palette == NULL || texture == NULL || texWidth < CTR_GEN5_DIM)
        return;
    for (unsigned y = 0; y < CTR_GEN5_DIM; ++y)
    {
        const uint8_t *row = indices + y * CTR_GEN5_DIM;

        for (unsigned x = 0; x < CTR_GEN5_DIM; ++x)
        {
            uint8_t idx = row[x];
            uint16_t texel = idx == 0u ? 0u : palette[idx];

            texture[CtrVideo_Texel(tileX + x, tileY + y, texWidth)] = texel;
        }
    }
}

bool CtrGen5_DecodeFrameFromFile(const uint8_t *file, uint32_t fileSize,
                                 const CtrGen5Header *hdr,
                                 const uint16_t palette[CTR_GEN5_MAX_COLORS],
                                 const CtrGen5FrameInfo *frame,
                                 uint8_t scratchIndices[CTR_GEN5_PIXELS],
                                 uint16_t *texture, unsigned texWidth,
                                 unsigned tileX, unsigned tileY)
{
    if (file == NULL || hdr == NULL || palette == NULL || frame == NULL
        || scratchIndices == NULL || texture == NULL)
        return false;
    if (hdr->width != CTR_GEN5_DIM || hdr->height != CTR_GEN5_DIM)
        return false;
    if (frame->offset > fileSize || frame->packedSize > fileSize - frame->offset)
        return false;
    if (tileX + CTR_GEN5_DIM > texWidth)
        return false;
    if (!CtrGen5_DecompressFrame(file + frame->offset, frame->packedSize, frame->codec,
                                 scratchIndices, CTR_GEN5_PIXELS))
        return false;
    for (uint32_t i = 0; i < CTR_GEN5_PIXELS; ++i)
        if (scratchIndices[i] >= hdr->paletteColors)
            return false;
    CtrGen5_ComposeTile(scratchIndices, palette, texture, texWidth, tileX, tileY);
    return true;
}

unsigned CtrGen5_FrameAtTime(const CtrGen5FrameInfo *frames, unsigned frameCount,
                             uint32_t elapsedMs, uint32_t totalDurationMs)
{
    uint32_t acc = 0;

    if (frames == NULL || frameCount == 0u)
        return 0u;
    if (totalDurationMs == 0u)
    {
        for (unsigned i = 0; i < frameCount; ++i)
            totalDurationMs += frames[i].delayMs;
        if (totalDurationMs == 0u)
            return 0u;
    }
    elapsedMs %= totalDurationMs;
    for (unsigned i = 0; i < frameCount; ++i)
    {
        acc += frames[i].delayMs;
        if (elapsedMs < acc)
            return i;
    }
    return frameCount - 1u;
}

bool CtrGen5_FormatFilename(char *out, size_t outSize, uint16_t speciesId, uint8_t formId,
                            bool isBack, bool isShiny)
{
    int written;

    if (out == NULL || outSize == 0u || speciesId == 0u
        || speciesId > CTR_GEN5_MAX_SPECIES || formId > 99u)
        return false;
    written = snprintf(out, outSize, "%04u_%02u_%s_%s.g5s",
                       (unsigned)speciesId, (unsigned)formId,
                       isBack ? "back" : "front",
                       isShiny ? "shiny" : "normal");
    return written > 0 && (size_t)written < outSize;
}

bool CtrGen5_FormatPath(char *out, size_t outSize, uint16_t speciesId, uint8_t formId,
                        bool isBack, bool isShiny)
{
    char name[40];
    unsigned bucket;
    int written;

    if (!CtrGen5_FormatFilename(name, sizeof(name), speciesId, formId, isBack, isShiny))
        return false;
    bucket = ((unsigned)speciesId / 100u) * 100u;
    written = snprintf(out, outSize, "%s%04u/%s", CTR_GEN5_SD_DIR, bucket, name);
    return written > 0 && (size_t)written < outSize;
}

bool CtrGen5_SilhouetteMatches(const uint8_t *tiles, const uint8_t *picture)
{
    if (tiles == NULL || picture == NULL)
        return false;
    for (unsigned i = 0u; i < CTR_GEN5_GBA_FRAME_BYTES; ++i)
    {
        uint8_t a = tiles[i];
        uint8_t b = picture[i];

        if (((a & 15u) != 0u) != ((b & 15u) != 0u)
            || ((a >> 4) != 0u) != ((b >> 4) != 0u))
            return false;
    }
    return true;
}

unsigned CtrGen5_CutOf(const uint8_t *vram, const uint8_t *tiles)
{
    unsigned same = 0u;

    if (vram == NULL || tiles == NULL)
        return 0u;
    while (same < CTR_GEN5_GBA_FRAME_BYTES && vram[same] == tiles[same])
        ++same;
    same &= ~255u;
    if (same == 0u || same == CTR_GEN5_GBA_FRAME_BYTES)
        return 0u;
    for (unsigned i = same; i < CTR_GEN5_GBA_FRAME_BYTES; ++i)
        if (vram[i] != 0u)
            return 0u;
    if (memcmp(vram, tiles, same) != 0)
        return 0u;
    return CTR_GEN5_GBA_FRAME_BYTES - same;
}

void CtrGen5_GbaBounds(const uint8_t *tiles, float *centerXOut, float *bottomYOut)
{
    unsigned minX = CTR_GEN5_GBA_DIM, maxX = 0u, maxY = 0u;
    bool found = false;

    if (tiles != NULL)
    {
        for (unsigned y = 0u; y < CTR_GEN5_GBA_DIM; ++y)
        {
            unsigned tileRow = (y / 8u) * 8u;
            unsigned inRow = (y & 7u) * 4u;

            for (unsigned x = 0u; x < CTR_GEN5_GBA_DIM; ++x)
            {
                unsigned tile = tileRow + (x / 8u);
                uint8_t byte = tiles[tile * 32u + inRow + ((x & 7u) >> 1)];
                uint8_t px = (x & 1u) ? (byte >> 4) : (byte & 15u);

                if (px != 0u)
                {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y > maxY) maxY = y;
                    found = true;
                }
            }
        }
    }
    if (centerXOut != NULL)
        *centerXOut = found ? 0.5f * ((float)minX + (float)maxX + 1.0f) : 32.0f;
    if (bottomYOut != NULL)
        *bottomYOut = found ? (float)(maxY + 1u) : 56.0f;
}

void CtrGen5_SpriteBounds(const uint8_t *indices, uint8_t *minXOut, uint8_t *maxXOut,
                          uint8_t *minYOut, uint8_t *maxYOut)
{
    unsigned minX = CTR_GEN5_DIM, maxX = 0u;
    unsigned minY = CTR_GEN5_DIM, maxY = 0u;
    bool found = false;

    if (indices != NULL)
    {
        for (unsigned y = 0u; y < CTR_GEN5_DIM; ++y)
        {
            const uint8_t *row = indices + y * CTR_GEN5_DIM;

            for (unsigned x = 0u; x < CTR_GEN5_DIM; ++x)
            {
                if (row[x] != 0u)
                {
                    if (x < minX) minX = x;
                    if (x > maxX) maxX = x;
                    if (y < minY) minY = y;
                    if (y > maxY) maxY = y;
                    found = true;
                }
            }
        }
    }
    if (!found)
    {
        minX = 32u;
        maxX = 95u;
        minY = 56u;
        maxY = 119u;
    }
    if (minXOut != NULL) *minXOut = (uint8_t)minX;
    if (maxXOut != NULL) *maxXOut = (uint8_t)maxX;
    if (minYOut != NULL) *minYOut = (uint8_t)minY;
    if (maxYOut != NULL) *maxYOut = (uint8_t)maxY;
}

unsigned CtrGen5_SpriteHeight(const uint8_t *indices)
{
    uint8_t minY, maxY;

    CtrGen5_SpriteBounds(indices, NULL, NULL, &minY, &maxY);
    return (unsigned)maxY - (unsigned)minY + 1u;
}

float CtrGen5_ComputeScale(unsigned spriteHeight, bool isBack)
{
    float base = isBack ? 1.15f : 0.85f;
    float maxPx = isBack ? 84.0f : 76.0f;
    float minScale = isBack ? 0.65f : 0.55f;
    float scale = base;

    if (spriteHeight > 0u && (float)spriteHeight * scale > maxPx)
        scale = maxPx / (float)spriteHeight;
    if (scale < minScale)
        scale = minScale;
    return scale;
}

float CtrGen5_ComputeDexScale(unsigned spriteHeight, uint8_t baselineY, uint8_t minY)
{
    float scale = CtrGen5_ComputeScale(spriteHeight, false) * 2.0f;

    if (baselineY > minY)
    {
        float headSpan = (float)(baselineY - minY);
        float maxScale = 128.0f / headSpan;

        if (scale > maxScale)
            scale = maxScale;
    }
    return scale;
}

float CtrGen5_BackDropY(unsigned spriteHeight, float scale)
{
    float visH = (float)spriteHeight * scale;
    float drop = 1.0f + visH * 0.08f;

    if (drop < 2.5f)
        drop = 2.5f;
    if (drop > 9.0f)
        drop = 9.0f;
    return drop;
}

static int BlendChannel5(int u, int to, int y)
{
    return u + (((to - u) * y) >> 4);
}

static int DetectChannelTarget(const uint16_t unfaded[16], const uint16_t faded[16],
                               unsigned shift, int y, int maxTol, int *errOut)
{
    int bestTo = -1;
    int bestErr = 100000;

    for (int to = 0; to < 32; ++to)
    {
        int totalErr = 0;
        bool ok = true;

        for (unsigned i = 1u; i < 16u; ++i)
        {
            int u = (int)((unfaded[i] >> shift) & 31u);
            int f = (int)((faded[i] >> shift) & 31u);
            int pred = BlendChannel5(u, to, y);
            int diff = pred > f ? (pred - f) : (f - pred);

            if (diff > maxTol)
            {
                ok = false;
                break;
            }
            totalErr += diff;
        }
        if (ok && totalErr < bestErr)
        {
            bestErr = totalErr;
            bestTo = to;
            if (bestErr == 0)
                break;
        }
    }
    if (errOut != NULL)
        *errOut = bestErr;
    return bestTo;
}

bool CtrGen5_DetectPaletteTint(const uint16_t unfaded[16], const uint16_t faded[16],
                               uint16_t *colorOut, float *blendOut)
{
    bool same = true;
    int bestY = 0;
    uint16_t bestColor = 0u;
    int bestErr = 100000;

    if (colorOut != NULL)
        *colorOut = 0u;
    if (blendOut != NULL)
        *blendOut = 0.0f;
    if (unfaded == NULL || faded == NULL)
        return false;

    for (unsigned i = 1u; i < 16u; ++i)
    {
        if ((unfaded[i] & 0x7FFFu) != (faded[i] & 0x7FFFu))
        {
            same = false;
            break;
        }
    }
    if (same)
        return false;

    /* 快速精确路径：匹配 GBA BlendPalette 整数公式（先检查最常见的闪白与压暗）。 */
    for (int y = 1; y <= 16; ++y)
    {
        for (unsigned w = 0u; w < 2u; ++w)
        {
            int to = w ? 31 : 0;
            unsigned i = 1u;

            for (; i < 16u; ++i)
            {
                int ur = (int)(unfaded[i] & 31u), ug = (int)((unfaded[i] >> 5) & 31u), ub = (int)((unfaded[i] >> 10) & 31u);
                int fr = (int)(faded[i] & 31u), fg = (int)((faded[i] >> 5) & 31u), fb = (int)((faded[i] >> 10) & 31u);

                if (BlendChannel5(ur, to, y) != fr || BlendChannel5(ug, to, y) != fg || BlendChannel5(ub, to, y) != fb)
                    break;
            }
            if (i == 16u)
            {
                if (colorOut != NULL)
                    *colorOut = w ? 0x7FFFu : 0x0000u;
                if (blendOut != NULL)
                    *blendOut = (float)y / 16.0f;
                return true;
            }
        }
    }

    for (int y = 1; y <= 16; ++y)
    {
        int r = DetectChannelTarget(unfaded, faded, 0u, y, 0, NULL);
        int g, b;

        if (r < 0)
            continue;
        g = DetectChannelTarget(unfaded, faded, 5u, y, 0, NULL);
        if (g < 0)
            continue;
        b = DetectChannelTarget(unfaded, faded, 10u, y, 0, NULL);
        if (b < 0)
            continue;
        if (colorOut != NULL)
            *colorOut = (uint16_t)(r | (g << 5) | (b << 10));
        if (blendOut != NULL)
            *blendOut = (float)y / 16.0f;
        return true;
    }

    /* 容差回退路径：兼容多次叠加混色（±1 量化误差）。 */
    for (int y = 1; y <= 16; ++y)
    {
        int er = 0, eg = 0, eb = 0;
        int r = DetectChannelTarget(unfaded, faded, 0u, y, 1, &er);
        int g, b, tot;

        if (r < 0)
            continue;
        g = DetectChannelTarget(unfaded, faded, 5u, y, 1, &eg);
        if (g < 0)
            continue;
        b = DetectChannelTarget(unfaded, faded, 10u, y, 1, &eb);
        if (b < 0)
            continue;
        tot = er + eg + eb;
        if (tot < bestErr)
        {
            bestErr = tot;
            bestY = y;
            bestColor = (uint16_t)(r | (g << 5) | (b << 10));
        }
    }
    if (bestY > 0)
    {
        if (colorOut != NULL)
            *colorOut = bestColor;
        if (blendOut != NULL)
            *blendOut = (float)bestY / 16.0f;
        return true;
    }
    return false;
}
