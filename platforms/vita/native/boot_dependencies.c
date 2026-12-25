#include <melee/gm/gmboot.c>
#include <melee/gm/gmevent.h>
#include <melee/lb/lbarchive.h>
#include <melee/lb/lbcardnew.h>
#include <melee/ty/toy.h>
#include <sysdolphin/baselib/archive.h>
#include <dolphin/card.h>
#include <dolphin/ai.h>
#include <dolphin/ax.h>
#include "audio_startup.h"
#include "display_copy.h"
#include <dolphin/ar.h>
#include <dolphin/os/OSError.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/gxm.h>
#include <psp2/display.h>
#include <psp2/ctrl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sysdolphin/baselib/synth.h>
#ifdef DIRECT_NOTICE
#include "notice.h"
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <melee/gm/gm_1601.h>
#include <melee/ty/forward.h>
#include <melee/gm/gmopening.h>
#include <melee/mn/mnmain.h>
#include <melee/gr/grdatfiles.h>
#include <melee/gr/ground.h>
#include <melee/gr/stage.h>
#include <melee/gr/types.h>
#include <melee/it/it_3F14.h>
#include <melee/it/item.h>
#include <melee/mp/types.h>
#include <melee/mp/mplib.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/spline.h>
#include <sysdolphin/baselib/wobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/mobj.h>
#include <melee/lb/lbdvd.h>
#include <melee/lb/types.h>
#include <melee/pl/player.h>
#include <melee/pl/types.h>
#include <sysdolphin/baselib/particle.h>
#endif
#include <sysdolphin/baselib/hsd_393C.h>
#include <sysdolphin/baselib/id.h>

int vita_gx_boot_state(void);
int test_audio_driver(void);
int test_driver_ticks(void);
int test_bank_bytes(void);
int test_sem(void);
int test_group(int bank, int entry, int first, int count, int bytes);
void vita_launch(int argc, char** argv);
#include <melee/gm/startup.inc>

static void write_report(const char* message)
{
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
    if (!log || fprintf(log, "%s\n", message) < 0 || fclose(log))
        sceKernelExitProcess(1);
}

#ifdef DIRECT_NOTICE
// A single outstanding snapshot bounds both memory and storage backlog.
static struct {
    SceUID ready, done;
    bool pending;
    uint64_t begin, end;
    char text[16384];
} telemetry;
static struct {
    bool active;
    unsigned used, lost;
    char text[sizeof(telemetry.text)];
} deferred;

static int telemetry_worker(SceSize size, void* args)
{
    for (;;) {
        if (sceKernelWaitSema(telemetry.ready, 1, NULL) < 0) sceKernelExitProcess(1);
        telemetry.begin = sceKernelGetProcessTimeWide();
        write_report(telemetry.text);
        telemetry.end = sceKernelGetProcessTimeWide();
        if (sceKernelSignalSema(telemetry.done, 1) < 0) sceKernelExitProcess(1);
    }
}

static void flush_report(void)
{
    if (!telemetry.pending) return;
    if (sceKernelWaitSema(telemetry.done, 1, NULL) < 0) sceKernelExitProcess(1);
    telemetry.pending = false;
}

static void queue_report(const char* first, const char* second, uint64_t peak_end, unsigned peak)
{
    uint64_t before = sceKernelGetProcessTimeWide();
    if (!telemetry.ready) {
        telemetry.ready = sceKernelCreateSema("Log ready", 0, 0, 1, NULL);
        telemetry.done = sceKernelCreateSema("Log done", 0, 0, 1, NULL);
        SceUID id = sceKernelCreateThread("Live log", telemetry_worker, 0x10000100, 0x10000, 0, 0, NULL);
        if (telemetry.ready < 0 || telemetry.done < 0 || id < 0 ||
            sceKernelStartThread(id, 0, NULL) < 0) sceKernelExitProcess(1);
    }
    flush_report();
    unsigned wait = sceKernelGetProcessTimeWide() - before;
    uint64_t left = peak_end - peak, right = peak_end;
    if (left < telemetry.begin) left = telemetry.begin;
    if (right > telemetry.end) right = telemetry.end;
    int n = snprintf(telemetry.text, sizeof(telemetry.text),
                     "%s prev_write_us=%u log_wait_us=%u peak_write_us=%u deferred=%d\n%s",
                     first, (unsigned)(telemetry.end - telemetry.begin), wait,
                     right > left ? (unsigned)(right-left) : 0, deferred.active, second);
    if (n < 0 || (size_t)n >= sizeof(telemetry.text)) sceKernelExitProcess(1);
    if (deferred.active) {
        if (deferred.used + n + 64 >= sizeof(deferred.text)) {
            ++deferred.lost;
            return;
        }
        memcpy(deferred.text + deferred.used, telemetry.text, n);
        deferred.used += n;
        deferred.text[deferred.used++] = '\n';
        if (!live_css) telemetry.begin = telemetry.end = 0;
        return;
    }
    if (sceKernelSignalSema(telemetry.ready, 1) < 0) sceKernelExitProcess(1);
    telemetry.pending = true;
}

static void submit_deferred(void)
{
    flush_report();
    memcpy(telemetry.text, deferred.text, deferred.used);
    snprintf(telemetry.text + deferred.used, sizeof(telemetry.text) - deferred.used,
             "LIVE deferred bytes=%u lost=%u", deferred.used, deferred.lost);
    deferred.active = false;
    deferred.used = deferred.lost = 0;
    if (sceKernelSignalSema(telemetry.ready, 1) < 0) sceKernelExitProcess(1);
    telemetry.pending = true;
}
#endif

static void report(const char* message)
{
#ifdef DIRECT_NOTICE
    flush_report();
#endif
    write_report(message);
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

static DVDFileInfo* completed_read;

static void archive_read(s32 bytes, DVDFileInfo* file)
{
    if (completed_read || bytes != file->length || file->cb.transferredSize != bytes)
        fail("DVD completion");
    completed_read = file;
}

static void check_archive(const char* path, const char* const* names, unsigned count)
{
    DVDFileInfo file = {0};
    if (!DVDFastOpen(DVDConvertPathToEntrynum(path), &file)) fail(path);
    long size = file.length;
    if (size < 32 || size > 4 * 1024 * 1024) fail(path);
    void* buffer = malloc(size);
    BOOL level = OSDisableInterrupts();
    if (!buffer || !DVDReadAsyncPrio(&file, buffer, size, 0, archive_read, 2) ||
        completed_read) fail(path);
    OSRestoreInterrupts(level);
    if (completed_read != &file) fail("DVD completion order");
    completed_read = NULL;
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

static void next_audio_frame(void)
{
    OSTime limit = OSGetTime() + OSSecondsToTicks(1);
    u32 before = vita_audio_frames();
    int ticks = test_driver_ticks();
    while (before == vita_audio_frames()) {
        if (OSGetTime() >= limit) fail("AX frame timeout");
        vita_audio_poll();
    }
    if (test_driver_ticks() != ticks + 1) fail("AX driver clock");
}

static void check_pcm(u32 block)
{
    static u8 pcm[320] __attribute__((aligned(32)));
    for (int i = 0; i < 160; ++i) {
        s16 value = (i % 32 - 16) * 64;
        pcm[2 * i] = value >> 8;
        pcm[2 * i + 1] = value;
    }
    ARQRequest request;
    ARQPostRequest(&request, 3, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_HIGH,
                   (u32) pcm, block, sizeof(pcm), transferred);
    if (transfers != 3) fail("PCM upload");
    for (int i = 0; i < 8; ++i) next_audio_frame();
    BOOL level = OSDisableInterrupts();
    AXVPB* voice = AXAcquireVoice(1, NULL, 0);
    if (!voice) fail("AX voice allocation");
    u32 start = block / 2, end = start + 159;
    AXPBADDR addr = { 0, 10, 0, 0, end >> 16, end, start >> 16, start };
    AXPBMIX mix = { .vL = 0x8000, .vR = 0x4000, .vAuxAL = 0x8000, .vAuxBR = 0x8000 };
    AXPBVE envelope = { 0x8000, 0 };
    AXSetVoiceAddr(voice, &addr);
    AXSetVoiceSrcType(voice, AX_SRC_TYPE_NONE);
    AXSetVoiceMix(voice, &mix);
    AXSetVoiceVe(voice, &envelope);
    AXSetVoiceState(voice, 1);
    u32 before = vita_audio_frames();
    OSRestoreInterrupts(level);
    if (before == vita_audio_frames()) next_audio_frame();
    const s16* output = vita_audio_last();
    for (int i = 0; i < 160; ++i) {
        int expected = (i % 32 - 16) * 64;
        if (output[2 * i] != expected || output[2 * i + 1] != expected / 2)
            fail("AX stereo samples");
    }
    next_audio_frame();
    if (voice->pb.state || vita_audio_last() == output) fail("AX end or rotation");
    for (int i = 0; i < 320; ++i)
        if (vita_audio_last()[i]) fail("AX stale sample");
    OSTime start_time = OSGetTime();
    int reverb = -1, delay = -1;
    for (int i = 0; i < 80; ++i) {
        next_audio_frame();
        int frame = vita_audio_frames() - before - 1;
        for (int j = 0; j < 160; ++j) {
            if (reverb < 0 && vita_audio_last()[2 * j]) reverb = frame;
            if (delay < 0 && vita_audio_last()[2 * j + 1]) delay = frame;
        }
    }
    int us = OSTicksToMicroseconds(OSGetTime() - start_time);
    char message[96];
    // Two AX return buffers plus 11 frames to the first comb tap and
    // (310 - 5) / 5 frames in the right-channel delay line.
    if (reverb != 13 || delay != 63) {
        snprintf(message, sizeof(message), "AXFX first returns %d %d", reverb, delay);
        fail(message);
    }
    snprintf(message, sizeof(message), "NATIVE AX PCM16 reverb delay 80 callbacks in %d us", us);
    report(message);
    if (us < 300000 || us > 800000) fail("AX callback cadence");
    AIStopDMA();
    AXFreeVoice(voice);
}

static void check_banks(void)
{
    static const struct {
        const char* name;
        int bank, first, count, bytes;
    } groups[] = {
        { "/audio/us/main.ssm", 0, 0, 246, 2045824 },
        { "/audio/us/nr_name.ssm", 1, 1476, 52, 335552 },
        { "/audio/us/pokemon.ssm", 1, 246, 44, 494464 },
        { "/audio/us/end.ssm", 1, 1533, 1, 1536 },
        { "/audio/us/nr_title.ssm", 2, 290, 5, 153024 },
    };
    if (!test_sem() || HSD_SynthSFXGetPendingLoadCount()) fail("SEM or pending SSM");
    static u8 chunk[16384] __attribute__((aligned(32)));
    for (unsigned i = 0; i < ARRAY_SIZE(groups); ++i) {
        const typeof(*groups)* g = &groups[i];
        int entry = DVDConvertPathToEntrynum(g->name);
        int base = test_group(g->bank, entry, g->first, g->count, g->bytes);
        DVDFileInfo file;
        if (entry < 0 || base < 0 || !DVDFastOpen(entry, &file) || file.length < g->bytes)
            fail(g->name);
        int start = file.length - g->bytes;
        for (int j = 0; j < g->bytes; j += sizeof(chunk)) {
            int n = g->bytes - j;
            if (n > sizeof(chunk)) n = sizeof(chunk);
            if (DVDReadPrio(&file, chunk, n, start + j, 2) != n ||
                memcmp(chunk, vita_aram() + base + j, n)) fail(g->name);
        }
        if (!DVDClose(&file)) fail("SSM close");
    }
}

static void check_audio(void)
{
    if (!AICheckInit() || AIGetDSPSampleRate() != AI_SAMPLERATE_32KHZ)
        fail("audio port initialization");
    if (!ARCheckInit() || ARGetSize() != 0x1000000 || ARQGetChunkSize() != 4096)
        fail("ARAM setup");
    if (test_audio_driver() < 0) fail("AX driver free list or effects");
    int bank_size = test_bank_bytes();
    if (bank_size != 6248864) {
        char message[64];
        snprintf(message, sizeof(message), "bank size %d", bank_size);
        fail(message);
    }
    static u8 src[4128] __attribute__((aligned(32)));
    static u8 dst[sizeof(src)] __attribute__((aligned(32)));
    for (unsigned i = 0; i < sizeof(src); ++i) src[i] = (u8) (i * 7 + 1);
    u32 block = ARAlloc(sizeof(src)), size;
    uintptr_t lo, hi;
    lbMemory_800154BC(&lo, &hi);
    if (lo != block || hi != ARGetSize()) fail("LB ARAM range");
    ARQRequest write, read;
    BOOL level = OSDisableInterrupts();
    ARQPostRequest(&write, 1, ARQ_TYPE_MRAM_TO_ARAM, ARQ_PRIORITY_LOW,
                   (u32) src, block, sizeof(src), transferred);
    if (transfers) fail("premature ARQ completion");
    OSRestoreInterrupts(level);
    ARQPostRequest(&read, 2, ARQ_TYPE_ARAM_TO_MRAM, ARQ_PRIORITY_HIGH,
                   block, (u32) dst, sizeof(dst), transferred);
    if (block != ARGetBaseAddress() + 0x500 + bank_size + 0x30000 ||
        transfers != 2 || memcmp(src, dst, sizeof(src))) fail("ARAM round trip");
    check_pcm(block);
    check_banks();
    if (ARFree(&size) != block || size != sizeof(src)) fail("ARAM release");
    AISetDSPSampleRate(AI_SAMPLERATE_48KHZ);
    AISetDSPSampleRate(AI_SAMPLERATE_32KHZ);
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
        HSD_VIGetVIStatus()->black || HSD_VIGetXFBPtr(2) ||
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
    if (HSD_VISetUserGXDrawDoneCallback(HSD_VIDrawDoneXFB) != HSD_VIDrawDoneXFB)
        fail("initial draw callback");
    HSD_VISetBlack(true);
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

static int card_callbacks;

static void card_done(s32 chan, s32 result)
{
    if (chan || result != CARD_RESULT_READY) fail("card callback");
    ++card_callbacks;
}

static void wait_card(int result)
{
    if (result || card_callbacks) fail("card submission");
    OSRestoreInterrupts(OSDisableInterrupts());
    if (card_callbacks != 1) fail("card completion");
    card_callbacks = 0;
}

static void check_card(void)
{
    static u8 work[CARD_WORKAREA_SIZE] __attribute__((aligned(32)));
    static u8 sector[CARD_SYSTEM_BLOCK_SIZE] __attribute__((aligned(32)));
    CARDFileInfo file;
    char name[] = "native-card-test";
    lbCardNew_AllocWorkArea();
    if (lb_8001B7E0(0, name, NULL, NULL, NULL) != LbCardResult_NoFile)
        fail("LB empty card");
    wait_card(CARDMountAsync(0, work, NULL, card_done));
    wait_card(CARDCreateAsync(0, name, sizeof(sector), &file, card_done));
    for (unsigned i = 0; i < sizeof(sector); ++i) sector[i] = (u8) (i ^ (i >> 8));
    wait_card(CARDWriteAsync(&file, sector, sizeof(sector), 0, card_done));
    if (CARDClose(&file) || CARDUnmount(0)) fail("card unmount");
    wait_card(CARDMountAsync(0, work, NULL, card_done));
    if (CARDOpen(0, name, &file) ||
        CARDReadAsync(&file, sector, sizeof(sector), CARD_READ_SIZE, card_done) != CARD_RESULT_LIMIT)
        fail("card open or bounds");
    memset(sector, 0, sizeof(sector));
    wait_card(CARDReadAsync(&file, sector, sizeof(sector), 0, card_done));
    for (unsigned i = 0; i < sizeof(sector); ++i)
        if (sector[i] != (u8) (i ^ (i >> 8))) fail("card data");
    if (CARDClose(&file)) fail("card close");
    wait_card(CARDDeleteAsync(0, name, card_done));
    if (CARDOpen(0, name, &file) != CARD_RESULT_NOFILE || CARDUnmount(0))
        fail("card delete");
}

static void check_defaults(void)
{
    if (!lbLang_IsSavedLanguageUS() || *(u32*) gmMainLib_GetPowerCount() != 1 ||
        *gmMainLib_GetTrophyCount() || *(u16*) gmMainLib_GetTrophyCategoryFlags())
        fail("save defaults");
    for (int i = 0; i < GM_NAMETAG_BANK_COUNT * GM_NAMETAG_BANK_SIZE; ++i) {
        struct NameTagData* data = GetPersistentNameData(i);
        if (!data->rumble_enabled || data->namedata[0]) fail("name defaults");
    }
    // Poison only the scratch state after startup and verify the reset's exact write set.
    VitaToyStorage saved = vita_toy;
    memset(&vita_toy, 0xa5, sizeof(vita_toy));
    Toy_80311960();
    for (unsigned i = 0; i < sizeof(vita_toy); ++i) {
        int cleared = i == 0x197 || (i >= 0x19a && i < 0x3ee);
        if (((u8*) &vita_toy)[i] != (cleared ? 0 : 0xa5)) fail("trophy reset bounds");
    }
    vita_toy = saved;
}

#ifdef TEST_DISPATCH
#include <melee/gm/gmscmemcard.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/gobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/fobj.h>
unsigned test_init_count;
int test_ticks;
static unsigned presents, over20;
struct FrameCosts costs;
static struct FrameCosts measured;
static unsigned audio_start, audio_frames;
static uint64_t first, last, longest;

#ifdef DIRECT_NOTICE
int card_route = 3;
bool live_css;
bool css_stress;
static int route_capture;
unsigned card_buttons;
static struct GameCache demo_cache;
static unsigned demo_start;
static unsigned live_start;
static bool probe_requested, scripted_start, scripted_menu;

void opening_codec(int stage, int code)
{
    char line[120];
    snprintf(line, sizeof(line), "LIVE codec=%s stage=%d raw=%08x",
             stage ? "TurboJPEG fallback" : "SceJpeg", stage, (unsigned)code);
    report(line);
}

void live_title(void)
{
    if (live_start) return;
    live_start = presents;
    if (live_css) css_read_frame();
    report(gm_GetCurrentGameMode() == GM_TITLE ? "LIVE title skip" : "LIVE title natural");
}
static uint64_t demo_first, demo_last, demo_worst, demo_window, demo_recent[30];
static unsigned demo_frames;
const PreloadCache* test_demo_cache(void);

void test_demo_preload(void)
{
    if (card_route >= 10 && gm_GetCurrentGameMode() == GM_TITLE && !demo_start) {
        demo_start = presents;
        demo_frames = 0;
        report("MENU GS_TITLE");
        return;
    }
    if ((card_route != 8 && card_route != 9) || demo_start) fail("unexpected demo preload");
    demo_cache = lbDvd_GetPreloadCacheScene()->game_cache;
    demo_start = presents;
    report(card_route == 8 ? "DEMO GS_TITLE preload requested" : "DEMO opening preload requested");
}

static void check_stage_tree(HSD_JObj* joint, unsigned* joints, unsigned* draws)
{
    for (; joint; joint = joint->next) {
        if (++*joints > 64) fail("demo stage joint chain");
        for (HSD_DObj* draw = joint->u.dobj; draw; draw = draw->next) {
            if (++*draws > 34 || !draw->pobj || !draw->mobj || !draw->mobj->tobj ||
                !draw->mobj->tobj->imagedesc)
                fail("demo stage draw");
            HSD_TObj* tex = draw->mobj->tobj;
            if (!stage_texture_ready(tex)) fail("demo stage texture upload");
            if (tex->imagedesc->format == GX_TF_C8 && (!tex->tlut || tex->tlut->n_entries != 256))
                fail("demo stage palette");
        }
        check_stage_tree(joint->child, joints, draws);
    }
}

__attribute__((noreturn)) void test_demo_entry(StartMeleeData* md)
{
    uint64_t setup = sceKernelGetProcessTimeWide();
    if (!demo_start || demo_frames < 31 || (card_route == 8 && demo_frames < 600) ||
        gm_GetCurrentGameMode() != GM_OPENING_MV || gm_GetCurrentSceneIndex() != 1 ||
        (card_route == 9 && gm_804D67EC != 6130) || !title_draws || !background_draws || !md ||
        md->rules.stkind != demo_cache.stkind || md->rules.game_speed != 1.0f ||
        !md->rules.disable_pausing || md->rules.timer_enabled || md->rules.time_limit ||
        !md->rules.on_match_start)
        fail("demo title timeout or rules");
    for (int i = 0; i < 4; ++i) {
        if (md->players[i].ckind != demo_cache.entries[i].char_id ||
            md->players[i].color != demo_cache.entries[i].color ||
            md->players[i].slot_type != Gm_PKind_Cpu || md->players[i].cpu_level != 9 ||
            md->players[i].cpu_kind != 4 || Player_GetPlayerSlotType(i) != Gm_PKind_Cpu ||
            Player_GetPlayerCharacter(i) != md->players[i].ckind ||
            Player_GetCostumeId(i) != md->players[i].color ||
            Player_GetCpuLevel(i) != 9 || Player_GetCpuType(i) != 4)
            fail("demo CPU selection");
    }
    if (Player_GetPlayerSlotType(4) != Gm_PKind_NA || Player_GetPlayerSlotType(5) != Gm_PKind_NA)
        fail("extra demo players");
    if (!pl_804D6470 || pl_804D6470->x0 != 2.5f || pl_804D6470->x180 != 90.0f)
        fail("player common data");
    if (psNumCmdList[0] != 592 || psNumCmdList[31] != 31005 ||
        psFormGroupArray[0] != 36 || psFormGroupArray[31] != 1 ||
        !ptclref_804D0E5C[0][591] || !ptclref_804D0E5C[31][31004])
        fail("demo particle banks");
    char line[160];
    UnkArchiveStruct* slot = grDatFiles_GetArchive();
    UnkStageDat* map = slot->unk4;
    MapCollData* coll = stage_info.coll_data;
    GroundParam* param = stage_info.param;
    if (!slot->unk0 || !map || !coll || !param ||
        stage_info.grkind != Stage_8022519C(md->rules.stkind) ||
        !stage_info.on_touch_line || !stage_info.on_check_shadow_render ||
        map->count <= 0 || map->unkC <= 0 || coll->vert_count <= 0 ||
        coll->line_count <= 0 || coll->joint_count <= 0 ||
        !stage_info.map_ptcl || !stage_info.map_texg || psNumCmdList[64] <= 30000 ||
        !ptclref_804D0E5C[64][30000] || !psFormGroupArray[64])
        fail("demo stage activation");
    for (int i = 0; i < map->unk2C; ++i)
        if (map->unk28[i] && !(map->unk28[i]->rendermode & RENDER_SHADOW))
            fail("demo shadow material");
    int row = 0;
    while (row < param->stage_param_count && param->stage_params[row].stkind != md->rules.stkind)
        ++row;
    if (row == param->stage_param_count) fail("demo stage parameters");
    for (unsigned i = 0; i < ARRAY_SIZE(stage_info.item_weights); ++i)
        if (stage_info.item_weights[i] != param->x6A[i] * param->stage_params[row].x1A[i])
            fail("demo stage item weights");
    if (!it_804D6D28 || !it_804D6D24 || !it_804D6D38 || !it_804D6D30 ||
        it_804D6D28->x0 != 40 || Item_804A0C64.x4 != it_804D6D28->x0 ||
        it_804D6D28->x148 != 12 || Item_804A0C64.x64 != it_804D6D28->x148)
        fail("demo item allocation");
    if (stage_info.itemdata) {
        for (int i = 0; stage_info.itemdata[i]; ++i) {
            struct GroundItemData* item = stage_info.itemdata[i];
            if (it_804A0F60[item->gr_itkind - It_Kind_Section_Stage_Extended_Start] != item->article_data)
                fail("demo stage item registration");
        }
    }
    if (mpLib_8004D164() != coll || !mpGetGroundCollVtx() || !mpGetGroundCollLine() ||
        !mpGetGroundCollJoint() || !(param->y > 0) || Stage_GetCamMaxDepth() != param->x10 ||
        psNumCmdList[30] != psNumCmdList[64] || psFormGroupArray[30] != psFormGroupArray[64])
        fail("demo collision, camera or particles");
    for (int i = 0; i < coll->vert_count; ++i) {
        CollVtx* v = &mpGetGroundCollVtx()[i];
        if (v->pos.x != coll->verts[i].x * param->y || v->pos.y != coll->verts[i].y * param->y)
            fail("demo scaled vertices");
    }
    for (int i = 0; i < coll->line_count; ++i)
        if (mpGetGroundCollLine()[i].inner != &coll->lines[i]) fail("demo live lines");
    for (int i = 0; i < coll->joint_count; ++i)
        if (mpGetGroundCollJoint()[i].inner != &coll->joints[i]) fail("demo live joints");
    HSD_GObj* light_obj = Ground_801C498C();
    HSD_GObj* fog_obj = Ground_801C1E84();
    if (!light_obj || !light_obj->proc || !light_obj->render_cb || !light_obj->hsd_obj)
        fail("demo light object");
    unsigned lights = 0, animated = 0, points = 0;
    for (HSD_LObj* light = light_obj->hsd_obj; light; light = light->next) {
        if (light->aobj) ++animated;
        if (light->position && light->position->aobj && light->position->aobj->jobj) {
            HSD_JObj* joint = light->position->aobj->jobj;
            if (!(joint->flags & JOBJ_SPLINE) || !joint->u.spline) fail("demo light path");
            points = joint->u.spline->numcv;
        }
        if (++lights > 3) fail("demo light chain");
    }
    bool moving = stage_info.grkind == Gr_Kind_Izumi || stage_info.grkind == Gr_Kind_Corneria;
    bool fogged = stage_info.grkind != Gr_Kind_Izumi && stage_info.grkind != Gr_Kind_PStadium &&
                  stage_info.grkind != Gr_Kind_Story;
    if (lights != (moving ? 3 : 2) || !!animated != moving || !!fog_obj != fogged)
        fail("demo light or fog selection");
    if (fog_obj) {
        HSD_Fog* fog = fog_obj->hsd_obj;
        if (!fog_obj->render_cb || !fog || fog->type != GX_FOG_LIN || !(fog->end > fog->start))
            fail("demo fog object");
    }
    if (stage_info.grkind == Gr_Kind_Izumi && points != 33) fail("demo light spline binding");
    snprintf(line, sizeof(line), "DEMO lights=%u animated=%u fog=%d path_points=%u", lights, animated, !!fog_obj, points);
    report(line);
    int id = stage_info.grkind == Gr_Kind_Corneria ? 7 : 0;
    HSD_GObj* object = stage_info.map_gobjs[id];
    if (!object || !object->proc || !object->user_data || !object->hsd_obj)
        fail("demo first stage object");
    if (!object->render_cb || object->gx_link != 3 || object->render_priority != 0)
        fail("demo stage render registration");
    HSD_JObj* root = object->hsd_obj;
    if (!root->child || root->scale.x != param->y || root->scale.y != param->y ||
        root->scale.z != param->y) fail("demo stage scale");
    unsigned joints = 0, draws = 0, registered = 0;
    check_stage_tree(root->child, &joints, &draws);
    for (unsigned i = 0; i < ARRAY_SIZE(stage_info.x280); ++i)
        if (stage_info.x280[i]) ++registered;
    if (id == 7 ? (draws != 3 || joints != 8) : !registered)
        fail("demo first stage hierarchy");
    snprintf(line, sizeof(line), "DEMO object=%d joints=%u registered=%u draw_objects=%u",
             id, joints, registered, draws);
    report(line);
    snprintf(line, sizeof(line), "DEMO stage=%d descriptors=%d vertices=%d lines=%d joints=%d externs=%u particles=%d item_limit=%d",
             md->rules.stkind, map->unkC, coll->vert_count, coll->line_count, coll->joint_count,
             slot->unk0->header.nb_extern, psNumCmdList[64] - 30000, it_804D6D28->x0);
    report(line);
    const PreloadCache* cache = test_demo_cache();
    unsigned count = 0, bytes = 0, mask = 0;
    for (unsigned i = 0; i < ARRAY_SIZE(cache->entries); ++i) {
        const PreloadEntry* e = &cache->entries[i];
        if (!e->state || e->load_score <= 0 || !e->type) continue;
        if ((e->state != 3 && e->state != 4) || !e->raw_data || !e->size)
            fail("incomplete demo preload");
        mask |= e->unknown004;
        bytes += e->size;
        ++count;
    }
    snprintf(line, sizeof(line), "DEMO cache files=%u bytes=%u groups=%02x", count, bytes, mask);
    report(line);
    if ((mask & 0x5F) != 0x5F || HSD_SynthSFXGetPendingLoadCount())
        fail("demo asset groups or sound banks");
    snprintf(line, sizeof(line), "DEMO GS_VS setup stage=%d kind=%d CPUs=%d,%d,%d,%d title_frames=%u",
             md->rules.stkind, md->rules.match_kind, md->players[0].ckind, md->players[1].ckind,
             md->players[2].ckind, md->players[3].ckind, presents - demo_start);
    report(line);
    snprintf(line, sizeof(line), "DEMO title intervals=%u us=%llu max_us=%llu slow30_us=%llu to_setup_us=%llu",
             demo_frames - 1, (unsigned long long)(demo_last - demo_first),
             (unsigned long long)demo_worst, (unsigned long long)demo_window,
             (unsigned long long)(setup - demo_last));
    report(line);
    if (sceGxmDisplayQueueFinish() < 0) fail("display queue");
    title_release();
    AIReset();
    report("NATIVE PASS demo first stage object");
    sceKernelExitProcess(0);
    __builtin_unreachable();
}
static int decision = -1, choice = -1;
static unsigned since, visited, confirmations;
static uint64_t route_first, route_last, route_max;
static uint64_t movie_interval, movie_first, movie_last, movie_max;
enum { OpeningMovie, OpeningModel, OpeningSlide, OpeningBackground, OpeningPhaseCount };
static struct OpeningProfile {
    uint64_t us;
    unsigned count, slow, peak, peak_tick, window, end_tick, hud_window;
    struct OpeningTimes total, worst;
} profile[OpeningPhaseCount];

static void add_cost(struct OpeningTimes* t)
{
    t->read += opening_times.read;
    t->prepare += opening_times.prepare;
    t->decode += opening_times.decode;
    t->upload += opening_times.upload;
    t->wait += opening_times.wait;
    t->draw += opening_times.draw;
    t->finish += opening_times.finish;
    t->backdrop_wait += opening_times.backdrop_wait;
    t->pipelined += opening_times.pipelined;
    t->gpu_wait += opening_times.gpu_wait;
    t->submit += opening_times.submit;
    t->ticks += opening_times.ticks;
    t->packets += opening_times.packets;
    t->skipped += opening_times.skipped;
    t->unique += opening_times.unique;
    t->repeated += opening_times.repeated;
    t->superseded += opening_times.superseded;
    t->hidden += opening_times.hidden;
    t->background += opening_times.background;
    t->bands += opening_times.bands;
    t->glow += opening_times.glow;
    t->lettering += opening_times.lettering;
    t->hud += opening_times.hud;
    t->passes += opening_times.passes;
    t->background_passes += opening_times.background_passes;
    t->reduced_passes += opening_times.reduced_passes;
    t->reduced_rays += opening_times.reduced_rays;
    t->culled += opening_times.culled;
    if (opening_times.packets) t->cpu = opening_times.cpu;
}

static void live_sample(uint64_t now, unsigned delta)
{
    static struct OpeningTimes t;
    static uint64_t start, audio, peak_end;
    static unsigned frames, peak, batch, previous, previous_audio, layers;
    static unsigned consumed, bypassed;
    unsigned phase = live_start ? 4 : background_draws ? 3 : gm_804D67EC >= 5130 ? 2 : 1;
    if (!delta) {
        start = now;
        audio = costs.audio;
        previous_audio = vita_audio_frames();
        frames = peak = batch = 0;
        t = (struct OpeningTimes){0};
        return;
    }
    bool mixed = phase != previous || layers != opening_times.layers;
    if (!start) {
        start = now - delta;
        audio = costs.audio;
    }
    add_cost(&t);
    consumed += opening_times.packets;
    bypassed += opening_times.skipped;
    ++frames;
    if (delta > peak) { peak = delta; peak_end = now; }
    if (opening_times.ticks > batch) batch = opening_times.ticks;
    if (!mixed && now - start < 3000000 && !opening_times.probe) return;
    char line[384];
    unsigned blocks = vita_audio_frames();
    snprintf(line, sizeof(line),
             "LIVE phase=%u tick=%u frames=%u us=%llu peak=%u ticks=%u batch=%u packets=%u skipped=%u "
             "read=%u prep=%u jpeg=%u upload=%u wait=%u draw=%u finish=%u swap=%u "
             "audio_us=%llu audio_frames=%u cpu_main=%d cpu_jpeg=%u mixed=%d layers=%x probe_us=%u",
             phase, gm_804D67EC, frames, (unsigned long long)(now-start), peak, t.ticks, batch,
             t.packets, t.skipped, t.read, t.prepare, t.decode, t.upload, t.wait, t.draw, t.finish, t.submit,
             (unsigned long long)(costs.audio-audio), blocks-previous_audio, sceKernelGetCpuId(), t.cpu,
             mixed, opening_times.layers, opening_times.probe);
    char requested[112] = "", video[128] = "", cpu[224] = "";
    if (phase == 4 && previous != 4) {
        if (consumed + bypassed > movie_packets) fail("movie packet accounting");
        snprintf(requested, sizeof(requested), "VIDEO requested=%u consumed=%u skipped=%u pending=%u\n",
                 movie_packets, consumed, bypassed, movie_packets - consumed - bypassed);
    }
    if (t.packets || t.repeated) {
        snprintf(video, sizeof(video), "VIDEO unique=%u repeated=%u superseded=%u hidden=%u requested=%u%s",
                 t.unique, t.repeated, t.superseded, t.hidden, movie_packets, t.passes ? "\n" : "");
    }
    if (t.passes) {
        snprintf(cpu, sizeof(cpu), "TITLE CPU us background=%u bands=%u glow=%u lettering=%u hud=%u passes=%u culled=%u "
                 "backdrop_wait_us=%u pipelined=%u gpu_wait_us=%u",
                 t.background, t.bands, t.glow, t.lettering, t.hud, t.passes, t.culled, t.backdrop_wait, t.pipelined, t.gpu_wait);
    }
    char detail[sizeof(requested) + sizeof(video) + sizeof(cpu)];
    snprintf(detail, sizeof(detail), "%s%s%s", requested, video, cpu);
    if (*detail) queue_report(line, detail, peak_end, peak);
    else report(line);
    previous = phase;
    layers = opening_times.layers;
    previous_audio = blocks;
    start = now;
    audio = costs.audio;
    frames = peak = batch = 0;
    t = (struct OpeningTimes){0};
}

static void opening_sample(uint64_t now, unsigned delta)
{
    static uint64_t shown[30], hud[30];
    static unsigned index, previous = OpeningPhaseCount, run;
    unsigned phase = background_draws ? OpeningBackground : gm_804D67EC >= 5130 ? OpeningSlide :
                     gm_804D67EC >= 950 && gm_804D67EC < 974 ? OpeningModel : OpeningMovie;
    if (previous != phase) run = 0;
    previous = phase;
    struct OpeningProfile* p = &profile[phase];
    p->us += delta;
    ++p->count;
    p->slow += delta > 20000;
    add_cost(&p->total);
    if (delta > p->peak) {
        p->peak = delta;
        p->peak_tick = gm_804D67EC;
        p->worst = opening_times;
    }
    if (run++ >= 30) {
        if (now - shown[index] > p->window) {
            p->window = now - shown[index];
            p->end_tick = gm_804D67EC;
        }
        if (opening_times.begin - hud[index] > p->hud_window)
            p->hud_window = opening_times.begin - hud[index];
    }
    shown[index] = now;
    hud[index] = opening_times.begin;
    index = (index + 1) % 30;
}
static unsigned route_slow, route_peak;
static uint64_t recent[30], slow_window;
static unsigned window_end;
static struct { unsigned frame, us; } stalls[16];
extern unsigned bank_pairs;
extern unsigned create_us, transfer_us, card_transfers;
static uint64_t save_start, save_end, save_frame, save_prev;
static char route_events[32][160];
static unsigned event_count;
static int loaded;

void test_load_result(int result)
{
    char line[96];
    u32* matches = gmMainLib_GetTimeMatchTotal();
    snprintf(line, sizeof(line), "LOAD result=%d time_matches=%u", result, (unsigned)*matches);
    if (card_route) report(line);
    if (card_route == 5) {
        if (result != LbCardResult_NoFile || *matches) fail("seed defaults");
        *matches = 37;
    } else if (scripted_start && !live_css) {
        if (result != LbCardResult_Ready) fail("live Start requires saved card");
        loaded = 1;
    } else if (live_css || card_route == 6 || card_route >= 8) {
        if (result != LbCardResult_Ready || *matches != 37) fail("save restoration");
        loaded = 1;
    } else if (card_route == 7) {
        if (result != 3 || *matches != 0)
            fail("damaged save accepted");
    } else if (card_route != 3 && result != LbCardResult_NoFile) {
        fail("expected empty card");
    }
}

void card_log(const char* operation, int raw, int result)
{
    char line[128];
    snprintf(line, sizeof(line), "CARD %s raw=%08x result=%d", operation, (unsigned)raw, result);
    report(line);
}

void test_save_time(int done, int result)
{
    if (done) {
        save_end = sceKernelGetProcessTimeWide();
        if (card_route == 3 || result) card_log("save LB", result, result);
    } else {
        save_prev = route_last;
        save_start = sceKernelGetProcessTimeWide();
    }
}

static unsigned menu_frames, visit, sweep_summary_frame;
static uint64_t last_menu;
static bool sweep_done;
struct TitleReturn title_return;

void live_menu_exit(void)
{
    if (card_route == 3)
        title_return = (struct TitleReturn){ .start = sceKernelGetProcessTimeWide() };
}

static struct {
    uint64_t first, start, audio, last_audio, peak_end;
    unsigned frames, peak, slow;
    struct OpeningTimes total;
} recovery;

static void begin_recovery(uint64_t now)
{
    struct TitleReturn* r = &title_return;
    if (!r->start || gm_GetCurrentGameMode() != GM_TITLE || !opening_times.layers)
        fail("title return sequence");
    char line[320], frame[192];
    snprintf(line, sizeof(line),
             "TITLE RETURN visit=%u exit_us=%llu gap_us=%llu drain_us=%u release_us=%u "
             "reads=%u bytes=%u read_us=%u archive_us=%u scanout_us=%u "
             "cached_reads=%u cached_images=%u archive_at_us=%u draw_at_us=%u",
             visit, (unsigned long long)(now-r->start), (unsigned long long)(now-last_menu),
             r->drain, r->release, r->reads, r->bytes, r->read_us, r->archive, r->scanout,
             r->cached_reads, r->cached_images, r->archive_at, r->draw_at);
    snprintf(frame, sizeof(frame),
             "TITLE FIRST visit=%u draw=%u backdrop_wait_us=%u background=%u reduced=%u",
             visit, opening_times.draw, opening_times.backdrop_wait,
             opening_times.background_passes, opening_times.reduced_passes);
    r->start = 0;
    recovery = (typeof(recovery)){ .first = now, .start = now, .audio = costs.audio };
    deferred.active = true;
    queue_report(line, frame, 0, 0);
}

static void sample_recovery(uint64_t now, unsigned delta, bool leaving)
{
    if (!leaving) {
        add_cost(&recovery.total);
        recovery.last_audio = costs.audio;
        ++recovery.frames;
        if (delta > recovery.peak) { recovery.peak = delta; recovery.peak_end = now; }
        recovery.slow += delta > 20000;
    }
    if (!leaving && now - recovery.start < 1000000) return;
    if (recovery.frames) {
        struct OpeningTimes* t = &recovery.total;
        char line[224], detail[192];
        snprintf(line, sizeof(line),
                 "TITLE RECOVERY visit=%u elapsed_us=%llu frames=%u us=%llu peak=%u over20=%u partial=%d",
                 visit, (unsigned long long)(now-recovery.first), recovery.frames,
                 (unsigned long long)(now-recovery.start), recovery.peak, recovery.slow, leaving);
        snprintf(detail, sizeof(detail),
                 "TITLE COST visit=%u draw=%u finish=%u backdrop_wait_us=%u swap=%u audio_us=%llu pipelined=%u",
                 visit, t->draw, t->finish, t->backdrop_wait, t->submit,
                 (unsigned long long)(recovery.last_audio-recovery.audio), t->pipelined);
        queue_report(line, detail, recovery.peak_end, recovery.peak);
    }
    bool done = leaving || now - recovery.first >= 3000000;
    if (done) submit_deferred();
    recovery = (typeof(recovery)){ .first = done ? 0 : recovery.first, .start = now, .audio = costs.audio };
    if (done && !leaving) {
        live_sample(now, 0);
        if (scripted_menu && visit == 2) {
            AIReset();
            report("NATIVE PASS menu navigation");
            sceKernelExitProcess(0);
        }
    }
}
bool manual_profile;
bool lottery_timing;
static bool archives_probe, archives_css;
enum { TrophyFull = 13, TrophyCoins = 14, LotteryDraw = 15 };
static void capture_scanout(unsigned age, int id);

bool lottery_prize_active;

int lottery_prize(int id)
{
    lottery_prize_active = true;
    if (card_route == LotteryDraw && route_capture == 40) id = 114; // Crate
    char line[80];
    snprintf(line, sizeof(line), "LOTTERY prize=%d previous_copies=%d", id, Toy_803048C0(id));
    if (card_route == LotteryDraw) report(line);
    else queue_report(line, "", 0, 0);
    return id;
}

static void check_lottery_draw(void)
{
    if (gm_801623D8() != 9980 || Toy_GetTrophyTotal() != 1) fail("Lottery draw");
    unsigned owned = 0;
    for (unsigned i = 0; i < TY_TROPHY_COUNT; ++i) {
        int copies = Toy_803048C0(i);
        if (copies != 0 && copies != 1) fail("Lottery duplicate prize");
        if (!!copies != !!Toy_80304924(i)) fail("Lottery prize flag");
        owned += copies;
    }
    if (owned != 1) fail("Lottery prize count");
}

static void trophy_profile_presented(uint64_t now)
{
    static uint64_t previous, start, worst;
    static unsigned frames;
    if (menu_active == TrophyLottery && card_route == LotteryDraw) {
        if (gm_GetCurrentGameMode() != GM_TOY_LOTTERY) fail("Lottery dispatch");
        char line[128];
        ++frames;
        if (route_capture) {
            static unsigned reveal;
            // Readbacks can advance several scene ticks per presentation.
            // Leave the falling prize ten ticks to land before sampling it.
            if (lottery_prize_active && !reveal) reveal = frames + 12;
            if (frames > 480) fail("Lottery reveal timeout");
            const unsigned targets[] = {120, 186, 194, reveal};
            if (frames == 1) report("LOTTERY first presentation");
            card_buttons = frames >= 180 && frames < 183 ? SCE_CTRL_CROSS : 0;
            for (unsigned i = 0; i < ARRAY_SIZE(targets); ++i) {
                if (frames + 6 >= targets[i] && frames <= targets[i])
                    capture_scanout(frames + 38 - targets[i], 40 + i);
                if (frames == targets[i]) {
                    snprintf(line, sizeof(line), "LOTTERY capture=%u coins=%u owned=%d",
                             frames, gm_801623D8() / 10u, Toy_GetTrophyTotal());
                    report(line);
                }
            }
            if (frames == targets[ARRAY_SIZE(targets)-1]) {
                if (!lottery_prize_active) fail("Lottery prize released before capture");
                check_lottery_draw();
                report("NATIVE PASS Lottery images");
                sceKernelExitProcess(0);
            }
            return;
        }
        if (frames == 1) {
            snprintf(line, sizeof(line), "LOTTERY entry_us=%u", (unsigned)(now - previous));
            report(line);
        }
        static unsigned pipelined, draw, waits, passes;
        if (frames == 60) {
            struct MenuAudio warmup;
            vita_menu_audio_sample(&warmup);
            start = now;
        }
        if (frames > 60) {
            pipelined += opening_times.pipelined;
            draw += opening_times.draw;
            waits += opening_times.gpu_wait;
            passes += opening_times.passes;
        }
        if (frames > 60 && now - previous > worst) worst = now - previous;
        previous = now;
        card_buttons = frames >= 180 && frames < 183 ? SCE_CTRL_CROSS : 0;
        if (frames == 180 || frames == 480) {
            struct MenuAudio pcm;
            vita_menu_audio_sample(&pcm);
            snprintf(line, sizeof(line), "LOTTERY PCM blocks=%u silent=%u starved=%u late=%u max_gap_us=%u",
                     pcm.blocks, pcm.silent, pcm.starved, pcm.late, pcm.max_gap_us);
            report(line);
            snprintf(line, sizeof(line), "LOTTERY GXM pipelined=%u draw_us=%u gpu_wait_us=%u passes=%u",
                     pipelined, draw, waits, passes);
            report(line);
            pipelined = draw = waits = passes = 0;
            snprintf(line, sizeof(line), "LOTTERY intervals=%u us=%u worst_us=%u coins=%u owned=%d",
                     frames == 180 ? 120 : 300, (unsigned)(now - start), (unsigned)worst,
                     gm_801623D8() / 10u, Toy_GetTrophyTotal());
            report(line);
            start = now;
            worst = 0;
        }
        if (frames == 480) {
            check_lottery_draw();
            report("NATIVE PASS Lottery draw");
            sceKernelExitProcess(0);
        }
        return;
    }
    if (!loaded || gm_GetCurrentGameMode() != GM_MENU) fail("trophy profile dispatch");
    previous = now;
    ++menu_frames;
    card_buttons = 0;
    if (menu_frames == 1) {
        if (card_route == TrophyFull) {
            u16* flags = gmMainLib_GetTrophyFlags();
            // One copy per ID, marked new as on the first award.
            for (unsigned i = 0; i < TY_TROPHY_COUNT; ++i) flags[i] = 0x8001;
            *gmMainLib_GetTrophyCount() = TY_TROPHY_COUNT;
        } else {
            // The original Lottery divides the stored balance by ten.
            gm_801623FC(9990);
        }
    }
    unsigned step = menu_frames / 60;
    if (step >= 2 && step <= 5 && menu_frames % 60 < 3)
        card_buttons = step == 4 ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
    if (card_route == LotteryDraw && menu_frames >= 360 && menu_frames < 363)
        card_buttons = SCE_CTRL_CROSS;
    if (menu_frames > 480) fail("Lottery entry timeout");
    if (menu_frames != 360) return;
    unsigned owned = 0;
    for (unsigned i = 0; i < TY_TROPHY_COUNT; ++i) {
        int copies = Toy_803048C0(i);
        if (card_route == TrophyCoins && copies) {
            char item[64];
            snprintf(item, sizeof(item), "TROPHY saved_id=%u copies=%d", i, copies);
            report(item);
        }
        if (card_route == TrophyFull && (copies != 1 || !Toy_80304924(i)))
            fail("full trophy profile flags");
        owned += copies != 0;
    }
    unsigned coins = gm_801623D8() / 10u;
    char line[96];
    snprintf(line, sizeof(line), "TROPHY profile owned=%u roster=%u coins=%u", owned, TY_TROPHY_COUNT, coins);
    report(line);
    if (mn_804A04F0.cur_menu != MENU_KIND_TOY || mn_804A04F0.hovered_selection != SEL_TOY_LOTTERY ||
        owned != Toy_GetTrophyTotal() || (card_route == TrophyFull ? owned != TY_TROPHY_COUNT :
                                        (card_route == LotteryDraw ? owned != 0 : owned >= TY_TROPHY_COUNT) ||
                                        coins != 999))
        fail("trophy profile or submenu");
    if (card_route == LotteryDraw) return;
    report("NATIVE PASS trophy profile and submenu");
    sceKernelExitProcess(0);
}

static const unsigned menu_capture_frames[] = {60, 330, 390, 510, 570, 990, 1050, 1110, 80, 100, 120};
static struct FrameCosts menu_entry_costs;
static void capture_choice(unsigned age)
{
    if (route_capture >= 25 && card_route != 12) {
        if (menu_frames < menu_capture_frames[route_capture - 25]) return;
    }
    if (route_capture >= 20) {
        static unsigned reads;
        if ((route_capture == 20 && movie_packets < 130) ||
            (route_capture == 21 && !mark_draws) ||
            (route_capture == 22 && !title_draws) ||
            (route_capture == 23 && gm_804D67EC < 5350) ||
            (route_capture == 24 && (!background_draws || gm_804D67EC < 5570))) return;
        age = 32 + reads++;
        if (card_route == 12 && age == 38) reads = 0;
    } else if (decision != route_capture || choice) return;
    capture_scanout(age, route_capture);
    if (age != 38 || card_route == 12) return;
    char path[64];
    AIReset();
    if (route_capture >= 25) {
        snprintf(path, sizeof(path), "CAPTURE menu=%u selection=%u frame=%u",
                 mn_804A04F0.cur_menu, mn_804A04F0.hovered_selection, menu_frames);
        report(path);
    } else if (route_capture >= 20) {
        snprintf(path, sizeof(path), "CAPTURE tick=%u packets=%u", gm_804D67EC, movie_packets);
        report(path);
    }
    report(route_capture >= 25 ? "NATIVE PASS menu image" :
           route_capture >= 20 ? "NATIVE PASS movie image" : "NATIVE PASS card image");
    sceKernelExitProcess(0);
}

static uint64_t last_menu_audio, last_menu_output;
static unsigned last_menu_blocks;

void menu_tick_start(void)
{
    opening_times.tick_start = sceKernelGetProcessTimeWide();
    opening_times.pre_audio = costs.audio - last_menu_audio;
    opening_times.pre_output = costs.output - last_menu_output;
    opening_times.pre_blocks = vita_audio_frames() - last_menu_blocks;
}

static void live_menu_sample(uint64_t now)
{
    static struct OpeningTimes t;
    static uint64_t start, previous, audio, peak_end;
    static unsigned last_card, last_dvd, last_upload;
    static char detail[512];
    static unsigned frames, peak, kind;
    bool reset_costs = scripted_menu && !sweep_done && menu_frames == 60;
    unsigned frame_audio = costs.audio - last_menu_audio;
    last_menu_audio = reset_costs ? 0 : costs.audio;
    last_menu_output = reset_costs ? 0 : costs.output;
    last_menu_blocks = vita_audio_frames();
    if (menu_frames == 1) {
        t = (struct OpeningTimes){0};
        frames = peak = 0;
        start = previous = now;
        audio = costs.audio;
        last_card = transfer_us;
        last_dvd = menu_dvd_us;
        last_upload = menu_upload_us;
        kind = mn_804A04F0.cur_menu;
        struct MenuAudio discarded;
        vita_menu_audio_sample(&discarded);
        return;
    }
    add_cost(&t);
    ++frames;
    bool mixed = kind != mn_804A04F0.cur_menu;
    if (now - previous > peak) {
        peak = now - previous;
        peak_end = now;
        struct OpeningTimes* p = &opening_times;
        int n = snprintf(detail, sizeof(detail),
                 "MENU PEAK frame=%u ticks=%u before_ticks=%u update=%u draw=%u finish=%u swap=%u "
                 "audio=%u card=%u dvd=%u upload=%u\n"
                 "MENU PRE post=%u events=%u input=%u service=%u polls=%u audio=%u output=%u blocks=%u summary=%d",
                 menu_frames, p->ticks, (unsigned)(p->tick_start-previous), (unsigned)(p->begin-p->tick_start),
                 p->draw, p->finish, p->submit, frame_audio,
                 transfer_us-last_card, menu_dvd_us-last_dvd, menu_upload_us-last_upload,
                 (unsigned)(p->post_end-previous), (unsigned)(p->events_end-p->post_end),
                 (unsigned)(p->input_end-p->events_end), (unsigned)(p->tick_start-p->input_end),
                 p->polls, p->pre_audio, p->pre_output, p->pre_blocks,
                 visit == 1 && menu_frames == sweep_summary_frame + 1);
        if (n < 0 || (size_t)n >= sizeof(detail)) fail("menu peak log");
    }
    previous = now;
    last_card = transfer_us;
    last_dvd = menu_dvd_us;
    last_upload = menu_upload_us;
    if (!mixed && !reset_costs && now - start < 3000000 && !opening_times.probe) return;
    struct MenuAudio pcm;
    vita_menu_audio_sample(&pcm);
    char line[384];
    snprintf(line, sizeof(line),
             "MENU LIVE kind=%u mixed=%d frames=%u us=%llu peak=%u ticks=%u draw=%u finish=%u "
             "backdrop_wait_us=%u pipelined=%u gpu_wait_us=%u swap=%u passes=%u background=%u reduced=%u probe_us=%u audio_us=%llu visit=%u",
             kind, mixed, frames, (unsigned long long)(now-start), peak, t.ticks, t.draw, t.finish,
             t.backdrop_wait, t.pipelined, t.gpu_wait, t.submit, t.passes, t.background_passes, t.reduced_passes,
             opening_times.probe, (unsigned long long)(costs.audio-audio), visit);
    char sound[sizeof(detail) + 224];
    snprintf(sound, sizeof(sound),
             "MENU PCM blocks=%u silent=%u rail_samples=%u peak=%u late=%u max_gap_us=%u starved=%u max_wait_us=%u\n%s",
             pcm.blocks, pcm.silent, pcm.clipped, pcm.peak, pcm.late, pcm.max_gap_us, pcm.starved, pcm.max_wait_us, detail);
    queue_report(line, sound, peak_end, peak);
    start = now;
    audio = reset_costs ? 0 : costs.audio;
    kind = mn_804A04F0.cur_menu;
    frames = peak = 0;
    t = (struct OpeningTimes){0};
}

static void capture_scanout(unsigned age, int id)
{
    if (age < 32 || age > 38) return;
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
        fail("choice scanout");
    (void)*(volatile unsigned*)fb.base;
    if (age != 38) return;
    char path[64];
    snprintf(path, sizeof(path), "ux0:data/card-%d-0.rgba", id);
    FILE* out = fopen(path, "wb");
    if (!out || fwrite(fb.base, 960 * 544 * 4, 1, out) != 1 || fclose(out))
        fail("choice capture");
}

int test_css_right, test_css_vertical;
unsigned test_css_back_ticks;
static unsigned css_selection;
static int css_watch;
static const unsigned css_modes[] = {
    GM_VS, GM_STAMINA_VS, GM_SUPER_SUDDEN_DEATH_VS, GM_GIANT_VS, GM_TINY_VS,
    GM_INVISIBLE_VS, GM_CAMERA_VS, GM_SINGLE_BUTTON_VS, GM_LIGHTNING_VS, GM_SLOMO_VS,
    GM_TRAINING, GM_TARGET_TEST, GM_HOME_RUN_CONTEST,
    GM_10MAN_VS, GM_100MAN_VS, GM_3MIN_VS, GM_15MIN_VS, GM_ENDLESS_VS, GM_CRUEL_VS,
    GM_CLASSIC, GM_ADVENTURE, GM_ALLSTAR, GM_EVENT, GM_CAMERA_MODE,
};

static void css_portraits(unsigned frame, uint64_t now)
{
    extern float test_css_cursor_x(void), test_css_cursor_y(void);
    extern void test_css_slot(int, unsigned*, unsigned*, unsigned*, unsigned*);
    static const unsigned snapshots[] = {45, 135, 180, 270};
    float x = test_css_cursor_x(), y = test_css_cursor_y();
    if (css_watch) {
        static uint64_t start, previous, begin;
        static struct FrameCosts baseline;
        static unsigned upload, worst, count, phase, first_hover, first_upload, last_upload;
        static const unsigned ends[] = {5000, 7000, 15000, 22000, 24000, 30000};
        static const char* names[] = {"empty", "enter", "hover", "selected", "leave", "cleared"};
        if (!start) {
            start = begin = previous = now;
            baseline = costs;
            upload = menu_upload_us;
        }
        unsigned ms = (now - start) / 1000;
        if (phase == 1 && !first_hover) {
            unsigned kind, icon, held, hidden;
            test_css_slot(0, &kind, &icon, &held, &hidden);
            if (held && icon < 25 && !hidden) {
                first_hover = now - previous;
                first_upload = menu_upload_us - last_upload;
            }
        }
        last_upload = menu_upload_us;
        if (phase < ARRAY_SIZE(ends) && now > previous) {
            if (now - previous > worst) worst = now - previous;
            ++count;
            if (ms >= ends[phase]) {
                unsigned kind, icon, held, hidden;
                test_css_slot(0, &kind, &icon, &held, &hidden);
                char line[220];
                snprintf(line, sizeof(line), "CSS %s intervals=%u us=%u worst_us=%u upload_us=%u draw=%u finish=%u submit=%u icon=%u held=%u hidden=%u",
                         names[phase], count, (unsigned)(now - begin), worst, menu_upload_us - upload,
                         (unsigned)(costs.draw - baseline.draw) / count, (unsigned)(costs.finish - baseline.finish) / count,
                         (unsigned)(costs.submit - baseline.submit) / count, icon, held, hidden);
                report(line);
                if (phase == 1) {
                    if (!first_hover) fail("missing CSS hover");
                    snprintf(line, sizeof(line), "CSS first_hover_us=%u upload_us=%u", first_hover, first_upload);
                    report(line);
                }
                ++phase;
                baseline = costs;
                begin = now;
                upload = menu_upload_us;
                count = worst = 0;
            }
        }
        previous = now;
        if (phase == 1) {
            if (x < -23.5f) test_css_right = 1;
            else if (y < 11) test_css_vertical = 1;
        }
        if (phase == 3 && css_stress) {
            unsigned elapsed = (now - begin) / 1000;
            if (elapsed < 150) card_buttons = SCE_CTRL_CROSS;
            else if (elapsed >= 300 && elapsed < 450) card_buttons = SCE_CTRL_CIRCLE;
            else if (elapsed >= 500 && elapsed < 800 && x < -15) test_css_right = 1;
            else if (elapsed >= 850 && elapsed < 1000) card_buttons = SCE_CTRL_CROSS;
            else if (elapsed >= 2400) card_buttons = SCE_CTRL_CIRCLE;
        } else if (phase == 3 && now - begin < 250000) card_buttons = SCE_CTRL_CROSS;
        if (phase == 4) {
            if (now - begin < 250000) card_buttons = SCE_CTRL_CIRCLE;
            else if (y > -9) test_css_vertical = -1;
        }
        if (phase == ARRAY_SIZE(ends)) card_buttons = SCE_CTRL_CIRCLE;
        return;
    }
    if (frame >= 55 && frame < 110) {
        if (x < -23.5f) test_css_right = 1;
        else if (y < 11.0f) test_css_vertical = 1;
    }
    if (frame >= 145 && frame < 148) card_buttons = SCE_CTRL_CROSS;
    if (frame >= 190 && frame < 193) card_buttons = SCE_CTRL_CIRCLE;
    if (frame >= 200 && frame < 245 && y > -9) test_css_vertical = -1;
    for (unsigned i = 0; i < ARRAY_SIZE(snapshots); ++i) {
        if (frame < snapshots[i] || frame > snapshots[i] + 6) continue;
        route_capture = 37 + i;
        capture_choice(0);
        if (frame != snapshots[i] + 6) return;
        for (int port = 0; port < 4; ++port) {
            unsigned kind, icon, held, hidden;
            test_css_slot(port, &kind, &icon, &held, &hidden);
            char line[128];
            snprintf(line, sizeof(line), "CSS phase=%u port=%d x=%d y=%d kind=%u icon=%u held=%u hidden=%u",
                     i, port, (int)x, (int)y, kind, icon, held, hidden);
            report(line);
            int active = port == 0 && i != 0;
            int visible = active && i != 3;
            if (kind != (active ? 0 : 3) || (icon < 25) != visible ||
                held != (visible && i == 1) || hidden != (visible ? 0 : 3))
                fail("CSS portrait state");
        }
    }
}

static unsigned css_menu_row(void)
{
    extern unsigned test_multiman_cursor(void);
    extern unsigned test_event_cursor(void);
    if (mn_804A04F0.cur_menu == MENU_KIND_EVENT) return test_event_cursor();
    return mn_804A04F0.cur_menu == MENU_KIND_MULTI_VS ? test_multiman_cursor() :
                                                       mn_804A04F0.hovered_selection;
}

static unsigned css_windows;

static void css_report(const char* line, const char* detail, uint64_t end, unsigned interval, bool window)
{
    if (!live_css) {
        queue_report(line, detail, end, interval);
        return;
    }
    // The title recovery buffer is idle while the menu owns the screen.
    deferred.active = true;
    queue_report(line, detail, end, interval);
    deferred.active = false;
    if (window) ++css_windows;
    if (css_windows == 5 || deferred.used > sizeof(deferred.text) - 1024) {
        submit_deferred();
        css_windows = 0;
    }
}

static void menu_pacing(uint64_t now)
{
    static uint64_t previous;
    static unsigned kind, row, frames, peak, missed, elapsed, motion;
    unsigned current = mn_804A04F0.cur_menu;
    unsigned selection = mn_804A04F0.hovered_selection;
    bool shared = menu_active == SharedMenu;
    if (previous) {
        unsigned delta = now - previous;
        unsigned phase = !shared || current != kind ? 2 :
                         selection != row || mn_804D6BC8.cooldown ? 1 : 0;
        if (phase > motion) motion = phase;
        elapsed += delta;
        ++frames;
        if (delta > peak) peak = delta;
        if (delta > 16666) ++missed;
        if (elapsed >= 1000000 || phase == 2) {
            char line[160];
            snprintf(line, sizeof(line),
                     "MENU id=%u phase=%s intervals=%u us=%u worst_us=%u over_budget=%u",
                     kind, motion == 2 ? "transition" : motion ? "navigation" : "idle",
                     frames, elapsed, peak, missed);
            css_report(line, "", now, delta, false);
            elapsed = frames = peak = missed = motion = 0;
        }
    }
    previous = shared ? now : 0;
    row = selection;
    kind = current;
}

static void css_live_sample(uint64_t now)
{
    extern unsigned css_preview_state(void);
    static const char* const states[] = { "empty", "hover", "selected", "mixed" };
    static uint64_t previous, start, peak_end;
    static unsigned scene, frames, peak, slow, mode, state, pipelined, wait, draw;
    static unsigned last_state, last_dvd, last_card, last_upload;
    static unsigned follow, last_reads, last_worker, last_relay;
    unsigned current = menu_active == CharacterSelect ? css_preview_state() : 0;
    if (live_css) menu_pacing(now);
    if (live_css && menu_active) css_read_frame();
    char line[160];
    unsigned audio = costs.audio - last_menu_audio, output = costs.output - last_menu_output;
    unsigned dvd = menu_dvd_us - last_dvd, card = transfer_us - last_card, upload = menu_upload_us - last_upload;
    last_menu_audio = costs.audio;
    last_menu_output = costs.output;
    last_menu_blocks = vita_audio_frames();
    last_dvd = menu_dvd_us;
    last_card = transfer_us;
    last_upload = menu_upload_us;
    if (!menu_active || scene != menu_active) {
        follow = 0;
        struct MenuAudio transition = {0};
        if (menu_active) vita_menu_audio_sample(&transition);
        if (menu_active == CharacterSelect) {
            css_reads = css_read_us = css_read_bytes = css_drain_us = 0;
            css_relay_reads = css_relay_bytes = css_menu_hits = 0;
            last_reads = last_worker = last_relay = 0;
            mode = gm_GetCurrentGameMode();
            snprintf(line, sizeof(line), "CSS LIVE mode=%u entry_us=%u", mode, (unsigned)(now - previous));
            if (live_css) {
                char detail[256];
                snprintf(detail, sizeof(detail),
                         "CSS ENTRY cache_bytes=%u audio=%u upload=%u blocks=%u max_gap_us=%u starved=%u max_wait_us=%u",
                         css_cache_bytes, audio, menu_upload_us, transition.blocks, transition.max_gap_us,
                         transition.starved, transition.max_wait_us);
                css_report(line, detail, now, now - previous, false);
                css_cache_bytes = 0;
                follow = 5;
            } else report(line);
        } else if (scene == CharacterSelect) {
            snprintf(line, sizeof(line), "CSS LIVE mode=%u return_us=%u back_ticks=%u",
                     mode, (unsigned)(now - previous), test_css_back_ticks);
            if (live_css) {
                char detail[320];
                snprintf(detail, sizeof(detail),
                         "CSS RETURN drain_us=%u archive_us=%u reads=%u bytes=%u worker_us=%u\n"
                         "CSS IO relay_reads=%u relay_bytes=%u menu_cache_bytes=%u before_archive_us=%u",
                         css_drain_us, menu_archive_us, css_reads, css_read_bytes, css_read_us,
                         css_relay_reads, css_relay_bytes, css_menu_hits,
                         menu_archive_start >= previous ? (unsigned)(menu_archive_start - previous) : 0);
                css_report(line, detail, now, now - previous, false);
                follow = 1;
            } else report(line);
        }
        if (scene && live_css && menu_active != CharacterSelect && deferred.used) {
            submit_deferred();
            css_windows = 0;
        }
        scene = menu_active;
    } else {
        unsigned delta = now - previous;
        if (current == 2 && last_state != 2) follow = 6;
        if (live_css && (follow || current != last_state || delta > 40000)) {
            struct OpeningTimes* p = &opening_times;
            snprintf(line, sizeof(line), "CSS FRAME frame=%u from=%s to=%s us=%u ticks=%u",
                     presents, scene == CharacterSelect ? states[last_state] : "menu",
                     scene == CharacterSelect ? states[current] : "menu", delta, p->ticks);
            char split[384];
            int n = snprintf(split, sizeof(split),
                "CSS SPLIT before=%u update=%u draw=%u finish=%u swap=%u "
                "audio=%u output=%u sound=%u preload=%u dvd=%u card=%u upload=%u "
                "reads=%u relay=%u worker_us=%u",
                (unsigned)(p->tick_start - previous), (unsigned)(p->begin - p->tick_start),
                p->draw, p->finish, p->submit, audio, output, p->css_sound, p->css_preload, dvd, card, upload,
                css_reads - last_reads, css_relay_reads - last_relay, css_read_us - last_worker);
            if (n < 0 || (size_t)n >= sizeof(split)) fail("CSS split log");
            css_report(line, split, now, delta, false);
            if (follow) --follow;
        }
        last_reads = css_reads;
        last_relay = css_relay_reads;
        last_worker = css_read_us;
        last_state = current;
        if (current != state) state = 3;
        pipelined += opening_times.pipelined;
        wait += opening_times.backdrop_wait;
        draw += opening_times.draw;
        ++frames;
        if (delta > 20000) ++slow;
        if (delta > peak) {
            peak = delta;
            peak_end = now;
        }
        if (now - start < 1000000) {
            previous = now;
            return;
        }
        snprintf(line, sizeof(line),
                 "CSS LIVE scene=%s intervals=%u us=%u fps_x100=%u worst_us=%u over20=%u state=%s",
                 scene == CharacterSelect ? "css" : scene == TrophyLottery ? "lottery" : "menu", frames, (unsigned)(now - start),
                 (unsigned)(frames * 100000000ULL / (now - start)), peak, slow,
                 scene == CharacterSelect ? states[state] : "menu");
        struct MenuAudio pcm;
        vita_menu_audio_sample(&pcm);
        char detail[288];
        snprintf(detail, sizeof(detail), "CSS COST pipelined=%u draw_us=%u backdrop_wait_us=%u\n"
                 "CSS PCM frame=%u blocks=%u silent=%u late=%u max_gap_us=%u starved=%u max_wait_us=%u",
                 pipelined, draw, wait, presents, pcm.blocks, pcm.silent, pcm.late, pcm.max_gap_us,
                 pcm.starved, pcm.max_wait_us);
        css_report(line, detail, peak_end, peak, true);
    }
    previous = start = now;
    state = last_state = current;
    frames = peak = slow = pipelined = wait = draw = 0;
}

static void css_presented(uint64_t now)
{
    extern float test_css_cursor_x(void);
    static unsigned frames, returned, draws;
    static uint64_t previous, first, worst;
    static float start_x;
    unsigned mode = css_modes[css_selection];
    unsigned menu = css_selection ? MENU_KIND_SPECIAL : MENU_KIND_VS;
    unsigned selection = css_selection ? css_selection : SEL_VS_MELEE;
    if (mode == GM_CAMERA_MODE) {
        selection = SEL_SPECIAL_VS_CAMERA;
    } else if (mode == GM_EVENT) {
        menu = MENU_KIND_EVENT;
        selection = 2; // The first two events specify a fighter and skip CSS.
    } else if (mode >= GM_CLASSIC && mode <= GM_ALLSTAR) {
        menu = MENU_KIND_REG;
        selection = mode - GM_CLASSIC;
    } else if (mode >= GM_10MAN_VS && mode <= GM_CRUEL_VS) {
        menu = MENU_KIND_MULTI_VS;
        selection = mode - GM_10MAN_VS;
    } else if (mode == GM_TRAINING) {
        menu = MENU_KIND_1P;
        selection = SEL_1P_TRAINING;
    } else if (mode == GM_TARGET_TEST || mode == GM_HOME_RUN_CONTEST) {
        menu = MENU_KIND_STADIUM;
        selection = mode == GM_TARGET_TEST ? SEL_STADIUM_TARGET : SEL_STADIUM_HOMERUN;
    }
    card_buttons = 0;
    test_css_right = test_css_vertical = 0;
    if (mode == GM_CAMERA_MODE && !menu_active) {
        static unsigned prompt_frames;
        if (++prompt_frames == 1) {
            char line[64];
            snprintf(line, sizeof(line), "CSS GS_CAMERA_VS entry_us=%u", (unsigned)(now - previous));
            report(line);
        }
        if (prompt_frames >= 60 && prompt_frames < 63) card_buttons = SCE_CTRL_CROSS;
        if (prompt_frames > 180) fail("camera prompt timeout");
        previous = now;
        return;
    }
    if (menu_active == CharacterSelect) {
        if (gm_GetCurrentGameMode() != mode || gm_GetPreviousGameMode() != GM_MENU)
            fail("character select dispatch");
        if (++frames == 1) {
            char line[64];
            snprintf(line, sizeof(line), "CSS mode=%u GS_CSS selection=%u entry_us=%u",
                     mode, selection, (unsigned)(now - previous));
            report(line);
        }
        if (frames == 30) first = now;
        if (!route_capture && !css_watch && frames > 30 && frames <= 120) {
            if (now - previous > worst) worst = now - previous;
            if (frames == 120) {
                char line[96];
                snprintf(line, sizeof(line), "CSS intervals=90 us=%u worst_us=%u",
                         (unsigned)(now - first), (unsigned)worst);
                report(line);
            }
        }
        if (route_capture >= 37 || css_watch) {
            css_portraits(frames, now);
            if (!css_watch && frames >= 285) card_buttons = SCE_CTRL_CIRCLE;
            previous = now;
            return;
        }
        if (route_capture && frames >= 96 && frames <= 102) capture_choice(0);
        if (frames == 60) {
            draws = menu_draws;
            start_x = test_css_cursor_x();
        }
        if (frames >= 60 && frames < 72) test_css_right = 1;
        if (frames == 90) {
            if (draws == menu_draws || !(test_css_cursor_x() > start_x + 1))
                fail("CSS cursor movement or drawing");
            report("CSS player one moved right");
        }
        if (frames >= 120 && frames < 160) card_buttons = SCE_CTRL_CIRCLE;
        if (frames > 240) fail("CSS hold B timeout");
    } else if (frames) {
        if (++returned < 60) return;
        char line[112];
        snprintf(line, sizeof(line), "CSS presents=%u back_ticks=%u mode=%u previous=%u menu=%u selection=%u",
                 frames, test_css_back_ticks, gm_GetCurrentGameMode(), gm_GetPreviousGameMode(),
                 mn_804A04F0.cur_menu, css_menu_row());
        report(line);
        if (test_css_back_ticks <= 30 || gm_GetCurrentGameMode() != GM_MENU || gm_GetPreviousGameMode() != mode ||
            mn_804A04F0.cur_menu != menu || css_menu_row() != selection)
            fail("character select return");
        report("NATIVE PASS character select return");
        sceKernelExitProcess(0);
    } else {
        ++menu_frames;
        if (mode == GM_ALLSTAR && menu_frames == 1) {
            gmMainLib_8015EDE4();
            report("CSS disposable All-Star unlock");
        }
        unsigned confirm = menu == MENU_KIND_SPECIAL ? 7 + selection : 4;
        if (menu == MENU_KIND_1P) confirm = 4;
        if (menu == MENU_KIND_REG) confirm = 4 + selection;
        if (menu == MENU_KIND_EVENT) confirm = 5 + selection;
        if (menu == MENU_KIND_STADIUM) confirm = 6 + selection;
        if (menu == MENU_KIND_MULTI_VS) confirm = 9 + selection;
        unsigned step = menu_frames / 60;
        if (step >= 2 && step <= confirm && menu_frames % 60 < 3) {
            if (step == confirm && menu_frames % 60 == 0 &&
                (mn_804A04F0.cur_menu != menu || css_menu_row() != selection))
                fail("CSS menu selection");
            if (menu == MENU_KIND_1P)
                card_buttons = step == 3 ? SCE_CTRL_UP : SCE_CTRL_CROSS;
            else if (menu == MENU_KIND_REG)
                card_buttons = step <= 3 || step == confirm ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
            else if (menu == MENU_KIND_EVENT)
                card_buttons = step == 2 || step == 4 || step == confirm ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
            else if (menu == MENU_KIND_MULTI_VS)
                card_buttons = step == 2 || step == 5 || step == 8 || step == confirm ? SCE_CTRL_CROSS :
                               step > 8 ? SCE_CTRL_RIGHT : SCE_CTRL_DOWN;
            else if (menu == MENU_KIND_STADIUM)
                card_buttons = step == 2 || step == 5 || step == confirm ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
            else
                card_buttons = step == 3 || step == 6 || step == confirm ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
        }
        if (step > confirm + 2) fail("CSS entry timeout");
    }
    previous = now;
}

static void compare_menu_logging(uint64_t now)
{
    enum { Settle = 60, Step = 20, Changes = 12, Window = Step * Changes };
    static unsigned frame;
    static uint64_t previous;
    static struct { unsigned peak, slow, count; uint64_t us; } sample[2][2];
    unsigned pass = frame / (Settle + Window + 1);
    unsigned age = frame++ % (Settle + Window + 1);
    if (pass > 1) {
        card_buttons = SCE_CTRL_CIRCLE;
        return;
    }
    if (age < Settle) return;
    unsigned elapsed = age - Settle;
    unsigned step = elapsed / Step;
    if (!elapsed) {
        flush_report();
        deferred.active = pass == 1;
    } else {
        unsigned delta = now - previous;
        typeof(sample[0][0])* s = &sample[pass][((elapsed - 1) / Step) % 2];
        ++s->count;
        s->us += delta;
        if (delta > s->peak) s->peak = delta;
        s->slow += delta > 20000;
    }
    previous = now;
    if (elapsed % Step == 0 &&
        (mn_804A04F0.cur_menu != (step % 2 ? MENU_KIND_1P : MENU_KIND_MAIN) ||
         (!(step % 2) && mn_804A04F0.hovered_selection != SEL_MAIN_1P)))
        fail("Main/1P comparison sequence");
    if (elapsed < Window) {
        if (elapsed % Step < 3) card_buttons = step % 2 ? SCE_CTRL_CIRCLE : SCE_CTRL_CROSS;
    } else if (pass) {
        for (unsigned i = 0; i < 2; ++i) {
            char lines[2][144];
            for (unsigned j = 0; j < 2; ++j) {
                typeof(sample[0][0])* s = &sample[i][j];
                snprintf(lines[j], sizeof(lines[j]),
                         "MENU AB ram=%u to_main=%u frames=%u us=%llu peak=%u over20=%u",
                         i, j, s->count, (unsigned long long)s->us, s->peak, s->slow);
            }
            queue_report(lines[0], lines[1], 0, 0);
        }
    }
}

static void menu_presented(uint64_t now)
{
    static const struct { unsigned menu, selection, button; } steps[] = {
        {MENU_KIND_MAIN, SEL_MAIN_1P, SCE_CTRL_DOWN},
        {MENU_KIND_MAIN, SEL_MAIN_VS, SCE_CTRL_CROSS},
        {MENU_KIND_VS, SEL_VS_MELEE, SCE_CTRL_DOWN},
        {MENU_KIND_VS, SEL_VS_TOURNAMENT, SCE_CTRL_DOWN},
        {MENU_KIND_VS, SEL_VS_SPECIAL, SCE_CTRL_CROSS},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_CAMERA, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_STAMINA, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_SUDDEN_DEATH, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_GIANT, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_TINY, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_INVISIBLE, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_FIXED_CAMERA, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_SINGLE_BUTTON, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_LIGHTNING, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_SLOMO, SCE_CTRL_DOWN},
        {MENU_KIND_SPECIAL, SEL_SPECIAL_VS_CAMERA, SCE_CTRL_CIRCLE},
        {MENU_KIND_VS, SEL_VS_SPECIAL, SCE_CTRL_CIRCLE},
        {MENU_KIND_MAIN, SEL_MAIN_VS, SCE_CTRL_DOWN},
        {MENU_KIND_MAIN, SEL_MAIN_TOY, SCE_CTRL_CROSS},
        {MENU_KIND_TOY, SEL_TOY_GALLERY, SCE_CTRL_CIRCLE},
        {MENU_KIND_MAIN, SEL_MAIN_TOY, SCE_CTRL_DOWN},
        {MENU_KIND_MAIN, SEL_MAIN_SETTINGS, SCE_CTRL_CROSS},
        {MENU_KIND_SETTINGS, SEL_SETTINGS_RUMBLE, SCE_CTRL_CIRCLE},
        {MENU_KIND_MAIN, SEL_MAIN_SETTINGS, SCE_CTRL_DOWN},
        {MENU_KIND_MAIN, SEL_MAIN_DATA, SCE_CTRL_CROSS},
        {MENU_KIND_DATA, SEL_DATA_SNAP, SCE_CTRL_DOWN},
        {MENU_KIND_DATA, SEL_DATA_ARCHIVES, SCE_CTRL_DOWN},
        {MENU_KIND_DATA, SEL_DATA_RECORDS, SCE_CTRL_CROSS},
        {MENU_KIND_RECORDS, SEL_RECORDS_VS, SCE_CTRL_CIRCLE},
        {MENU_KIND_DATA, SEL_DATA_RECORDS, SCE_CTRL_CIRCLE},
        {MENU_KIND_MAIN, SEL_MAIN_DATA, SCE_CTRL_DOWN},
        {MENU_KIND_MAIN, SEL_MAIN_1P, SCE_CTRL_CROSS},
        {MENU_KIND_1P, SEL_1P_REG, SCE_CTRL_CROSS},
        {MENU_KIND_REG, SEL_REG_CLASSIC, SCE_CTRL_CIRCLE},
        {MENU_KIND_1P, SEL_1P_REG, SCE_CTRL_DOWN},
        {MENU_KIND_1P, SEL_1P_EVENT, SCE_CTRL_DOWN},
        {MENU_KIND_1P, SEL_1P_STADIUM, SCE_CTRL_CROSS},
        {MENU_KIND_STADIUM, SEL_STADIUM_TARGET, SCE_CTRL_CIRCLE},
        {MENU_KIND_1P, SEL_1P_STADIUM, SCE_CTRL_CIRCLE},
    };
    static struct { unsigned count, worst, over20, frame, slow30, upload; uint64_t us; } samples[4];
    static unsigned window[30], sum, run, last_phase;
    static uint64_t previous, entry;
    static unsigned audio, nonzero, last_draws, first_upload;
    static unsigned last_upload;
    if (!menu_frames) {
        if (gm_GetCurrentGameMode() != GM_MENU) fail("menu dispatch");
        if (card_route == 3) {
            if (recovery.first) sample_recovery(route_last, 0, true);
            ++visit;
            if (gm_GetPreviousGameMode() != GM_TITLE && gm_GetPreviousGameMode() != GM_OPENING_MV)
                fail("live menu source");
            queue_report("MENU timing start", "LIVE main menu", 0, 0);
        } else if (!loaded || !demo_start || gm_GetPreviousGameMode() != GM_TITLE) fail("menu dispatch");
        entry = now - route_last;
        menu_entry_costs.draw = costs.draw - menu_entry_costs.draw;
        menu_entry_costs.finish = costs.finish - menu_entry_costs.finish;
        menu_entry_costs.submit = costs.submit - menu_entry_costs.submit;
        first_upload = menu_upload_us;
        if (menu_title_end < route_last || menu_archive_start < menu_title_end ||
            menu_first_draw < menu_archive_start + menu_archive_us || now < menu_first_draw)
            fail("menu entry clock");
        audio = movie_audio.blocks;
        nonzero = movie_audio.nonzero;
    }
    ++menu_frames;
    if (card_route == 3) {
        last_menu = now;
        live_menu_sample(now);
    }
    card_buttons = 0;
    if (card_route == 3 && !scripted_menu) return;
    if (sweep_done) {
        if (visit == 1) compare_menu_logging(now);
        else if (menu_frames >= 90) card_buttons = SCE_CTRL_CIRCLE;
        return;
    }
    if (menu_frames == 60) memset(&costs, 0, sizeof(costs));
    if (menu_frames > 60 && last_draws == menu_draws) fail("no menu draws");
    last_draws = menu_draws;
    unsigned elapsed = menu_frames > 300 ? menu_frames - 300 : 0;
    unsigned step = elapsed / 60 % ARRAY_SIZE(steps);
    if (menu_frames > 1 && !route_capture) {
        unsigned button = elapsed ? steps[(elapsed - 1) / 60 % ARRAY_SIZE(steps)].button : 0;
        unsigned phase = !button ? 0 : (button == SCE_CTRL_CROSS || button == SCE_CTRL_CIRCLE) ? 2 : 1;
        if (menu_frames <= 60) phase = 3;
        if (phase != last_phase) sum = run = 0;
        last_phase = phase;
        if (now <= previous) fail("menu presentation clock");
        unsigned us = now - previous;
        unsigned slot = run % ARRAY_SIZE(window);
        if (run >= ARRAY_SIZE(window)) sum -= window[slot];
        window[slot] = us;
        sum += us;
        if (++run >= ARRAY_SIZE(window) && sum > samples[phase].slow30)
            samples[phase].slow30 = sum;
        samples[phase].us += us;
        ++samples[phase].count;
        if (us > samples[phase].worst) {
            samples[phase].worst = us;
            samples[phase].frame = menu_frames;
            samples[phase].upload = menu_upload_us - last_upload;
        }
        if (us > 20000) ++samples[phase].over20;
    }
    previous = now;
    last_upload = menu_upload_us;
    if (menu_frames >= 300 && elapsed % 60 < 3) {
        if (elapsed % 60 == 0 && (mn_804A04F0.cur_menu != steps[step].menu ||
            mn_804A04F0.hovered_selection != steps[step].selection)) {
            char message[96];
            snprintf(message, sizeof(message), "menu frame=%u kind=%u selection=%u expected=%u:%u",
                     menu_frames, mn_804A04F0.cur_menu, mn_804A04F0.hovered_selection,
                     steps[step].menu, steps[step].selection);
            fail(message);
        }
        card_buttons = steps[step].button;
    }
    if (route_capture) {
        capture_choice(0);
        return;
    }
    if (elapsed != 60 * ARRAY_SIZE(steps)) return;
    sweep_summary_frame = menu_frames;
    char line[144];
    unsigned blocks = movie_audio.blocks - audio;
    unsigned audible = movie_audio.nonzero - nonzero;
    if (!blocks || !audible) fail("menu audio");
    snprintf(line, sizeof(line), "MENU entry_us=%llu draws=%u audio_blocks=%u nonzero=%u",
             (unsigned long long)entry, menu_draws, blocks, audible);
    report(line);
    snprintf(line, sizeof(line), "MENU exit_us=%u preload_us=%u setup_us=%u first_draw_present_us=%u",
             (unsigned)(menu_title_end - route_last), (unsigned)(menu_archive_start - menu_title_end),
             (unsigned)(menu_first_draw - menu_archive_start - menu_archive_us),
             (unsigned)(route_last + entry - menu_first_draw));
    report(line);
    snprintf(line, sizeof(line), "MENU archive_us=%u first_upload_us=%u later_upload_us=%u draw_us=%u finish_us=%u submit_us=%u",
             menu_archive_us, first_upload, menu_upload_us - first_upload,
             (unsigned)menu_entry_costs.draw, (unsigned)menu_entry_costs.finish, (unsigned)menu_entry_costs.submit);
    report(line);
    unsigned intervals = menu_frames - 60;
    snprintf(line, sizeof(line), "MENU us/frame draw=%u finish=%u overlay=%u submit=%u audio=%u wait=%u",
             (unsigned)(costs.draw/intervals), (unsigned)(costs.finish/intervals), (unsigned)(costs.overlay/intervals),
             (unsigned)(costs.submit/intervals), (unsigned)(costs.audio/intervals), (unsigned)(costs.wait/intervals));
    report(line);
    static const char* const names[] = {"idle", "navigation", "transition", "warmup"};
    for (unsigned i = 0; i < ARRAY_SIZE(samples); ++i) {
        snprintf(line, sizeof(line), "MENU %s intervals=%u us=%llu worst_us=%u over20=%u frame=%u slow30_us=%u upload_us=%u",
                 names[i], samples[i].count, (unsigned long long)samples[i].us,
                 samples[i].worst, samples[i].over20, samples[i].frame, samples[i].slow30, samples[i].upload);
        report(line);
    }
    if (scripted_menu) {
        sweep_done = true;
        card_buttons = 0;
        return;
    }
    AIReset();
    report("NATIVE PASS menu navigation");
    sceKernelExitProcess(0);
}

void test_decision(int next, int selected)
{
    if (next == decision && selected == choice) return;
    if (card_route && !route_capture && event_count < 32) {
        snprintf(route_events[event_count++], sizeof(route_events[0]),
                 "CARD decision=%d choice=%d frame=%u previous=%d:%d intervals=%u us=%llu max_us=%llu over20=%u",
                 next, selected, presents, decision, choice, presents > since + 32 ? presents - since - 32 : 0,
                 (unsigned long long)(last-first), (unsigned long long)longest, over20);
        if (card_route == 3) report(route_events[event_count-1]);
    }
    if (next < 0 || next > 20) fail("card decision");
    if (card_route == 7 && next == 3) {
        AIReset();
        report("NATIVE PASS corrupt warning");
        sceKernelExitProcess(0);
    }
    visited |= 1u << next;
    if (next == 19 && decision != 19) ++confirmations;
    decision = next;
    choice = selected;
    since = presents;
    first = last = longest = over20 = 0;
}

static void title_pose(HSD_JObj* j, unsigned* joints, unsigned* draws, unsigned* visible)
{
    for (; j; j = j->next) {
        unsigned index = (*joints)++;
        if (index >= 31) fail("extra title joints");
        for (HSD_DObj* d = j->u.dobj; d; d = d->next) {
            if (!d->mobj || !d->pobj || ++*draws > 29) fail("title draw list");
            if (!(j->flags & JOBJ_HIDDEN)) *visible |= 1u << index;
        }
        title_pose(j->child, joints, draws, visible);
    }
}

static unsigned joints, draws, visible;

void test_title_pose(HSD_JObj* root)
{
    title_pose(root, &joints, &draws, &visible);
    if (joints != 31 || draws != 29 || !visible || root->translate.y != -3)
        fail("opening title pose");
}

void test_opening(HSD_Archive* archive)
{
    if (HSD_SynthSFXGetPendingLoadCount() || movie_draws < 2 || !mark_draws ||
        movie_packets != 3036 || gm_804D67EC != 5678 || !movie_interval ||
        !visible || !title_draws || !background_draws)
        fail("opening sound bank or movie draw");
    if (card_route != 9) notice_movie_close();
    if (!archive || !HSD_ArchiveGetPublicAddress(archive, "TtlMoji_Top_joint") ||
        !HSD_ArchiveGetPublicAddress(archive, "ScTitle_cam_int1_camera") ||
        !HSD_ArchiveGetPublicAddress(archive, "TitleMark_sobjdesc") ||
        gm_GetCurrentGameMode() != GM_OPENING_MV ||
        gm_GetPreviousGameMode() != GM_BOOT || leave_data.mode_id != GM_OPENING_MV ||
        gm_GetCurrentSceneIndex() != 0 ||
        decision != 20 || test_init_count != 25 || (card_route != 3 && !loaded && !bank_pairs) ||
        ((card_route == 6 || card_route == 9) && (!loaded || (visited & (1u << 5)) || !leave_data.x0)) ||
        ((card_route == 1 || card_route == 5) && (!(visited & (1u << 7)) || !leave_data.x0)) ||
        (card_route == 2 && (confirmations != 2 || leave_data.x0)) ||
        (card_route == 4 && (!(visited & (1u << 8)) || !confirmations || leave_data.x0)))
        fail("boot leave");
    char line[160];
    snprintf(line, sizeof(line), "ROUTE intervals=%u us=%llu max_us=%llu peak_frame=%u over20=%u first_movie_interval_us=%llu",
             presents ? presents - 1 : 0, (unsigned long long)(route_last - route_first), (unsigned long long)route_max,
             route_peak, route_slow, (unsigned long long)movie_interval);
    if (card_route != 9) AIReset();
    for (unsigned i = 0; i < event_count; ++i) report(route_events[i]);
    report(line);
    snprintf(line, sizeof(line), "TITLE joints=%u descriptors=%u visible=%08x draws=%u background=%u tick=%u",
             joints, draws, visible, title_draws, background_draws, gm_804D67EC);
    report(line);
    snprintf(line, sizeof(line), "MOVIE packets=%u mark_draws=%u intervals=%u us=%llu max_us=%llu",
             movie_packets, mark_draws, movie_draws - 1, (unsigned long long)(movie_last - movie_first),
             (unsigned long long)movie_max);
    report(line);
    const char* names[] = {"MOVIE", "MODEL", "SLIDE", "BACKGROUND"};
    for (unsigned i = 0; i < OpeningPhaseCount; ++i) {
        struct OpeningProfile* p = &profile[i];
        if (!p->count) fail("missing opening phase");
        const char* name = names[i];
        if (i != OpeningMovie) {
            snprintf(line, sizeof(line), "%s intervals=%u us=%llu max_us=%u", name,
                     p->count, (unsigned long long)p->us, p->peak);
            report(line);
        }
        snprintf(line, sizeof(line), "PACE %s n=%u over20=%u peak=%u tick=%u slow30=%u end=%u hud30=%u",
                 name, p->count, p->slow, p->peak, p->peak_tick, p->window, p->end_tick, p->hud_window);
        report(line);
        struct OpeningTimes t = p->total, w = p->worst;
        snprintf(line, sizeof(line), "COST %s read/decode/wait/draw/finish/swap avg=%u/%u/%u/%u/%u/%u peak_frame=%u/%u/%u/%u/%u/%u",
                 name, t.read/p->count, (t.prepare+t.decode+t.upload)/p->count, t.wait/p->count, t.draw/p->count,
                 t.finish/p->count, t.submit/p->count, w.read, w.prepare+w.decode+w.upload, w.wait, w.draw, w.finish, w.submit);
        report(line);
    }
    snprintf(line, sizeof(line), "AUDIO blocks=%u nonzero=%u silence_max=%u gap_us=%u span_us=%llu tail_us=%llu",
             movie_audio.blocks, movie_audio.nonzero, movie_audio.longest_silence, movie_audio.max_gap_us,
             (unsigned long long)(movie_audio.last - movie_audio.first),
             (unsigned long long)(movie_audio.last - movie_audio.last_nonzero));
    report(line);
    extern unsigned stream_wraps, stream_stops;
    snprintf(line, sizeof(line), "STREAM wraps=%u stops=%u", stream_wraps, stream_stops);
    report(line);
    // Rev 2 opening.hps has 53 stereo packets, ending at 93.99 s.
    if (stream_stops != 2 || stream_wraps != 106 || movie_audio.nonzero < 9200 ||
        movie_audio.longest_silence > 10 || movie_audio.last_nonzero - movie_audio.first < 93000000)
        fail("opening audio discontinuity");
    if (window_end) {
        snprintf(line, sizeof(line), "WINDOW intervals=30 us=%llu end_frame=%u",
                 (unsigned long long)slow_window, window_end);
        report(line);
    }
    for (unsigned i = 0; i < route_slow && i < 16; ++i) {
        snprintf(line, sizeof(line), "STALL frame=%u us=%u", stalls[i].frame, stalls[i].us);
        report(line);
    }
    if (save_start) {
        snprintf(line, sizeof(line), "SAVE first_frame_us=%u pending_us=%u worker_us=%u transfers=%u transfer_us=%u",
                 (unsigned)(save_frame-save_prev), (unsigned)(save_end-save_start),
                 create_us, card_transfers, transfer_us);
        report(line);
        extern unsigned seeks, opens, position_us, write_us;
        snprintf(line, sizeof(line), "FILE seeks=%u reopens=%u position_us=%u write_us=%u",
                 seeks, opens, position_us, write_us);
        report(line);
    }
    snprintf(line, sizeof(line), "BANK nonzero stereo pairs=%u", bank_pairs);
    report(line);
    snprintf(line, sizeof(line), "PCM cpu3_requested=%d setter=%08x read=%08x mask=%08x",
             vita_cpu3, vita_pcm_set, vita_pcm_read, vita_pcm_mask);
    report(line);
    if (card_route == 9) return;
    report("NATIVE PASS GM_OPENING_MV GS_MOVIE_OPENING MvOpen title");
    sceKernelExitProcess(0);
    __builtin_unreachable();
}
void archives_closed(unsigned count, unsigned displayed, unsigned draws)
{
    char line[128];
    snprintf(line, sizeof(line), "ARCHIVES packets=%u requested=%u displayed=%u draws=%u",
             count, movie_packets, displayed, draws);
    report(line);
}

static void archives_presented(uint64_t now)
{
    static const unsigned buttons[] = {
        SCE_CTRL_UP, SCE_CTRL_CROSS, SCE_CTRL_DOWN, SCE_CTRL_CROSS,
        SCE_CTRL_CROSS, SCE_CTRL_CIRCLE, SCE_CTRL_DOWN, SCE_CTRL_CROSS,
        SCE_CTRL_START, SCE_CTRL_CIRCLE, SCE_CTRL_CIRCLE, SCE_CTRL_DOWN
    };
    static unsigned frame, step;
    card_buttons = 0;
    if (step == ARRAY_SIZE(buttons)) {
        if (++frame < 60) return;
        archives_css = true;
        archives_probe = false;
        css_presented(now);
        return;
    }
    if (++frame >= 60 && frame < 63) card_buttons = buttons[step];
    if (frame == 63) {
        frame = 0;
        ++step;
    }
}
#endif

void test_presented(uint64_t now)
{
    ++presents;
#ifdef DIRECT_NOTICE
    if (card_route) {
        if (card_route >= 10 && !menu_active && gm_GetCurrentGameMode() == GM_CAMERA_MODE) {
            if (card_route == 12) {
                if (css_modes[css_selection] != GM_CAMERA_MODE) fail("unexpected camera prompt");
                css_presented(now);
            }
            return;
        }
        if (menu_active) {
            static bool seeded;
            if (manual_profile && !seeded && gm_GetCurrentGameMode() == GM_MENU) {
                if (!loaded) fail("manual card not loaded");
                gm_801623FC(9990);
                seeded = true;
                css_report("MANUAL menu coins=999", "", now, 0, false);
            }
            if (card_route >= TrophyFull) { trophy_profile_presented(now); return; }
            if ((live_css || card_route == 12) && !route_capture) css_live_sample(now);
            if (archives_probe) {
                archives_presented(now);
                return;
            }
            if (live_css && !css_watch && !archives_css) {
                if (!menu_frames) {
                    if (recovery.first) sample_recovery(route_last, 0, true);
                    ++visit;
                }
                ++menu_frames;
                last_menu = now;
                card_buttons = 0;
                return;
            }
            if (card_route == 12 || css_watch || archives_css) css_presented(now);
            else menu_presented(now);
            return;
        }
        if (live_css) css_live_sample(now);
        if (card_route == 3 && menu_frames) {
            begin_recovery(now);
            menu_frames = 0;
            menu_title_end = menu_first_draw = 0;
            route_last = 0;
            live_sample(now, 0);
        }
        unsigned age = presents - since;
        if (demo_start) {
            if (!demo_frames) demo_first = now;
            else if (now - demo_last > demo_worst) demo_worst = now - demo_last;
            unsigned index = demo_frames % 30;
            if (demo_frames >= 30 && now - demo_recent[index] > demo_window)
                demo_window = now - demo_recent[index];
            demo_recent[index] = demo_last = now;
            ++demo_frames;
        }
        if (!route_last) {
            route_first = now;
        } else {
            if (now <= route_last) fail("route presentation clock");
            uint64_t delta = now - route_last;
            static unsigned last_draws;
            if (card_route == 3 && (movie_draws || live_start)) {
                if (recovery.first) sample_recovery(now, delta, false);
                else live_sample(now, delta);
                if (probe_requested && live_start && presents - live_start == 60)
                    title_probe = true;
                if (live_start && presents - live_start == 600 && title_draws && background_draws)
                    report("LIVE title 600 presentations");
            } else if (last_draws && !demo_start) opening_sample(now, delta);
            if (movie_draws != last_draws) {
                if (!last_draws) {
                    movie_interval = delta;
                    movie_first = now;
                } else if (delta > movie_max) movie_max = delta;
                movie_last = now;
                last_draws = movie_draws;
            }
            if (delta > route_max) {
                route_max = delta;
                route_peak = presents;
            }
            if (delta > 20000) {
                if (route_slow < 16) {
                    stalls[route_slow].frame = presents;
                    stalls[route_slow].us = delta;
                }
                ++route_slow;
            }
        }
        if (presents > 30 && now - recent[presents % 30] > slow_window) {
            slow_window = now - recent[presents % 30];
            window_end = presents;
        }
        recent[presents % 30] = now;
        route_last = now;
        if (card_route >= 10 || card_route == 3) menu_entry_costs = costs;
        if (save_start && !save_frame) save_frame = now;
        if (route_capture && route_capture < 25) capture_choice(age);
        card_buttons = 0;
        static unsigned skip_start;
        if ((card_route == 8 || card_route >= 10 || scripted_start) && movie_draws >= 60 && !skip_start) {
            if (!loaded || (visited & (1u << 5))) fail("demo save load");
            skip_start = presents;
            report(scripted_start ? "LIVE opening Start" : card_route >= 10 ? "MENU opening Start" : "DEMO opening Start");
        }
        if (skip_start && !live_start && presents - skip_start < 2) card_buttons = SCE_CTRL_START;
        if (scripted_menu && live_start && presents - live_start == 600) card_buttons = SCE_CTRL_START;
        if ((css_watch || archives_probe) && live_start && presents - live_start == 60) card_buttons = SCE_CTRL_START;
        if (sweep_done && visit == 1 && !recovery.first) card_buttons = SCE_CTRL_START;
        if ((card_route == 10 || card_route >= 12) && demo_start && demo_frames >= 60 && demo_frames < 62)
            card_buttons = SCE_CTRL_START;
        unsigned press = route_capture ? 48 : 152;
        if (card_route == 2 && decision == 5 && age >= 8 && age < 14)
            card_buttons = SCE_CTRL_CIRCLE;
        if (card_route != 3 && card_route < 6 && age >= press && age < press + 6) {
            if (decision == 5 && card_route == 2 && !choice)
                card_buttons = SCE_CTRL_RIGHT;
            else if (decision == 19 && choice != (card_route == 2 && confirmations == 1))
                card_buttons = choice ? SCE_CTRL_LEFT : SCE_CTRL_RIGHT;
            else if (decision == 5 || decision == 19 || decision == 7 || decision == 8)
                card_buttons = SCE_CTRL_CROSS;
        }
        if (age == 32) first = last = now;
        if (age > 32) {
            uint64_t delta = now - last;
            if (delta > longest) longest = delta;
            if (delta > 20000) ++over20;
            last = now;
        }
        return;
    }
#endif
    if (presents == 32) {
        audio_start = vita_audio_frames();
        memset(&costs, 0, sizeof(costs));
        first = last = now;
    } else if (presents > 32) {
        if (now <= last) fail("non-monotonic presentation");
        uint64_t delta = now - last;
        if (delta > longest) longest = delta;
        if (delta > 20000) ++over20;
        last = now;
        if (presents == 272) {
            measured = costs;
            audio_frames = vita_audio_frames() - audio_start;
        }
    }
}
int test_card_archives(void);
int test_card_update(void);

void check_card_model(int frame)
{
#ifdef DIRECT_NOTICE
    if (gm_GetCurrentGameMode() != GM_BOOT) return;
#endif
    HSD_GObj* object = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_MEMCARD];
    HSD_JObj* root = NULL;
    HSD_CObj* camera = NULL;
    for (; object; object = object->next) {
        if (object->classifier != HSD_GOBJ_CLASS_MEMCARD) continue;
        if (object->obj_kind == HSD_GObj_CameraKind && object->gxlink_prios == (1 << 19))
            camera = object->hsd_obj;
        if (object->obj_kind == HSD_GObj_JObjKind && object->gx_link == 19 &&
            object->proc && object->render_cb == HSD_GObj_JObjCallback)
            root = object->hsd_obj;
    }
    if (!camera || HSD_CObjGetNear(camera) != 10 || HSD_CObjGetFar(camera) != 5000 ||
        !root || root->translate.x != 21.5f || root->translate.y != 16.5f ||
        !root->child || root->child->parent != root || root->child->child)
        fail("card camera or joint");
    HSD_DObj* draw = root->child->u.dobj;
    for (int i = 0; i < 4; ++i, draw = draw->next) {
        if (!draw || !draw->pobj || !draw->mobj ||
#ifdef DIRECT_NOTICE
            draw->mobj->tevdesc ||
#else
            !draw->mobj->tevdesc ||
#endif
            draw->pobj->n_display != 1 || !draw->pobj->display || !draw->pobj->verts ||
            draw->pobj->display[0] != 0x98 ||
            draw->pobj->verts[0].stride != 6 || draw->pobj->verts[0].frac != 12)
            fail("card polygon or material");
        HSD_TObj* texture = draw->mobj->tobj;
        if ((texture != NULL) != (i % 2)) fail("card material order");
        if (texture && (!texture->imagedesc || texture->imagedesc->width != (i == 1 ? 56 : 48) ||
                        texture->imagedesc->height != (i == 1 ? 64 : 8)))
            fail("card texture");
        if (i == 1) {
            HSD_AObj* anim = draw->mobj->aobj;
            if (!anim || anim->end_frame != 20 || anim->curr_frame != frame ||
                !(anim->flags & AOBJ_LOOP)) fail("card animation");
            HSD_FObj* track = anim->fobj;
            for (int j = 0; j < 3; ++j, track = track->next)
                if (!track || track->obj_type != HSD_A_M_DIFFUSE_R + j ||
                    track->length != (j ? 10 : 7)) fail("card color track");
            if (track) fail("extra card color track");
        }
    }
    if (draw) fail("extra card material");
}

__attribute__((noreturn)) void test_scene(GameMode* mode, GameModeState* state, GameScene* scene)
{
    if (test_init_count != 25 || gm_GetCurrentGameMode() != GM_BOOT ||
        !(*(u16*) gmMainLib_GetTrophyCategoryFlags() & 4) ||
        gmMainLib_8015CDC8()->stocks != 3 || gmMainLib_8015CDE0()->stocks != 1 ||
        gm_GetPreviousGameMode() != GM_COUNT || mode->states != gm_Mode_Boot_States ||
        state != mode->states || state->on_enter != bootOnLoad || state->on_exit != bootOnLeave ||
        state->info.enter_data != &load_data || load_data.mode_id != GM_OPENING_MV ||
        load_data.x0 || load_data.x4 || !scene || scene->kind != GS_MEMCARD ||
        scene->on_enter != gm_Scene_MemCard_OnEnter || scene->on_frame != gm_Scene_MemCard_OnFrame ||
        !test_card_update() || !test_card_archives() ||
        HSD_GObjLibInitData.gproc_pri_max != 24 || !HSD_GObjPLinkHead[0] ||
        !HSD_GObj_GObjProcHead[0])
        fail("boot dispatch");
    HSD_GObj* window = HSD_GObjPLinkHead[21];
    if (!window || window->classifier != 20 || window->obj_kind != HSD_GObj_CameraKind ||
        !window->hsd_obj || window->gxlink_prios != 0x4000 || !HSD_GObjPLinkHead[17] ||
        !HSD_SisLib_804D1124[3] || !HSD_SisLib_804D797C || HSD_SisLib_804D797C->xA != 3)
        fail("message window");
    HSD_CObj* camera = window->hsd_obj;
    Vec3 eye;
    HSD_CObjGetEyePosition(camera, &eye);
    if (eye.z != 64 || HSD_CObjGetNear(camera) != 10 || HSD_CObjGetFar(camera) != 5000 ||
        HSD_CObjGetFov(camera) != 41.539f || HSD_CObjGetAspect(camera) != 1.18f)
        fail("message camera");
    check_card_model(test_ticks % 20);
    if (presents != 272 || !first || last <= first || last - first > UINT32_MAX)
        fail("presentation count");
    char timing[128];
    snprintf(timing, sizeof(timing), "CARD presents=%u intervals=%u us=%u max_us=%u over20=%u ticks=%d",
             presents, presents-32, (unsigned)(last-first), (unsigned)longest, over20, test_ticks);
    report(timing);
    char profile[224];
    snprintf(profile, sizeof(profile),
             "PROFILE us/frame draw=%u finish=%u copy=%u clear=%u scan=%u overlay=%u submit=%u wait=%u audio=%u output=%u blocks=%u",
             (unsigned)(measured.draw/240), (unsigned)(measured.finish/240),
             (unsigned)(measured.copy/240), (unsigned)(measured.clear/240),
             (unsigned)(measured.scan/240), (unsigned)(measured.overlay/240),
             (unsigned)(measured.submit/240), (unsigned)(measured.wait/240),
             (unsigned)(measured.audio/240), (unsigned)(measured.output/240), audio_frames);
    report(profile);
    SceDisplayFrameBuf frame = { .size = sizeof(frame) };
    if (sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.width != 960 || frame.height != 544 || frame.pitch != 960)
        fail("card scanout");
    FILE* out = fopen("ux0:data/card.rgba", "wb");
    if (!out || fwrite(frame.base, 960 * 544 * 4, 1, out) != 1 || fclose(out))
        fail("card capture");
#ifdef DIRECT_NOTICE
    report("NATIVE GM 25 initializers GM_BOOT GS_MEMCARD NoFile decision 5 GXM DObj SIS");
#else
    report("NATIVE GM 25 initializers GM_BOOT GS_MEMCARD NoFile decision 5 HSD XFB");
#endif
    if (sceGxmDisplayQueueFinish() < 0) fail("display queue");
    AIReset();
    report("NATIVE PASS boot-dispatch");
    sceKernelExitProcess(0);
    __builtin_unreachable();
}
#endif

int main(int argc, char** argv)
{
    report("NATIVE START");
#ifdef DIRECT_NOTICE
    FILE* route = fopen("ux0:data/MLNAT0001.route", "rb");
    if (route) {
        card_route = fgetc(route);
        route_capture = fgetc(route);
        vita_cpu3 = fgetc(route) == 1;
        int flags = card_route == 12 ? 0 : fgetc(route);
        if (flags != EOF && flags) {
            if (flags > 7 || card_route != 3 || route_capture) fail("live diagnostic route");
            probe_requested = flags & 1;
            scripted_start = flags & 2;
            scripted_menu = flags & 4;
        }
        if (card_route == 12) {
            css_selection = fgetc(route);
            int watch = fgetc(route);
            css_stress = watch == 2;
            css_watch = watch == 1 || css_stress;
            if (css_selection >= ARRAY_SIZE(css_modes)) fail("CSS mode selection");
        }
        if (card_route == LotteryDraw ? (route_capture != 0 && route_capture != 40) :
            card_route == 12 ? (route_capture != 0 && route_capture != 36 &&
                               !(route_capture == 37 && css_selection == 0)) :
            route_capture != 0 && route_capture != 7 && route_capture != 8 &&
            route_capture != 19 && (route_capture < 20 || route_capture >= 25 + (int)ARRAY_SIZE(menu_capture_frames)))
            fail("card image route");
        if ((card_route == TrophyFull || card_route == TrophyCoins) && route_capture) fail("trophy profile capture");
        if (card_route < 0 || card_route > 17 || fclose(route)) fail("card route");
        lottery_timing = card_route == LotteryDraw && !route_capture;
        // CSS input policy is independent of the live decoder and frame pipeline.
        if (card_route == 11 || card_route == 16 || card_route == 17 || css_watch) {
            if (route_capture || css_selection) fail("live CSS route");
            manual_profile = card_route == 16;
            archives_probe = card_route == 17;
            live_css = true;
            scripted_start = !manual_profile;
            card_route = 3;
            report(manual_profile ? "MANUAL natural opening" : css_watch ? "CSS live watch" : "CSS live interactive");
        }
    }
#endif
    vita_launch(argc, argv);
#ifndef TEST_DISPATCH
    extern int db_ScreenshotNumber;
    extern unsigned int db_ScreenshotPending;
    db_ScreenshotNumber = db_ScreenshotPending = 1;
#endif
    startup();
#ifdef TEST_DISPATCH
    fail("dispatch returned");
    return 1;
#else
    if (!db_AreItemSpawnsEnabled() || db_ScreenshotPending || db_ScreenshotNumber)
        fail("pre-dispatch settings");
    if (gmMainLib_8046B0F0.skip_intro || !gmMainLib_8046B0F0.x10 ||
        lbSnap_8001D338(0) || lbSnap_8001D338(1)) fail("GM cold boot or card probes");
    if (!free_head || free_head->size != 0xc000 - sizeof(SisBlock) || used_head)
        fail("SIS heap");
    void* text = HSD_SisLib_Alloc(128);
    if (!text || !used_head) fail("SIS allocation");
    HSD_SisLib_Free(text);
    if (used_head || !free_head || free_head->size != 0xc000 - sizeof(SisBlock))
        fail("SIS release");
    check_startup();
    check_components();
    check_audio();
    check_defaults();
    check_card();
    report("NATIVE PRE-DISPATCH defaults card roundtrip 5 SSM 348 sounds 4035 SEM pointers");
    if (DbLevel != DbLKind_Master || !arena_size) fail("launch settings");
    OSAlarm alarm;
    OSCreateAlarm(&alarm);
    OSSetAlarm(&alarm, OSMillisecondsToTicks(1), alarm_fired);
    OSTime before = OSGetTime();
    u32 retrace = VIGetRetraceCount();
    if (HSD_VISetUserPreRetraceCallback(before_retrace) ||
        HSD_VISetUserPostRetraceCallback(after_retrace) != gmMain_8015FDA0)
        fail("initial retrace callbacks");
    VIWaitForRetrace();
    VIWaitForRetrace();
    if (callbacks != 4 || HSD_VISetUserPreRetraceCallback(NULL) != before_retrace ||
        HSD_VISetUserPostRetraceCallback(gmMain_8015FDA0) != after_retrace) fail("retrace callbacks");
    if (PADGetSpec() != PAD_SPEC_5 || HSD_PadLibData.qnum != 5 ||
        HSD_PadLibData.queue != gmMain_8046B108 || !HSD_PadLibData.qcount ||
        HSD_PadLibData.queue[HSD_PadLibData.qread].stat[0].err ||
        HSD_PadLibData.rumble_info.max_list != 12) fail("HSD pad queue");
    if (fired != 1) fail("alarm");
    PADStatus pads[PAD_MAX_CONTROLLERS];
    PADRead(pads);
    PADClamp(pads);
    if (OSGetTime() <= before || VIGetRetraceCount() == retrace || pads[0].err ||
        !CARDProbe(0) || CARDProbe(1) || DVDConvertPathToEntrynum("/usa.ini") < 0 ||
        DVDConvertPathToEntrynum("/develop.ini") >= 0) fail("startup services");
    check_swap();
    report("NATIVE STARTUP HSD XFB AX PAD LB card GM SIS");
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
#endif
}
