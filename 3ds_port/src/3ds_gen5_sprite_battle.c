/*
 * 五代动态战斗精灵 (.g5s) 原生端 128 KiB 线性堆纹理槽位管理与异步 SD 卡流式加载器。
 *
 * 严格约束（详见 AGENTS.md）：
 *   - 严禁占用 VRAM：在 CtrVideo_Init() 阶段于 8 MiB 线性堆预分配 1 张 256x256 RGBA5551
 *     纹理（4 个 128x128 固定槽位，总计 128 KiB），全生命周期复用，严禁每帧分配释放。
 *   - 异步只读加载：所有 sdmc:/3ds/emerald3ds/gen5_sprites/ 目录下的 .g5s 文件读取都在独立
 *     后台线程完成，绝不阻塞游戏主线程或渲染线程；缺失/损坏/未就绪/替身/训练家时静默回退 GBA。
 *   - 缓存一致性：CPU Morton 写入后调用 C3D_TexFlush，并通过 CtrGen5_ConsumeTexDirty
 *     通知渲染器在采样前触发 TexCacheDrop()，防止实机残留旧帧或花屏。
 */

#include <3ds.h>
#include <citro2d.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "3ds_data.h"
#include "3ds_gen5_sprite.h"
#include "3ds_log.h"
#include "3ds_platform.h"
#include "3ds_video.h"

#define GEN5_DIR_STAT_PATH "sdmc:/3ds/emerald3ds/gen5_sprites"
#define GEN5_MAX_FILE_BYTES (4u * 1024u * 1024u)
#define GEN5_QUEUE_CAP 16u

typedef struct
{
    uint16_t species;
    uint8_t form;
    bool isBack;
    bool isShiny;
} Gen5Key;

typedef struct
{
    uint8_t *fileData;
    uint32_t fileSize;
    CtrGen5Header hdr;
    uint16_t palette[CTR_GEN5_MAX_COLORS];
    CtrGen5FrameInfo frames[CTR_GEN5_MAX_FRAMES];
    CtrGen5Box bounds; /* stable opaque union of all animation frames */
} Gen5Asset;

typedef struct
{
    bool set;
    unsigned tileNum;
    unsigned bufferFrames;
    unsigned refFrame;
    uint8_t buffer[CTR_GEN5_BUFFER_FRAMES][CTR_GEN5_GBA_FRAME_BYTES];
    uint8_t monPicture[CTR_GEN5_GBA_FRAME_BYTES];
    bool hasMonPicture;
    bool silhouetteOk;

    uint32_t reqGen;
    Gen5Key wantedKey;
    bool requestSent;
    bool assetMissing;
    Gen5Asset *asset;
    uint64_t animStartMs;
    uint64_t animLastMs;
    uint32_t animAccumMs;
    uint32_t animSubMs;
    uint8_t animSpeedPct;

    uint16_t unfadedPal[16];
    bool hasUnfadedPal;
    uint16_t slotTintColor;
    float slotTintBlend;

    int oam;
    int objWinOam;
    int objWinX;
    int objWinY;
    bool objWinFlipX;
    bool objWinFlipY;
    float owMa, owMb, owMc, owMd;
    int monBg;
    bool bgDraw;
    int bgX;
    int bgY;
    unsigned bgPalBank;
    unsigned cut;
    bool flipX;
    bool flipY;
    float ma, mb, mc, md;

    CtrGen5Box reference;
    unsigned atlasX, atlasY, atlasSide, texW, texH;
    bool composed;
    const Gen5Asset *composedAsset;
    unsigned composedFrame;
} Gen5Slot;

typedef struct
{
    Gen5Slot slots[CTR_GEN5_SLOTS];
    uint8_t scratchIndices[CTR_GEN5_PIXELS];
    /* One CPU-only preview, independent of all four GPU battle slots. */
    Gen5Slot preview;
    /* 8 scene portraits pack opaque crops in 64/128px cells of the existing atlas, never
     * new GPU memory. Identity and exact OAM attributes are supplied by
     * the game bridge; slot generations protect asynchronous results. */
    Gen5Slot portraits[CTR_GEN5_PORTRAIT_SLOTS];
    uint32_t portraitIdentity[CTR_GEN5_PORTRAIT_SLOTS];
    unsigned portraitOam[CTR_GEN5_PORTRAIT_SLOTS];
    uint16_t portraitAttrs[CTR_GEN5_PORTRAIT_SLOTS][3];
    uint8_t previewIndices[CTR_GEN5_PIXELS];
} Gen5Arena;

typedef struct
{
    unsigned slot;
    uint32_t gen;
    Gen5Key key;
} Gen5Req;

typedef struct
{
    unsigned slot;
    uint32_t gen;
    Gen5Key key;
    bool ok;
    Gen5Asset *asset;
} Gen5Result;

static C3D_Tex sTex;
static bool sTexAllocated;
static bool sTexFailed;
static bool sTexDirty;
static unsigned sBgMask;
static uint32_t sBgAnimVersion;

static Gen5Arena *sArena;
static int sDexSlot = -1;
static bool sDexPending;
static uint32_t sPreviewVersion;
#define GEN5_PREVIEW_SLOT CTR_GEN5_SLOTS
#define GEN5_PORTRAIT_FIRST (GEN5_PREVIEW_SLOT + 1u)
static bool sPortraitAtlas;

static void InvalidateAtlas(void)
{
    if (sArena == NULL)
        return;
    for (unsigned i = 0; i < CTR_GEN5_SLOTS; ++i)
        sArena->slots[i].composed = false;
    for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
        sArena->portraits[i].composed = false;
}

static void AtlasMode(bool portrait)
{
    if (sPortraitAtlas != portrait)
    {
        InvalidateAtlas();
        sPortraitAtlas = portrait;
    }
}
static bool sDirMissing;
static bool sLoggedCount;

static CtrLock sQueueLock;
static CtrCond sQueueCond;
static CtrThread sWorker;
static bool sWorkerSyncReady;
static bool sWorkerStarted;
static bool sWorkerStop;
static bool sShutdownHooked;

static Gen5Req sReqQueue[GEN5_QUEUE_CAP];
static unsigned sReqHead;
static unsigned sReqTail;

static Gen5Result sResQueue[GEN5_QUEUE_CAP];
static unsigned sResHead;
static unsigned sResTail;

static bool KeysEqual(Gen5Key a, Gen5Key b)
{
    return a.species == b.species
        && a.form == b.form
        && a.isBack == b.isBack
        && a.isShiny == b.isShiny;
}

static void FreeAsset(Gen5Asset *asset)
{
    if (asset == NULL)
        return;
    free(asset->fileData);
    free(asset);
}

static bool FlagAcquire(const bool *flag)
{
    return __atomic_load_n(flag, __ATOMIC_ACQUIRE);
}

static void FlagRelease(bool *flag, bool value)
{
    __atomic_store_n(flag, value, __ATOMIC_RELEASE);
}

static void ClearSlotAsset(Gen5Slot *s)
{
    FreeAsset(s->asset);
    s->asset = NULL;
    s->assetMissing = false;
    s->reference = (CtrGen5Box){0,0,0,0};
    s->composed = false;
    s->composedAsset = NULL;
    s->composedFrame = 0u;
    s->oam = -1;
    s->objWinOam = -1;
    s->monBg = 0;
    s->bgDraw = false;
}

static void DrainReadyQueue(void)
{
    if (!sWorkerSyncReady)
        return;

    for (;;)
    {
        Gen5Result res;
        bool hasItem;

        CtrLock_Lock(&sQueueLock);
        hasItem = sResHead != sResTail;
        if (hasItem)
            res = sResQueue[sResHead++ % GEN5_QUEUE_CAP];
        CtrLock_Unlock(&sQueueLock);
        if (!hasItem)
            break;

        if (sArena != NULL && res.slot < GEN5_PORTRAIT_FIRST + CTR_GEN5_PORTRAIT_SLOTS)
        {
            Gen5Slot *s = res.slot < GEN5_PREVIEW_SLOT ? &sArena->slots[res.slot]
                : res.slot == GEN5_PREVIEW_SLOT ? &sArena->preview
                : &sArena->portraits[res.slot - GEN5_PORTRAIT_FIRST];

            /* A dex request intentionally has no battler set. Match the
             * outstanding request (including its generation), not set. */
            if (s->requestSent && res.gen == s->reqGen && KeysEqual(res.key, s->wantedKey))
            {
                FreeAsset(s->asset);
                s->asset = res.ok ? res.asset : NULL;
                s->assetMissing = !res.ok;
                s->animStartMs = CtrPlatform_Milliseconds();
                s->animLastMs = s->animStartMs;
                s->animAccumMs = 0u;
                s->animSubMs = 0u;
                s->composed = false;
                s->composedAsset = NULL;
                continue;
            }
        }
        FreeAsset(res.asset);
    }
}

static void PushResult(const Gen5Result *res)
{
    for (;;)
    {
        CtrLock_Lock(&sQueueLock);
        if (sResTail - sResHead < GEN5_QUEUE_CAP)
        {
            sResQueue[sResTail++ % GEN5_QUEUE_CAP] = *res;
            CtrLock_Unlock(&sQueueLock);
            return;
        }
        if (sWorkerStop)
        {
            CtrLock_Unlock(&sQueueLock);
            FreeAsset(res->asset);
            return;
        }
        CtrLock_Unlock(&sQueueLock);
        CtrPlatform_SleepUs(1000u);
    }
}

static bool LoadAssetBytesFromSd(Gen5Key key, uint8_t **outBuf, uint32_t *outSize)
{
    char path[128];
    struct stat st;
    FILE *fp;
    uint32_t fileSize;
    uint8_t *buf;

    *outBuf = NULL;
    *outSize = 0u;
    if (FlagAcquire(&sDirMissing))
        return false;

    if (stat(GEN5_DIR_STAT_PATH, &st) != 0 || !S_ISDIR(st.st_mode))
    {
        FlagRelease(&sDirMissing, true);
        return false;
    }

    if (!CtrGen5_FormatPath(path, sizeof(path), key.species, key.form, key.isBack, key.isShiny))
        return false;

    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode)
        || st.st_size < (off_t)CTR_GEN5_HEADER_BYTES
        || (uint64_t)st.st_size > GEN5_MAX_FILE_BYTES)
        return false;

    fileSize = (uint32_t)st.st_size;
    fp = fopen(path, "rb");
    if (fp == NULL)
        return false;

    buf = malloc(fileSize);
    if (buf == NULL)
    {
        fclose(fp);
        return false;
    }
    if (fread(buf, 1u, fileSize, fp) != fileSize)
    {
        free(buf);
        fclose(fp);
        return false;
    }
    fclose(fp);
    *outBuf = buf;
    *outSize = fileSize;
    return true;
}

static bool LoadAssetBytesFromPak(Gen5Key key, uint8_t **outBuf, uint32_t *outSize)
{
    char name[40];
    char rel[96];
    unsigned bucket;
    int written;
    uint32_t size = 0u;
    uint8_t *buf;

    *outBuf = NULL;
    *outSize = 0u;
    if (!CtrGen5_FormatFilename(name, sizeof(name), key.species, key.form, key.isBack, key.isShiny))
        return false;
    bucket = (key.species / 100u) * 100u;
    written = snprintf(rel, sizeof(rel), "gen5_sprites/%04u/%s", bucket, name);
    if (written <= 0 || (size_t)written >= sizeof(rel))
        return false;
    buf = CtrData_Load(rel, &size);
    if (buf == NULL || size < CTR_GEN5_HEADER_BYTES || size > GEN5_MAX_FILE_BYTES)
    {
        free(buf);
        return false;
    }
    *outBuf = buf;
    *outSize = size;
    return true;
}

static bool LoadAssetFromSd(Gen5Key key, Gen5Asset **outAsset)
{
    uint32_t fileSize = 0u;
    uint8_t *buf = NULL;
    Gen5Asset *asset;

    *outAsset = NULL;
    /* SD 卡散文件优先（便于玩家自定义覆盖），缺失时回退到 emerald3ds.pak 可选段。 */
    if (!LoadAssetBytesFromSd(key, &buf, &fileSize)
        && !LoadAssetBytesFromPak(key, &buf, &fileSize))
        return false;

    asset = calloc(1u, sizeof(*asset));
    if (asset == NULL)
    {
        free(buf);
        return false;
    }
    if (!CtrGen5_ParseMetadata(buf, fileSize, fileSize, &asset->hdr,
                               asset->palette, asset->frames, CTR_GEN5_MAX_FRAMES))
    {
        free(buf);
        free(asset);
        return false;
    }
    unsigned wantedFlags=(key.isBack?CTR_GEN5_FLAG_BACK:0u)|(key.isShiny?CTR_GEN5_FLAG_SHINY:0u);
    if (asset->hdr.speciesId!=key.species || asset->hdr.formId!=key.form ||
        (asset->hdr.flags&(CTR_GEN5_FLAG_BACK|CTR_GEN5_FLAG_SHINY))!=wantedFlags)
    { free(buf); free(asset); return false; }
    asset->fileData = buf;
    asset->fileSize = fileSize;
    /* Validate palette indices and measure once on the I/O worker, not in
     * either eye's draw or each menu frame. Preserve internal motion. */
    asset->bounds = (CtrGen5Box){128,128,0,0};
    uint8_t *pixels = malloc(CTR_GEN5_PIXELS);
    if (!pixels) { FreeAsset(asset); return false; }
    for (unsigned n=0; n<asset->hdr.frameCount; ++n)
    {
        const CtrGen5FrameInfo *f = &asset->frames[n];
        if (!CtrGen5_DecompressFrame(buf+f->offset,f->packedSize,f->codec,pixels,CTR_GEN5_PIXELS))
        { free(pixels); FreeAsset(asset); return false; }
        for (unsigned j=0; j<CTR_GEN5_PIXELS; ++j)
        {
            uint8_t idx=pixels[j];
            if (idx >= asset->hdr.paletteColors) { free(pixels); FreeAsset(asset); return false; }
            if (idx && (asset->palette[idx]&1u))
                CtrGen5_Include(&asset->bounds,(int)(j%CTR_GEN5_DIM),(int)(j/CTR_GEN5_DIM));
        }
    }
    free(pixels);
    if (!CtrGen5_BoxValid(asset->bounds)) { FreeAsset(asset); return false; }
    *outAsset = asset;
    return true;
}

static void WorkerThread(void *arg)
{
    (void)arg;
    for (;;)
    {
        Gen5Req req;
        bool hasReq = false;

        CtrLock_Lock(&sQueueLock);
        while (sReqHead == sReqTail && !sWorkerStop)
            CtrCond_Wait(&sQueueCond, &sQueueLock);
        if (sWorkerStop && sReqHead == sReqTail)
        {
            CtrLock_Unlock(&sQueueLock);
            return;
        }
        if (sReqHead != sReqTail)
        {
            req = sReqQueue[sReqHead++ % GEN5_QUEUE_CAP];
            hasReq = true;
        }
        CtrLock_Unlock(&sQueueLock);

        if (!hasReq)
            continue;

        Gen5Result res;
        memset(&res, 0, sizeof(res));
        res.slot = req.slot;
        res.gen = req.gen;
        res.key = req.key;
        res.ok = LoadAssetFromSd(req.key, &res.asset);
        PushResult(&res);
    }
}

static void StopWorker(void)
{
    if (!sWorkerSyncReady)
        return;
    if (sWorkerStarted)
    {
        CtrLock_Lock(&sQueueLock);
        sWorkerStop = true;
        CtrCond_Broadcast(&sQueueCond);
        CtrLock_Unlock(&sQueueLock);
        if (sWorker != NULL)
            CtrPlatform_JoinThread(sWorker, 2000u);
        sWorker = NULL;
        sWorkerStarted = false;
    }
    CtrLock_Lock(&sQueueLock);
    while (sResHead != sResTail)
    {
        Gen5Result res = sResQueue[sResHead++ % GEN5_QUEUE_CAP];
        FreeAsset(res.asset);
    }
    sReqHead = sReqTail = 0u;
    sResHead = sResTail = 0u;
    CtrLock_Unlock(&sQueueLock);
}

static bool EnsureWorker(void)
{
    if (!sWorkerSyncReady)
    {
        CtrLock_Init(&sQueueLock);
        CtrCond_Init(&sQueueCond);
        sWorkerSyncReady = true;
    }
    if (!sShutdownHooked)
    {
        sShutdownHooked = true;
        CtrPlatform_AtShutdown(StopWorker);
    }
    if (!sWorkerStarted)
    {
        sWorkerStop = false;
        sWorker = CtrPlatform_StartJoinable(WorkerThread, NULL, 24u * 1024u, -2);
        sWorkerStarted = (sWorker != NULL);
        if (!sWorkerStarted)
            return false;
    }
    return true;
}

static bool EnsureArena(void)
{
    if (sArena != NULL)
        return true;
    sArena = calloc(1u, sizeof(*sArena));
    if (sArena == NULL)
    {
        CtrLog_Write(CTR_LOG_ERROR, "gen5 sprites: out of memory for arena (%u bytes)",
                     (unsigned)sizeof(*sArena));
        return false;
    }
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        sArena->slots[i].oam = -1;
        sArena->slots[i].objWinOam = -1;
        sArena->slots[i].animSpeedPct = 100u;
    }
    return true;
}

static void QueueLoad(unsigned slotIdx, Gen5Slot *s)
{
    bool queued;

    if (s->wantedKey.species == 0u)
        return;
    if (!EnsureWorker())
    {
        s->assetMissing = true; /* no worker: use the authentic picture */
        return;
    }

    CtrLock_Lock(&sQueueLock);
    /* Fast scrolling: replace an outstanding, not-yet-started request for
     * this slot instead of decoding every species that just scrolled past. */
    for (unsigned n=sReqHead; n!=sReqTail; ++n)
    {
        Gen5Req *req=&sReqQueue[n%GEN5_QUEUE_CAP];
        if (req->slot==slotIdx)
        {
            req->gen=s->reqGen;
            req->key=s->wantedKey;
            s->requestSent=true;
            CtrLock_Unlock(&sQueueLock);
            return;
        }
    }
    queued = (sReqTail - sReqHead) < GEN5_QUEUE_CAP;
    if (queued)
    {
        sReqQueue[sReqTail++ % GEN5_QUEUE_CAP] = (Gen5Req){
            .slot = slotIdx,
            .gen = s->reqGen,
            .key = s->wantedKey,
        };
        CtrCond_Broadcast(&sQueueCond);
    }
    CtrLock_Unlock(&sQueueLock);
    if (queued)
        s->requestSent = true;
}

void CtrGen5_Reserve(void)
{
    if (sTexAllocated || sTexFailed)
        return;
    if (!C3D_TexInit(&sTex, CTR_GEN5_ATLAS_DIM, CTR_GEN5_ATLAS_DIM, GPU_RGBA5551))
    {
        sTexFailed = true;
        memset(&sTex, 0, sizeof(sTex));
        CtrLog_Write(CTR_LOG_ERROR, "gen5 sprites: linear alloc failed for %ux%u (linear free=%lu)",
                     CTR_GEN5_ATLAS_DIM, CTR_GEN5_ATLAS_DIM, (unsigned long)linearSpaceFree());
        return;
    }
    C3D_TexSetFilter(&sTex, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&sTex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    memset(sTex.data, 0, CTR_GEN5_ATLAS_BYTES);
    C3D_TexFlush(&sTex);

    sTexAllocated = true;
    CtrLog_Write(CTR_LOG_VIDEO, "gen5 sprites: reserved %ux%u linear atlas (%u KiB, linear free=%lu)",
                 CTR_GEN5_ATLAS_DIM, CTR_GEN5_ATLAS_DIM, CTR_GEN5_ATLAS_BYTES / 1024u,
                 (unsigned long)linearSpaceFree());
}

void CtrGen5_Shutdown(void)
{
    StopWorker();
    if (sArena != NULL)
    {
        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
            ClearSlotAsset(&sArena->slots[i]);
        ClearSlotAsset(&sArena->preview);
        for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
            ClearSlotAsset(&sArena->portraits[i]);
        free(sArena);
        sArena = NULL;
    }
    if (sTexAllocated && sTex.data != NULL)
        C3D_TexDelete(&sTex);
    memset(&sTex, 0, sizeof(sTex));
    sTexAllocated = false;
    sTexDirty = false;
    sPortraitAtlas = false;
}

bool CtrGen5_Enabled(void)
{
    return !sTexFailed
        && CtrSettings_GetInt(CTR_GEN5_SETTINGS_KEY, 1) == 1;
}

void CtrGen5_OnSettingChanged(void)
{
    FlagRelease(&sDirMissing, false);
    if (!CtrGen5_Enabled())
    {
        CtrGen5_ClearBattlers();
        if (sArena != NULL)
        {
            ++sArena->preview.reqGen;
            sArena->preview.requestSent = false;
            sArena->preview.wantedKey = (Gen5Key){0};
            ClearSlotAsset(&sArena->preview);
            for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
            {
                Gen5Slot *s = &sArena->portraits[i];
                ++s->reqGen;
                s->set = s->requestSent = false;
                ClearSlotAsset(s);
            }
        }
        return;
    }
    if (sArena == NULL)
        return;
    sArena->preview.assetMissing = false;
    sArena->preview.requestSent = false;
    ++sArena->preview.reqGen;
    for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
    {
        sArena->portraits[i].assetMissing = false;
        sArena->portraits[i].requestSent = false;
        ++sArena->portraits[i].reqGen;
    }
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        Gen5Slot *s = &sArena->slots[i];

        s->assetMissing = false;
        s->requestSent = false;
        ++s->reqGen;
    }
}

void CtrGen5_ClearBattlers(void)
{
    sDexSlot = -1;
    sLoggedCount = false;
    sBgMask = 0u;
    ++sBgAnimVersion;
    DrainReadyQueue();
    if (sArena == NULL)
        return;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        Gen5Slot *s = &sArena->slots[i];

        s->set = false;
        s->hasMonPicture = false;
        s->silhouetteOk = false;
        s->hasUnfadedPal = false;
        s->slotTintColor = 0u;
        s->slotTintBlend = 0.0f;
        s->animSpeedPct = 100u;
        s->animAccumMs = 0u;
        s->animSubMs = 0u;
        s->requestSent = false;
        ++s->reqGen;
        ClearSlotAsset(s);
    }
}

void CtrGen5_SetBattlerVisual(unsigned position, const uint16_t unfadedPal[16], uint8_t animSpeedPct)
{
    Gen5Slot *s;

    if (position >= CTR_GEN5_SLOTS || !CtrGen5_Enabled() || !EnsureArena())
        return;
    s = &sArena->slots[position];
    s->animSpeedPct = animSpeedPct > 200u ? 200u : animSpeedPct;
    if (unfadedPal != NULL)
    {
        memcpy(s->unfadedPal, unfadedPal, sizeof(s->unfadedPal));
        s->hasUnfadedPal = true;
    }
    else
    {
        s->hasUnfadedPal = false;
        s->slotTintColor = 0u;
        s->slotTintBlend = 0.0f;
    }
}

void CtrGen5_SetSlot(unsigned position, unsigned tileNum, const uint8_t *buffer,
                     unsigned bufferFrames, unsigned refFrame, uint16_t national,
                     uint8_t formId, bool isBack, bool isShiny, const uint8_t *monPicture)
{
    Gen5Slot *s;
    Gen5Key key;
    bool bufferChanged = false;
    bool picChanged = false;
    bool keyChanged;

    if (position >= CTR_GEN5_SLOTS || !CtrGen5_Enabled() || !EnsureArena())
        return;
    s = &sArena->slots[position];
    if (buffer == NULL || bufferFrames == 0u || national == 0u || !CtrGen5_TileBaseValid(tileNum))
    {
        s->set = false;
        s->silhouetteOk = false;
        s->oam = -1;
        return;
    }
    if (bufferFrames > CTR_GEN5_BUFFER_FRAMES)
        bufferFrames = CTR_GEN5_BUFFER_FRAMES;
    if (refFrame >= bufferFrames)
        refFrame = 0u;

    bufferChanged = !s->set || s->bufferFrames != bufferFrames || s->refFrame != refFrame
                 || memcmp(s->buffer, buffer, bufferFrames * CTR_GEN5_GBA_FRAME_BYTES) != 0;
    if (bufferChanged && s->set && s->bufferFrames == bufferFrames && s->refFrame == refFrame)
    {
        bool cutOnly = true;

        for (unsigned f = 0u; f < bufferFrames && cutOnly; ++f)
        {
            const uint8_t *srcFrame = buffer + f * CTR_GEN5_GBA_FRAME_BYTES;

            if (memcmp(s->buffer[f], srcFrame, CTR_GEN5_GBA_FRAME_BYTES) != 0
                && CtrGen5_CutOf(srcFrame, s->buffer[f]) == 0u)
                cutOnly = false;
        }
        if (cutOnly)
            bufferChanged = false;
    }
    if (bufferChanged)
    {
        memcpy(s->buffer, buffer, bufferFrames * CTR_GEN5_GBA_FRAME_BYTES);
        s->bufferFrames = bufferFrames;
        s->refFrame = refFrame;
    }

    if ((monPicture != NULL) != s->hasMonPicture
        || (monPicture != NULL && memcmp(s->monPicture, monPicture, CTR_GEN5_GBA_FRAME_BYTES) != 0))
    {
        s->hasMonPicture = (monPicture != NULL);
        if (monPicture != NULL)
            memcpy(s->monPicture, monPicture, CTR_GEN5_GBA_FRAME_BYTES);
        picChanged = true;
    }

    key = (Gen5Key){national, formId, isBack, isShiny};
    keyChanged = !s->set || !KeysEqual(s->wantedKey, key);
    if (keyChanged)
    {
        s->wantedKey = key;
        s->requestSent = false;
        ++s->reqGen;
        ClearSlotAsset(s);
    }

    if (bufferChanged || picChanged || keyChanged || !s->set)
        s->silhouetteOk = s->hasMonPicture
            && CtrGen5_SilhouetteMatches(s->buffer[s->refFrame], s->monPicture);
    if (picChanged || keyChanged || !s->set)
        s->reference = CtrGen5_TileBounds(s->hasMonPicture ? s->monPicture : NULL);

    s->set = true;
    s->tileNum = tileNum;

    if (!s->requestSent && !s->assetMissing && s->asset == NULL)
        QueueLoad(position, s);
}

static int FindBufferFrame(Gen5Slot *s, const uint8_t *vramTiles)
{
    s->cut = 0u;
    for (unsigned f = 0u; f < s->bufferFrames; ++f)
        if (memcmp(vramTiles, s->buffer[f], CTR_GEN5_GBA_FRAME_BYTES) == 0)
            return (int)f;
    for (unsigned f = 0u; f < s->bufferFrames; ++f)
    {
        unsigned cut = CtrGen5_CutOf(vramTiles, s->buffer[f]);

        if (cut != 0u)
        {
            s->cut = cut;
            return (int)f;
        }
    }
    return -1;
}

static bool MatchMonBg(const CtrVideoMemory *mem, Gen5Slot *s, unsigned bg,
                       int *outX, int *outY, unsigned *outCut, unsigned *outPalBank)
{
    unsigned dispcnt = mem->regs[0];
    unsigned mode = dispcnt & 7u;
    unsigned cnt, chars, map, size, entry0, baseTile, palBits, tileBytesOff;
    unsigned savedCut = s->cut;
    int bgW, bgH, x, y;

    if (bg != 1u && bg != 2u)
        return false;
    if (mode > 1u || (mode == 1u && bg == 2u))
        return false;
    if (!(dispcnt & (0x100u << bg)))
        return false;

    cnt = mem->regs[4u + bg];
    /* 仅拦截标准 4bpp 非马赛克 text BG（与 MoveBattlerSpriteToBG 一致）。 */
    if ((cnt & 0xC0u) != 0u)
        return false;
    chars = ((cnt >> 2) & 3u) * 0x4000u;
    map = ((cnt >> 8) & 31u) * 0x800u;
    size = cnt >> 14;
    if (map + 0x800u > 0x10000u)
        return false;

    entry0 = (unsigned)mem->vram[map] | ((unsigned)mem->vram[map + 1u] << 8);
    if ((entry0 & 0x0C00u) != 0u)
        return false;
    baseTile = entry0 & 0x3FFu;
    palBits = entry0 & 0xF000u;

    /* DrawBattlerOnBg 恒将 64x64 图元顺序平铺在 tilemap (0..7, 0..7)。 */
    for (unsigned r = 0u; r < 8u; ++r)
    {
        for (unsigned c = 0u; c < 8u; ++c)
        {
            unsigned off = map + (r * 32u + c) * 2u;
            unsigned entry = (unsigned)mem->vram[off] | ((unsigned)mem->vram[off + 1u] << 8);
            unsigned expected = palBits | ((baseTile + r * 8u + c) & 0x3FFu);

            if (entry != expected)
                return false;
        }
    }

    tileBytesOff = chars + baseTile * 32u;
    if (tileBytesOff + CTR_GEN5_GBA_FRAME_BYTES > 0x10000u)
        return false;

    if (FindBufferFrame(s, mem->vram + tileBytesOff) < 0)
    {
        s->cut = savedCut;
        return false;
    }
    *outCut = s->cut;
    s->cut = savedCut;

    bgW = (size & 1u) ? 512 : 256;
    bgH = (size & 2u) ? 512 : 256;
    x = -((int)(mem->regs[8u + bg * 2u] & (unsigned)(bgW - 1)));
    y = -((int)(mem->regs[9u + bg * 2u] & (unsigned)(bgH - 1)));
    if (x <= -(bgW / 4))
        x += bgW;
    if (y <= -(bgH * 3 / 8))
        y += bgH;
    *outX = x;
    *outY = y;
    *outPalBank = (palBits >> 12) & 15u;
    return true;
}

static void AdvanceSlotClock(Gen5Slot *s, uint64_t nowMs)
{
    if (nowMs >= s->animLastMs)
    {
        uint64_t delta = nowMs - s->animLastMs;

        if (delta > 250u)
            delta = 250u;
        s->animSubMs += (uint32_t)delta * (uint32_t)s->animSpeedPct;
        s->animAccumMs += s->animSubMs / 100u;
        s->animSubMs %= 100u;
    }
    s->animLastMs = nowMs;
}

static bool ComposeSlotFrame(unsigned slotIdx, Gen5Slot *s, bool *texWritten)
{
    unsigned animFrame;

    if (s->asset == NULL)
        return false;
    animFrame = CtrGen5_FrameAtTime(s->asset->frames, s->asset->hdr.frameCount,
                                    s->animAccumMs,
                                    s->asset->hdr.totalDurationMs);
    if (s->composed && s->composedAsset == s->asset && s->composedFrame == animFrame)
        return true;
    {
        unsigned tileX = (slotIdx % 2u) * CTR_GEN5_DIM;
        unsigned tileY = (slotIdx / 2u) * CTR_GEN5_DIM;

        if (!CtrGen5_DecodeFrameFromFile(s->asset->fileData, s->asset->fileSize,
                                         &s->asset->hdr, s->asset->palette,
                                         &s->asset->frames[animFrame],
                                         sArena->scratchIndices, sTex.data,
                                         CTR_GEN5_ATLAS_DIM, tileX, tileY))
        {
            if (s->monBg != 0)
                sBgMask &= ~(1u << (unsigned)s->monBg);
            ClearSlotAsset(s);
            s->assetMissing = true;
            return false;
        }
        s->composed = true;
        s->composedAsset = s->asset;
        s->composedFrame = animFrame;
        if (texWritten != NULL)
            *texWritten = true;
    }
    return true;
}

unsigned CtrGen5_Frame(const void *memory, bool battle, uint32_t skip[4])
{
    const CtrVideoMemory *mem = memory;
    unsigned found = 0u;
    unsigned prevBgMask = sBgMask;
    bool texWritten = false;
    bool bgAnimChanged = false;
    uint64_t nowMs;
    int matched[CTR_GEN5_SLOTS];
    int matchedObjWin[CTR_GEN5_SLOTS];

    memset(skip, 0, 4u * sizeof(uint32_t));
    if (battle)
        AtlasMode(false);
    sBgMask = 0u;
    DrainReadyQueue();
    if (sArena != NULL)
        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        {
            sArena->slots[i].oam = -1;
            sArena->slots[i].objWinOam = -1;
            sArena->slots[i].monBg = 0;
            sArena->slots[i].bgDraw = false;
        }

    if (!battle || mem == NULL || !CtrGen5_Enabled() || !sTexAllocated || sArena == NULL
        || !(mem->regs[0] & 0x1000u) || !(mem->regs[0] & 0x40u))
    {
        if (sBgMask != prevBgMask)
            ++sBgAnimVersion;
        return 0u;
    }

    nowMs = CtrPlatform_Milliseconds();

    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        Gen5Slot *s = &sArena->slots[i];

        matched[i] = -1;
        matchedObjWin[i] = -1;
        if (!s->set || !s->silhouetteOk)
            continue;

        for (unsigned o = 0u; o < 128u && (s->oam < 0 || s->objWinOam < 0); ++o)
        {
            unsigned attr0 = mem->oam[o * 4u];
            unsigned attr1 = mem->oam[o * 4u + 1u];
            unsigned attr2 = mem->oam[o * 4u + 2u];
            bool affine = (attr0 & 0x100u) != 0u;
            unsigned mode = (attr0 >> 10) & 3u;
            float ma = 1.0f, mb = 0.0f, mc = 0.0f, md = 1.0f;
            unsigned savedCut;

            /* 匹配 64x64、16 色非马赛克精灵：常规/半透明 (mode 0/1) 及 OBJ 窗口蒙版副本 (mode 2)。 */
            if ((!affine && (attr0 & 0x200u)) || (attr0 & 0x3000u) != 0u
                || mode >= 3u || (attr0 >> 14) != 0u)
                continue;
            if ((attr1 >> 14) != 3u || (attr2 & 1023u) != s->tileNum)
                continue;
            if (mode < 2u && s->oam >= 0)
                continue;
            if (mode == 2u && s->objWinOam >= 0)
                continue;
            if (affine)
            {
                unsigned m = ((attr1 >> 9) & 31u) * 16u;

                ma = (int16_t)mem->oam[m + 3u] / 256.0f;
                mb = (int16_t)mem->oam[m + 7u] / 256.0f;
                mc = (int16_t)mem->oam[m + 11u] / 256.0f;
                md = (int16_t)mem->oam[m + 15u] / 256.0f;
                if (fabsf(ma * md - mb * mc) < 0.00001f)
                    continue;
            }
            savedCut = s->cut;
            if (FindBufferFrame(s, mem->vram + 0x10000u + s->tileNum * 32u) < 0)
            {
                s->cut = savedCut;
                continue;
            }

            if (mode < 2u)
            {
                s->oam = (int)o;
                s->flipX = !affine && (attr1 & 0x1000u) != 0u;
                s->flipY = !affine && (attr1 & 0x2000u) != 0u;
                s->ma = ma;
                s->mb = mb;
                s->mc = mc;
                s->md = md;
                matched[i] = (int)o;
            }
            else
            {
                bool twice = affine && (attr0 & 0x200u) != 0u;
                int box = twice ? 128 : 64;
                int ox = (int)(attr1 & 511u);
                int oy = (int)(attr0 & 255u);

                if (s->oam >= 0)
                    s->cut = savedCut;
                if (ox + box > 512) ox -= 512;
                if (oy + box > 256) oy -= 256;
                if (twice) { ox += 32; oy += 32; }
                s->objWinOam = (int)o;
                s->objWinX = ox;
                s->objWinY = oy;
                s->objWinFlipX = !affine && (attr1 & 0x1000u) != 0u;
                s->objWinFlipY = !affine && (attr1 & 0x2000u) != 0u;
                s->owMa = ma;
                s->owMb = mb;
                s->owMc = mc;
                s->owMd = md;
                matchedObjWin[i] = (int)o;
            }
        }
    }

    if (CtrGen5_DropAmbiguousOam(matched, CTR_GEN5_SLOTS) != 0u)
    {
        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
            if (matched[i] < 0)
                sArena->slots[i].oam = -1;
    }
    if (CtrGen5_DropAmbiguousOam(matchedObjWin, CTR_GEN5_SLOTS) != 0u)
    {
        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
            if (matchedObjWin[i] < 0)
                sArena->slots[i].objWinOam = -1;
    }

    /* 检测被 monbg (MoveBattlerSpriteToBG) 暂存到 BG1/BG2 的战位（仅战斗场景生效）：
     * - OAM 隐藏期间由 BG 路径继续绘制五代动态精灵；
     * - 进出 monbg 的 1 帧过渡期（OAM 与 BG 共存）屏蔽原版 BG 拷贝避免双影。 */
    for (unsigned bg = 1u; bg <= 2u; ++bg)
    {
        int bestSlot = -1;
        int bestX = 0, bestY = 0;
        unsigned bestCut = 0u;
        unsigned bestPalBank = 0u;
        int bestRank = -1;

        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        {
            Gen5Slot *s = &sArena->slots[i];
            int bx = 0, by = 0;
            unsigned bcut = 0u;
            unsigned bpal = 0u;
            int rank;

            if (!s->set || !s->silhouetteOk || s->monBg != 0)
                continue;
            if (!MatchMonBg(mem, s, bg, &bx, &by, &bcut, &bpal))
                continue;
            /* Ownership comes before availability. Use a co-located live
             * OBJ (the one-frame handoff) or an OBJ absent from OAM
             * (BG-only). Both are plausible: a tie keeps the GBA layer.
             * A ready duplicate on the other side of the field
             * must not erase the actual owner's missing/fallback BG. BG
             * number alone cannot identify a battler during special moves. */
            rank=2;
            if (s->oam>=0)
            {
                unsigned a0=mem->oam[s->oam*4u], a1=mem->oam[s->oam*4u+1];
                bool twice=(a0&0x300u)==0x300u;
                int box=twice?128:64, ox=a1&511u, oy=a0&255u;
                if (ox+box>512) ox-=512;
                if (oy+box>256) oy-=256;
                if (twice) { ox+=32; oy+=32; }
                rank=(ox==bx && oy==by)?2:1;
            }
            if (rank > bestRank)
            {
                bestRank = rank;
                bestSlot = (int)i;
                bestX = bx;
                bestY = by;
                bestCut = bcut;
                bestPalBank = bpal;
            }
            else if (rank == bestRank) bestSlot = -1; /* ambiguous ownership */
        }
        if (bestSlot >= 0)
        {
            Gen5Slot *s = &sArena->slots[bestSlot];

            /* A real missing owner (or a tie above) leaves the authentic
             * backdrop visible; a different ready sprite is not a substitute. */
            if (s->assetMissing || !CtrGen5_BoxValid(s->reference) ||
                (!s->asset && (bestCut || s->cut || s->objWinOam>=0))) continue;
            s->monBg = (int)bg;
            s->bgX = bestX;
            s->bgY = bestY;
            s->bgPalBank = bestPalBank;
            s->bgDraw = (s->oam < 0);
            if (s->bgDraw)
                s->cut = bestCut;
            sBgMask |= 1u << bg;
        }
    }

    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        Gen5Slot *s = &sArena->slots[i];
        bool frameWritten = false;
        uint16_t prevTintColor = s->slotTintColor;
        float prevTintBlend = s->slotTintBlend;

        if (s->assetMissing || !CtrGen5_BoxValid(s->reference) ||
            (s->oam < 0 && !s->bgDraw && s->objWinOam < 0)) continue;
        if (!s->asset)
        {
            bool claim=s->bgDraw; /* fully matched mon BG, no mask or tile cuts */
            if (s->oam>=0 && !s->cut && s->objWinOam<0 &&
                !(mem->oam[s->oam*4u] & 0x0C00u))
            {
                skip[s->oam>>5] |= 1u<<(s->oam&31);
                claim=true;
            }
            if (claim) ++found;
            continue;
        }

        /* 按异常状态速率（冰冻 0%、睡眠 50%、麻痹 60%、正常 100%）平滑推进动画时钟。 */
        AdvanceSlotClock(s, nowMs);

        /* 检测当前槽位对应的实时调色板混色（受击闪白、中毒/烧伤/冰冻/收服着色）。 */
        s->slotTintColor = 0u;
        s->slotTintBlend = 0.0f;
        if (s->hasUnfadedPal && mem->palette != NULL)
        {
            const uint16_t *fadedPal = NULL;

            if (s->oam >= 0)
            {
                unsigned palBank = (mem->oam[(unsigned)s->oam * 4u + 2u] >> 12) & 15u;
                fadedPal = mem->palette + (16u + palBank) * 16u;
            }
            else if (s->bgDraw && s->bgPalBank < 16u)
            {
                fadedPal = mem->palette + s->bgPalBank * 16u;
            }
            if (fadedPal != NULL)
                CtrGen5_DetectPaletteTint(s->unfadedPal, fadedPal, &s->slotTintColor, &s->slotTintBlend);
        }
        if (s->bgDraw && (s->slotTintColor != prevTintColor || fabsf(s->slotTintBlend - prevTintBlend) > 0.001f))
            bgAnimChanged = true;

        if (!ComposeSlotFrame(i, s, &frameWritten))
            continue;
        if (frameWritten)
        {
            texWritten = true;
            if (s->bgDraw)
                bgAnimChanged = true;
        }

        if (s->oam >= 0)
            skip[s->oam >> 5] |= 1u << (s->oam & 31);
        ++found;
        if (!sLoggedCount)
        {
            CtrLog_Write(CTR_LOG_VIDEO, "gen5 sprites: active slot %u species=%04u form=%u (%u frames)",
                         i, s->wantedKey.species, s->wantedKey.form, s->asset->hdr.frameCount);
            sLoggedCount = true;
        }
    }

    if (texWritten)
    {
        C3D_TexFlush(&sTex);
        sTexDirty = true;
    }
    if (sBgMask != prevBgMask || bgAnimChanged)
        ++sBgAnimVersion;
    return found;
}

unsigned CtrGen5_BgMask(void)
{
    return sBgMask;
}

bool CtrGen5_BgShouldDraw(unsigned bg)
{
    if (sArena == NULL || bg < 1u || bg > 2u || !(sBgMask & (1u << bg)))
        return false;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        if (sArena->slots[i].monBg == (int)bg && sArena->slots[i].bgDraw && sArena->slots[i].composed)
            return true;
    return false;
}

uint32_t CtrGen5_BgAnimVersion(void)
{
    return sBgAnimVersion;
}

bool CtrGen5_ConsumeTexDirty(void)
{
    bool dirty = sTexDirty;

    sTexDirty = false;
    return dirty;
}

void CtrGen5_SetPortraitSlot(unsigned slot, uint32_t identity, unsigned oam,
                             uint16_t attr0, uint16_t attr1, uint16_t attr2,
                             uint16_t national, uint8_t form, bool isBack, bool shiny)
{
    Gen5Slot *s;
    Gen5Key key = {national, form, isBack, shiny};
    if (slot >= CTR_GEN5_PORTRAIT_SLOTS || !CtrGen5_Enabled())
        return;
    if (sArena == NULL && !national)
        return;
    if (!EnsureArena())
        return;
    s = &sArena->portraits[slot];
    if (!national || !identity || national > CTR_GEN5_MAX_SPECIES || form > 99u)
    {
        if (s->set)
        {
            ++s->reqGen;
            s->set = s->requestSent = false;
            ClearSlotAsset(s);
        }
        return;
    }
    if (!s->set || !KeysEqual(key, s->wantedKey) || sArena->portraitIdentity[slot] != identity)
    {
        ++s->reqGen;
        ClearSlotAsset(s);
        s->wantedKey = key;
        s->set = true;
        s->requestSent = false;
        s->animSpeedPct = 100u;
    }
    sArena->portraitIdentity[slot] = identity;
    sArena->portraitOam[slot] = oam;
    sArena->portraitAttrs[slot][0] = attr0;
    sArena->portraitAttrs[slot][1] = attr1;
    sArena->portraitAttrs[slot][2] = attr2;
    if (!s->requestSent && !s->assetMissing && s->asset == NULL)
        QueueLoad(GEN5_PORTRAIT_FIRST + slot, s);
}

/* Pack opaque crops rather than padded 128px canvases. Small source sprites
 * fit natively in a 64px cell. Big ones get 128px cells while capacity
 * permits; even eight registered portraits fit the original 128 KiB atlas.
 * Repacking invalidates changed cells even when the animation frame is held. */
static void LayoutPortraitAtlas(void)
{
    unsigned total=0, large=0, li=0, si=0;
    bool useLarge[CTR_GEN5_PORTRAIT_SLOTS]={false};
    for (unsigned i=0;i<CTR_GEN5_PORTRAIT_SLOTS;++i)
        if (sArena->portraits[i].set) ++total;
    unsigned capacity=(16u-total)/3u;
    for (unsigned i=0;i<CTR_GEN5_PORTRAIT_SLOTS && large<capacity;++i)
    {
        Gen5Slot *s=&sArena->portraits[i];
        if (s->set && s->asset)
        {
            CtrGen5Box b=s->asset->bounds;
            if (b.x1-b.x0>64 || b.y1-b.y0>64) { useLarge[i]=true; ++large; }
        }
    }
    for (unsigned i=0;i<CTR_GEN5_PORTRAIT_SLOTS;++i)
    {
        Gen5Slot *s=&sArena->portraits[i];
        if (!s->set) continue;
        unsigned q=useLarge[i]?li++:large+si/4u;
        unsigned x=q%2u*128u, y=q/2u*128u, side=useLarge[i]?128u:64u;
        if (!useLarge[i]) { x+=(si%2u)*64u; y+=((si/2u)%2u)*64u; ++si; }
        if (s->atlasX!=x || s->atlasY!=y || s->atlasSide!=side)
            s->composed=false;
        s->atlasX=x; s->atlasY=y; s->atlasSide=side;
    }
}

unsigned CtrGen5_PortraitFrame(const void *memory, bool active, uint32_t skip[4])
{
    const CtrVideoMemory *mem = memory;
    unsigned found = 0;
    bool written = false;
    if (!active || !sArena || !mem || !sTexAllocated || !CtrGen5_Enabled()
        || !(mem->regs[0] & 0x1000u) || !(mem->regs[0] & 0x40u))
        return 0;
    DrainReadyQueue();
    LayoutPortraitAtlas();
    for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
    {
        Gen5Slot *s = &sArena->portraits[i];
        unsigned o = sArena->portraitOam[i], frame;
        const uint16_t *attr = sArena->portraitAttrs[i];
        const CtrGen5FrameInfo *f;
        unsigned tileX=s->atlasX, tileY=s->atlasY;
        s->oam = -1;
        if (!s->set || s->assetMissing || o >= 128u || (skip[o / 32u] & (1u << (o % 32u)))
            || mem->oam[o * 4u] != attr[0] || mem->oam[o * 4u + 1u] != attr[1]
            || mem->oam[o * 4u + 2u] != attr[2])
            continue;
        /* Special masks, mosaic transitions, 8bpp and non-64x64 sprites
         * keep their authentic picture and effects. */
        if ((attr[0] & 0xF800u) != 0u || (attr[1] >> 14) != 3u
            || !CtrGen5_TileBaseValid(attr[2] & 1023u)
            || (!(attr[0] & 0x100u) && (attr[0] & 0x200u)))
            continue;
        s->ma = s->md = 1.0f;
        s->mb = s->mc = 0.0f;
        if (attr[0] & 0x100u)
        {
            unsigned m = ((attr[1] >> 9) & 31u) * 16u;
            s->ma = (int16_t)mem->oam[m+3u] / 256.0f;
            s->mb = (int16_t)mem->oam[m+7u] / 256.0f;
            s->mc = (int16_t)mem->oam[m+11u] / 256.0f;
            s->md = (int16_t)mem->oam[m+15u] / 256.0f;
            if (fabsf(s->ma*s->md - s->mb*s->mc) < 0.00001f)
                continue;
        }
        /* Read this object's actual reference frame only after the bridge and
         * latched OAM agree. Keep it stable across the original animation. */
        if (!CtrGen5_BoxValid(s->reference))
            s->reference=CtrGen5_TileBounds(mem->vram+0x10000u+(attr[2]&1023u)*32u);
        if (!CtrGen5_BoxValid(s->reference)) continue;
        AtlasMode(true);
        if (!s->asset)
        {
            /* Pending, exact key/identity/OAM only. Leave the layer transparent,
             * never expose a GBA frame or the previous species under its name. */
            skip[o/32u] |= 1u << (o%32u);
            ++found;
            continue;
        }
        AdvanceSlotClock(s, CtrPlatform_Milliseconds());
        frame = CtrGen5_FrameAtTime(s->asset->frames, s->asset->hdr.frameCount,
                                    s->animAccumMs, s->asset->hdr.totalDurationMs);
        f = &s->asset->frames[frame];
        if (!s->composed || s->composedAsset != s->asset || s->composedFrame != frame)
        {
            uint16_t *texels = sTex.data;
            bool invalid = false;
            if (!CtrGen5_DecompressFrame(s->asset->fileData + f->offset, f->packedSize, f->codec,
                                         sArena->scratchIndices, CTR_GEN5_PIXELS))
                invalid = true;
            for (unsigned j = 0; !invalid && j < CTR_GEN5_PIXELS; ++j)
                if (sArena->scratchIndices[j] >= s->asset->hdr.paletteColors)
                    invalid = true;
            if (invalid)
            {
                ClearSlotAsset(s);
                s->assetMissing = true;
                continue;
            }
            CtrGen5Box src=s->asset->bounds;
            int sw=src.x1-src.x0, sh=src.y1-src.y0;
            s->texW=sw; s->texH=sh;
            if ((unsigned)sw>s->atlasSide || (unsigned)sh>s->atlasSide)
            {
                CtrGen5Box fit=CtrGen5_FitPortrait(src,(CtrGen5Box){0,0,(int)s->atlasSide,(int)s->atlasSide});
                s->texW=fit.x1-fit.x0; s->texH=fit.y1-fit.y0;
            }
            unsigned xmap[CTR_GEN5_DIM];
            for (unsigned x=0;x<s->texW;++x)
                xmap[x]=src.x0+CtrGen5_SampleAxis(x,s->texW,sw);
            for (unsigned y=0;y<s->texH;++y)
            {
                int sy=src.y0+CtrGen5_SampleAxis(y,s->texH,sh);
                for (unsigned x=0;x<s->texW;++x)
                {
                    unsigned sx=xmap[x];
                    texels[CtrVideo_Texel(tileX+x,tileY+y,CTR_GEN5_ATLAS_DIM)]=
                        s->asset->palette[sArena->scratchIndices[sy*CTR_GEN5_DIM+sx]];
                }
            }
            s->composed = true;
            s->composedAsset = s->asset;
            s->composedFrame = frame;
            written = true;
        }
        s->oam = (int)o;
        skip[o/32u] |= 1u << (o%32u);
        ++found;
    }
    if (written)
    {
        C3D_TexFlush(&sTex);
        sTexDirty = true;
    }
    return found;
}

static void DrawTexTransformed(Tex3DS_SubTexture sub, float drawX, float drawY, float scale,
                               bool effFlipX, bool effFlipY, bool useAffine,
                               float ma, float mb, float mc, float md,
                               float cx, float cy, const C2D_ImageTint *useTint)
{
    bool plain = !useAffine || (ma == 1.0f && mb == 0.0f && mc == 0.0f && md == 1.0f);

    if (plain)
    {
        float dx = roundf(drawX * 2.0f) * 0.5f;
        float dy = roundf(drawY * 2.0f) * 0.5f;

        C2D_DrawImageAt((C2D_Image){&sTex, &sub}, dx, dy, 0.0f, useTint,
                        effFlipX ? -scale : scale, effFlipY ? -scale : scale);
        return;
    }

    {
        float det = ma * md - mb * mc;
        float m00 = md / det;
        float m01 = -mb / det;
        float m10 = -mc / det;
        float m11 = ma / det;
        float ox0 = drawX - cx;
        float oy0 = drawY - cy;
        C3D_Mtx saved, m, view;

        C2D_ViewSave(&saved);
        Mtx_Identity(&m);
        m.r[0] = FVec4_New(m00 * scale, m01 * scale, 0.0f, cx + m00 * ox0 + m01 * oy0);
        m.r[1] = FVec4_New(m10 * scale, m11 * scale, 0.0f, cy + m10 * ox0 + m11 * oy0);
        Mtx_Multiply(&view, &saved, &m);
        C2D_ViewRestore(&view);
        C2D_DrawImageAt((C2D_Image){&sTex, &sub}, 0.0f, 0.0f, 0.0f, useTint, 1.0f, 1.0f);
        C2D_Flush();
        C2D_ViewRestore(&saved);
    }
}

/* Full-resolution battle tiles share the same source silhouette and actual
 * target silhouette as the menus. All battle effects keep their existing
 * geometry transforms, origin, palette/timing and validated sprite owner. */
static float BattlePlacement(const Gen5Slot *s, bool flipX, bool flipY, float *left, float *top)
{
    CtrGen5Box ref=s->reference, src=s->asset->bounds;
    float sw=src.x1-src.x0, sh=src.y1-src.y0;
    float scale=fminf((ref.x1-ref.x0)/sw,(ref.y1-ref.y0)/sh);
    *left=((ref.x0+ref.x1)-sw*scale)*0.5f;
    *top=ref.y1-sh*scale;
    if (flipX) *left=64.0f-*left-sw*scale;
    if (flipY) *top=64.0f-ref.y1;
    return scale;
}

static void DrawSlotInternal(unsigned slotIdx, const Gen5Slot *s, float x, float y,
                             bool flipX, bool flipY, bool useAffine, bool maskOnly,
                             float ma, float mb, float mc, float md,
                             const void *tintPtr, float paletteFade, uint16_t paletteFadeColor)
{
    Tex3DS_SubTexture sub;
    C2D_ImageTint tint;
    const C2D_ImageTint *useTint = NULL;
    float scale, drawX, drawY;
    if (!s || !s->asset || !CtrGen5_BoxValid(s->reference)) return;
    CtrGen5Box src=s->asset->bounds;
    scale=BattlePlacement(s,flipX,flipY,&drawX,&drawY);
    if (scale<=0.0f) return;
    unsigned cutRows=(s->cut/256u)*8u;
    int h=src.y1-src.y0;
    if (cutRows)
    {
        int visible=(int)ceilf((64.0f-cutRows-drawY)/scale);
        if (visible<=0) return;
        if (visible<h) h=visible;
    }
    unsigned tx=(slotIdx%2u)*128u, ty=(slotIdx/2u)*128u;
    int first=flipY?src.y1-h:src.y0;
    int last=first+h;
    sub=(Tex3DS_SubTexture){(u16)(src.x1-src.x0),(u16)h,
        (tx+src.x0)/256.0f,1.0f-(ty+first)/256.0f,
        (tx+src.x1)/256.0f,1.0f-(ty+last)/256.0f};
    drawX+=x; drawY+=y;
    if (tintPtr != NULL)
    {
        tint = *(const C2D_ImageTint *)tintPtr;
        useTint = &tint;
    }
    if (!maskOnly)
    {
        if (paletteFade > 0.0f && (useTint == NULL || tint.corners[0].blend == 0.0f))
        {
            uint32_t fadeTo = CtrVideo_RGBA8(paletteFadeColor, true);

            C2D_PlainImageTint(&tint, C2D_Color32(fadeTo >> 24, fadeTo >> 16, (fadeTo >> 8) & 0xFFu, 255),
                               paletteFade);
            useTint = &tint;
        }
        if (s->slotTintBlend > 0.0f)
        {
            uint32_t slotRgba = CtrVideo_RGBA8(s->slotTintColor, true);
            float sr = (float)((slotRgba >> 24) & 0xFFu);
            float sg = (float)((slotRgba >> 16) & 0xFFu);
            float sb = (float)((slotRgba >> 8) & 0xFFu);
            float sBlend = s->slotTintBlend;
            float gBlend = (useTint != NULL) ? tint.corners[0].blend : 0.0f;

            if (gBlend <= 0.001f)
            {
                C2D_PlainImageTint(&tint, C2D_Color32((uint8_t)sr, (uint8_t)sg, (uint8_t)sb, 255), sBlend);
                useTint = &tint;
            }
            else
            {
                uint32_t gCol = tint.corners[0].color;
                float gr = (float)(gCol & 0xFFu);
                float gg = (float)((gCol >> 8) & 0xFFu);
                float gb = (float)((gCol >> 16) & 0xFFu);
                float outBlend = 1.0f - (1.0f - sBlend) * (1.0f - gBlend);
                float ws = sBlend * (1.0f - gBlend);
                float or_ = (sr * ws + gr * gBlend) / outBlend;
                float og_ = (sg * ws + gg * gBlend) / outBlend;
                float ob_ = (sb * ws + gb * gBlend) / outBlend;

                C2D_PlainImageTint(&tint,
                                   C2D_Color32((uint8_t)(or_ + 0.5f), (uint8_t)(og_ + 0.5f), (uint8_t)(ob_ + 0.5f), 255),
                                   outBlend);
                useTint = &tint;
            }
        }
    }

    DrawTexTransformed(sub, drawX, drawY, scale, flipX, flipY, useAffine,
                       ma, mb, mc, md, x + 32.0f, y + 32.0f, useTint);
}

void CtrGen5_Draw(unsigned oam, float x, float y, bool flipX, bool flipY,
                  const void *tintPtr, float paletteFade, uint16_t paletteFadeColor)
{
    if (sPortraitAtlas && sArena != NULL)
    {
        for (unsigned i = 0; i < CTR_GEN5_PORTRAIT_SLOTS; ++i)
        {
            const Gen5Slot *s = &sArena->portraits[i];
            if (s->oam == (int)oam && s->composed)
            {
                CtrGen5Box dst=CtrGen5_FitPortrait(s->asset->bounds,s->reference);
                float tx=s->atlasX, ty=s->atlasY;
                Tex3DS_SubTexture sub = {(u16)s->texW,(u16)s->texH,tx/256.0f,1.0f-ty/256.0f,
                    (tx+s->texW)/256.0f,1.0f-(ty+s->texH)/256.0f};
                float scale=fminf((float)(s->reference.x1-s->reference.x0)/s->texW,
                                  (float)(s->reference.y1-s->reference.y0)/s->texH);
                float left=(s->reference.x0+s->reference.x1-scale*s->texW)*0.5f;
                float top=dst.y1-scale*s->texH;
                /* Flip around the center of the same 64px object as the GBA,
                 * including its asymmetric margins. Reversed V would signal
                 * a rotated Tex3DS tile: use the normal C2D mirror instead. */
                if (flipX) left=64.0f-left-scale*s->texW;
                if (flipY) top=64.0f-dst.y1;
                C2D_ImageTint fade;
                const C2D_ImageTint *tint = tintPtr;
                if (paletteFade > 0.0f && (!tint || tint->corners[0].blend == 0.0f))
                {
                    uint32_t rgba = CtrVideo_RGBA8(paletteFadeColor, true);
                    C2D_PlainImageTint(&fade, C2D_Color32(rgba>>24,rgba>>16,rgba>>8,255),paletteFade);
                    tint = &fade;
                }
                DrawTexTransformed(sub, x+left, y+top, scale, flipX, flipY, true,
                                   s->ma,s->mb,s->mc,s->md,x+32.0f,y+32.0f,tint);
                return;
            }
        }
        return;
    }
    if (!sTexAllocated || sArena == NULL || oam >= 128u)
        return;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        if (sArena->slots[i].oam == (int)oam && sArena->slots[i].composed)
        {
            const Gen5Slot *s = &sArena->slots[i];

            DrawSlotInternal(i, s, x, y, s->flipX || flipX, s->flipY || flipY, true, false,
                             s->ma, s->mb, s->mc, s->md, tintPtr, paletteFade, paletteFadeColor);
            return;
        }
}

bool CtrGen5_IsObjWinOam(unsigned oam)
{
    if (!sTexAllocated || sArena == NULL || oam >= 128u)
        return false;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        if (sArena->slots[i].objWinOam == (int)oam && sArena->slots[i].composed)
            return true;
    return false;
}

void CtrGen5_ExpandObjWinBounds(int *x0, int *y0, int *x1, int *y1)
{
    if (!sTexAllocated || sArena == NULL || x0 == NULL || y0 == NULL || x1 == NULL || y1 == NULL)
        return;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        const Gen5Slot *s = &sArena->slots[i];
        if (s->objWinOam<0 || !s->composed || !s->asset || !CtrGen5_BoxValid(s->reference)) continue;
        float lx,ly,scale=BattlePlacement(s,s->objWinFlipX,s->objWinFlipY,&lx,&ly);
        CtrGen5Box src=s->asset->bounds;
        float det=s->owMa*s->owMd-s->owMb*s->owMc;
        if (fabsf(det)<0.00001f) continue;
        float minx=100000,maxx=-100000,miny=100000,maxy=-100000;
        for (unsigned c=0;c<4;++c)
        {
            float dx=lx-32.0f+((c&1)?(src.x1-src.x0)*scale:0.0f);
            float dy=ly-32.0f+((c&2)?(src.y1-src.y0)*scale:0.0f);
            float px=s->objWinX+32.0f+(s->owMd*dx-s->owMb*dy)/det;
            float py=s->objWinY+32.0f+(-s->owMc*dx+s->owMa*dy)/det;
            minx=fminf(minx,px); maxx=fmaxf(maxx,px);
            miny=fminf(miny,py); maxy=fmaxf(maxy,py);
        }
        int bx0=(int)floorf(minx), bx1=(int)ceilf(maxx);
        int by0=(int)floorf(miny), by1=(int)ceilf(maxy);
        if (bx0 < *x0) *x0 = bx0;
        if (by0 < *y0) *y0 = by0;
        if (bx1 > *x1) *x1 = bx1;
        if (by1 > *y1) *y1 = by1;
    }
}

void CtrGen5_DrawObjWin(unsigned oam, float x, float y, bool flipX, bool flipY,
                        const void *tintPtr)
{
    if (!sTexAllocated || sArena == NULL || oam >= 128u)
        return;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        if (sArena->slots[i].objWinOam == (int)oam && sArena->slots[i].composed)
        {
            const Gen5Slot *s = &sArena->slots[i];

            DrawSlotInternal(i, s, x, y, s->objWinFlipX || flipX, s->objWinFlipY || flipY, true, true,
                             s->owMa, s->owMb, s->owMc, s->owMd, tintPtr, 0.0f, 0u);
            return;
        }
}

void CtrGen5_DrawBg(unsigned bg, float viewX, float viewY,
                    const void *tintPtr, float paletteFade, uint16_t paletteFadeColor)
{
    if (!sTexAllocated || sArena == NULL || bg < 1u || bg > 2u || !(sBgMask & (1u << bg)))
        return;
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        if (sArena->slots[i].monBg == (int)bg && sArena->slots[i].bgDraw && sArena->slots[i].composed)
        {
            const Gen5Slot *s = &sArena->slots[i];

            DrawSlotInternal(i, s, viewX + (float)s->bgX, viewY + (float)s->bgY,
                             false, false, false, false, 1.0f, 0.0f, 0.0f, 1.0f,
                             tintPtr, paletteFade, paletteFadeColor);
            return;
        }
}

bool CtrGen5_PreviewFrame(uint16_t national, uint8_t formId, bool isShiny,
                          CtrGen5Preview *out)
{
    Gen5Slot *s;
    Gen5Key key = {national, formId, false, isShiny};
    unsigned frame;
    if (out == NULL)
        return false;
    memset(out, 0, sizeof(*out));
    if (!CtrGen5_Enabled() || national > CTR_GEN5_MAX_SPECIES || formId > 99u)
        return false;
    if (national == 0u && sArena == NULL)
        return false;
    if (!EnsureArena())
        return false;
    DrainReadyQueue();
    s = &sArena->preview;
    if (!KeysEqual(s->wantedKey, key))
    {
        ++s->reqGen;
        ClearSlotAsset(s);
        s->wantedKey = key;
        s->requestSent = false;
        s->animSpeedPct = 100u;
        s->animAccumMs = s->animSubMs = 0u;
        s->animLastMs = CtrPlatform_Milliseconds();
    }
    if (national == 0u)
        return false;
    if (!s->requestSent && !s->assetMissing && s->asset == NULL)
        QueueLoad(GEN5_PREVIEW_SLOT, s);
    if (s->asset == NULL)
    {
        out->pending = !s->assetMissing;
        return false;
    }
    AdvanceSlotClock(s, CtrPlatform_Milliseconds());
    frame = CtrGen5_FrameAtTime(s->asset->frames, s->asset->hdr.frameCount,
                                s->animAccumMs, s->asset->hdr.totalDurationMs);
    if (!s->composed || s->composedAsset != s->asset || s->composedFrame != frame)
    {
        const CtrGen5FrameInfo *f = &s->asset->frames[frame];
        if (!CtrGen5_DecompressFrame(s->asset->fileData + f->offset, f->packedSize,
                                   f->codec, sArena->previewIndices, CTR_GEN5_PIXELS))
            goto invalid;
        for (unsigned i = 0; i < CTR_GEN5_PIXELS; ++i)
            if (sArena->previewIndices[i] >= s->asset->hdr.paletteColors)
                goto invalid;
        s->composed = true;
        s->composedAsset = s->asset;
        s->composedFrame = frame;
        if (++sPreviewVersion == 0u)
            ++sPreviewVersion;
    }
    out->bounds = s->asset->bounds;
    out->indices = sArena->previewIndices;
    out->palette = s->asset->palette;
    out->baselineY = s->asset->hdr.baselineY;
    out->version = sPreviewVersion;
    return true;
invalid:
    ClearSlotAsset(s);
    s->assetMissing = true;
    return false;
}

bool CtrGen5_DexPending(void) { return sDexPending; }

bool CtrGen5_PrepareDex(uint16_t national, uint8_t formId, bool isShiny)
{
    Gen5Key key;
    int slotIdx = -1;
    Gen5Slot *s;
    bool texWritten = false;

    sDexSlot = -1;
    sDexPending = false;
    AtlasMode(false);
    if (!CtrGen5_Enabled() || !sTexAllocated || national == 0u || !EnsureArena())
        return false;

    DrainReadyQueue();
    key = (Gen5Key){national, formId, false, isShiny};

    /* 优先命中已缓存或刚刚捕获留存的战位资产，避免图鉴切换或捕获弹窗时重复加载。 */
    for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
    {
        if (KeysEqual(sArena->slots[i].wantedKey, key)
            && (sArena->slots[i].asset != NULL || sArena->slots[i].requestSent || sArena->slots[i].assetMissing))
        {
            slotIdx = (int)i;
            break;
        }
    }
    if (slotIdx < 0)
    {
        for (unsigned i = 0u; i < CTR_GEN5_SLOTS; ++i)
        {
            if (!sArena->slots[i].set)
            {
                slotIdx = (int)i;
                break;
            }
        }
    }
    if (slotIdx < 0)
        return false;

    s = &sArena->slots[(unsigned)slotIdx];
    if (s->set)
    {
        if (s->asset != NULL && s->composed)
        {
            sDexSlot = slotIdx;
            return true;
        }
        sDexPending = !s->assetMissing;
        return false;
    }

    if (!KeysEqual(s->wantedKey, key))
    {
        s->wantedKey = key;
        s->requestSent = false;
        s->assetMissing = false;
        s->animSpeedPct = 100u;
        s->animAccumMs = 0u;
        s->animSubMs = 0u;
        s->animLastMs = CtrPlatform_Milliseconds();
        s->cut = 0u;
        s->slotTintBlend = 0.0f;
        ++s->reqGen;
        ClearSlotAsset(s);
    }
    if (!s->requestSent && !s->assetMissing && s->asset == NULL)
        QueueLoad((unsigned)slotIdx, s);
    if (s->asset == NULL)
    {
        sDexPending = !s->assetMissing;
        return false;
    }

    AdvanceSlotClock(s, CtrPlatform_Milliseconds());
    if (!ComposeSlotFrame((unsigned)slotIdx, s, &texWritten))
        return false;
    if (texWritten)
    {
        C3D_TexFlush(&sTex);
        sTexDirty = true;
    }
    sDexSlot = slotIdx;
    return true;
}

void CtrGen5_DrawDex(float x, float y, float cellScale, CtrGen5Box ref,
                     int dx, int dy, float a, float b, float c, float d, bool hidden)
{
    if (hidden || !sTexAllocated || !sArena || sDexSlot<0 || sDexSlot>=(int)CTR_GEN5_SLOTS)
        return;
    const Gen5Slot *s = &sArena->slots[(unsigned)sDexSlot];
    if (!s->asset || !s->composed) return;
    CtrGen5Box src=s->asset->bounds;
    CtrGen5Box dst=CtrGen5_FitPortrait(src,ref);
    if (!CtrGen5_BoxValid(dst)) return;
    float scale=cellScale*fminf((float)(ref.x1-ref.x0)/(src.x1-src.x0),(float)(ref.y1-ref.y0)/(src.y1-src.y0));
    x+=dx*cellScale; y+=dy*cellScale;
    unsigned tx=((unsigned)sDexSlot%2u)*128u, ty=((unsigned)sDexSlot/2u)*128u;
    Tex3DS_SubTexture sub = {(u16)(src.x1-src.x0),(u16)(src.y1-src.y0),
        (tx+src.x0)/256.0f,1.0f-(ty+src.y0)/256.0f,
        (tx+src.x1)/256.0f,1.0f-(ty+src.y1)/256.0f};
    DrawTexTransformed(sub,x+((ref.x0+ref.x1)*cellScale-sub.width*scale)*0.5f,
                       y+ref.y1*cellScale-sub.height*scale,scale,
                       false,false,fabsf(a*d-b*c)>=0.00001f,a,b,c,d,
                       x+32.0f*cellScale,y+32.0f*cellScale,NULL);
}
