#include <3ds.h>
#include <stdlib.h>
#include <malloc.h>
#include <unistd.h>
#include <string.h>
#include "3ds_platform.h"
#include "3ds_daynight.h"
#include "3ds_data.h"
#include "3ds_locale.h"
#if CTR_LANG_ZH_CN
#include "3ds_zh_text.h"
#endif
#include "3ds_audio.h"
#include "3ds_video.h"
#include "3ds_assets.h"
#include "3ds_local.h"
#include "3ds_bottom.h"
#include "voxel/ctr_voxel.h"

static CtrPlatformHooks sHooks;
static aptHookCookie sAptHook;
static bool sInitialized, sExit, sWaiting;
static uint64_t sFrames;
static uint64_t sWorkStart, sExitStart;
static CtrTiming sTiming;
/* What this game frame went through besides itself, for the frame profiler
 * (CTR_TICK_FLAG_*): set as it happens, handed over and cleared at its end. */
static unsigned sTickFlags;

static void Lifecycle(APT_HookType type, void *parameter)
{
    (void)parameter;
    if (type == APTHOOK_ONSLEEP)
    {
        CtrLog_Write(CTR_LOG_BOOT, "suspend/sleep");
        /* The lid closed in a link: it ends for everyone. The game finds the
         * link lost when it wakes, as the others already have. */
        LocalLink_LeaveBeforeSleep();
    }
    else if (type == APTHOOK_ONSUSPEND)
        CtrLog_Write(CTR_LOG_BOOT, "suspend/sleep");
    else if (type == APTHOOK_ONRESTORE || type == APTHOOK_ONWAKEUP)
    {
        if (type == APTHOOK_ONWAKEUP)
            LocalLink_AfterWake();
        CtrDayNight_Resume();
        CtrInput_Clear();
        CtrBottom_OnResume();
        sExitStart = 0;
        /* The next picture's interval spans the time away. */
        sTickFlags |= CTR_TICK_FLAG_RESUME;
        CtrVideo_NoteResume();
        CtrLog_Write(CTR_LOG_BOOT, "resume");
    }
    else if (type == APTHOOK_ONEXIT)
        sExit = true;
}

uint64_t CtrPlatform_Milliseconds(void)
{
    return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);
}

int64_t CtrPlatform_WallSeconds(void)
{
    return (int64_t)time(NULL);
}

uint64_t CtrPlatform_Ticks(void)
{
    return svcGetSystemTick();
}

float CtrPlatform_TickMs(uint64_t ticks)
{
    return (float)(ticks * 1000.0 / SYSCLOCK_ARM11);
}

uint64_t CtrPlatform_FrameCount(void)
{
    return sFrames;
}

const CtrTiming *CtrPlatform_GetTiming(void) { return &sTiming; }
void CtrPlatform_NoteBottom(float ms) { sTiming.bottomMs = ms; }

bool CtrPlatform_Init(void)
{
    /* The bottom screen at RGB565 from the start: its frame buffers live in
     * the linear heap, and gfxInitDefault made them BGR8 (450 KiB) before
     * CtrLog_Init turned the screen to 565, which never shrinks them. The
     * top screen stays BGR8: at 565 the top screen came out garbled on a
     * New 3DS from the first frame (Azahar showed it fine). */
    gfxInit(GSP_BGR8_OES, GSP_RGB565_OES, false);
    /* A New 3DS runs the application core at 804 MHz with its L2 cache when
     * asked; an Old 3DS ignores this. */
    osSetSpeedupEnable(true);
    CtrLog_Init();
    sInitialized = true;
    atexit(CtrPlatform_Shutdown);
    aptHook(&sAptHook, Lifecycle, NULL);
    CtrInput_Clear();
    sFrames = 0;
    CtrLog_Write(CTR_LOG_VIDEO, "diagnostic console; game renderer will use GPU");
    CtrLog_Write(CTR_LOG_INPUT, "HID: held/down/up, touch, raw circle pad");
    if (!CtrFs_Init())
    {
        CtrLog_Write(CTR_LOG_ERROR, "platform init: filesystem failed");
        return false;
    }
    CtrSettings_Load();
    CtrScenario_Init();
    CtrProf_LogIdentity();
    if (!CtrData_Init())
        CtrPlatform_ShowDataError(CtrData_ErrorTitle(), CtrData_ErrorDetail());
    if (!CtrVideo_Init())
    {
        CtrLog_Write(CTR_LOG_ERROR, "platform init: GPU video failed");
        return false;
    }
    /* A console without dumped DSP firmware still plays; it just plays silent.
     * CtrAudio_Init says so in the log and the game is left running. */
    CtrAudio_Init();
    /* The radio of the emulated Wireless Adapter; idle until a link counter
     * starts a session. */
    LocalLink_Init();
    return true;
}

void CtrPlatform_SetHooks(const CtrPlatformHooks *hooks)
{
    if (hooks)
        sHooks = *hooks;
    else
        memset(&sHooks, 0, sizeof(sHooks));
}

/* Free memory in the two pools a 3DSX actually competes for: the application
 * heap newlib allocates from, and the linear heap the GPU can address.
 * mallinfo's free is only what the arena holds now; the heap still grows by
 * sbrk up to fake_heap_end (__system_allocateHeaps), so the room it really
 * has left is both. */
extern char *fake_heap_end;

void CtrPlatform_ReportMemory(const char *stage)
{
    struct mallinfo info = mallinfo();
    char *top = sbrk(0);
    size_t grow = top != (char *)-1 && top < fake_heap_end ? (size_t)(fake_heap_end - top) : 0;

    CtrLog_Write(CTR_LOG_BOOT, "memory %s: heap used=%u free=%u, linear free=%lu, VRAM free=%lu, "
                 "heap room=%lu KiB (%lu KiB past the arena)",
                 stage, (unsigned)info.uordblks, (unsigned)info.fordblks,
                 (unsigned long)linearSpaceFree(), (unsigned long)vramSpaceFree(),
                 (unsigned long)((info.fordblks + grow) >> 10), (unsigned long)(grow >> 10));
}

size_t CtrPlatform_HeapRoom(void)
{
    struct mallinfo info = mallinfo();
    char *top = sbrk(0);
    size_t grow = top != (char *)-1 && top < fake_heap_end ? (size_t)(fake_heap_end - top) : 0;

    return (size_t)info.fordblks + grow;
}

/* The heap's yielding cache (the voxel world's cold meshes): asked only after
 * the allocator itself said no, so it costs a pointer test on the way out. */
static bool (*volatile sHeapYield)(void);

void CtrPlatform_SetHeapYield(bool (*yield)(void))
{
    sHeapYield = yield;
}

static bool HeapYield(size_t size)
{
    bool (*yield)(void) = sHeapYield;

    return size != 0 && yield != NULL && yield();
}

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *ptr, size_t size);
void *__real_memalign(size_t alignment, size_t size);

void *__wrap_malloc(size_t size)
{
    void *ptr = __real_malloc(size);

    return ptr != NULL || !HeapYield(size) ? ptr : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    void *ptr = __real_calloc(count, size);

    return ptr != NULL || !HeapYield(count * size) ? ptr : __real_calloc(count, size);
}

void *__wrap_realloc(void *old, size_t size)
{
    void *ptr = __real_realloc(old, size);

    /* (a failed realloc leaves the old block as it was) */
    return ptr != NULL || !HeapYield(size) ? ptr : __real_realloc(old, size);
}

void *__wrap_memalign(size_t alignment, size_t size)
{
    void *ptr = __real_memalign(alignment, size);

    return ptr != NULL || !HeapYield(size) ? ptr : __real_memalign(alignment, size);
}

_Static_assert(sizeof(CtrLock) == sizeof(LightLock), "CtrLock is a LightLock");

void CtrLock_Init(CtrLock *lock) { LightLock_Init((LightLock *)lock); }
void CtrLock_Lock(CtrLock *lock) { LightLock_Lock((LightLock *)lock); }
void CtrLock_Unlock(CtrLock *lock) { LightLock_Unlock((LightLock *)lock); }

_Static_assert(sizeof(CtrCond) == sizeof(CondVar), "CtrCond is a CondVar");

void CtrCond_Init(CtrCond *cond) { CondVar_Init((CondVar *)cond); }
void CtrCond_Wait(CtrCond *cond, CtrLock *lock) { CondVar_Wait((CondVar *)cond, (LightLock *)lock); }
void CtrCond_Broadcast(CtrCond *cond) { CondVar_Broadcast((CondVar *)cond); }

bool CtrCond_WaitTimeout(CtrCond *cond, CtrLock *lock, unsigned timeoutUs)
{
    return CondVar_WaitTimeout((CondVar *)cond, (LightLock *)lock, (s64)timeoutUs * 1000) == 0;
}

static Thread StartThread(void (*entry)(void *), void *arg, unsigned stack, int core, bool detached)
{
    s32 priority = 0x30;
    Thread thread = NULL;

    svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    priority = priority < 0x3F ? priority + 1 : 0x3F;
    /* The system core needs a share of it for the application first; one
     * already asked for (the sound engine's, the voxel streams') is kept. */
    if (core == 1)
    {
        u32 limit = 0;

        if ((R_SUCCEEDED(APT_GetAppCpuTimeLimit(&limit)) && limit >= 30)
            || R_SUCCEEDED(APT_SetAppCpuTimeLimit(30)))
            thread = threadCreate(entry, arg, stack, priority, 1, detached);
        if (thread != NULL)
            return thread;
        core = -2;
    }
    return threadCreate(entry, arg, stack, priority, core, detached);
}

bool CtrPlatform_StartThread(void (*entry)(void *), void *arg, unsigned stack, int core)
{
    return StartThread(entry, arg, stack, core, true) != NULL;
}

CtrThread CtrPlatform_StartJoinable(void (*entry)(void *), void *arg, unsigned stack, int core)
{
    return (CtrThread)StartThread(entry, arg, stack, core, false);
}

bool CtrPlatform_JoinThread(CtrThread thread, unsigned timeoutMs)
{
    Result rc;

    if (thread == NULL)
        return true;
    /* A wait that times out is no failure to R_FAILED (0x09401BFE, an info
     * level): anything but 0 means the thread may still be running, and
     * threadFree would leave it so. */
    rc = threadJoin((Thread)thread, (u64)timeoutMs * 1000000u);
    if (rc != 0)
        return false;
    threadFree((Thread)thread);
    return true;
}

/* The workers' stops CtrPlatform_Shutdown calls (CtrPlatform_AtShutdown). */
#define SHUTDOWN_STOPS 4
static void (*sStops[SHUTDOWN_STOPS])(void);
static unsigned sStopCount;

void CtrPlatform_AtShutdown(void (*stop)(void))
{
    if (sStopCount < SHUTDOWN_STOPS)
        sStops[sStopCount++] = stop;
    else
        CtrLog_Write(CTR_LOG_ERROR, "platform: no room for another worker's stop at exit");
}

void CtrPlatform_SleepUs(unsigned microseconds)
{
    svcSleepThread((s64)microseconds * 1000);
}

void CtrPlatform_RequestExit(void) { sExit = true; }

bool CtrPlatform_BeginFrame(void)
{
    /* The hang watch (3ds_log.h): APT may hold the loop for as long as the
     * HOME menu or the lid does, and that is no hang. */
    CtrLog_Mark(NULL);
    if (sExit || !aptMainLoop())
        return false;
    CtrLog_Beat();
    CtrLog_Mark("game");
    sWorkStart = svcGetSystemTick();
    CtrInput_Scan();
    const CtrInput *input = CtrInput_Get();
    /* Leave START and SELECT individually available to ReadKeys. Only the
     * deliberate one-second chord exits the game; with L and R as well it is
     * the game's soft reset, which may be held longer. */
    if ((input->physicalHeld & (CTR_KEY_START | CTR_KEY_SELECT | CTR_KEY_L | CTR_KEY_R))
        == (CTR_KEY_START | CTR_KEY_SELECT))
    {
        if (!sExitStart) sExitStart = CtrPlatform_Milliseconds();
        if (CtrPlatform_Milliseconds() - sExitStart >= 1000)
        {
            CtrLog_Write(CTR_LOG_INPUT, "START+SELECT: exit");
            return false;
        }
    }
    else sExitStart = 0;
    return true;
}

/*
 * Fast-forward (CtrSettings_SpeedHalves). Each game frame earns two halves;
 * a frame is presented and waits for the display once `speed` halves have
 * been earned, the others run back to back: at 2x one frame in two is shown,
 * at 1.5x two in three. Only
 * a presented frame ticks the sound engine (CtrPlatform_SoundTick), so music
 * and effects keep their speed while the game runs faster; a frame hidden by
 * real-time pacing (below) ticks it too, as it stands for real time. A frame is also
 * presented as soon as one more hidden frame and the present would no longer
 * fit in the display's frame: the game then runs as fast as the console
 * allows (an Old 3DS less than a New 3DS at 804 MHz) and the picture and the
 * sound stay at 60 Hz.
 */
#define FRAME_MS (1000.0f / 60)
static bool sSoundTick = true;
static unsigned sEarned;
/* Real-time pacing's hidden frame (PaceBehind): never two in a row. */
static unsigned sHidden;
static uint64_t sShownTick;
static float sPresentMs = 4.0f;

/*
 * Real-time pacing (OPTIONS' REAL-TIME PACING, key audio_clock), with the
 * sound engine on the DSP's clock (3ds_audio.c). A frame the console takes
 * longer than the display's over - an Old 3DS drawing a town, a New 3DS in
 * 3D with a town streaming in - used to slow the game by that much. Paced,
 * the game keeps the display's time instead: when it has fallen a whole
 * frame behind the clock, the next frame runs hidden, as fast-forward's do,
 * and the picture skips a step while the game and the music do not. Never
 * two hidden frames in a row, so the picture keeps at least half the rate;
 * and a long gap - the HOME menu, sleep, a map load - is let go rather than
 * caught up, which would be a burst of hidden frames.
 */
#define PACE_KEY "audio_clock"
#define PACE_HZ 59.8261f           /* the LCD's refresh */
#define PACE_LET_GO_FRAMES 4.0f
static bool sPace;
/* A battle's party menu, summary or bag up (the top screen held over the
 * battle, which waits under it): hidden frames there too (PaceUpdate). */
static bool sPaceMenus;
static uint64_t sPaceStart;
static float sPaceFrames;
/* This frame went through pacing, not fast-forward (FrameShown): a frame it
 * hides still ticks the sound engine, which otherwise (no worker on the DSP's
 * clock) would slow by exactly the frames pacing hides. */
static bool sPacedFrame;

/* Whether the game is a frame behind the clock, counting this frame as run. */
static bool PaceBehind(uint64_t now)
{
    float elapsed;

    if (sPaceStart == 0)
    {
        sPaceStart = now;
        sPaceFrames = 0.0f;
    }
    sPaceFrames += 1.0f;
    elapsed = (float)((now - sPaceStart) * (double)PACE_HZ / SYSCLOCK_ARM11);
    if (elapsed - sPaceFrames > PACE_LET_GO_FRAMES || elapsed < sPaceFrames - 1.0f)
    {
        /* Too far behind to catch up, or ahead (a timer change): start over. */
        sPaceStart = now;
        sPaceFrames = 0.0f;
        return false;
    }
    return elapsed - sPaceFrames >= 1.0f;
}

/* The setting, read once a frame. Hidden frames are for the field only (and a
 * battle's menus, below): the voxel world is what costs the frame there, and
 * a battle's own frames (its intro's slides) are best left as the GBA's. */
static void PaceUpdate(void)
{
    bool setting = CtrSettings_GetInt(PACE_KEY, 1) != 0;
    bool on = setting && !CtrVideo_InBattle();
    /* Nothing of the battle's own runs under its menus, only theirs: there
     * the game keeps the display's time too, a slow redraw of the bottom
     * screen's view costing the picture a step and not the game. Without the
     * DSP's clock a hidden frame ticks the sound engine (sPacedFrame), so the
     * music keeps its tempo. */
    bool menus = setting && CtrVideo_InBattle() && CtrVideo_TopHeld();
    /* The sound engine's clock goes with the setting, battles included: a
     * battle's frames stay the game's, but one that takes too long must not
     * leave the DSP without a frame to play, which is heard as a click and,
     * with 50 ms queued, comes back with every late frame for seconds. A link
     * battle keeps the engine on its frames, as the partner's does. */
    bool clock = setting && !(CtrVideo_InBattle() && LocalLink_InSession());

    CtrAudio_SetClock(clock);
    if (on != sPace)
    {
        sPace = on;
        sPaceStart = 0;
    }
    if (menus != sPaceMenus)
    {
        sPaceMenus = menus;
        sPaceStart = 0;
    }
}

/*
 * The battle scene's speed (CtrSettings_BattleSpeedHalves): while the battle
 * itself is on screen, its own speed paces the frames; the bag, the party and
 * the summary a battle opens, and the field, keep the overworld's SPEED. The
 * game reports the scene once a frame (CtrGame_WaitFrame). A link session
 * plays at 1x for everyone and a measured scenario is recorded at 1x, so
 * neither takes the battle's keys or speed.
 */
#define BADGE_MS 2000
static bool sBattleScene;
static uint64_t sBadgeUntil;

void CtrPlatform_SetBattleScene(bool on)
{
    sBattleScene = on;
}

bool CtrPlatform_BattleSpeedKeys(void)
{
    return sBattleScene && !LocalLink_InSession() && !CtrScenario_Active();
}

void CtrPlatform_StepBattleSpeed(int direction, bool wrap)
{
    CtrSettings_StepBattleSpeed(direction, wrap);
    /* Shown even at an end of the range, so the press is answered. */
    sBadgeUntil = CtrPlatform_Milliseconds() + BADGE_MS;
}

int CtrPlatform_BattleSpeedBadge(void)
{
    int halves;

    if (!CtrPlatform_BattleSpeedKeys())
        return 0;
    halves = CtrSettings_BattleSpeedHalves();
    return CtrPlatform_Milliseconds() < sBadgeUntil ? halves : 0;
}

static bool FrameShown(uint64_t now)
{
    /* In a local wireless session everyone plays at the same speed: the link
     * code times out on a partner that runs slower. */
    unsigned speed = LocalLink_InSession() ? 2
                   : CtrPlatform_BattleSpeedKeys() ? CtrSettings_BattleSpeedHalves()
                   : CtrSettings_SpeedHalves();
    float since = sShownTick ? (now - sShownTick) * 1000.0f / SYSCLOCK_ARM11 : FRAME_MS;

    sPacedFrame = (sPace || sPaceMenus) && speed <= 2;
    if (sPacedFrame)
    {
        bool behind = PaceBehind(now);

        if (behind && sHidden == 0)
        {
            sHidden = 1;
            return false;
        }
        sHidden = 0;
        return true;
    }
    sEarned += 2;
    if (speed <= 2 || since + sTiming.gameMs + sPresentMs > FRAME_MS)
    {
        sEarned = 0;
        return true;
    }
    if (sEarned >= speed)
    {
        sEarned -= speed;
        return true;
    }
    return false;
}

bool CtrPlatform_SoundTick(void)
{
    return sSoundTick;
}

/*
 * No HOME Menu in a local wireless session, as the GBA link games' own 3DS
 * releases have it: the link would go on without this system. A press is
 * refused, and a sign shows that it was (CtrVideo_ShowNoHome).
 */
static void UpdateHomeAllowed(void)
{
    bool allowed = !LocalLink_InSession();

    if (allowed != aptIsHomeAllowed())
    {
        aptSetHomeAllowed(allowed);
        CtrLog_Write(CTR_LOG_BOOT, "HOME button %s", allowed ? "allowed" : "blocked (local wireless)");
    }
    if (!allowed && aptCheckHomePressRejected())
        CtrVideo_ShowNoHome();
}

void CtrPlatform_EndFrame(void)
{
    if (sWaiting)
        return;
    sWaiting = true;
    UpdateHomeAllowed();
    uint64_t endStart = svcGetSystemTick();
    /* This frame's game work, for FrameShown (set again below). */
    sTiming.gameMs = (endStart - sWorkStart) * 1000.0f / SYSCLOCK_ARM11;
    PaceUpdate();
    bool shown = FrameShown(endStart);
    sSoundTick = shown || sPacedFrame;
    if (sHooks.audioFrame)
        sHooks.audioFrame();
    /* Latch the logical frame BEFORE GPU reads its registers/OAM/palette.
     * C3D owns display pacing and swapping; no second VBlank wait. */
    if (sHooks.vblank)
        sHooks.vblank();
    uint64_t presentStart = svcGetSystemTick();
    /* Before the present, which reads them: its DROP line is about the frame
     * that just ran, and the voxel builds after FrameEnd estimate the next
     * (gameMs is already this frame's, from above). */
    sTiming.vblankMs = (presentStart - endStart) * 1000.0f / SYSCLOCK_ARM11;
    /* FrameEnd(0) also flushes the console's linear LCD buffer. Calling
     * gfxFlushBuffers here would flush BOTH screens again, not just bottom. */
    CtrVideoFrameReport report;
    unsigned kind = CTR_TICK_NONE;

    if (sHooks.videoPresent && shown)
        sHooks.videoPresent();
    /* What this frame's present did - nothing at all for a hidden frame:
     * its wait is this frame's, never the last presented one's. */
    CtrVideo_TakeFrameReport(&report);
    if (sHooks.videoPresent && shown)
    {
        /* The present's own work, without its wait for the display. */
        sPresentMs = (svcGetSystemTick() - presentStart) * 1000.0f / SYSCLOCK_ARM11 - report.waitMs;
        if (sPresentMs < 0) sPresentMs = 0;
        sShownTick = svcGetSystemTick();
        kind = report.kind == CTR_PRESENT_DRAWN ? CTR_TICK_PRESENTED
             : report.kind == CTR_PRESENT_HELD ? CTR_TICK_HELD : CTR_TICK_FAILED;
    }
    else if (!shown)
        kind = sPacedFrame ? CTR_TICK_PACED : CTR_TICK_FAST;
    ++sFrames;
    uint64_t tick = svcGetSystemTick();
    sTiming.workMs = (tick - sWorkStart) * 1000.0 / SYSCLOCK_ARM11;
    sTiming.workMs -= report.waitMs;
    if (sTiming.workMs < 0) sTiming.workMs = 0;
    if (sTiming.workMs > sTiming.peakWorkMs) sTiming.peakWorkMs = sTiming.workMs;
    {
        unsigned flags = sTickFlags | (sPacedFrame ? CTR_TICK_FLAG_PACING : 0)
                       | (CtrAssets_WarmingUp() ? CTR_TICK_FLAG_WARMUP : 0);

        sTickFlags = 0;
        CtrProf_EndFrame(sTiming.workMs, kind, flags, sFrames, &report);
    }
    sWaiting = false;
}

void CtrPlatform_Shutdown(void)
{
    bool warmStopped;

    if (!sInitialized)
        return;
    sInitialized = false;
    /* The last segment and what the GPU's memory holds, before it is freed. */
    CtrProf_Close();
    /* The workers that read or write files first (the asset warm-up, then
     * those registered: the plate file's, the battle boxes'), each joined or
     * given up after a bound; the voxel stream stops with the video. */
    warmStopped = CtrAssets_StopWarmup();
    while (sStopCount != 0)
        sStops[--sStopCount]();
    CtrSettings_Shutdown();
    if (sHooks.shutdown)
        sHooks.shutdown();
    LocalLink_Shutdown();
    CtrVideo_Shutdown();
    CtrAudio_Shutdown();
    /* Give a slow asset read another chance while the other workers stop.
     * Leave its data, filesystem and logger available if it outlasts exit. */
    if (!warmStopped)
        warmStopped = CtrAssets_StopWarmup();
    if (warmStopped)
    {
        CtrData_Shutdown();
        CtrLog_Write(CTR_LOG_BOOT, "clean shutdown, platform frames=%llu", (unsigned long long)sFrames);
    }
    CtrScenario_Close();
    aptUnhook(&sAptHook);
    if (warmStopped)
    {
        CtrFs_Shutdown();
        CtrLog_Close();
    }
    gfxExit();
}

#if CTR_LANG_ZH_CN
/* 精简 5x7 ASCII 点阵（覆盖 0x20..0x7E），供数据包缺失时的独立直绘中文报错画面显示路径与 ABI。 */
static const uint8_t sFatalAscii5x7[95][5] = {
    {0x00,0x00,0x00,0x00,0x00}, {0x00,0x00,0x5F,0x00,0x00}, {0x00,0x07,0x00,0x07,0x00}, {0x14,0x7F,0x14,0x7F,0x14},
    {0x24,0x2A,0x7F,0x2A,0x12}, {0x23,0x13,0x08,0x64,0x62}, {0x36,0x49,0x55,0x22,0x50}, {0x00,0x05,0x03,0x00,0x00},
    {0x00,0x1C,0x22,0x41,0x00}, {0x00,0x41,0x22,0x1C,0x00}, {0x14,0x08,0x3E,0x08,0x14}, {0x08,0x08,0x3E,0x08,0x08},
    {0x00,0x50,0x30,0x00,0x00}, {0x08,0x08,0x08,0x08,0x08}, {0x00,0x60,0x60,0x00,0x00}, {0x20,0x10,0x08,0x04,0x02},
    {0x3E,0x51,0x49,0x45,0x3E}, {0x00,0x42,0x7F,0x40,0x00}, {0x42,0x61,0x51,0x49,0x46}, {0x21,0x41,0x45,0x4B,0x31},
    {0x18,0x14,0x12,0x7F,0x10}, {0x27,0x45,0x45,0x45,0x39}, {0x3C,0x4A,0x49,0x49,0x30}, {0x01,0x71,0x09,0x05,0x03},
    {0x36,0x49,0x49,0x49,0x36}, {0x06,0x49,0x49,0x29,0x1E}, {0x00,0x36,0x36,0x00,0x00}, {0x00,0x56,0x36,0x00,0x00},
    {0x08,0x14,0x22,0x41,0x00}, {0x14,0x14,0x14,0x14,0x14}, {0x00,0x41,0x22,0x14,0x08}, {0x02,0x01,0x51,0x09,0x06},
    {0x32,0x49,0x79,0x41,0x3E}, {0x7E,0x11,0x11,0x11,0x7E}, {0x7F,0x49,0x49,0x49,0x36}, {0x3E,0x41,0x41,0x41,0x22},
    {0x7F,0x41,0x41,0x22,0x1C}, {0x7F,0x49,0x49,0x49,0x41}, {0x7F,0x09,0x09,0x09,0x01}, {0x3E,0x41,0x49,0x49,0x7A},
    {0x7F,0x08,0x08,0x08,0x7F}, {0x00,0x41,0x7F,0x41,0x00}, {0x20,0x40,0x41,0x3F,0x01}, {0x7F,0x08,0x14,0x22,0x41},
    {0x7F,0x40,0x40,0x40,0x40}, {0x7F,0x02,0x0C,0x02,0x7F}, {0x7F,0x04,0x08,0x10,0x7F}, {0x3E,0x41,0x41,0x41,0x3E},
    {0x7F,0x09,0x09,0x09,0x06}, {0x3E,0x41,0x51,0x21,0x5E}, {0x7F,0x09,0x19,0x29,0x46}, {0x46,0x49,0x49,0x49,0x31},
    {0x01,0x01,0x7F,0x01,0x01}, {0x3F,0x40,0x40,0x40,0x3F}, {0x1F,0x20,0x40,0x20,0x1F}, {0x3F,0x40,0x38,0x40,0x3F},
    {0x63,0x14,0x08,0x14,0x63}, {0x07,0x08,0x70,0x08,0x07}, {0x61,0x51,0x49,0x45,0x43}, {0x00,0x7F,0x41,0x41,0x00},
    {0x02,0x04,0x08,0x10,0x20}, {0x00,0x41,0x41,0x7F,0x00}, {0x04,0x02,0x01,0x02,0x04}, {0x40,0x40,0x40,0x40,0x40},
    {0x00,0x01,0x02,0x04,0x00}, {0x20,0x54,0x54,0x54,0x78}, {0x7F,0x48,0x44,0x44,0x38}, {0x38,0x44,0x44,0x44,0x20},
    {0x38,0x44,0x44,0x48,0x7F}, {0x38,0x54,0x54,0x54,0x18}, {0x08,0x7E,0x09,0x01,0x02}, {0x0C,0x52,0x52,0x52,0x3E},
    {0x7F,0x08,0x04,0x04,0x78}, {0x00,0x44,0x7D,0x40,0x00}, {0x20,0x40,0x44,0x3D,0x00}, {0x7F,0x10,0x28,0x44,0x00},
    {0x00,0x41,0x7F,0x40,0x00}, {0x7C,0x04,0x18,0x04,0x78}, {0x7C,0x08,0x04,0x04,0x78}, {0x38,0x44,0x44,0x44,0x38},
    {0x7C,0x14,0x14,0x14,0x08}, {0x08,0x14,0x14,0x18,0x7C}, {0x7C,0x08,0x04,0x04,0x08}, {0x48,0x54,0x54,0x54,0x20},
    {0x04,0x3F,0x44,0x40,0x20}, {0x3C,0x40,0x40,0x20,0x7C}, {0x1C,0x20,0x40,0x20,0x1C}, {0x3C,0x40,0x30,0x40,0x3C},
    {0x44,0x28,0x10,0x28,0x44}, {0x0C,0x50,0x50,0x50,0x3C}, {0x44,0x64,0x54,0x4C,0x44}, {0x00,0x08,0x36,0x41,0x00},
    {0x00,0x00,0x7F,0x00,0x00}, {0x00,0x41,0x36,0x08,0x00}, {0x10,0x08,0x08,0x10,0x08},
};

static void PutTopBgrPixel(uint8_t *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b)
{
    uint32_t off;

    if (x < 0 || x >= 400 || y < 0 || y >= 240)
        return;
    off = ((uint32_t)x * 240u + (239u - (uint32_t)y)) * 3u;
    fb[off + 0u] = b;
    fb[off + 1u] = g;
    fb[off + 2u] = r;
}

static void DrawTopChineseText(uint8_t *fb, const uint8_t *font, size_t fontSize,
                               int startX, int startY, int maxX, int maxY,
                               const char *utf8, uint8_t r, uint8_t g, uint8_t b,
                               int *endYOut)
{
    int x = startX;
    int y = startY;
    const char *p = utf8 ? utf8 : "";
    uint32_t cp;

    while ((cp = CtrZh_NextUtf8Codepoint(&p)) != 0u)
    {
        int idx;
        int adv;

        if (cp == '\n')
        {
            x = startX;
            y += 16;
            if (y + 15 > maxY)
                break;
            continue;
        }
        if (cp == 0x3002u) /* 。 按窄句点显示 */
        {
            if (x + 6 > maxX)
            {
                x = startX;
                y += 16;
                if (y + 15 > maxY)
                    break;
            }
            PutTopBgrPixel(fb, x + 1, y + 9, r, g, b);
            PutTopBgrPixel(fb, x + 2, y + 9, r, g, b);
            PutTopBgrPixel(fb, x + 1, y + 11, r, g, b);
            PutTopBgrPixel(fb, x + 2, y + 11, r, g, b);
            PutTopBgrPixel(fb, x + 0, y + 10, r, g, b);
            PutTopBgrPixel(fb, x + 3, y + 10, r, g, b);
            x += 7;
            continue;
        }
        idx = (cp > 0x7Fu) ? CtrZh_CodepointToIndex(cp) : -1;
        if (idx >= 0 && ((size_t)(idx + 1) * CTR_ZH_GLYPH_BYTES <= fontSize))
        {
            const uint8_t *glyph = font + (size_t)idx * CTR_ZH_GLYPH_BYTES;

            adv = 12;
            if (x + adv > maxX)
            {
                x = startX;
                y += 16;
                if (y + 15 > maxY)
                    break;
            }
            for (int gy = 0; gy < 15; ++gy)
            {
                for (int gx = 0; gx < 12; ++gx)
                {
                    uint32_t off = (uint32_t)(((gy / 8) * 2 + gx / 8) * 16 + (gy % 8) * 2 + ((gx % 8) < 4));
                    uint8_t val = (glyph[off] >> (6 - 2 * (gx % 4))) & 3u;

                    if (val == 1u)
                        PutTopBgrPixel(fb, x + gx, y + gy, r, g, b);
                    else if (val == 2u)
                        PutTopBgrPixel(fb, x + gx, y + gy, (uint8_t)(r / 4u), (uint8_t)(g / 4u), (uint8_t)(b / 4u));
                }
            }
            x += adv;
            continue;
        }
        {
            uint8_t ascii = (cp >= 0x20u && cp <= 0x7Eu) ? (uint8_t)cp : '?';
            const uint8_t *cols = sFatalAscii5x7[ascii - 0x20u];

            adv = 6;
            if (x + adv > maxX)
            {
                x = startX;
                y += 16;
                if (y + 15 > maxY)
                    break;
            }
            for (int cx = 0; cx < 5; ++cx)
            {
                uint8_t bits = cols[cx];

                for (int cy = 0; cy < 7; ++cy)
                    if (bits & (1u << cy))
                        PutTopBgrPixel(fb, x + cx, y + 4 + cy, r, g, b);
            }
            x += adv;
        }
    }
    if (endYOut != NULL)
        *endYOut = y + 16;
}

static bool DrawFatalChineseScreen(const char *title, const char *detail)
{
    FILE *fp = CtrFs_OpenAsset("engine/fonts/chinese_normal.latfont");
    uint8_t *font = NULL;
    size_t expected = (size_t)CTR_ZH_GLYPH_COUNT * CTR_ZH_GLYPH_BYTES;
    uint8_t *fb;
    int y = 20;

    if (fp == NULL)
        return false;
    font = malloc(expected);
    if (font == NULL || fread(font, 1u, expected, fp) != expected)
    {
        free(font);
        fclose(fp);
        return false;
    }
    fclose(fp);

    gfxSetDoubleBuffering(GFX_TOP, false);
    fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    if (fb == NULL)
    {
        free(font);
        return false;
    }
    memset(fb, 0, 400u * 240u * 3u);
    DrawTopChineseText(fb, font, expected, 18, y, 384, 210, "Emerald 3DS", 240, 245, 250, &y);
    y += 8;
    DrawTopChineseText(fb, font, expected, 18, y, 384, 210, title, 255, 88, 88, &y);
    y += 8;
    DrawTopChineseText(fb, font, expected, 18, y, 384, 206, detail, 232, 236, 240, &y);
    DrawTopChineseText(fb, font, expected, 18, 214, 384, 234,
                       CTR_TEXT_ZH("Press START to exit.", "按 START 键退出。"),
                       120, 235, 160, NULL);
    free(font);
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
    return true;
}
#endif

/* Before the GPU compositor exists: a plain text screen on the top LCD that
 * tells the player what to do, until START. */
void CtrPlatform_ShowDataError(const char *title, const char *detail)
{
#if CTR_LANG_ZH_CN
    if (!DrawFatalChineseScreen(title, detail))
    {
        PrintConsole console;

        consoleInit(GFX_TOP, &console);
        consoleSelect(&console);
        consoleClear();
        printf("\x1b[2;2HEmerald 3DS\n\n\x1b[31m Game data pack missing or invalid.\x1b[0m\n\n");
        printf(" Re-run the builder and install\n /3ds/emerald3ds/emerald3ds.pak\n\n Press START to exit.");
    }
#else
    PrintConsole console;

    consoleInit(GFX_TOP, &console);
    consoleSelect(&console);
    consoleClear();
    printf("\x1b[2;2HEmerald 3DS\n\n\x1b[31m %s\x1b[0m\n\n", title);
    for (const char *line = detail; line && *line;)
    {
        const char *end = strchr(line, '\n');
        int length = end ? (int)(end - line) : (int)strlen(line);
        printf(" %.*s\n", length, line);
        line = end ? end + 1 : NULL;
    }
    printf("\n\n %s", CTR_TEXT("Press START to exit.",
                                "Press START to exit.",
                                "Appuie sur START pour quitter.",
                                "Premi START per uscire.",
                                "Aperte START para sair.",
                                "Press START to exit.",
                                "Press START to exit."));
#endif
    while (aptMainLoop())
    {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
    exit(EXIT_FAILURE);
}

void CtrPlatform_Fatal(const char *reason)
{
    CtrLog_Write(CTR_LOG_ERROR, "%s", reason);
    CtrLog_ShowFatal(reason);
    /* Keep the error visible and lifecycle responsive, without claiming PASS. */
    while (aptMainLoop())
    {
        hidScanInput();
        if (hidKeysDown() & KEY_START)
            break;
        gfxFlushBuffers();
        gfxSwapBuffers();
        gspWaitForVBlank();
    }
    exit(EXIT_FAILURE);
}

/* Marks along a stretch of game code (see port_platform.h): what each step of
 * a map load costs on the console, which an emulator cannot say. */
void Port_ProfileMark(const char *label)
{
    static uint64_t sLast;
    static unsigned sLogged;
    uint64_t now = svcGetSystemTick();
    float ms = sLast ? (float)((now - sLast) * 1000.0 / SYSCLOCK_ARM11) : 0.0f;

    sLast = now;
    /* Only map changes mark their steps: the frame profiler's flags. Those
     * of a walk across a map connection (fieldmap.c, field_camera.c) are a
     * crossing, played on screen; the rest are a warp's load, under a fade. */
    sTickFlags |= strncmp(label, "camera-", 7) == 0 || strcmp(label, "SaveMapView") == 0
                  || strcmp(label, "DrawWholeMapView") == 0 ? CTR_TICK_FLAG_CROSSING : CTR_TICK_FLAG_LOADING;
    if (ms >= 0.8f && ms < 200.0f && sLogged < 400)
    {
        ++sLogged;
        CtrLog_Write(CTR_LOG_VIDEO, "PROF %s %.1f ms", label, ms);
    }
}

/* Buckets along a path that runs every frame (the game's VBlank handler):
 * Port_ProfBegin starts the clock, Port_ProfAcc(name) charges the time since
 * the previous call to `name`; averaged and logged every 600 frames. */
#define PROF_BUCKETS 12
static struct { const char *name; uint64_t ticks; } sProf[PROF_BUCKETS];
static uint64_t sProfLast;
static unsigned sProfFrames;

void Port_ProfBegin(void)
{
    if (sProfFrames >= 600)
    {
        char text[256] = "";   /* no bucket named: logged empty, not garbage */
        size_t used = 0;

        for (unsigned i = 0; i < PROF_BUCKETS && sProf[i].name != NULL && used < sizeof(text) - 32; ++i)
        {
            used += (size_t)snprintf(text + used, sizeof(text) - used, " %s=%.2f", sProf[i].name,
                                     sProf[i].ticks * 1000.0 / SYSCLOCK_ARM11 / sProfFrames);
            sProf[i].ticks = 0;
        }
        CtrLog_Write(CTR_LOG_VIDEO, "PROF vblank handler (ms/frame):%s", text);
        sProfFrames = 0;
    }
    ++sProfFrames;
    sProfLast = svcGetSystemTick();
}

void Port_ProfAcc(const char *name)
{
    uint64_t now = svcGetSystemTick();

    for (unsigned i = 0; i < PROF_BUCKETS; ++i)
    {
        if (sProf[i].name == name || sProf[i].name == NULL)
        {
            sProf[i].name = name;
            sProf[i].ticks += now - sProfLast;
            break;
        }
    }
    sProfLast = now;
}
