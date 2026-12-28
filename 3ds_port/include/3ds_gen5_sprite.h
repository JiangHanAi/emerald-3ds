#ifndef CTR_GEN5_SPRITE_H
#define CTR_GEN5_SPRITE_H

/*
 * 五代动态战斗精灵 (.g5s) 的文件解析、帧解压与 PICA200 纹理切片解码接口。
 *
 * 本头文件完全 SDK 无关（不引入 libctru），供原生纹理管理单元与宿主单元测试共同使用。
 * 格式规约（小端序）：
 *   - 24 字节文件头（Magic "G5S1"，固定 128x128 画布，8bpp 索引色）
 *   - palette_colors * 2 字节预转换 PICA200 RGBA5551 调色板（索引 0 恒为 0x0000 透明）
 *   - frame_count * 12 字节帧索引表（偏移、压缩长度、frame_delays_ms、压缩编码）
 *   - 帧像素数据区（RAW / RLE / LZ4 raw block，解压后固定 128*128 字节 8bpp 索引）
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define CTR_GEN5_MAGIC "G5S1"
#define CTR_GEN5_VERSION 1u
#define CTR_GEN5_DIM 128u
#define CTR_GEN5_PIXELS (CTR_GEN5_DIM * CTR_GEN5_DIM)
#define CTR_GEN5_MAX_FRAMES 256u
#define CTR_GEN5_MAX_COLORS 256u
#define CTR_GEN5_MAX_SPECIES 9999u
#define CTR_GEN5_HEADER_BYTES 24u
#define CTR_GEN5_FRAME_ENTRY_BYTES 12u

/* 4 个 128x128 RGBA5551 战位槽位打包为一张 256x256 线性纹理（总计 128 KiB）。 */
#define CTR_GEN5_SLOTS 4u
#define CTR_GEN5_ATLAS_DIM 256u
#define CTR_GEN5_ATLAS_BYTES (CTR_GEN5_ATLAS_DIM * CTR_GEN5_ATLAS_DIM * 2u)

#define CTR_GEN5_GBA_DIM 64u
#define CTR_GEN5_GBA_FRAME_BYTES (CTR_GEN5_GBA_DIM * CTR_GEN5_GBA_DIM / 2u)
#define CTR_GEN5_BUFFER_FRAMES 4u

#define CTR_GEN5_SD_DIR "sdmc:/3ds/emerald3ds/gen5_sprites/"
#define CTR_GEN5_SETTINGS_KEY "battle_gen5"

enum
{
    CTR_GEN5_FLAG_BACK = 1u << 0,
    CTR_GEN5_FLAG_SHINY = 1u << 1,
    CTR_GEN5_FLAG_FEMALE = 1u << 2,
};

enum
{
    CTR_GEN5_CODEC_RAW = 0,
    CTR_GEN5_CODEC_RLE = 1,
    CTR_GEN5_CODEC_LZ4 = 2,
};

typedef struct
{
    uint16_t version;
    uint16_t width;
    uint16_t height;
    uint16_t frameCount;
    uint8_t bpp;
    uint8_t flags;
    uint16_t paletteColors;
    uint16_t speciesId;
    uint8_t formId;
    uint8_t baselineY;
    uint32_t totalDurationMs;
} CtrGen5Header;

typedef struct
{
    uint32_t offset;
    uint32_t packedSize;
    uint16_t delayMs;
    uint8_t codec;
} CtrGen5FrameInfo;

/* 校验并解析 24 字节 .g5s 文件头（仅需文件头与全文件大小即可做前置检查）。 */
bool CtrGen5_ParseHeader(const uint8_t *buf, uint32_t size, CtrGen5Header *out);

/* 返回完整读取头部 + 调色板 + 帧目录表所需的最少字节数；参数非法返回 0。 */
uint32_t CtrGen5_MetadataBytes(const CtrGen5Header *hdr);

/* 解析头部、PICA200 RGBA5551 调色板（索引 0 必须透明）与帧目录表，并校验所有偏移不越界。
 * `fileSize` 为底层文件总字节数，`bufSize` 为当前已读入 `buf` 的字节数（可仅读取元数据前缀）。 */
bool CtrGen5_ParseMetadata(const uint8_t *buf, uint32_t bufSize, uint32_t fileSize,
                           CtrGen5Header *hdrOut, uint16_t paletteOut[CTR_GEN5_MAX_COLORS],
                           CtrGen5FrameInfo *framesOut, unsigned maxFrames);

/* 解压单帧像素到 `dstIndices`（必须恰好输出 dstPixels 字节的 8bpp 索引流）。 */
bool CtrGen5_DecompressFrame(const uint8_t *src, uint32_t srcSize, uint8_t codec,
                             uint8_t *dstIndices, uint32_t dstPixels);

/* 将 128x128 8bpp 索引图按 Morton Swizzle 序写入 PICA200 RGBA5551 纹理槽位 (tileX, tileY)。 */
void CtrGen5_ComposeTile(const uint8_t *indices, const uint16_t palette[CTR_GEN5_MAX_COLORS],
                         uint16_t *texture, unsigned texWidth, unsigned tileX, unsigned tileY);

/* 从完整（或包含该帧区间的）文件缓冲直接解压一帧并写入 PICA200 纹理槽位。 */
bool CtrGen5_DecodeFrameFromFile(const uint8_t *file, uint32_t fileSize,
                                 const CtrGen5Header *hdr,
                                 const uint16_t palette[CTR_GEN5_MAX_COLORS],
                                 const CtrGen5FrameInfo *frame,
                                 uint8_t scratchIndices[CTR_GEN5_PIXELS],
                                 uint16_t *texture, unsigned texWidth,
                                 unsigned tileX, unsigned tileY);

/* 根据累计毫秒 `elapsedMs` 计算循环动画当前对应的帧下标。 */
unsigned CtrGen5_FrameAtTime(const CtrGen5FrameInfo *frames, unsigned frameCount,
                             uint32_t elapsedMs, uint32_t totalDurationMs);

/* 生成标准文件名：{species_id:04d}_{form_id:02d}_{front|back}_{normal|shiny}.g5s */
bool CtrGen5_FormatFilename(char *out, size_t outSize, uint16_t speciesId, uint8_t formId,
                            bool isBack, bool isShiny);

/* 生成完整的 SD 卡绝对路径：sdmc:/3ds/emerald3ds/gen5_sprites/%04u/%04u_%02u_%s_%s.g5s */
bool CtrGen5_FormatPath(char *out, size_t outSize, uint16_t speciesId, uint8_t formId,
                        bool isBack, bool isShiny);

/* ── 纯 C 战斗匹配、裁剪与形态映射辅助（SDK 无关，支持宿主单测）────────── */

static inline uint8_t CtrGen5_ResolveUnownForm(uint32_t personality)
{
    uint32_t letter = (((personality & 0x03000000u) >> 18)
                     | ((personality & 0x00030000u) >> 12)
                     | ((personality & 0x00000300u) >> 6)
                     | (personality & 0x00000003u)) % 28u;
    return (uint8_t)letter;
}

static inline uint8_t CtrGen5_ResolveForm(uint16_t nationalSpecies, uint32_t personality,
                                          uint8_t castformForm, bool deoxysSpeedForm)
{
    if (nationalSpecies == 201u)
        return CtrGen5_ResolveUnownForm(personality);
    if (nationalSpecies == 351u)
        return (uint8_t)(castformForm & 3u);
    if (nationalSpecies == 386u)
        return deoxysSpeedForm ? 3u : 0u;
    return 0u;
}

static inline bool CtrGen5_TileBaseValid(unsigned tileNum)
{
    return tileNum <= (32768u - CTR_GEN5_GBA_FRAME_BYTES) / 32u;
}

static inline bool CtrGen5_DrawEligible(unsigned oam, unsigned matched, const uint32_t skip[4],
                                        bool fog, bool lattice, bool particle)
{
    return matched != 0u && skip != NULL && oam < 128u
        && !fog && !lattice && !particle
        && (skip[oam >> 5] & (1u << (oam & 31))) != 0u;
}

static inline unsigned CtrGen5_DropAmbiguousOam(int matched[CTR_GEN5_SLOTS], unsigned count)
{
    unsigned ambiguous = 0u;

    if (matched == NULL || count > CTR_GEN5_SLOTS)
        return 0u;
    for (unsigned i = 0u; i < count; ++i)
        if (matched[i] >= 0 && matched[i] < 128)
            for (unsigned j = i + 1u; j < count; ++j)
                if (matched[i] == matched[j])
                    ambiguous |= (1u << i) | (1u << j);
    for (unsigned i = 0u; i < count; ++i)
        if (ambiguous & (1u << i))
            matched[i] = -1;
    return ambiguous;
}

/* 比较 4bpp 64x64 图元的非透明像素轮廓是否一致（自动识别替身玩偶与训练家）。 */
bool CtrGen5_SilhouetteMatches(const uint8_t *tiles, const uint8_t *picture);

/* 计算濒死下滑阶段尾部按 8x8 tile 行（256B 对齐）裁剪清零的字节数；非裁剪返回 0。 */
unsigned CtrGen5_CutOf(const uint8_t *vram, const uint8_t *tiles);

/* 扫描 64x64 GBA 4bpp 参考图非透明像素包围盒，返回脚底锚点 (centerX, bottomY)。 */
void CtrGen5_GbaBounds(const uint8_t *tiles, float *centerXOut, float *bottomYOut);

/* 扫描 128x128 8bpp 解码帧的非透明像素紧致包围盒；空帧返回默认范围。 */
void CtrGen5_SpriteBounds(const uint8_t *indices, uint8_t *minXOut, uint8_t *maxXOut,
                          uint8_t *minYOut, uint8_t *maxYOut);

/* 扫描 128x128 8bpp 解码帧的非透明像素实际高度；空帧返回 64。 */
unsigned CtrGen5_SpriteHeight(const uint8_t *indices);

/* 按前后视图与实体高度计算绘制缩放系数（自动对超大精灵做上限钳制）。 */
float CtrGen5_ComputeScale(unsigned spriteHeight, bool isBack);

/* 计算图鉴顶屏 2x 视窗中的五代贴图缩放系数（钳制顶部不超出视窗）。 */
float CtrGen5_ComputeDexScale(unsigned spriteHeight, uint8_t baselineY, uint8_t minY);

/* 按己方背面缩放后视觉高度计算自适应下沉量（GBA 像素），使全身脚底自然落入己方草坪。 */
float CtrGen5_BackDropY(unsigned spriteHeight, float scale);

/* 对比单槽未混色与实时 16 色调色板（跳过索引 0），提取受击闪白/异常状态混合色与权重。 */
bool CtrGen5_DetectPaletteTint(const uint16_t unfaded[16], const uint16_t faded[16],
                               uint16_t *colorOut, float *blendOut);

/* ── 原生端纹理管理与异步流式加载（3ds_gen5_sprite_battle.c）───────────── */

void CtrGen5_Reserve(void);
void CtrGen5_Shutdown(void);
bool CtrGen5_Enabled(void);
void CtrGen5_OnSettingChanged(void);
void CtrGen5_ClearBattlers(void);
void CtrGen5_SetSlot(unsigned position, unsigned tileNum, const uint8_t *buffer,
                     unsigned bufferFrames, unsigned refFrame, uint16_t national,
                     uint8_t formId, bool isBack, bool isShiny, const uint8_t *monPicture);
void CtrGen5_SetBattlerVisual(unsigned position, const uint16_t unfadedPal[16], uint8_t animSpeedPct);
unsigned CtrGen5_Frame(const void *memory, bool battle, uint32_t skip[4]);
bool CtrGen5_ConsumeTexDirty(void);
void CtrGen5_Draw(unsigned oam, float x, float y, bool flipX, bool flipY,
                  const void *tintPtr, float paletteFade, uint16_t paletteFadeColor);
bool CtrGen5_IsObjWinOam(unsigned oam);
void CtrGen5_ExpandObjWinBounds(int *x0, int *y0, int *x1, int *y1);
void CtrGen5_DrawObjWin(unsigned oam, float x, float y, bool flipX, bool flipY,
                        const void *tintPtr);
unsigned CtrGen5_BgMask(void);
bool CtrGen5_BgShouldDraw(unsigned bg);
uint32_t CtrGen5_BgAnimVersion(void);
void CtrGen5_DrawBg(unsigned bg, float viewX, float viewY,
                    const void *tintPtr, float paletteFade, uint16_t paletteFadeColor);

/* 在图鉴顶屏准备并推进指定全国图鉴宝可梦的五代动态贴图（复用 128 KiB 线性图集，不占新 VRAM）。 */
/* Half-open opaque pixel rectangles; the reference is in the original
 * 64x64 sprite cell. The source is the stable union of animation frames,
 * not the padded transport canvas or a breathing per-frame crop. */
typedef struct { int x0, y0, x1, y1; } CtrGen5Box;
static inline bool CtrGen5_BoxValid(CtrGen5Box b)
{
    return b.x0 < b.x1 && b.y0 < b.y1;
}
static inline void CtrGen5_Include(CtrGen5Box *b, int x, int y)
{
    if (x < b->x0) b->x0 = x;
    if (y < b->y0) b->y0 = y;
    if (x >= b->x1) b->x1 = x + 1;
    if (y >= b->y1) b->y1 = y + 1;
}
static inline CtrGen5Box CtrGen5_TileBounds(const uint8_t *tiles)
{
    CtrGen5Box b = {64,64,0,0};
    if (tiles != NULL)
        for (int y=0; y<64; ++y)
            for (int x=0; x<64; x+=2)
            {
                uint8_t v = tiles[((y>>3)*8+(x>>3))*32+(y&7)*4+((x&7)>>1)];
                if (v & 15) CtrGen5_Include(&b,x,y);
                if (v >> 4) CtrGen5_Include(&b,x+1,y);
            }
    return b;
}
/* Uniform contain, centered horizontally and grounded at the original
 * visible foot. Round once on the destination pixel grid. */
static inline CtrGen5Box CtrGen5_FitPortrait(CtrGen5Box src, CtrGen5Box ref)
{
    int w=ref.x1-ref.x0, h=ref.y1-ref.y0, sw=src.x1-src.x0, sh=src.y1-src.y0;
    if (w<=0 || h<=0 || sw<=0 || sh<=0) return (CtrGen5Box){0,0,0,0};
    if (w*sh <= h*sw) h=(w*sh+sw/2)/sw;
    else w=(h*sw+sh/2)/sh;
    if (!w) w=1;
    if (!h) h=1;
    int x=ref.x0+(ref.x1-ref.x0-w)/2;
    return (CtrGen5Box){x,ref.y1-h,x+w,ref.y1};
}
static inline int CtrGen5_SampleAxis(int d,int dw,int sw)
{
    return (2*d+1)*sw/(2*dw);
}
/* CPU-only portrait for native menus. Memory remains valid until the next
 * preview request; no GPU texture writes or synchronous file I/O here. */
typedef struct
{
    const uint8_t *indices;
    const uint16_t *palette;
    uint32_t version;
    uint8_t baselineY;
    bool pending;
    CtrGen5Box bounds;
} CtrGen5Preview;
bool CtrGen5_PreviewFrame(uint16_t national, uint8_t formId, bool isShiny,
                          CtrGen5Preview *out);
bool CtrGen5_PrepareDex(uint16_t national, uint8_t formId, bool isShiny);
bool CtrGen5_DexPending(void);
void CtrGen5_DrawDex(float x, float y, float cellScale, CtrGen5Box ref,
                     int dx, int dy, float a, float b, float c, float d, bool hidden);

/* ── 游戏端每帧同步（3ds_gen5_sprite_game.c）───────────────────────────── */

#define CTR_GEN5_PORTRAIT_SLOTS 8u
/* Only explicitly registered Pokemon art, not arbitrary 64x64 sprites. */
void CtrGen5Game_RegisterPortrait(unsigned spriteId, uint16_t species, uint32_t otId,
                                  uint32_t personality, bool isBack, bool speedForm);
void CtrGen5Game_UpdatePortraitForm(unsigned spriteId, bool speedForm);
void CtrGen5Game_Frame(void);
void CtrGen5_SetPortraitSlot(unsigned slot, uint32_t identity, unsigned oam,
                             uint16_t attr0, uint16_t attr1, uint16_t attr2,
                             uint16_t national, uint8_t form, bool isBack, bool shiny);
unsigned CtrGen5_PortraitFrame(const void *memory, bool active, uint32_t skip[4]);

#endif /* CTR_GEN5_SPRITE_H */
