#include <melee/gm/gmboot.c>
#include <melee/gm/gmevent.h>
#include <melee/lb/lbarchive.h>
#include <sysdolphin/baselib/archive.h>
#include <dolphin/card.h>
#include <dolphin/ai.h>
#include <dolphin/ar.h>
#include <dolphin/os/OSError.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/gxm.h>
#include <psp2/display.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysdolphin/baselib/synth.h>
#include <sysdolphin/baselib/hsd_393C.h>
#include <sysdolphin/baselib/id.h>

int vita_gx_boot_state(void);
int test_audio_driver(void);
#include <melee/gm/startup.inc>

static void report(const char* message)
{
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
    if (!log || fprintf(log, "%s\n", message) < 0 || fclose(log))
        sceKernelExitProcess(1);
}

static void fail(const char* where)
{
    char line[128];
    snprintf(line, sizeof(line), "NATIVE FAIL %s", where);
    report(line);
    sceKernelExitProcess(1);
}

_Static_assert(sizeof(GameModeState) == 0x18, "state ABI");
_Static_assert(sizeof(struct gmMainLib_8046B0F0_t) == 0x18, "GM ABI");
_Static_assert(sizeof(HSD_Archive) == 0x44, "archive ABI");

// Convert only archive metadata and pointer slots. Typed payloads remain BE.
static void prepare_archive(u32* words, size_t size)
{
    for (unsigned i = 0; i < 5; ++i) words[i] = __builtin_bswap32(words[i]);
    u32 bytes = words[1], reloc = words[2], roots = words[3];
    uint64_t end = 32ULL + bytes + 4ULL * reloc + 8ULL * roots;
    if (words[0] != size || bytes < 4 || bytes % 4 || words[4] || end >= size)
        fail("archive header");
    u32* data = words + 8;
    u32* table = data + bytes / 4;
    for (unsigned i = 0; i < reloc + 2 * roots; ++i)
        table[i] = __builtin_bswap32(table[i]);
    for (unsigned i = 0; i < reloc; ++i) {
        if (table[i] % 4 || table[i] > bytes - 4) fail("relocation offset");
        u32* slot = data + table[i] / 4;
        *slot = __builtin_bswap32(*slot);
        if (*slot >= bytes) fail("relocation target");
    }
    for (unsigned i = 0; i < roots; ++i) {
        u32* entry = table + reloc + 2 * i;
        if (entry[0] >= bytes || entry[1] >= size - end ||
            !memchr((u8*) words + end + entry[1], 0, size - end - entry[1]))
            fail("public symbol");
    }
}

static void check_archive(const char* path, const char* const* names, unsigned count)
{
    DVDFileInfo file = {0};
    if (!DVDFastOpen(DVDConvertPathToEntrynum(path), &file)) fail(path);
    long size = file.length;
    if (size < 32 || size > 4 * 1024 * 1024) fail(path);
    void* buffer = malloc(size);
    if (!buffer || DVDReadPrio(&file, buffer, size, 0, 2) != size) fail(path);
    prepare_archive(buffer, size);
    HSD_Archive archive;
    lbArchive_InitializeDAT(&archive, buffer, size);
    for (unsigned i = 0; i < archive.header.nb_reloc; ++i) {
        u32 target = *(u32*) (archive.data + archive.reloc_info[i].offset);
        if (target - (uintptr_t) archive.data >= archive.header.data_size) fail(path);
    }
    for (unsigned i = 0; i < count; ++i) {
        void* address;
        lbArchive_LoadSections(&archive, &address, names[i], (void**) NULL);
        if (!address) fail(names[i]);
    }
    free(buffer);
}

static unsigned fired;
static unsigned callbacks;
static u32 retrace_id;

static void before_retrace(u32 count)
{
    if (callbacks % 2 || count == retrace_id) fail("pre-retrace order");
    retrace_id = count;
    ++callbacks;
}

static void after_retrace(u32 count)
{
    if (!(callbacks % 2) || count != retrace_id) fail("post-retrace order");
    ++callbacks;
}

static volatile sig_atomic_t received;
static void observe_error(OSError error, OSContext* ctx, ...)
{
    if (ctx && ctx->lr && ctx->gpr[13]) received = error;
}

static void check_startup(void)
{
    void *lo, *hi;
    HSD_GetNextArena(&lo, &hi);
    u32 used = arena_size - ((uintptr_t) hi - (uintptr_t) lo);
    u32 reserved = 0x2000 + 2 * 640 * 480 * 2 + 0x40000 + HSD_DEFAULT_AUDIO_SIZE;
    // Four 12-byte release heap descriptors, rounded up to 32-byte alignment.
    if (used != reserved + 64 || OSGetArenaLo() != hi)
        fail("XFB/FIFO/heap allocation");
    int audio = HSD_Synth_804D6018, main_heap = HSD_GetHeap();
    if (audio < 0 || main_heap < 0 || audio == main_heap || main_heap != __OSCurrHeap)
        fail("heap handles");
    long free_audio = OSCheckHeap(audio), free_main = OSCheckHeap(main_heap);
    void* a = OSAllocFromHeap(audio, 256);
    void* b = OSAlloc(1024);
    if (!a || !b || (uintptr_t) a >= (uintptr_t) lo || (uintptr_t) b < (uintptr_t) lo ||
        (uintptr_t) b >= (uintptr_t) hi || OSCheckHeap(audio) >= free_audio ||
        OSCheckHeap(main_heap) >= free_main) fail("heap isolation");
    OSFree(b);
    OSFreeToHeap(audio, a);
    if (OSCheckHeap(audio) != free_audio || OSCheckHeap(main_heap) != free_main)
        fail("heap release");
    for (int i = 0; i < 16; ++i) {
        OSErrorHandler old = OSSetErrorHandler(i, observe_error);
        if (!!old != (i != 4 && i != 7 && i != 8 && i != 9)) fail("error registration");
        if (i == OS_ERROR_PROGRAM && (raise(SIGILL) || received != i)) fail("signal routing");
        if (OSSetErrorHandler(i, old) != observe_error) fail("error restore");
    }
    s32 before, after;
    hsd_80393E34(NULL, &before);
    OSReport("GXM context ready\n");
    hsd_80393E34(NULL, &after);
    if (after != before + 1) fail("HSD report buffer");
}

static void alarm_fired(OSAlarm* alarm, OSContext* context)
{
    ++fired;
}

static unsigned transfers;
static void transferred(ARQRequest* request)
{
    if (request->owner != transfers + 1) fail("ARQ completion order");
    ++transfers;
}

static void check_audio(void)
{
    if (!AICheckInit() || AIGetDSPSampleRate() != AI_SAMPLERATE_32KHZ)
        fail("audio port initialization");
    AISetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    AISetDSPSampleRate(AI_SAMPLERATE_32KHZ);
    if (!ARCheckInit() || ARGetSize() != 0x1000000 || ARQGetChunkSize() != 4096)
        fail("ARAM setup");
    int bank_size = test_audio_driver();
    if (bank_size < 0) fail("AX driver free list");
    if (bank_size != 6248864) {
        char message[64];
        snprintf(message, sizeof(message), "bank size %d", bank_size);
        fail(message);
    }
    static u8 src[4128] __attribute__((aligned(32)));
    static u8 dst[sizeof(src)] __attribute__((aligned(32)));
    for (unsigned i = 0; i < sizeof(src); ++i) src[i] = (u8) (i * 7 + 1);
    u32 block = ARAlloc(sizeof(src)), size;
    ARQRequest write, read;
    BOOL level = OSDisableInterrupts();
    ARQPostRequest(&write, 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_LOW,
                   (u32) src, block, sizeof(src), transferred);
    if (transfers) fail("premature ARQ completion");
    OSRestoreInterrupts(level);
    ARQPostRequest(&read, 2, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH,
                   block, (u32) dst, sizeof(dst), transferred);
    if (block != ARGetBaseAddress() || transfers != 2 || memcmp(src, dst, sizeof(src)) ||
        ARFree(&size) != block || size != sizeof(src)) fail("ARAM round trip");
}

static void check_components(void)
{
    if (*HSD_RandSeedPtr == 1) fail("HSD random seed");
    if (!vita_gx_boot_state()) fail("GX light and vertex state");
    if (HSD_SetInitParameter(HSD_INIT_HEAP_MAX_NUM, 4)) fail("HSD initialization incomplete");
    HSD_ObjAllocData* pool = HSD_IDGetAllocData();
    if (pool->size != sizeof(IDEntry) || pool->used) fail("ID pool");
    HSD_IDInsertToTable(NULL, 1, HSD_VIGetXFBPtr(0));
    HSD_IDInsertToTable(NULL, 102, HSD_VIGetXFBPtr(1));
    HSD_IDRemoveByIDFromTable(NULL, 1);
    if (pool->used != 1 || HSD_IDGetData(1, NULL) ||
        HSD_IDGetData(102, NULL) != HSD_VIGetXFBPtr(1)) fail("ID collision");
    HSD_IDRemoveByIDFromTable(NULL, 102);
    if (pool->used || HSD_IDGetData(102, NULL)) fail("ID release");
    if (HSD_VIGetNbXFB() != 2 || HSD_VIData.perf.frame_period != 60 ||
        !HSD_VIGetVIStatus()->black || HSD_VIGetXFBPtr(2) ||
        HSD_VIData.xfb[0].status != HSD_VI_XFB_FREE ||
        HSD_VIData.xfb[1].status != HSD_VI_XFB_FREE) fail("HSD VI state");
    const u8* first = HSD_VIGetXFBPtr(0);
    const u8* second = HSD_VIGetXFBPtr(1);
    if (!first || second != first + 640 * 480 * 2) fail("XFB layout");
    for (unsigned i = 0; i < 640 * 480 * 2; i += 2)
        if (first[i] != 16 || first[i + 1] != 128 || second[i] || second[i + 1])
            fail("initial XFB copy");
}

static void check_swap(void)
{
    // Exercise copy-before-clear and the original two-buffer queue, not a game scene.
    if (HSD_VISetUserGXDrawDoneCallback(HSD_VIDrawDoneXFB)) fail("initial draw callback");
    HSD_VIStatus* vi = HSD_VIGetVIStatus();
    vi->clear_clr = (GXColor) { 255, 0, 0, 255 };
    HSD_VICopyXFBAsync(HSD_RP_SCREEN);
    vi->clear_clr = (GXColor) { 0 };
    HSD_VICopyXFBAsync(HSD_RP_SCREEN);
    if (HSD_VIData.drawdone.waiting || HSD_VIData.xfb[0].status != HSD_VI_XFB_NEXT ||
        HSD_VIData.xfb[1].status != HSD_VI_XFB_DRAWDONE) fail("draw completion");
    const u8* first = HSD_VIGetXFBPtr(0);
    const u8* second = HSD_VIGetXFBPtr(1);
    if (first[0] != 16 || second[0] != 82 || second[1] != 90 ||
        second[2] != 82 || second[3] != 240) fail("copy before clear");
    HSD_VIWaitXFBFlush();
    if (HSD_VIData.xfb[0].status != HSD_VI_XFB_FREE ||
        HSD_VIData.xfb[1].status != HSD_VI_XFB_DISPLAY) fail("display ownership");
    SceDisplayFrameBuf frame = { .size = sizeof(frame) };
    if (sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.width != 960 || frame.height != 544 ||
        frame.pitch != 960 || ((u32*) frame.base)[272 * frame.pitch + 480] != 0)
        fail("black VI scanout");
    void* old = frame.base;
    HSD_VISetBlack(false);
    HSD_VICopyXFBAsync(HSD_RP_SCREEN);
    HSD_VIWaitXFBFlush();
    if (HSD_VIData.xfb[0].status != HSD_VI_XFB_DISPLAY ||
        HSD_VIData.xfb[1].status != HSD_VI_XFB_FREE ||
        sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.base == old || frame.pitch != 960 ||
        ((u32*) frame.base)[272 * frame.pitch + 480] != 0xff000000u ||
        ((u32*) frame.base)[272 * frame.pitch] != 0) fail("unblanked XFB scanout");
    if (HSD_VISetUserGXDrawDoneCallback(NULL) != HSD_VIDrawDoneXFB) fail("draw callback");
}

int main(void)
{
    report("NATIVE START");
    startup();
    check_startup();
    check_components();
    check_audio();
    if (DbLevel != DbLKind_Master || !arena_size) fail("launch settings");
    OSAlarm alarm;
    OSCreateAlarm(&alarm);
    OSSetAlarm(&alarm, OSMillisecondsToTicks(1), alarm_fired);
    OSTime before = OSGetTime();
    u32 retrace = VIGetRetraceCount();
    if (HSD_VISetUserPreRetraceCallback(before_retrace) ||
        HSD_VISetUserPostRetraceCallback(after_retrace))
        fail("initial retrace callbacks");
    VIWaitForRetrace();
    VIWaitForRetrace();
    if (callbacks != 4 || HSD_VISetUserPreRetraceCallback(NULL) != before_retrace ||
        HSD_VISetUserPostRetraceCallback(NULL) != after_retrace) fail("retrace callbacks");
    if (fired != 1) fail("alarm");
    PADStatus pads[PAD_MAX_CONTROLLERS];
    PADRead(pads);
    PADClamp(pads);
    if (OSGetTime() <= before || VIGetRetraceCount() == retrace || pads[0].err ||
        !CARDProbe(0) || CARDProbe(1) || DVDConvertPathToEntrynum("/usa.ini") < 0 ||
        DVDConvertPathToEntrynum("/develop.ini") >= 0) fail("startup services");
    check_swap();
    report("NATIVE STARTUP HSD components XFB swap ARQ AI banks AX list");
    // Invoke the actual callback in isolation, not a substitute scene registry.
    struct loadData data;
    GameModeState state = { .info.enter_data = &data };
    for (int skip = 0; skip <= 1; ++skip) {
        memset(&data, 0xff, sizeof(data));
        gmMainLib_8046B0F0.skip_intro = skip;
        gm_801BF708(1);
        bootOnLoad(&state);
        if (data.x0 || data.x4 || data.mode_id != (skip ? GM_TITLE : GM_OPENING_MV) ||
            gm_801BF718() != skip) fail("bootOnLoad");
    }
    static const char* const menu[] = {
#include <menu-roots.inc>
    };
    check_archive("LbMcGame.usd", (const char*[]){"MemCardIconData"}, 1);
    check_archive("NtMemAc.usd", (const char*[]){"ScNtcCommon_scene_data"}, 1);
    check_archive("MnMaAll.usd", menu, sizeof(menu) / sizeof(*menu));
    check_archive("SdMenu.usd", (const char*[]){"SIS_MenuData"}, 1);
    check_archive("SdToy.dat", (const char*[]){"SIS_ToyData"}, 1);
    report("NATIVE ARCHIVES ready");
    // No scenes submitted. Stock Vita3K hangs destroying an unused context;
    // drain the queue and let process exit reclaim the process-wide GXM state.
    if (sceGxmDisplayQueueFinish() < 0) fail("display queue");
    AIReset();
    report("NATIVE PASS boot-dependencies");
    sceKernelExitProcess(0);
    return 0;
}
