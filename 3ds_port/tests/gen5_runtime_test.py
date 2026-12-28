#!/usr/bin/env python3
"""五代动态战斗精灵运行时逻辑、SD 回退、异步流式加载与设置入口宿主测试。

直接提取 3ds_gen5_sprite_battle.c 的生产逻辑并用轻量宿主桩编译，验证：
1. 底部菜单 (3ds_extras.c / 3ds_bottom_options.inc / 3ds_bottom_options_help.inc) 注册正确且遵守字库与 6 行上限约束；
2. CtrGen5_Reserve 在线性堆预分配 256x256 (128 KiB) 纹理，零 VRAM 分配；
3. 目录缺失与单文件缺失时静默回退 GBA 精灵；
4. 替身玩偶 / 训练家等轮廓不一致时不错误替换；
5. 濒死裁剪、时间轴切帧、纹理缓存脏标记、设置关闭清理及退场释放全部正确。
"""

from pathlib import Path
import os
import re
import struct
import subprocess
import tempfile

PORT = Path(__file__).resolve().parents[1]


def build_synthetic_g5s(species_id: int, form_id: int = 0, is_back: bool = False, is_shiny: bool = False) -> bytes:
    """构造带 2 帧不同颜色像素的合法 RAW .g5s 测试文件。"""
    flags = (1 if is_back else 0) | (2 if is_shiny else 0)
    palette = [0x0000, 0xF801, 0x07C1] + [0] * 253
    palette = palette[:3]
    meta_bytes = 24 + len(palette) * 2 + 2 * 12
    off0 = meta_bytes
    off1 = off0 + 128 * 128
    frame0 = bytearray(128 * 128)
    frame1 = bytearray(128 * 128)
    frame0[0] = 1
    frame0[128 * 60 + 64] = 1
    frame1[0] = 2
    frame1[128 * 60 + 64] = 2

    hdr = struct.pack(
        "<4sHHHHBBHHBBI",
        b"G5S1",
        1,
        128,
        128,
        2,
        8,
        flags,
        len(palette),
        species_id,
        form_id,
        120,
        100,
    )
    pal_bytes = struct.pack(f"<{len(palette)}H", *palette)
    tbl = struct.pack("<IIHBB", off0, len(frame0), 50, 0, 0) + struct.pack("<IIHBB", off1, len(frame1), 50, 0, 0)
    return hdr + pal_bytes + tbl + bytes(frame0) + bytes(frame1)


def check_ui_and_video_hooks() -> None:
    extras = (PORT / "src/3ds_extras.c").read_text(encoding="utf-8")
    options = (PORT / "src/3ds_bottom_options.inc").read_text(encoding="utf-8")
    helps = (PORT / "src/3ds_bottom_options_help.inc").read_text(encoding="utf-8")
    video_c = (PORT / "src/3ds_video.c").read_text(encoding="utf-8")
    obj_inc = (PORT / "src/video/obj.inc").read_text(encoding="utf-8")
    compose_inc = (PORT / "src/video/compose.inc").read_text(encoding="utf-8")
    present_inc = (PORT / "src/video/present.inc").read_text(encoding="utf-8")
    stereo_inc = (PORT / "src/video/stereo.inc").read_text(encoding="utf-8")
    game_full = (PORT / "src/3ds_game_full.c").read_text(encoding="utf-8")

    assert re.search(r'\{CTR_EXTRAS_ENHANCEMENTS,\s*CTR_TEXT\([^)]+\),\s*CTR_GEN5_SETTINGS_KEY,\s*2,\s*1,\s*gCtrExtrasOffOn,\s*Gen5EnabledChanged', extras)

    m = re.search(r"static const OptRowDef sRowsEffects\[\]\s*=\s*\{(.*?)\};", options, re.S)
    assert m, "sRowsEffects not found"
    row_count = len(re.findall(r"(?:GAME|EXTRA|CONFIRM)_ROW\(", m.group(1)))
    assert row_count <= 6, f"sRowsEffects exceeds 6 rows: {row_count}"
    assert 'EXTRA_ROW("battle_gen5")' in m.group(1)

    hm = re.search(r'\{"battle_gen5",\s*0,\s*CTR_TEXT\((.*?)\)\}', helps, re.S)
    assert hm, "battle_gen5 help missing"
    for str_lit in re.findall(r'"([^"]*)"', hm.group(1)):
        for ch in '();"+=\n\r':
            assert ch not in str_lit, f"forbidden font char {ch!r} in battle_gen5 help"

    assert "CtrGen5_Reserve();" in video_c
    assert "CtrGen5_Shutdown();" in video_c
    assert "CtrGen5_Frame(&sMemory, sBattle && !sTransition, sGen5MonSkip)" in present_inc
    assert "sGen5BgMask = CtrGen5_BgMask();" in present_inc
    assert "CtrGen5_DrawEligible(" in obj_inc and "TexCacheClear();" in obj_inc
    assert "CtrGen5_DrawObjWin(" in obj_inc
    assert "CtrGen5_DrawBg(" in compose_inc
    assert "CtrGen5_ExpandObjWinBounds(" in compose_inc
    assert "sGen5MonCount" in stereo_inc
    # 确保 StereoWholeEyes 之前先清 sObjWinSlotted，否则增益/减益 OBJ 窗口特效会被跳过。
    sw_idx = stereo_inc.find("StereoWholeEyes(slider, world, clear);")
    clr_idx = stereo_inc.rfind("sObjWinSlotted = false;", 0, sw_idx)
    assert sw_idx > 0 and clr_idx > 0 and sw_idx - clr_idx < 120
    assert "CtrGen5Game_Frame();" in game_full


def check_c_runtime() -> None:
    battle_src = (PORT / "src/3ds_gen5_sprite_battle.c").read_text(encoding="utf-8")
    # 剔除 3DS SDK 头文件与静态资源目录宏，保留完整生产状态机与渲染调用。
    for inc in (
        "#include <3ds.h>",
        "#include <citro2d.h>",
        "#include <errno.h>",
        "#include <sys/stat.h>",
        '#include "3ds_gen5_sprite.h"',
        '#include "3ds_log.h"',
        '#include "3ds_platform.h"',
        '#include "3ds_video.h"',
    ):
        battle_src = battle_src.replace(inc, "")
    battle_src = battle_src.replace('#define GEN5_DIR_STAT_PATH "sdmc:/3ds/emerald3ds/gen5_sprites"', "")

    harness = r'''
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "3ds_gen5_sprite.h"
#include "3ds_log.h"
#include "3ds_video.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef int32_t CtrLock;
typedef int32_t CtrCond;
typedef struct CtrThreadTag *CtrThread;

#define GPU_RGBA5551 0
#define GPU_NEAREST 0
#define GPU_CLAMP_TO_EDGE 0
#define S_ISDIR(m) (((m) & 0x4000u) != 0u)
#define S_ISREG(m) (((m) & 0x8000u) != 0u)

typedef struct {
    void *data;
    int width, height;
} C3D_Tex;

typedef struct {
    u16 width, height;
    float left, top, right, bottom;
} Tex3DS_SubTexture;

typedef struct {
    C3D_Tex *tex;
    const Tex3DS_SubTexture *subtex;
} C2D_Image;

typedef struct {
    struct { uint32_t color; float blend; } corners[4];
} C2D_ImageTint;

typedef struct {
    float x, y, z, w;
} FVec4;

typedef struct {
    FVec4 r[4];
} C3D_Mtx;

struct test_stat {
    unsigned st_mode;
    long long st_size;
};
#define stat test_stat

static const char *sTestRoot = "";
static bool sTestDirPresent = true;
static int sSettingGen5 = 1;
static uint64_t sNowMs = 1000;
static uint16_t sTexBuf[CTR_GEN5_ATLAS_DIM * CTR_GEN5_ATLAS_DIM];
static unsigned sTexInitCalls, sTexFlushCalls, sTexDeleteCalls, sDrawCalls;
static float sLastDrawX, sLastDrawY, sLastDrawW, sLastDrawH, sLastScaleX, sLastScaleY;
static float sLastTintBlend;
static uint32_t sLastTintColor;
static unsigned sLastTexH;
static bool sLastAffine;

static char GEN5_DIR_STAT_PATH[512];
static bool TestFormatPath(char *out, size_t outSize, uint16_t speciesId, uint8_t formId,
                           bool isBack, bool isShiny)
{
    char name[48];
    unsigned bucket;
    if (!CtrGen5_FormatFilename(name, sizeof(name), speciesId, formId, isBack, isShiny))
        return false;
    bucket = ((unsigned)speciesId / 100u) * 100u;
    return snprintf(out, outSize, "%s/%04u/%s", sTestRoot, bucket, name) < (int)outSize;
}
#define CtrGen5_FormatPath TestFormatPath

static int test_stat(const char *path, struct test_stat *st)
{
    if (strcmp(path, GEN5_DIR_STAT_PATH) == 0)
    {
        if (!sTestDirPresent)
            return -1;
        st->st_mode = 0x4000u;
        st->st_size = 0;
        return 0;
    }
    FILE *fp = fopen(path, "rb");
    if (fp == NULL)
        return -1;
    fseek(fp, 0, SEEK_END);
    st->st_size = ftell(fp);
    fclose(fp);
    st->st_mode = 0x8000u;
    return 0;
}

static unsigned long linearSpaceFree(void) { return 8u * 1024u * 1024u; }
static bool C3D_TexInit(C3D_Tex *t, int w, int h, int fmt)
{ (void)fmt; ++sTexInitCalls; t->width = w; t->height = h; t->data = sTexBuf; return true; }
static void C3D_TexSetFilter(C3D_Tex *t, int a, int b) { (void)t; (void)a; (void)b; }
static void C3D_TexSetWrap(C3D_Tex *t, int a, int b) { (void)t; (void)a; (void)b; }
static void C3D_TexFlush(C3D_Tex *t) { (void)t; ++sTexFlushCalls; }
static void C3D_TexDelete(C3D_Tex *t) { ++sTexDeleteCalls; t->data = NULL; }
static void C2D_Flush(void) {}
static uint32_t C2D_Color32(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{ return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | r; }
static void C2D_PlainImageTint(C2D_ImageTint *t, uint32_t color, float blend)
{ for (int i = 0; i < 4; ++i) { t->corners[i].color = color; t->corners[i].blend = blend; } }
static void C2D_ViewSave(C3D_Mtx *m) { memset(m, 0, sizeof(*m)); }
static void C2D_ViewRestore(const C3D_Mtx *m) { (void)m; }
static void Mtx_Identity(C3D_Mtx *m) { memset(m, 0, sizeof(*m)); }
static void Mtx_Multiply(C3D_Mtx *out, const C3D_Mtx *a, const C3D_Mtx *b) { (void)a; (void)b; memset(out, 0, sizeof(*out)); }
static FVec4 FVec4_New(float x, float y, float z, float w) { return (FVec4){x, y, z, w}; }
static bool C2D_DrawImageAt(C2D_Image img, float x, float y, float d, const C2D_ImageTint *tint, float sx, float sy)
{
    (void)d; (void)tint;
    ++sDrawCalls;
    sLastDrawX = x;
    sLastDrawY = y;
    sLastTexH = img.subtex->height;
    sLastDrawW = img.subtex->width * fabsf(sx);
    sLastDrawH = img.subtex->height * fabsf(sy);
    sLastScaleX = sx;
    sLastScaleY = sy;
    sLastTintBlend = tint != NULL ? tint->corners[0].blend : 0.0f;
    sLastTintColor = tint != NULL ? tint->corners[0].color : 0u;
    sLastAffine = (sx == 1.0f && sy == 1.0f);
    assert(img.subtex->top >= img.subtex->bottom); /* 禁止 top < bottom 误触发 Tex3DS 旋转 */
    return true;
}

static int CtrSettings_GetInt(const char *key, int fallback)
{ return strcmp(key, CTR_GEN5_SETTINGS_KEY) == 0 ? sSettingGen5 : fallback; }
static uint64_t CtrPlatform_Milliseconds(void) { return sNowMs; }
static void CtrPlatform_SleepUs(unsigned us) { (void)us; }
static void CtrPlatform_AtShutdown(void (*fn)(void)) { (void)fn; }
static void CtrLock_Init(CtrLock *l) { *l = 0; }
static void CtrLock_Lock(CtrLock *l) { (void)l; }
static void CtrLock_Unlock(CtrLock *l) { (void)l; }
static void CtrCond_Init(CtrCond *c) { *c = 0; }
static void CtrCond_Wait(CtrCond *c, CtrLock *l) { (void)c; (void)l; }
static void CtrCond_Broadcast(CtrCond *c) { (void)c; }

/* 同步执行入队任务，模拟后台线程及时完成读写与状态发布，确定性验证全部状态转换。 */
static void (*sWorkerFn)(void *);
static bool sStarted;
static bool sInlineDone;
static CtrThread CtrPlatform_StartJoinable(void (*entry)(void *), void *arg, unsigned stack, int core)
{ (void)arg; (void)stack; (void)core; sWorkerFn = entry; sStarted = true; return (CtrThread)1; }
static bool CtrPlatform_JoinThread(CtrThread t, unsigned ms) { (void)t; (void)ms; return true; }
static void *CtrData_Load(const char *path, uint32_t *outSize)
{ (void)path; if (outSize) *outSize = 0u; return NULL; }
void CtrLog_Write(CtrLogCategory category, const char *format, ...) { (void)category; (void)format; }
'''

    # 替换 WorkerThread / QueueLoad 使其在单测内可按需手动泵入，避免死等 CondVar。
    driver = r'''
static void PumpWorkerOnce(void)
{
    while (sReqHead != sReqTail)
    {
        Gen5Req req = sReqQueue[sReqHead++ % GEN5_QUEUE_CAP];
        Gen5Result res;
        memset(&res, 0, sizeof(res));
        res.slot = req.slot;
        res.gen = req.gen;
        res.key = req.key;
        res.ok = LoadAssetFromSd(req.key, &res.asset);
        PushResult(&res);
    }
    (void)sWorkerFn;
    (void)sInlineDone;
    (void)sStarted;
}

int main(int argc, char **argv)
{
    uint16_t regs[64] = {0x1040u}, oam[512] = {0}, pal[512] = {0};
    uint8_t vram[0x18000] = {0};
    CtrVideoMemory mem = {vram, pal, oam, regs};
    uint8_t monBuf[2 * CTR_GEN5_GBA_FRAME_BYTES];
    uint8_t subBuf[2 * CTR_GEN5_GBA_FRAME_BYTES];
    uint32_t skip[4] = {0};
    C2D_ImageTint tint;
    memset(&tint, 0, sizeof(tint));

    assert(argc == 2);
    sTestRoot = argv[1];
    snprintf(GEN5_DIR_STAT_PATH, sizeof(GEN5_DIR_STAT_PATH), "%s", sTestRoot);

    memset(monBuf, 0x11, sizeof(monBuf));
    memset(subBuf, 0x00, sizeof(subBuf));
    subBuf[10] = 0x22; /* 替身玩偶不同轮廓 */

    /* 1. 启动阶段预分配一次 128 KiB 线性纹理（绝不每帧分配）。 */
    CtrGen5_Reserve();
    assert(sTexAllocated && sTexInitCalls == 1u && sTexFlushCalls == 1u);

    /* 2. 目录缺失时：后台探测一次后静默回退原版 GBA，不得修改 skip 或崩坏。 */
    sTestDirPresent = false;
    CtrGen5_SetSlot(0u, 0u, monBuf, 2u, 0u, 25u, 0u, false, false, monBuf);
    PumpWorkerOnce();
    memcpy(vram + 0x10000u, monBuf, CTR_GEN5_GBA_FRAME_BYTES);
    oam[1] = 3u << 14;
    assert(CtrGen5_Frame(&mem, true, skip) == 0u);
    assert(skip[0] == 0u);

    /* 3. 目录存在 + 开关重新开启：加载 0000/0025_00_front_normal.g5s，而缺失的 0006 回退 GBA。 */
    sTestDirPresent = true;
    CtrGen5_OnSettingChanged();
    assert(CtrGen5_Enabled());
    CtrGen5_SetSlot(0u, 0u, monBuf, 2u, 0u, 25u, 0u, false, false, monBuf);
    CtrGen5_SetSlot(1u, 64u, subBuf, 2u, 0u, 6u, 0u, true, false, subBuf);
    assert(CtrGen5_Frame(&mem,true,skip)==1u && skip[0]==1u);
    CtrGen5_Draw(0u,0,0,false,false,NULL,0,0);
    assert(!sDrawCalls); /* exact cold OAM suppressed, no stale replacement */
    PumpWorkerOnce();
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);
    assert(skip[0] == 1u && (skip[1] | skip[2] | skip[3]) == 0u);
    assert(sTexFlushCalls == 2u);
    assert(CtrGen5_ConsumeTexDirty() && !CtrGen5_ConsumeTexDirty());

    /* 同帧保持同一动画索引不重复解压或刷新缓存。 */
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);
    assert(sTexFlushCalls == 2u && !CtrGen5_ConsumeTexDirty());

    /* 4. 推进时间轴至第 1 帧（50ms），触发重解码与脏标记。 */
    sNowMs += 55u;
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);
    assert(sTexFlushCalls == 3u && CtrGen5_ConsumeTexDirty());

    /* 5. The visible 65x61 source fits the original filled 64x64 object:
     * foot=104, left=100, nearest half-pixel origin; no 128px canvas fit. */
    const float battleScale=64.0f/65.0f;
    CtrGen5_Draw(0u,100.0f,40.0f,false,false,&tint,0.0f,0u);
    assert(sDrawCalls==1u && sLastTexH==61u && fabsf(sLastScaleX-battleScale)<0.001f);
    assert(fabsf(sLastDrawX-100.0f)<0.01f && fabsf(sLastDrawY+sLastDrawH-104.0f)<=0.25f);
    CtrGen5_Draw(0u,100.0f,40.0f,true,true,&tint,0.0f,0u);
    assert(sDrawCalls==2u && fabsf(sLastScaleX+battleScale)<0.001f &&
           fabsf(sLastScaleY+battleScale)<0.001f && sLastDrawY==40.0f);

    /* 6. Original fainting cuts 16 screen rows, not 16 source texels. */
    memset(vram+0x10000u+1536u,0,512u);
    assert(CtrGen5_Frame(&mem,true,skip)==1u);
    CtrGen5_Draw(0u,100.0f,40.0f,false,false,&tint,0.0f,0u);
    assert(sLastTexH==45u && sLastDrawY+sLastDrawH<=89.0f);
    memcpy(vram + 0x10000u, monBuf, CTR_GEN5_GBA_FRAME_BYTES);

    /* 6b. monbg (MoveBattlerSpriteToBG) 拦截与 1 帧过渡期消重影验证。 */
    {
        unsigned mapOff = 30u * 0x800u;
        unsigned charOff = 0x4000u;
        uint32_t verBefore = CtrGen5_BgAnimVersion();

        regs[0] |= 0x0400u; /* enable BG2 */
        regs[6] = (1u << 14) | (30u << 8) | (1u << 2) | 2u; /* 512x256, map 30, char 1, prio 2 */
        regs[12] = (uint16_t)((-24) & 511); /* BG2HOFS -> screen X = 24 */
        regs[13] = (uint16_t)((-52) & 511); /* BG2VOFS -> screen Y = 52 */
        memcpy(vram + charOff, monBuf, CTR_GEN5_GBA_FRAME_BYTES);
        for (unsigned r = 0u; r < 8u; ++r)
            for (unsigned c = 0u; c < 8u; ++c)
            {
                uint16_t entry = (uint16_t)((9u << 12) | (r * 8u + c));
                vram[mapOff + (r * 32u + c) * 2u] = (uint8_t)(entry & 0xFFu);
                vram[mapOff + (r * 32u + c) * 2u + 1u] = (uint8_t)(entry >> 8);
            }

        /* 过渡帧：OAM 0 与 BG2 共存，BG2 被屏蔽但不重复绘制。 */
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        assert(skip[0] == 1u && CtrGen5_BgMask() == (1u << 2) && !CtrGen5_BgShouldDraw(2u));
        assert(CtrGen5_BgAnimVersion() != verBefore);

        /* 受击/吐丝主阶段：OAM 0 隐藏，BG2 接管绘制五代动态精灵。 */
        oam[0] = 0x200u;
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        assert(skip[0] == 0u && CtrGen5_BgMask() == (1u << 2) && CtrGen5_BgShouldDraw(2u));
        CtrGen5_DrawBg(2u, 80.0f, 80.0f, &tint, 0.0f, 0u);
        assert(sDrawCalls == 4u && fabsf(sLastDrawX - (80.0f + 24.0f)) <= 0.25f);

        /* 清理 monbg 状态恢复常规 OAM。 */
        CtrGen5_SetSlot(0u,0u,monBuf,2u,0u,1000u,0u,false,false,monBuf);
        unsigned before=sDrawCalls;
        assert(CtrGen5_Frame(&mem,true,skip)==1u && !skip[0]);
        assert(CtrGen5_BgMask()==(1u<<2) && !CtrGen5_BgShouldDraw(2u));
        CtrGen5_DrawBg(2u,80,80,&tint,0,0);
        assert(sDrawCalls==before); /* pending cold BG never submits stale texels */
        PumpWorkerOnce();
        assert(CtrGen5_Frame(&mem,true,skip)==1u && CtrGen5_BgShouldDraw(2u));
        CtrGen5_DrawBg(2u,80,80,&tint,0,0);
        assert(sDrawCalls==before+1); /* becomes visible, not a permanent blank */
        CtrGen5_SetSlot(0u,0u,monBuf,2u,0u,26u,0u,false,false,monBuf);
        assert(CtrGen5_Frame(&mem,true,skip)==1u && CtrGen5_BgMask()==(1u<<2));
        PumpWorkerOnce();
        assert(CtrGen5_Frame(&mem,true,skip)==0u && CtrGen5_BgMask()==0u);
        /* Missing BG owner, identical ready sprite in a different OBJ. Never
         * let resource availability arbitrate ownership: keep original BG. */
        CtrGen5_SetSlot(1u,64u,monBuf,2u,0u,1025u,0u,true,true,monBuf);
        memcpy(vram+0x10000u+64u*32u,monBuf,2048);
        oam[4]=8; oam[5]=(3u<<14)|144u; oam[6]=64;
        PumpWorkerOnce();
        assert(CtrGen5_Frame(&mem,true,skip)==1u && skip[0]==2u &&
               !CtrGen5_BgMask() && !CtrGen5_BgShouldDraw(2u));
        oam[4]=52; oam[5]=(3u<<14)|24u; /* co-located handoff vs missing BG-only: ambiguous */
        assert(CtrGen5_Frame(&mem,true,skip)==1u && skip[0]==2u && !CtrGen5_BgMask());
        oam[4]=0x200; /* two equally plausible BG-only owners: no guess */
        assert(CtrGen5_Frame(&mem,true,skip)==0u && !CtrGen5_BgMask());
        CtrGen5_SetSlot(1u,0u,NULL,0,0,0,0,false,false,NULL);
        CtrGen5_SetSlot(0u,0u,monBuf,2u,0u,25u,0u,false,false,monBuf);
        PumpWorkerOnce();
        oam[0] = 0u;
        regs[0] &= (uint16_t)~0x0400u;
        assert(CtrGen5_Frame(&mem, true, skip) == 1u && CtrGen5_BgMask() == 0u);
    }

    /* 6c. 单槽调色板状态着色（受击闪白）+ 异常状态动画帧率（冰冻 0%、睡眠 50%）。 */
    {
        uint16_t unfaded[16];
        for (unsigned c = 0u; c < 16u; ++c)
            unfaded[c] = (uint16_t)(((c * 2u) & 31u) | (((c * 2u) & 31u) << 5) | (((31u - c) & 31u) << 10));
        /* 初始与实时 OBJ 调色板一致：无着色。 */
        memcpy(pal + 256u, unfaded, sizeof(unfaded));
        CtrGen5_SetBattlerVisual(0u, unfaded, 0u); /* 冰冻：0% 速率定格 */
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        unsigned flushFrozen = sTexFlushCalls;
        sNowMs += 80u;
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        assert(sTexFlushCalls == flushFrozen); /* 冰冻期间不推进帧 */

        /* 模拟单槽受击闪白（y = 8 朝向 0x7FFF），全局 sPaletteFade 仍为 0。 */
        for (unsigned c = 1u; c < 16u; ++c)
        {
            int r = unfaded[c] & 31, g = (unfaded[c] >> 5) & 31, b = (unfaded[c] >> 10) & 31;
            r += ((31 - r) * 8) >> 4;
            g += ((31 - g) * 8) >> 4;
            b += ((31 - b) * 8) >> 4;
            pal[256u + c] = (uint16_t)(r | (g << 5) | (b << 10));
        }
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        CtrGen5_Draw(0u, 100.0f, 40.0f, false, false, &tint, 0.0f, 0u);
        assert(fabsf(sLastTintBlend - 0.5f) < 0.01f);

        /* 恢复睡眠 50% 速率与无混色调色板。 */
        memcpy(pal + 256u, unfaded, sizeof(unfaded));
        CtrGen5_SetBattlerVisual(0u, unfaded, 50u);
        sNowMs += 110u; /* 110ms * 50% = 55ms -> 跨过 50ms 触发切帧 */
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        assert(sTexFlushCalls == flushFrozen + 1u);
        CtrGen5_SetBattlerVisual(0u, unfaded, 100u);
    }

    /* 6d. 增益/减益 OBJ Window (mode 2) 轮廓蒙版匹配、包围盒扩展与纯蒙版绘制验证。 */
    {
        int x0 = 40, y0 = 50, x1 = 104, y1 = 114;

        /* OAM 5 作为 slot 0 的 OBJ Window 副本（同 tileNum=0, mode=2, x=40, y=50） */
        oam[5 * 4 + 0] = (2u << 10) | 50u;
        oam[5 * 4 + 1] = (3u << 14) | 40u;
        oam[5 * 4 + 2] = 0u;
        assert(CtrGen5_Frame(&mem, true, skip) == 1u);
        assert((skip[0] & 1u) == 1u && (skip[0] & (1u << 5)) == 0u);
        assert(CtrGen5_IsObjWinOam(5u) && !CtrGen5_IsObjWinOam(0u));
        CtrGen5_ExpandObjWinBounds(&x0, &y0, &x1, &y1);
        assert(x0 <= 40 && y0 <= 50 && x1 >= 104 && y1 >= 114);
        CtrGen5_DrawObjWin(5u, 40.0f, 50.0f, false, false, &tint);
        assert(sLastTintBlend == 0.0f);
        oam[5 * 4 + 0] = 0x200u; /* 清理 OAM 5 */
    }

    /* 7. 替身玩偶切换：buffer 轮廓与 monPicture 不匹配时立即退回 GBA。 */
    CtrGen5_SetSlot(0u, 0u, subBuf, 2u, 0u, 25u, 0u, false, false, monBuf);
    assert(CtrGen5_Frame(&mem, true, skip) == 0u && skip[0] == 0u);
    CtrGen5_SetSlot(0u, 0u, monBuf, 2u, 0u, 25u, 0u, false, false, monBuf);
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);

    /* 8. 仿射矩阵缩放与非战斗态关闭。 */
    oam[0] |= 0x100u; /* affine */
    oam[3] = 256; oam[7] = 0; oam[11] = 0; oam[15] = 256;
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);
    oam[3] = 128; oam[15] = 512;
    assert(CtrGen5_Frame(&mem, true, skip) == 1u);
    CtrGen5_Draw(0u, 100.0f, 40.0f, false, false, &tint, 0.5f, 0x7FFFu);
    assert(sLastAffine);
    assert(CtrGen5_Frame(&mem, false, skip) == 0u && skip[0] == 0u);

    /* 8b. 验证 4 位图鉴与百位分桶子目录（1000/1000_00_*、1000/1025_00_*）加载。 */
    oam[0] = 0u;
    oam[1] = 3u << 14;
    oam[2] = 0u;
    oam[4] = 0u;
    oam[5] = 3u << 14;
    oam[6] = 64u;
    memcpy(vram + 0x10000u + 64u * 32u, monBuf, CTR_GEN5_GBA_FRAME_BYTES);
    CtrGen5_SetSlot(0u, 0u, monBuf, 2u, 0u, 1000u, 0u, false, false, monBuf);
    CtrGen5_SetSlot(1u, 64u, monBuf, 2u, 0u, 1025u, 0u, true, true, monBuf);
    PumpWorkerOnce();
    assert(CtrGen5_Frame(&mem, true, skip) == 2u && (skip[0] & 3u) == 3u);

    /* Both forms, including a back/shiny slot, use the original source
     * reference rather than a special back scale. Missing reverts, and an
     * OBJ-window/partial special effect is not suppressed while pending. */
    unsigned before=sDrawCalls;
    CtrGen5_Draw(1u,5,9,false,false,NULL,0,0);
    assert(sDrawCalls==before+1 && fabsf(sLastDrawX-5)<=0.25f &&
           fabsf(sLastDrawY+sLastDrawH-73)<=0.25f && sLastTexH==61);
    CtrGen5_SetSlot(1u,64u,monBuf,2u,0u,26u,0u,true,true,monBuf);
    assert(CtrGen5_Frame(&mem,true,skip)==2u && (skip[0]&3u)==3u);
    oam[20]=(2u<<10); oam[21]=(3u<<14); oam[22]=64u;
    assert(CtrGen5_Frame(&mem,true,skip)==1u && (skip[0]&3u)==1u);
    oam[20]=0x200u;
    PumpWorkerOnce();
    assert(CtrGen5_Frame(&mem,true,skip)==1u && (skip[0]&3u)==1u);

    /* 9. 关闭开关时释放在用缓冲，最终退出释放纹理。 */
    /* A non-battler dex slot must accept the matching asynchronous result. */
    CtrGen5_ClearBattlers();
    assert(!CtrGen5_PrepareDex(25u, 0u, false) && CtrGen5_DexPending());
    PumpWorkerOnce();
    assert(CtrGen5_PrepareDex(25u, 0u, false) && !CtrGen5_DexPending());
    assert(CtrGen5_ConsumeTexDirty());
    {
        CtrGen5Preview p, q;
        unsigned flushes = sTexFlushCalls;
        assert(!CtrGen5_PreviewFrame(25u, 0u, false, &p) && !p.version && p.pending);
        PumpWorkerOnce();
        assert(CtrGen5_PreviewFrame(25u, 0u, false, &p) && p.version);
        assert(p.indices && p.palette && p.baselineY == 120u);
        assert(CtrGen5_PreviewFrame(25u, 0u, false, &q) && q.version == p.version);
        sNowMs += 55u;
        assert(CtrGen5_PreviewFrame(25u, 0u, false, &q) && q.version != p.version);
        assert(sTexFlushCalls == flushes); /* no GPU writes for CPU menus */
        /* A late result for another key must never be reused. */
        assert(!CtrGen5_PreviewFrame(1000u, 0u, false, &q));
        assert(!CtrGen5_PreviewFrame(25u, 0u, true, &q));
        PumpWorkerOnce();
        assert(!CtrGen5_PreviewFrame(25u, 0u, true, &q) && !q.version && !q.pending);
        assert(!CtrGen5_PreviewFrame(0u, 0u, false, &q));
        assert(!CtrGen5_PreviewFrame(25u, 0u, false, &q));
        PumpWorkerOnce();
        assert(CtrGen5_PreviewFrame(25u, 0u, false, &q) && q.version);
    }
    /* Six simultaneously visible Hall-of-Fame-style portraits reuse the
     * fixed atlas. A stale OAM attribute, mosaic or a disabled feature
     * must never suppress the game's sprite. */
    {
        unsigned flushes = sTexFlushCalls;
        for (unsigned i = 0; i < 6u; ++i)
        {
            memcpy(vram+0x10000u+i*2048u,monBuf,2048u);
            oam[4*i] = (uint16_t)(i*2u);
            oam[4*i+1] = (uint16_t)((3u<<14) | i*8u);
            oam[4*i+2] = (uint16_t)(i*64u);
            CtrGen5_SetPortraitSlot(i,i+1u,i,oam[4*i],oam[4*i+1],oam[4*i+2],
                                    25u,0u,false,false);
        }
        assert(CtrGen5_Frame(&mem,false,skip)==0u);
        assert(CtrGen5_PortraitFrame(&mem,true,skip)==6u && (skip[0]&63u)==63u);
        assert(CtrGen5_Frame(&mem,false,skip)==0u);
        PumpWorkerOnce();
        assert(CtrGen5_PortraitFrame(&mem,true,skip)==6u && (skip[0]&63u)==63u);
        assert(sTexInitCalls==1u && sTexFlushCalls==flushes+1u);
        assert(sPortraitAtlas);
        for (unsigned i=0;i<6u;++i)
        {
            Gen5Slot *p=&sArena->portraits[i];
            assert(CtrGen5_BoxValid(p->reference) && p->texW<=p->atlasSide);
            assert(sTexBuf[CtrVideo_Texel(p->atlasX,p->atlasY,256)]==0xf801u);
        }
        CtrGen5_Draw(4u,80.0f,40.0f,false,false,&tint,0.0f,0u);
        assert(CtrGen5_Frame(&mem,false,skip)==0u);
        oam[2] ^= 1u; /* exact latched OAM mismatch */
        oam[4] |= 0x1000u; /* mosaic */
        CtrGen5_SetPortraitSlot(1u,2u,1u,oam[4],oam[5],oam[6],25u,0u,false,false);
        assert(CtrGen5_PortraitFrame(&mem,true,skip)==4u && (skip[0]&3u)==0u);
        CtrGen5_SetPortraitSlot(2u,99u,2u,oam[8],oam[9],oam[10],25u,0u,false,true);
        assert(CtrGen5_Frame(&mem,false,skip)==0u);
        assert(CtrGen5_PortraitFrame(&mem,true,skip)==4u); /* new shiny key: pending, not old art */
        PumpWorkerOnce();
        assert(CtrGen5_Frame(&mem,false,skip)==0u);
        assert(CtrGen5_PortraitFrame(&mem,true,skip)==3u); /* missing shiny falls back */
        assert(CtrGen5_PrepareDex(25u,0u,false)); /* invalidated portrait tiles before dex draw */
        assert(!sPortraitAtlas);
        assert(sTexInitCalls==1u);
        for (unsigned i=0;i<6u;++i)
            CtrGen5_SetPortraitSlot(i,0u,128u,0u,0u,0u,0u,0u,false,false);
    }
    sSettingGen5 = 0;
    CtrGen5_OnSettingChanged();
    assert(!CtrGen5_Enabled());
    {
        CtrGen5Preview p;
        assert(!CtrGen5_PreviewFrame(25u, 0u, false, &p) && !p.version);
    }
    CtrGen5_Shutdown();
    assert(sTexDeleteCalls == 1u && sTexInitCalls == 1u);
    puts("PASS gen5_runtime_test");
    return 0;
}
'''

    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "0000").mkdir()
        (root / "1000").mkdir()
        (root / "0000" / "0025_00_front_normal.g5s").write_bytes(build_synthetic_g5s(25, 0, False, False))
        (root / "1000" / "1000_00_front_normal.g5s").write_bytes(build_synthetic_g5s(1000, 0, False, False))
        (root / "1000" / "1025_00_back_shiny.g5s").write_bytes(build_synthetic_g5s(1025, 0, True, True))
        cfile = root / "gen5_runtime.c"
        binfile = root / "gen5_runtime.exe"
        # 移除 gen5_sprite_battle.c 中已自包含头文件之后的重复标准库包含不会冲突，直接使用整合代码编译。
        cfile.write_text(harness + "\n" + battle_src + "\n" + driver, encoding="utf-8")
        subprocess.run(
            [
                os.environ.get("HOSTCC", "cc"),
                "-std=gnu99",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                "-I" + str(PORT / "include"),
                str(cfile),
                str(PORT / "src/3ds_gen5_sprite_decode.c"),
                str(PORT / "src/3ds_video_decode.c"),
                "-lm",
                "-o",
                str(binfile),
            ],
            check=True,
        )
        subprocess.run([str(binfile), str(root)], check=True)


def main() -> None:
    check_ui_and_video_hooks()
    check_c_runtime()


if __name__ == "__main__":
    main()
