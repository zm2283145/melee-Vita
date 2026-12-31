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
#include <psp2/kernel/threadmgr.h>
#include <psp2/gxm.h>
#include <psp2/display.h>
#include <psp2/ctrl.h>
#ifdef MANUAL_VS_HARDWARE
#include <psp2/power.h>
#endif
#include <signal.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#if defined(VITA_TRACE_MATCH) || defined(VITA_STADIUM_BENCHMARK)
#include <errno.h>
#endif
#if defined(VITA_STADIUM_BENCHMARK) || defined(VITA_CLASSIC_SMOKE)
#include <psp2/io/fcntl.h>
#include <psp2/kernel/clib.h>
#endif
#include <stdlib.h>
#include <string.h>
#include <sysdolphin/baselib/synth.h>
#ifdef DIRECT_NOTICE
#include "notice.h"
#include <melee/ft/ftdata.h>
#include <melee/ft/ftlib.h>
#include <melee/gm/gmvs.h>
#include <melee/gm/gm_1601.h>
#ifdef STOCK_CALLBACKS
#include <melee/ft/kinds/ftKoopa/forward.h>
#include <melee/ft/kinds/ftMewtwo/forward.h>
#include <melee/ft/kinds/ftSamus/forward.h>
#include <melee/ft/kinds/ftDonkey/forward.h>
#include <melee/ft/kinds/ftCaptain/forward.h>
#include <melee/ft/kinds/ftMars/forward.h>
#include <melee/ft/kinds/ftLuigi/forward.h>
#include <melee/ft/kinds/ftPurin/forward.h>
#include <melee/ft/kinds/ftPeach/forward.h>
#include <melee/ef/efasync.h>
#include <melee/ef/types.h>
#include <melee/it/types.h>
#include <melee/it/it_3F14.h>
#include <melee/gm/gmvsmelee.h>
#ifdef VITA_STADIUM_BENCHMARK
#include <melee/gm/gmvsmode.h>
#include <melee/gm/gm_1A3F.h>
#include <melee/mn/types.h>
#endif
#include <melee/gm/gmscene.h>
#include <melee/if/ifall.h>
#include <melee/if/iftime.h>
#include <melee/if/if_2F6E.h>
#include <melee/if/if_2F72.h>
#include <melee/if/types.h>
#include <melee/lb/lbarchive.h>
#endif
#include <melee/gm/gmmain_lib.h>
#include <melee/ft/ftanim.h>
#include <melee/ft/fighter.h>
#include <melee/ft/ftcommon.h>
#include <melee/ft/kinds/ftCommon/ftCo_Fall.h>
#ifdef VITA_STADIUM_CLOAK
#include <melee/ft/ft_0C88.h>
#endif
#include <melee/ft/ftparts.h>
#include <melee/ft/ft_081B.h>
#include <melee/ft/ft_084E.h>
#include <melee/ft/ftchangeparam.h>
#include <melee/ft/ftwalkcommon.h>
#include <melee/lb/lbanim.h>
#include <melee/lb/lb_00F9.h>
#include <melee/ft/kinds/ftCommon/ftCo_0A01.h>
#include <melee/ft/kinds/ftCommon/ftCo_Bury.h>
#include <melee/ft/kinds/ftCommon/ftCo_Dash.h>
#include <melee/ft/kinds/ftCommon/ftCo_Jump.h>
#include <melee/ft/kinds/ftCommon/ftCo_KneeBend.h>
#include <melee/ft/kinds/ftCommon/ftCo_Turn.h>
#include <sysdolphin/baselib/gobjplink.h>
#include <sysdolphin/baselib/gobjproc.h>
#include <melee/ft/ftCo_800C7CA0.h>
#include <melee/ft/ft_0C8C.h>
#include <melee/ft/types.h>
#include <melee/cm/types.h>
#include <sysdolphin/baselib/objalloc.h>
#include <melee/gm/gmopening.h>
#include <melee/mn/mnmain.h>
#include <melee/gr/grdatfiles.h>
#include <melee/gr/ground.h>
#include <melee/cm/camera.h>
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
extern HSD_Particle* hsd_804D0908[16];
#include <sysdolphin/baselib/generator.h>
#include <melee/gr/grpstadium.h>
#include <melee/ef/eflib.h>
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

#ifdef MANUAL_VS_HARDWARE
static char deferred_menu[2048];
#ifndef VITA_MIX_WORKER
// The opening ends at tick 5678. Defer its 120-frame reports until the next regular write.
static char movie_log[64 * 1024];
static unsigned movie_log_used;
static bool movie_log_ready;
#endif
#endif

#ifdef VITA_CLASSIC_BENCHMARK
static unsigned classic_log_us;
#endif
#if defined(VITA_REGULAR_ENDING) && (!defined(VITA_CLASSIC_SMOKE) || defined(VITA_CLASSIC_BENCHMARK))
static char classic_log[32768];
static unsigned classic_log_used;
static bool classic_logging;

// Only copied text crosses threads. Keep slow card appends off the AX clock.
static SceUID log_ready, log_free;
static struct {
    unsigned size;
    char bytes[sizeof(classic_log)];
} log_slots[4];

static int write_log(SceSize size, void* args)
{
    for (unsigned i = 0; ; i = (i + 1) % ARRAY_SIZE(log_slots)) {
        if (sceKernelWaitSema(log_ready, 1, NULL) < 0) sceKernelExitProcess(1);
        FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
        unsigned n = log_slots[i].size;
        if (!log || fwrite(log_slots[i].bytes, 1, n, log) != n || fclose(log) ||
            sceKernelSignalSema(log_free, 1) < 0) sceKernelExitProcess(1);
    }
}

static void flush_classic_log(void)
{
    if (!classic_log_used) return;
#ifdef VITA_CLASSIC_BENCHMARK
    uint64_t began = sceKernelGetProcessTimeWide();
#endif
    static unsigned slot;
    if (!log_ready) {
        log_ready = sceKernelCreateSema("log ready", 0, 0, ARRAY_SIZE(log_slots), NULL);
        log_free = sceKernelCreateSema("log free", 0, ARRAY_SIZE(log_slots), ARRAY_SIZE(log_slots), NULL);
        SceUID thread = sceKernelCreateThread("log writer", write_log, 0x10000101, 0x10000, 0, 0, NULL);
        if (log_ready < 0 || log_free < 0 || thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0)
            sceKernelExitProcess(1);
    }
    if (sceKernelWaitSema(log_free, 1, NULL) < 0) sceKernelExitProcess(1);
    memcpy(log_slots[slot].bytes, classic_log, classic_log_used);
    log_slots[slot].size = classic_log_used;
    slot = (slot + 1) % ARRAY_SIZE(log_slots);
    if (sceKernelSignalSema(log_ready, 1) < 0) sceKernelExitProcess(1);
    classic_log_used = 0;
#ifdef VITA_CLASSIC_BENCHMARK
    classic_log_us += sceKernelGetProcessTimeWide() - began;
#endif
}

static void append_log(const char* message)
{
    size_t n = strlen(message);
    if (n >= sizeof(classic_log)) sceKernelExitProcess(1);
    if (n + 1 > sizeof(classic_log) - classic_log_used) flush_classic_log();
    memcpy(classic_log + classic_log_used, message, n);
    classic_log_used += n;
    classic_log[classic_log_used++] = '\n';
}
#endif
static void report(const char* message)
{
#if defined(VITA_REGULAR_ENDING) && (!defined(VITA_CLASSIC_SMOKE) || defined(VITA_CLASSIC_BENCHMARK))
    // On hardware even a single append can stall several presentations.
    if (manual_vs && strncmp(message, "NATIVE ", 7)) {
#ifndef VITA_MIX_WORKER
        if (movie_log_ready) {
            for (char* p = movie_log; *p; ) {
                char* end = strchr(p, '\n');
                if (end) *end = 0;
                append_log(p);
                if (!end) break;
                p = end + 1;
            }
            movie_log_ready = false;
            movie_log_used = 0;
        }
#endif
        if (deferred_menu[0]) {
            append_log(deferred_menu);
            deferred_menu[0] = 0;
        }
#ifdef VITA_CLASSIC_BENCHMARK
        if (!strncmp(message, "MANUAL ", 7) || !strncmp(message, "STAGE ", 6) ||
            !strncmp(message, "VS ", 3) || !strcmp(message, "CLASSIC Master Hand")) {
            char stamp[40];
            snprintf(stamp, sizeof(stamp), "EVENT at=%u", (unsigned)sceKernelGetProcessTimeWide());
            append_log(stamp);
        }
#endif
        append_log(message);
        if (!classic_logging) flush_classic_log();
        return;
    }
    flush_classic_log();
    if (log_ready && (sceKernelWaitSema(log_free, ARRAY_SIZE(log_slots), NULL) < 0 ||
                      sceKernelSignalSema(log_free, ARRAY_SIZE(log_slots)) < 0))
        sceKernelExitProcess(1);
#endif
#ifdef VITA_CLASSIC_BENCHMARK
    uint64_t began = sceKernelGetProcessTimeWide();
#endif
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
#ifdef MANUAL_VS_HARDWARE
#ifndef VITA_MIX_WORKER
    if (log && movie_log_ready) {
        if (fprintf(log, "%s\n", movie_log) < 0) sceKernelExitProcess(1);
        movie_log_ready = false;
        movie_log_used = 0;
    }
#endif
    if (log && deferred_menu[0]) {
        if (fprintf(log, "%s\n", deferred_menu) < 0) sceKernelExitProcess(1);
        deferred_menu[0] = 0;
    }
#endif
    if (!log || fprintf(log, "%s\n", message) < 0 || fclose(log))
        sceKernelExitProcess(1);
#ifdef VITA_CLASSIC_BENCHMARK
    classic_log_us += sceKernelGetProcessTimeWide() - began;
#endif
}

void bench_note(const char* line)
{
    report(line);
}

#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
static void fail(const char* where);
void manual_movie_finished(void)
{
    vita_movie_pcm_finish();
    int n = snprintf(movie_log + movie_log_used, sizeof(movie_log) - movie_log_used,
                     "INTRO PCM blocks=%u nonzero=%u longest_silence=%u late=%u max_gap_us=%u "
                     "starved=%u max_wait_us=%u packets=%u",
                     movie_audio.blocks, movie_audio.nonzero, movie_audio.longest_silence,
                     movie_audio.late, movie_audio.max_gap_us, movie_audio.starved,
                     movie_audio.max_wait_us, movie_packets);
    if (n < 0 || (unsigned)n >= sizeof(movie_log) - movie_log_used) fail("intro PCM format");
    movie_log_ready = true;
    movie_audio = (struct MovieAudio){0};
}
#endif

#ifdef DIRECT_NOTICE
#ifdef MANUAL_VS_HARDWARE
static void report_menu(const char* line);
#endif
void opening_codec(int stage, int code)
{
    char line[120];
    snprintf(line, sizeof(line), "LIVE codec=%s stage=%d raw=%08x",
             stage ? "TurboJPEG fallback" : "SceJpeg", stage, (unsigned)code);
    report(line);
}

void notice_stats(int scene, unsigned frames, unsigned elapsed)
{
    extern unsigned css_cache_bytes, css_menu_hits, css_relay_reads;
    char line[160];
    snprintf(line, sizeof(line), "LIVE scene=%d banks=%u us=%u css=%u menu=%u relay=%u",
             scene, frames, elapsed, css_cache_bytes, css_menu_hits, css_relay_reads);
#ifdef MANUAL_VS_HARDWARE
    report_menu(line);
#else
    report(line);
#endif
}
#endif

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
#ifdef VITA_DEBUG_FRAME_DUMP
    SceDisplayFrameBuf frame = { .size = sizeof(frame) };
    if (sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.width != 960 || frame.height != 544 ||
        frame.pitch != 960 || ((u32*) frame.base)[272 * frame.pitch + 480] != 0)
        fail("black VI scanout");
    void* old = frame.base;
#endif
    HSD_VISetBlack(false);
    HSD_VICopyXFBAsync(HSD_RP_SCREEN);
    HSD_VIWaitXFBFlush();
    if (HSD_VIData.xfb[0].status != HSD_VI_XFB_DISPLAY ||
        HSD_VIData.xfb[1].status != HSD_VI_XFB_FREE) fail("unblanked XFB ownership");
#ifdef VITA_DEBUG_FRAME_DUMP
    if (sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.base == old || frame.pitch != 960 ||
        ((u32*) frame.base)[272 * frame.pitch + 480] != 0xff000000u ||
        ((u32*) frame.base)[272 * frame.pitch] != 0) fail("unblanked XFB scanout");
#endif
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
bool manual_vs;

static int route_capture;
int demo_stage_override;
int demo_replay;
int demo_stock;
static bool item_images;
static bool vs_stock;
static bool vs_results;
static bool vs_live;
static bool vs_exchange;
static bool vs_specials;
static bool vs_charges;
static bool vs_falcon;
static bool vs_projectiles;
static const struct VsPair {
    CharacterKind kind[2];
    unsigned icon[2];
    float x[2], y[2];
    const char* name;
    const char* level[2];
} blasters = {
    { CKind_Fox, CKind_Falco }, { 10, 9 }, { -23.5f, -30.5f }, { 11.5f, 11.5f },
    "Fox vs Falco", { "VS Fox CPU level 9", "VS Falco CPU level 9" }
}, jolts = {
    { CKind_Pikachu, CKind_Pichu }, { 19, 18 }, { -16.5f, -23.5f }, { 18.5f, 4.5f },
    "Pikachu vs Pichu", { "VS Pikachu CPU level 9", "VS Pichu CPU level 9" }
}, bows = {
    { CKind_Link, CKind_CLink }, { 16, 17 }, { 18.3f, 24.f }, { 11.5f, 11.5f },
    "Link vs Young Link", { "VS Link CPU level 9", "VS Young Link CPU level 9" }
}, swords = {
    { CKind_Mars, CKind_Emblem }, { 23, 24 }, { 11.3f, 18.3f }, { 4.5f, 4.5f },
    "Marth vs Roy", { "VS Marth CPU level 9", "VS Roy CPU level 9" }
}, rush = {
    { CKind_Ganon, CKind_Luigi }, { 8, 2 }, { 24.f, -16.5f }, { 18.5f, 18.5f },
    "Ganondorf vs Luigi", { "VS Ganondorf CPU level 9", "VS Luigi CPU level 9" }
}, thunder = {
    { CKind_Ness, CKind_GameWatch }, { 11, 22 }, { -16.5f, 4.5f }, { 11.5f, 4.5f },
    "Ness vs Game and Watch", { "VS Ness CPU level 9", "VS Game and Watch CPU level 9" }
}, cutter = {
    { CKind_Kirby, CKind_Purin }, { 13, 20 }, { -2.7f, -9.5f }, { 11.5f, 4.5f },
    "Kirby vs Jigglypuff", { "VS Kirby CPU level 9", "VS Jigglypuff CPU level 9" }
}, ice = {
    { CKind_PopoNana, CKind_Mario }, { 12, 1 }, { -9.5f, -23.5f }, { 11.5f, 18.5f },
    "Ice Climbers vs Mario", { "VS Climbers CPU level 9", "VS Mario CPU level 9" }
}, fire = {
    { CKind_Zelda, CKind_Peach }, { 15, 4 }, { 11.3f, -2.7f }, { 11.5f, 18.5f },
    "Zelda vs Peach", { "VS Zelda CPU level 9", "VS Peach CPU level 9" }
}, needles = {
    { CKind_Zelda, CKind_Mario }, { 15, 1 }, { 11.3f, -23.5f }, { 11.5f, 18.5f },
    "Sheik vs Mario", { "VS Zelda CPU level 9", "VS Mario CPU level 9" }
};
static const struct VsPair* vs_pair;
static bool vs_shield;
static bool vs_impact;
static CharacterKind vs_fighter(int slot)
{
    if (vs_pair) return vs_pair->kind[slot];
    if (vs_specials) return slot ? CKind_Mewtwo : CKind_Koopa;
    if (vs_charges) return slot ? CKind_Donkey : CKind_Samus;
    if (vs_projectiles) return slot ? CKind_Yoshi : CKind_DrMario;
    return slot ? CKind_Captain : CKind_Mario;
}
static StKind vs_stage = St_Kind_PStadium;
static bool vs_stage_images;
static bool vs_watch;
static int demo_players = 4;
static unsigned placed_slots;
#ifdef STOCK_CALLBACKS
static unsigned selected_slots;
static bool manual_match;
static unsigned rendered_frames;
#if defined(VITA_TRACE_MATCH) || defined(VITA_STADIUM_MOTION)
static int trace_item_kind(Item_GObj* obj)
{
    Item* item = obj ? obj->user_data : NULL;
    return item ? (int)item->kind : -1;
}
#endif

#ifdef MANUAL_VS_HARDWARE
struct ManualTimes manual_times;
#ifdef VITA_STADIUM_ANGLES
// Joint and particle SRT matrices are built on the main thread. The worker
// consumes frozen matrices and never touches this cache.
void benchmark_angle(float angle, float* s, float* c)
{
    static struct Angle { unsigned key; float sine, cosine; } angles[512];
    unsigned key;
    memcpy(&key, &angle, sizeof(key));
    if ((key << 1) == 0) {
        *s = angle;
        *c = 1.0f;
        ++manual_times.angle_hit;
        return;
    }
    struct Angle* entry = &angles[(key * 2654435761u) >> 23];
    if (entry->key == key) {
        *s = entry->sine;
        *c = entry->cosine;
        ++manual_times.angle_hit;
        return;
    }
    *s = sinf(angle);
    *c = cosf(angle);
    if (isfinite(angle)) *entry = (struct Angle){key, *s, *c};
    ++manual_times.angle_miss;
}
#endif
bool css_hover, css_pick;
unsigned css_preload_us;
static struct {
    uint64_t last, exit_start, drained, released;
    int from;
    unsigned dvd, upload, swap, follow;
#ifdef VITA_MENU_HANDOFF
    unsigned archive, menu, css;
    char trial[512];
#endif
    char transition[256];
} handoff;
static struct CssPeak {
    unsigned count, interval, update, draw, upload, preload, dvd, swap;
} css_peak[3];

static void report_menu(const char* line)
{
    char batch[1536];
    int n = snprintf(batch, sizeof(batch), "%s%s", line, handoff.transition);
    if (n < 0 || (unsigned)n >= sizeof(batch)) fail("menu report");
    static const char* names[] = {"hover", "pick", "after"};
    for (unsigned i = 0; i < ARRAY_SIZE(css_peak); ++i) {
        struct CssPeak* p = &css_peak[i];
        if (!p->count) continue;
        int len = snprintf(batch + n, sizeof(batch) - n,
            "\nCSS event=%s n=%u max_us=%u update=%u draw=%u upload=%u preload=%u dvd=%u swap=%u",
            names[i], p->count, p->interval, p->update, p->draw, p->upload, p->preload, p->dvd, p->swap);
        if (len < 0 || (unsigned)len >= sizeof(batch) - n) fail("CSS event format");
        n += len;
    }
    // Avoid opening and closing the log between outgoing and incoming menus.
    if ((menu_active == SharedMenu || menu_active == CharacterSelect
#if VITA_MENU_HANDOFF
         || menu_title_active()
#endif
        ) &&
        !strncmp(line, "LIVE ", 5) && strlen(deferred_menu) + n + 2 <= sizeof(deferred_menu)) {
        if (deferred_menu[0]) strcat(deferred_menu, "\n");
        strcat(deferred_menu, batch);
    } else {
        report(batch);
    }
    handoff.transition[0] = 0;
    memset(css_peak, 0, sizeof(css_peak));
}

struct PageTimes {
    unsigned intervals, us, worst12;
};
static struct {
    uint64_t previous, times[12];
    unsigned page, count, next;
} menu_history;

static struct {
    uint64_t start, update_start, draw_start;
    unsigned frames, ticks, first_tick, update, draw;
#ifdef VITA_STADIUM_BENCHMARK
    uint64_t previous_end;
    unsigned frame_bins[5], max_frame_us;
#endif
    unsigned dispatches, samples, ground, fighter, item, effect, other;
#if defined(VITA_STADIUM_PROFILE) || (defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK))
    struct ProcCost {
        unsigned address, link, calls, us;
    } costs[256];
    unsigned dropped;
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    unsigned state_hash;
#endif
#endif
    struct PageTimes main, vs;
    unsigned transition_max;
} pace;

static void menu_interval(uint64_t now)
{
    unsigned page = mn_804A04F0.cur_menu;
    unsigned elapsed = now - menu_history.previous;
    if (!menu_history.previous || page != menu_history.page) {
        if (menu_history.previous && elapsed > pace.transition_max)
            pace.transition_max = elapsed;
        menu_history.page = page;
        menu_history.count = menu_history.next = 0;
    } else if (page == MENU_KIND_MAIN || page == MENU_KIND_VS) {
        struct PageTimes* stats = page == MENU_KIND_MAIN ? &pace.main : &pace.vs;
        ++stats->intervals;
        stats->us += elapsed;
        if (menu_history.count == 12) {
            unsigned span = now - menu_history.times[menu_history.next];
            if (span > stats->worst12) stats->worst12 = span;
        }
    }
    menu_history.previous = now;
    menu_history.times[menu_history.next] = now;
    menu_history.next = (menu_history.next + 1) % 12;
    if (menu_history.count < 12) ++menu_history.count;
}

#ifdef VITA_STADIUM_PROFILE
bool benchmark_item_link(unsigned link)
{
    return link == HSD_GOBJ_PLINK_ITEM;
}
#endif

#if defined(VITA_STADIUM_PROFILE) || (defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK))
static void sample_callback(unsigned link, unsigned elapsed)
{
    extern unsigned benchmark_proc;
    unsigned address = __atomic_load_n(&benchmark_proc, __ATOMIC_RELAXED);
    unsigned slot = (address >> 2) % ARRAY_SIZE(pace.costs);
    for (unsigned i = 0; address && i < ARRAY_SIZE(pace.costs); ++i) {
        struct ProcCost* cost = &pace.costs[(slot + i) % ARRAY_SIZE(pace.costs)];
        if (!cost->address || (cost->address == address && cost->link == link)) {
            cost->address = address;
            cost->link = link;
            ++cost->calls;
            cost->us += elapsed;
            return;
        }
    }
    ++pace.dropped;
}
#endif

#ifdef VITA_STADIUM_PROFILE
static void append_profile(char* line, unsigned capacity, unsigned used)
{
    int n = snprintf(line + used, capacity - used,
        "\nPROFILE run_us=%u item_update_us=%u item_calls=%u item_us=%u accessory_us=%u effect_us=%u sprites=%u "
        "sprite_vertices=%u decode_px=%u ramp_px=%u copy_px=%u dropped=%u anchor=%08x",
        manual_times.run_us, manual_times.item_update_us, manual_times.item_calls,
        manual_times.item_us, manual_times.accessory_us, manual_times.effect_us,
        manual_times.sprites, manual_times.sprite_vertices, manual_times.decode_px,
        manual_times.ramp_px, manual_times.copy_px, pace.dropped, (unsigned)manual_present_end);
    if (n < 0 || (unsigned)n >= capacity - used) fail("PROFILE format");
    used += n;
    // This window resets immediately after reporting. Consume the six
    // largest totals in place, without allocating or sorting in the hot path.
    for (unsigned rank = 0; rank < 6; ++rank) {
        struct ProcCost* best = NULL;
        for (unsigned i = 0; i < ARRAY_SIZE(pace.costs); ++i) {
            struct ProcCost* cost = &pace.costs[i];
            if (cost->us && (!best || cost->us > best->us)) best = cost;
        }
        if (!best) break;
        n = snprintf(line + used, capacity - used, " hot%u=%08x:%u:%u:%u",
                     rank, best->address, best->link, best->calls, best->us);
        if (n < 0 || (unsigned)n >= capacity - used) fail("PROFILE callback format");
        used += n;
        best->us = 0;
    }
}
#endif

int manual_proc_begin(void)
{
    if (!manual_match || pace.dispatches++ % 17) return 0;
    ++pace.samples;
    return 1;
}

unsigned manual_proc_time(void)
{
    return (unsigned)sceKernelGetProcessTimeWide();
}

void manual_proc_end(unsigned link, unsigned start)
{
    unsigned elapsed = manual_proc_time() - start;
#ifdef VITA_STADIUM_PROFILE
    sample_callback(link, elapsed);
    if (link == HSD_GOBJ_PLINK_ITEM) {
        manual_times.item_update_us += elapsed;
        ++manual_times.item_calls;
    }
#elif defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    if (tune.aux & 134217728) sample_callback(link, elapsed);
#endif
    switch (link) {
    case HSD_GOBJ_PLINK_GROUND: pace.ground += elapsed; break;
    case HSD_GOBJ_PLINK_FIGHTER: pace.fighter += elapsed; break;
    case HSD_GOBJ_PLINK_ITEM: pace.item += elapsed; break;
    case HSD_GOBJ_PLINK_EFFECT_UNK0:
    case HSD_GOBJ_PLINK_EFFECT_UNK1: pace.effect += elapsed; break;
    default: pace.other += elapsed; break;
    }
}

#ifdef VITA_STADIUM_CPU
struct CpuSample {
    SceUID id;
    int rc;
    SceKernelThreadInfo info;
};
static struct CpuSample cpu_start[2];

static void sample_threads(struct CpuSample samples[2])
{
    SceUID ids[] = { sceKernelGetThreadId(), benchmark_fighter_thread() };
    for (unsigned i = 0; i < ARRAY_SIZE(ids); ++i) {
        struct CpuSample* s = &samples[i];
        *s = (struct CpuSample){ .id = ids[i], .info.size = sizeof(s->info) };
        if (s->id > 0) s->rc = sceKernelGetThreadInfo(s->id, &s->info);
        else s->rc = s->id;
    }
}

static void append_threads(char* line, unsigned capacity, unsigned used,
                           const struct CpuSample end[2])
{
    for (unsigned i = 0; i < ARRAY_SIZE(cpu_start); ++i) {
        const struct CpuSample* a = &cpu_start[i];
        const struct CpuSample* b = &end[i];
        // The fighter thread is created lazily. Its first lifetime starts
        // inside this window, so there is no earlier run time to subtract.
        bool created = i == 1 && !a->id && b->id > 0;
        bool valid = !a->rc && !b->rc && b->id > 0 && (created || a->id == b->id) &&
                     b->info.runClocks >= a->info.runClocks;
        int n = snprintf(line + used, capacity - used,
            "\nCPU role=%s id=%d start_id=%d rc=%d start_rc=%d new=%d run=%lld "
            "start_cpu=%d cpu=%d last=%d moves=%lld preempt=%lld mask=%x status=%x wait=%x",
            i ? "fighter" : "main", b->id, a->id, b->rc, a->rc, created,
            valid ? (long long)(b->info.runClocks - a->info.runClocks) : -1LL,
            a->id > 0 && !a->rc ? a->info.lastExecutedCpuId : -1,
            b->id > 0 && !b->rc ? b->info.currentCpuId : -1,
            b->id > 0 && !b->rc ? b->info.lastExecutedCpuId : -1,
            valid ? (long long)(unsigned)(b->info.changeCpuCount - (unsigned)a->info.changeCpuCount) : -1LL,
            valid ? (long long)(unsigned)(b->info.threadPreemptCount - a->info.threadPreemptCount) : -1LL,
            (unsigned)b->info.currentCpuAffinityMask, b->info.status, b->info.waitType);
        if (n < 0 || (unsigned)n >= capacity - used) fail("CPU format");
        used += n;
    }
}
#endif

#ifdef MATCH_PROFILE
#include "vitaprofiler.h"
static struct vp_context profile;
static struct vp_slot profile_slots[65536];
static unsigned tracing, producers;
static uint64_t trace_start;

static uint64_t profile_clock(void* unused) { return sceKernelGetProcessTimeWide(); }
static uint32_t profile_thread(void* unused) { return sceKernelGetThreadId(); }

void match_metric(enum MatchMetric id, unsigned value)
{
    if (!__atomic_load_n(&tracing, __ATOMIC_ACQUIRE)) return;
    __atomic_add_fetch(&producers, 1, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&tracing, __ATOMIC_SEQ_CST))
        vp_counter(&profile, id, value);
    __atomic_sub_fetch(&producers, 1, __ATOMIC_SEQ_CST);
}

static void profile_finish(void)
{
    if (!__atomic_exchange_n(&tracing, 0, __ATOMIC_SEQ_CST)) return;
    while (__atomic_load_n(&producers, __ATOMIC_SEQ_CST)) sceKernelDelayThread(100);
    struct vp_stats stats;
    if (vp_get_stats(&profile, &stats)) fail("profile stats");
    int fd = sceIoOpen("ux0:data/MLNAT0001.vprf", SCE_O_CREAT | SCE_O_EXCL | SCE_O_WRONLY, 0666);
    if (fd < 0) fail("profile open");
    struct vp_wire_header header;
    static uint8_t bytes[256 * VP_WIRE_EVENT_SIZE];
    static struct vp_event events[256];
    vp_wire_header_init(&header, trace_start);
    if (vp_encode_wire_header_le(&header, bytes) ||
        sceIoWrite(fd, bytes, VP_WIRE_HEADER_SIZE) != VP_WIRE_HEADER_SIZE) fail("profile header");
    unsigned total = 0, n;
    while ((n = vp_drain(&profile, events, 256))) {
        for (unsigned i = 0; i < n; ++i)
            if (vp_encode_event_le(&events[i], bytes + i * VP_WIRE_EVENT_SIZE)) fail("profile encode");
        int size = n * VP_WIRE_EVENT_SIZE;
        if (sceIoWrite(fd, bytes, size) != size) fail("profile write");
        total += n;
    }
    if (sceIoClose(fd) < 0 || total != stats.accepted) fail("profile drain");
    char line[96];
    snprintf(line, sizeof(line), "VPRF events=%u dropped=%u", total, stats.dropped);
    report(line);
}
#endif

void manual_update_begin(unsigned tick)
{
#if defined(VITA_REGULAR_ENDING) && (!defined(VITA_CLASSIC_SMOKE) || defined(VITA_CLASSIC_BENCHMARK))
    // The boss load has no VS panel. Keep its setup messages in one batch,
    // even when no match or menu is active between scenes.
    int mode = gm_GetCurrentGameMode();
    bool batch = mode == GM_CLASSIC || mode == GM_CLASSIC_GOVER ||
                 mode == GM_CHALLENGER_APPROACH;
    if (classic_logging && !batch) flush_classic_log();
    classic_logging = batch;
#endif
#ifdef MATCH_PROFILE
    if (manual_match && !trace_start) {
        struct vp_config config = {profile_slots, 65536, profile_clock, NULL, profile_thread, NULL};
        if (vp_init(&profile, &config)) fail("profile init");
        trace_start = sceKernelGetProcessTimeWide();
        __atomic_store_n(&tracing, 1, __ATOMIC_RELEASE);
    }
#endif
    BENCH_PHASE("update");
    css_hover = css_pick = false;
    css_preload_us = 0;
    handoff.swap = manual_times.swap;
    pace.first_tick = tick;
#ifdef VITA_STADIUM_CPU
    if (manual_match && !pace.frames) sample_threads(cpu_start);
#endif
    pace.update_start = sceKernelGetProcessTimeWide();
    if (!pace.frames) pace.start = pace.update_start;
}

#ifdef VITA_ADVENTURE_BENCHMARK
unsigned trophy_dispatch_us;
static unsigned trophy_ticks, trophy_update_us;
#endif

void manual_update_end(unsigned tick)
{
    BENCH_PHASE("pose");
    pace.draw_start = sceKernelGetProcessTimeWide();
    pace.update += pace.draw_start - pace.update_start;
#ifdef MATCH_PROFILE
    match_metric(ProfileUpdate, pace.draw_start - pace.update_start);
#endif
    pace.ticks += tick - pace.first_tick;
#ifdef VITA_ADVENTURE_BENCHMARK
    trophy_ticks = tick - pace.first_tick;
    trophy_update_us = pace.draw_start - pace.update_start;
#endif
}

#ifdef VITA_STADIUM_FAST
struct Tune tune = {VITA_WORLD_W, VITA_WORLD_H, 1, 0, 444, 222, 0, 1, 1, 0, 2, 0, 5400, 3, {-1, -1, -1, -1}};

static void apply_clocks(void)
{
    int arm = tune.arm ? scePowerSetArmClockFrequency(tune.arm) : 0;
    int gpu = tune.gpu ? scePowerSetGpuClockFrequency(tune.gpu) : 0;
    int xbar = tune.gpu > 111 ? scePowerSetGpuXbarClockFrequency(166) : 0;
    int bus = tune.arm > 333 ? scePowerSetBusClockFrequency(222) : 0;
    char line[192];
    snprintf(line, sizeof(line), "CLOCK requested=%d/%d status=%d/%d/%d/%d arm=%d gpu=%d bus=%d xbar=%d",
             tune.arm, tune.gpu, arm, gpu, bus, xbar, scePowerGetArmClockFrequency(),
             scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
    report(line);
}
#define BENCH_PLAYERS (tune.players % 100)
// players 1xx repeats the first two fighters in their second costume.
// players 2xx starts the lineup at Fox: Fox, Link, Mario, Captain Falcon.
#define BENCH_KIND(i) (tune.kinds[i] >= 0 ? tune.kinds[i] : tune.players >= 200 ? bench_kind[((i) + 2) & 3] : tune.players >= 100 ? bench_kind[(i) & 1] : bench_kind[i])
#define BENCH_COLOR(i) (tune.kinds[i] < 0 && tune.players >= 100 && tune.players < 200 && (i) >= 2)
#define BENCH_STAGE (tune.stage ? (StKind)tune.stage : St_Kind_PStadium)
#define BENCH_TICKS ((unsigned)tune.ticks)
#define BENCH_STOCKS tune.stocks
#else
#define BENCH_TICKS 5400u
#define BENCH_STOCKS 3
#define BENCH_PLAYERS 2
#define BENCH_KIND(i) bench_kind[i]
#define BENCH_COLOR(i) 0
#define BENCH_STAGE St_Kind_PStadium
#endif
#ifdef VITA_STADIUM_BENCHMARK
// Mario, Captain Falcon, Fox, Link
static const u8 bench_kind[4] = {8, 0, 2, 6};
#endif

static void reset_window(void)
{
    memset(&pace, 0, sizeof(pace));
    manual_times = (struct ManualTimes){0};
}

#ifdef VITA_MENU_HANDOFF
unsigned menu_archive_total;
extern unsigned css_cache_bytes, css_menu_hits, card_buttons, movie_draws;
static unsigned menu_step, menu_age;

static void drive_menu_trial(uint64_t now)
{
    static uint64_t start;
    static unsigned pulse;
    if (!start) start = now;
    if (now - start > 90000000) fail("menu route timeout");
    card_buttons = 0;
    if (!menu_active && !menu_title_active()) {
        if (!menu_step && movie_draws >= 60 && movie_draws % 60 < 3)
            card_buttons = SCE_CTRL_START;
        return;
    }
    ++menu_age;
    if (menu_age == 15 && handoff.trial[0]) {
        report(handoff.trial);
        handoff.trial[0] = 0;
    }
    if (menu_age > 360) fail("menu input timeout");
    if (menu_step == 8) {
        if (menu_age == 45) {
            if (sceGxmDisplayQueueFinish() < 0) fail("menu display drain");
            report("MENU DONE cycles=2");
            sceKernelExitProcess(0);
        }
        return;
    }
    if (!menu_active) {
        if (menu_age >= 90 && menu_age % 90 < 3) card_buttons = SCE_CTRL_START;
    } else if (menu_active == CharacterSelect) {
        if (menu_age >= 90 && menu_age < 130) card_buttons = SCE_CTRL_CIRCLE;
    } else if (menu_age >= 90 && (menu_age - 90) % 60 < 3) {
        if ((menu_age - 90) % 60 == 0) {
            if (menu_step % 4 == 3) pulse = SCE_CTRL_CIRCLE;
            else if (mn_804A04F0.cur_menu == MENU_KIND_MAIN)
                pulse = mn_804A04F0.hovered_selection == SEL_MAIN_VS ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
            else if (mn_804A04F0.cur_menu == MENU_KIND_VS &&
                     mn_804A04F0.hovered_selection == SEL_VS_MELEE) pulse = SCE_CTRL_CROSS;
            else fail("menu unexpected page");
        }
        card_buttons = pulse;
    }
}
#endif

static void record_menu_present(uint64_t now)
{
#ifdef VITA_MENU_HANDOFF
    if (handoff.released && handoff.last) {
        static const int route[] = {0, SharedMenu, CharacterSelect, SharedMenu, 0};
        unsigned i = menu_step % 4;
        if (menu_step >= 8 || handoff.from != route[i] || menu_active != route[i+1] ||
            handoff.trial[0]) fail("menu unexpected handoff");
        ++menu_step;
        int n = snprintf(handoff.trial, sizeof(handoff.trial),
            "HANDOFF from=%d to=%d us=%u leave=%u drain=%u teardown=%u setup=%u update=%u draw=%u "
            "dvd=%u upload=%u retire=%u archive=%u images=%u pooled=%u pages=%u menu_bytes=%u css_bytes=%u "
            "arm=%d gpu=%d bus=%d xbar=%d",
            handoff.from, menu_active, (unsigned)(now - handoff.last),
            (unsigned)(handoff.exit_start - handoff.last), (unsigned)(handoff.drained - handoff.exit_start),
            (unsigned)(handoff.released - handoff.drained), (unsigned)(pace.update_start - handoff.released),
            (unsigned)(pace.draw_start - pace.update_start), (unsigned)(now - pace.draw_start),
            menu_dvd_us - handoff.dvd, menu_upload_us, menu_retire_us, menu_archive_total - handoff.archive,
            menu_images, menu_pooled, menu_pages, css_menu_hits - handoff.menu, css_cache_bytes - handoff.css,
            scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(),
            scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
        if (n < 0 || (unsigned)n >= sizeof(handoff.trial)) fail("menu handoff format");
    }
    handoff.archive = menu_archive_total;
    handoff.menu = css_menu_hits;
    handoff.css = css_cache_bytes;
#else
    if (handoff.released && handoff.last &&
        ((handoff.from == SharedMenu && menu_active == CharacterSelect) ||
         (handoff.from == CharacterSelect && menu_active == StageSelect))) {
        snprintf(handoff.transition, sizeof(handoff.transition),
                 "\nHANDOFF from=%d to=%d us=%u leave=%u drain=%u teardown=%u setup=%u update=%u draw=%u dvd=%u upload=%u",
                 handoff.from, menu_active, (unsigned)(now - handoff.last),
                 (unsigned)(handoff.exit_start - handoff.last),
                 (unsigned)(handoff.drained - handoff.exit_start),
                 (unsigned)(handoff.released - handoff.drained),
                 (unsigned)(pace.update_start - handoff.released),
                 (unsigned)(pace.draw_start - pace.update_start), (unsigned)(now - pace.draw_start),
                 menu_dvd_us - handoff.dvd, menu_upload_us);
    } else if (menu_active == CharacterSelect && handoff.last && !handoff.released) {
        if (css_pick || css_hover || handoff.follow) {
            struct CssPeak* p = &css_peak[css_pick ? 1 : css_hover ? 0 : 2];
            unsigned interval = now - handoff.last;
            ++p->count;
            if (interval > p->interval)
                *p = (struct CssPeak){p->count, interval, pace.draw_start - pace.update_start,
                    now - pace.draw_start, menu_upload_us - handoff.upload, css_preload_us,
                    menu_dvd_us - handoff.dvd, manual_times.swap - handoff.swap};
        }
        if (css_pick) handoff.follow = 5;
        else if (handoff.follow) --handoff.follow;
    }
#endif
    handoff.released = 0;
    handoff.last = now;
    handoff.dvd = menu_dvd_us;
    handoff.upload = menu_upload_us;
}

#ifdef VITA_STADIUM_BENCHMARK
static uint64_t benchmark_start;
enum { WatchStarting, WatchReady, WatchFailed, WatchExternal };
static unsigned benchmark_watch_state, benchmark_rng, benchmark_seed = 0x09219a62;
static unsigned benchmark_matches, benchmark_frames, benchmark_results;
static bool benchmark_full;
static unsigned benchmark_present, benchmark_sim, benchmark_tick, benchmark_finished;
static SceUID benchmark_main;
const char* benchmark_phase = "startup";
unsigned benchmark_proc;
#ifdef VITA_STADIUM_MOTION
// One record per completed dispatch. Only the last tick of a presentation
// can acquire a vertex sample; the other ticks were intentionally not drawn.
static struct MotionSample {
    unsigned match, tick, sim, us, present;
    int action, air, item, secondary;
    unsigned flags, batch;
    float x, y, z, vy, kb_y, prev_y, anim, hitlag, damage, root_y, screen_y, vertex_y;
} motion_samples[512];
_Static_assert(sizeof(struct MotionSample) == 92, "motion trace layout");
static unsigned motion_used, motion_total, motion_draws;
static int motion_fd;
static struct {
    unsigned count, flags;
    int line, skip, ignore, remap, action;
    float from, to, bottom0, bottom1, contact, left, right, y0, y1;
} motion_floor;

static unsigned capture_tick, capture_saves;
static float capture_initial;

static struct EcbStep {
    unsigned tick, flags;
    int action, step, steps, locked;
    float anim, root, joint[6], loaded, desired, before, after;
} ecb_load = { .loaded = NAN, .root = NAN }, ecb_history[4], ecb_at_snap[4];

static Fighter* motion_owner(CollData* cd)
{
    if (!manual_match || !cd->x0_gobj || cd->x0_gobj != Player_GetEntity(0)) return NULL;
    Fighter* fp = cd->x0_gobj->user_data;
    return fp && cd == &fp->coll_data ? fp : NULL;
}

void benchmark_capture_save(Fighter* fp, int initial)
{
    if (!motion_owner(&fp->coll_data)) return;
    if (initial) {
        capture_initial = fp->x2174.y;
        capture_saves = 0;
    } else {
        ++capture_saves;
    }
}

// Read already-computed matrices only: resolving a dirty constraint here
// would change the pose that the release code is about to restore.
static void capture_pose(Fighter* fp, const char* phase, float root, float bottom)
{
    HSD_JObj* top = fp->parts[0].joint;
    HSD_JObj* trans = fp->parts[ftParts_GetBoneIndex(fp, FtPart_TransN)].joint;
    HSD_JObj* rot = fp->parts[ftParts_GetBoneIndex(fp, FtPart_XRotN)].joint;
    HSD_JObj* hip = fp->parts[ftParts_GetBoneIndex(fp, FtPart_HipN)].joint;
    char line[512];
    int n = snprintf(line, sizeof(line),
        "CAPTURE tick=%u phase=%s action=%d anim=%.3f bound=%d fp=%.3f root=%.3f bottom=%.3f"
        " initial=%.3f saves=%u saved=%.3f offset=%.3f scale=%.3f local=%.3f,%.3f,%.3f,%.3f"
        " world=%.3f,%.3f,%.3f,%.3f dirty=%d%d%d%d",
        __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED) + 1, phase, fp->motion_id,
        fp->cur_anim_frame, !!fp->x2226_b2, fp->cur_pos.y, root, bottom,
        capture_initial, capture_saves, fp->x2174.y, fp->x1A70.y, fp->x34_scale.y,
        top->translate.y, trans->translate.y, rot->translate.y, hip->translate.y,
        top->mtx[1][3], trans->mtx[1][3], rot->mtx[1][3], hip->mtx[1][3],
        !!HSD_JObjMtxIsDirty(top), !!HSD_JObjMtxIsDirty(trans),
        !!HSD_JObjMtxIsDirty(rot), !!HSD_JObjMtxIsDirty(hip));
    if (n < 0 || n >= (int)sizeof(line)) fail("CAPTURE format");
    report(line);
}

void benchmark_capture_release(Fighter* victim, Fighter* released, float anchor, int adjust)
{
    if (!motion_owner(&victim->coll_data)) return;
    if (!victim->x2226_b2) {
        capture_initial = NAN;
        capture_saves = 0;
    }
    capture_tick = __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED) + 1;
    capture_pose(victim, victim != released ? "anchor" : adjust ? "detach-adjust" : "detach",
                 anchor, victim->coll_data.ecb.bottom.y);
}

void benchmark_ecb_load(CollData* cd, unsigned flags, const float* joint_y)
{
    Fighter* fp = motion_owner(cd);
    if (!fp) return;
    ecb_load.flags = flags;
    ecb_load.root = cd->cur_pos.y;
    ecb_load.loaded = cd->desired_ecb.bottom.y;
    for (int i = 0; i < 6; ++i) ecb_load.joint[i] = joint_y[i] - cd->cur_pos.y;
    if (capture_tick == __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED) + 1)
        capture_pose(fp, "load", cd->cur_pos.y, ecb_load.loaded);
}

void benchmark_ecb_step(CollData* cd, int step, int steps, int locked)
{
    Fighter* fp = motion_owner(cd);
    if (!fp) return;
    memmove(ecb_history, ecb_history + 1, sizeof(ecb_history) - sizeof(*ecb_history));
    struct EcbStep* s = &ecb_history[ARRAY_SIZE(ecb_history) - 1];
    *s = step ? s[-1] : ecb_load;
    if (!step) ecb_load = (struct EcbStep){ .loaded = NAN, .root = NAN };
    s->tick = __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED) + 1;
    s->action = fp->motion_id;
    s->anim = fp->cur_anim_frame;
    s->step = step + 1;
    s->steps = steps;
    s->locked = locked;
    s->desired = cd->desired_ecb.bottom.y;
    s->before = cd->prev_ecb.bottom.y;
    s->after = cd->ecb.bottom.y;
}

void benchmark_floor_snap(CollData* cd, int ignore, int remap)
{
    Fighter* fp = motion_owner(cd);
    if (!fp || motion_floor.count++) return;
    memcpy(ecb_at_snap, ecb_history, sizeof(ecb_at_snap));
    motion_floor.action = fp->motion_id;
    motion_floor.line = cd->floor.index;
    motion_floor.flags = cd->floor.flags;
    motion_floor.skip = cd->floor_skip;
    motion_floor.ignore = ignore;
    motion_floor.remap = remap;
    motion_floor.from = cd->prev_pos.y;
    motion_floor.to = cd->cur_pos.y;
    motion_floor.bottom0 = cd->prev_ecb.bottom.y;
    motion_floor.bottom1 = cd->ecb.bottom.y;
    motion_floor.contact = cd->contact.y;
    MapLine* line = mpGetGroundCollLine()[cd->floor.index].inner;
    CollVtx* verts = mpGetGroundCollVtx();
    motion_floor.left = verts[line->v0_idx].pos.x;
    motion_floor.right = verts[line->v1_idx].pos.x;
    motion_floor.y0 = verts[line->v0_idx].pos.y;
    motion_floor.y1 = verts[line->v1_idx].pos.y;
}

static void motion_flush(void)
{
    unsigned bytes = motion_used * sizeof(*motion_samples);
    if (bytes && sceIoWrite(motion_fd, motion_samples, bytes) != (int)bytes)
        fail("MOTION write");
    motion_used = 0;
}

void benchmark_motion_tick(unsigned tick)
{
    static struct MotionSample previous;
    unsigned snaps = motion_floor.count;
    capture_tick = 0;
    if (previous.match != benchmark_matches) memset(ecb_history, 0, sizeof(ecb_history));
    motion_floor.count = 0;
    if (!manual_match) return;
    HSD_GObj* player = Player_GetEntity(0);
    Fighter* fp = player ? player->user_data : NULL;
    if (!fp) return;
    if (fp->kind != Ft_Kind_Mario || fp->player_idx != 0) fail("MOTION lineup");
    if (motion_used == ARRAY_SIZE(motion_samples)) motion_flush();
    motion_samples[motion_used++] = (struct MotionSample){
        .match = benchmark_matches, .tick = tick, .sim = gmVs_GetSceneController()->state.frame_count,
        .us = (unsigned)(sceKernelGetProcessTimeWide() - benchmark_start),
        .action = fp->motion_id, .air = fp->ground_or_air,
        .item = trace_item_kind(fp->item_gobj), .secondary = trace_item_kind(fp->x1978),
        .flags = (!!fp->is_sleeping) | (!!fp->invisible << 1) | (!!fp->x2226_b5 << 2) |
                 (!!fp->is_metal << 3) | (!!fp->x197C << 4) | (!!fp->x1984_heldItemSpec << 5) |
                 (!!fp->x221E_b5 << 6) | ((unsigned)fp->x1968_jumpsUsed << 8),
        .batch = ~0u, .x = fp->cur_pos.x, .y = fp->cur_pos.y, .z = fp->cur_pos.z,
        .vy = fp->self_vel.y, .kb_y = fp->x8c_kb_vel.y, .prev_y = fp->prev_pos.y,
        .anim = fp->cur_anim_frame, .hitlag = fp->dmg.x195c_hitlag_frames,
        .damage = fp->dmg.x1830_percent, .root_y = NAN, .screen_y = NAN, .vertex_y = NAN
    };
    struct MotionSample* now = &motion_samples[motion_used - 1];
    if (motion_total && previous.match == now->match && previous.tick + 1 == tick &&
        previous.air == GA_Air && now->air == GA_Ground && now->y > previous.y) {
        char line[512];
        int n = snprintf(line, sizeof(line),
            "RISE match=%u tick=%u action=%d->%d y=%.3f->%.3f final=%d flags=%x snaps=%u",
            now->match, tick, previous.action, now->action, previous.y, now->y,
            fp->coll_data.floor.index, (unsigned)fp->coll_data.floor.flags, snaps);
        if (n < 0 || n >= (int)sizeof(line)) fail("RISE format");
        if (snaps) {
            int extra = snprintf(line + n, sizeof(line) - n,
                " first=%d at=%d bits=%x skip=%d ignore=%d remap=%d root=%.3f,%.3f"
                " bottom=%.3f,%.3f contact=%.3f segment=%.3f,%.3f:%.3f,%.3f",
                motion_floor.line, motion_floor.action, motion_floor.flags, motion_floor.skip,
                motion_floor.ignore, motion_floor.remap, motion_floor.from, motion_floor.to,
                motion_floor.bottom0, motion_floor.bottom1, motion_floor.contact,
                motion_floor.left, motion_floor.y0, motion_floor.right, motion_floor.y1);
            if (extra < 0 || extra >= (int)sizeof(line) - n) fail("RISE detail");
        }
        report(line);
        if (snaps) {
            ftData_x44_t* ids = fp->ft_data->x44;
            for (unsigned i = 0; i < ARRAY_SIZE(ecb_at_snap); ++i) {
                const struct EcbStep* s = &ecb_at_snap[i];
                if (!s->steps) continue;
                n = snprintf(line, sizeof(line),
                    "ECB rise=%u tick=%u action=%d anim=%.3f step=%d/%d flags=%x lock=%d"
                    " root=%.3f joints=%d:%.3f,%d:%.3f,%d:%.3f,%d:%.3f,%d:%.3f,%d:%.3f"
                    " loaded=%.3f desired=%.3f before=%.3f after=%.3f",
                    tick, s->tick, s->action, s->anim, s->step, s->steps, s->flags, s->locked,
                    s->root, ids->unk0, s->joint[0], ids->unk2, s->joint[1], ids->unk4, s->joint[2],
                    ids->unk6, s->joint[3], ids->unk8, s->joint[4], ids->unkA, s->joint[5],
                    s->loaded, s->desired, s->before, s->after);
                if (n < 0 || n >= (int)sizeof(line)) fail("ECB format");
                report(line);
            }
        }
    }
    previous = *now;
    ++motion_total;
}

void benchmark_motion_draw(unsigned batch, float vertex_y, float root_y, float screen_y)
{
    if (!manual_match || !motion_used) return;
    struct MotionSample* s = &motion_samples[motion_used - 1];
    if (s->tick != __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED) ||
        s->match != benchmark_matches || s->present) return;
    s->present = benchmark_frames + 1;
    s->batch = batch;
    s->vertex_y = vertex_y;
    s->root_y = root_y;
    s->screen_y = screen_y;
    ++motion_draws;
}
#endif
#ifdef VITA_STADIUM_CLOAK
unsigned benchmark_refracted;
static bool cloak_triggered;
static unsigned cloak_presents;
#endif

static void benchmark_external_watch(const char* reason)
{
    __atomic_store_n(&benchmark_watch_state, WatchExternal, __ATOMIC_RELEASE);
    char line[96];
    snprintf(line, sizeof(line), "BENCH WATCH external-only reason=%s", reason);
    report(line);
}

void benchmark_update_tick(unsigned tick)
{
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
    if (manual_match && (tune.aux & 134217728)) {
        // Hash only simulation values, never padding, pointers or wall time.
        unsigned hash = (pace.state_hash ^ *HSD_RandSeedPtr) * 16777619u;
        for (int i = 0; i < BENCH_PLAYERS; ++i) {
            HSD_GObj* player = Player_GetEntity(i);
            Fighter* fp = player ? player->user_data : NULL;
            if (!fp) continue;
            const float fields[] = {fp->cur_pos.x, fp->cur_pos.y, fp->cur_pos.z, fp->cur_anim_frame,
                                    fp->coll_data.ecb.bottom.y, fp->self_vel.x, fp->self_vel.y};
            for (unsigned j = 0; j < ARRAY_SIZE(fields); ++j) {
                unsigned bits;
                memcpy(&bits, &fields[j], sizeof(bits));
                hash = (hash ^ bits) * 16777619u;
            }
            hash = (hash ^ fp->motion_id) * 16777619u;
            hash = (hash ^ fp->ground_or_air) * 16777619u;
            hash = (hash ^ fp->coll_data.floor.index) * 16777619u;
        }
        pace.state_hash = hash;
    }
#endif
#ifdef VITA_STADIUM_CLOAK
    if (manual_match && !cloak_triggered && gmVs_GetSceneController()->state.frame_count == 240) {
        HSD_GObj* player = Player_GetEntity(1);
        Fighter* fp = player ? player->user_data : NULL;
        if (!fp || fp->player_idx != 1 || fp->is_sleeping || fp->x2226_b4 || !p_ftCommonData)
            fail("CLOAK P2 unavailable");
        ftCo_800C88D4(player, p_ftCommonData->x7CC, true);
        if (!fp->x2226_b5) fail("CLOAK P2 activation");
        cloak_triggered = true;
        report("CLOAK P2 active sim=240");
    }
#endif
    __atomic_store_n(&benchmark_tick, tick, __ATOMIC_RELAXED);
    __atomic_store_n(&benchmark_rng, *HSD_RandSeedPtr, __ATOMIC_RELAXED);
}

// Never inspect live game objects or use the main thread's stdio stream on a stall.
static int benchmark_watch(SceSize size, void* args)
{
    unsigned last = 0;
    uint64_t progress = benchmark_start;
    int priority = sceKernelGetThreadCurrentPriority();
    for (;;) {
        unsigned state = __atomic_load_n(&benchmark_watch_state, __ATOMIC_ACQUIRE);
        if (state == WatchExternal) return 0;
        unsigned present = __atomic_load_n(&benchmark_present, __ATOMIC_ACQUIRE);
        uint64_t now = sceKernelGetProcessTimeWide();
        if (present != last) {
            last = present;
            progress = now;
        }
        bool timeout = now - benchmark_start >= 900000000ULL;
        bool stalled = now - progress >= (present ? 15000000ULL : 60000000ULL);
        if (state == WatchReady && (timeout || stalled)) {
            if (__atomic_exchange_n(&benchmark_finished, 1, __ATOMIC_ACQ_REL)) return 0;
        } else if (__atomic_load_n(&benchmark_finished, __ATOMIC_ACQUIRE)) return 0;
        SceKernelThreadInfo info = {.size = sizeof(info)};
        int rc = sceKernelGetThreadInfo(benchmark_main, &info);
        // Keep progress independent of the main thread's stdio and allocator locks.
        char line[384];
        int n = sceClibSnprintf(line, sizeof(line),
            "%s phase=%s present=%u sim=%u tick=%u idle_us=%u "
            "proc=%08x anchor=%08x thread_rc=%d status=%x wait=%x id=%x "
            "rng=%08x us=%u run_lo=%08x main_prio=%x watch_prio=%x cpu=%d\n",
            timeout ? "NATIVE FAIL BENCH timeout" : stalled ? "NATIVE FAIL BENCH stall" : "BENCH WATCH",
            __atomic_load_n(&benchmark_phase, __ATOMIC_RELAXED), present,
            __atomic_load_n(&benchmark_sim, __ATOMIC_RELAXED),
            __atomic_load_n(&benchmark_tick, __ATOMIC_RELAXED),
            (unsigned)(now - progress), __atomic_load_n(&benchmark_proc, __ATOMIC_RELAXED),
            (unsigned)benchmark_watch, rc, info.status, info.waitType, info.waitId,
            __atomic_load_n(&benchmark_rng, __ATOMIC_RELAXED), (unsigned)(now - benchmark_start),
            (unsigned)info.runClocks, info.currentPriority, priority, info.lastExecutedCpuId);
        int fd = sceIoOpen("ux0:data/MLNAT0001.watch",
                           SCE_O_WRONLY | SCE_O_CREAT |
                           (state == WatchReady ? SCE_O_APPEND : SCE_O_TRUNC), 0666);
        bool written = fd >= 0 && n > 0 && (unsigned)n < sizeof(line) &&
                       sceIoWrite(fd, line, n) == n;
        if (fd >= 0 && sceIoClose(fd) < 0) written = false;
        if (state == WatchReady && (timeout || stalled)) sceKernelExitProcess(written ? 1 : 2);
        if (!written) break;
        if (state == WatchStarting &&
            !__atomic_compare_exchange_n(&benchmark_watch_state, &state, WatchReady, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return 0;
        if (sceKernelDelayThread(1000000) < 0) break;
    }
    unsigned state = __atomic_load_n(&benchmark_watch_state, __ATOMIC_ACQUIRE);
    if (state != WatchExternal)
        __atomic_compare_exchange_n(&benchmark_watch_state, &state, WatchFailed, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
    return 0;
}

static void benchmark_begin(void)
{
#ifdef VITA_STADIUM_CLOAK
#ifdef VITA_CLOAK_CONTROL
    report("BENCH START stadium-cloak control");
#elif defined(VITA_CLOAK_REFRACT)
    report("BENCH START stadium-cloak refract");
#elif defined(VITA_CLOAK_COMBINED)
    report("BENCH START stadium-cloak combined");
#else
    report("BENCH START stadium-cloak solo");
#endif
#else
    FILE* mode = fopen("ux0:data/MLNAT0001.mode", "rb");
    if (mode) {
        char value[5];
        bool valid = fread(value, 1, sizeof(value), mode) == 4 && !ferror(mode) &&
                     !memcmp(value, "full", 4);
        if (fclose(mode) || !valid) fail("BENCH invalid mode");
        benchmark_full = true;
    } else if (errno != ENOENT) fail("BENCH mode open");
    FILE* seed = fopen("ux0:data/MLNAT0001.seed", "rb");
    if (seed) {
        bool valid = fread(&benchmark_seed, sizeof(benchmark_seed), 1, seed) == 1 &&
                     fgetc(seed) == EOF && !ferror(seed);
        if (fclose(seed) || !valid) fail("BENCH invalid seed");
    } else if (errno != ENOENT) fail("BENCH seed open");
    report(benchmark_full ? "BENCH START stadium-v4 full" : "BENCH START stadium-v4 short");
#ifdef VITA_STADIUM_CONCAT
    report("CONCAT scalar delayed stores");
#endif
#ifdef VITA_STADIUM_HOT
    report("HOT animation=4 collision=3 O3");
#endif
#ifdef VITA_STADIUM_PREP
    report(VITA_STADIUM_PREP ? "PREP v1 before" : "PREP v1 after");
#endif
#ifdef VITA_STADIUM_480
#ifdef VITA_STADIUM_FAST
    FILE* settings = fopen("ux0:data/MLNAT0001.tune", "rb");
    if (settings) {
        int* v = &tune.w;
        for (unsigned i = 0; i < sizeof(tune) / sizeof(int); ++i)
            if (fscanf(settings, "%d", &v[i]) != 1) {
                if (i < 10) fail("BENCH invalid tune");
                break;  // players and stage are optional
            }
        fclose(settings);
    } else if (errno != ENOENT) fail("BENCH tune open");
    if (!(tune.w == 960 && tune.h == 544) && !(tune.w == 848 && tune.h == 480) &&
        !(tune.w == 720 && tune.h == 408)) fail("BENCH world size");
    if (tune.players % 100 < 2 || tune.players % 100 > 4 || tune.players >= 300 || tune.stage < 0) fail("BENCH lineup setting");
    if (tune.ticks < 600 || tune.ticks > 36000 || tune.stocks < 1 || tune.stocks > 99) fail("BENCH length setting");
    for (int i = 0; i < 4; ++i)
        if (tune.kinds[i] < -1 || tune.kinds[i] > 25) fail("BENCH character setting");
    extern int vita_mix_cpu3, vita_aux_worker;
    vita_mix_cpu3 = tune.cpu3 & 1;
    vita_aux_worker = tune.aux;
    extern void vita2d_set_vblank_wait(int);
    vita2d_set_vblank_wait(tune.vblank);
    apply_clocks();
    char world[224];
    snprintf(world, sizeof(world), "WORLD v3 requested=%dx%d display=960x544 linear mixer=worker fighters=neon"
             " tune=%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d", tune.w, tune.h, tune.w, tune.h, tune.vblank, tune.serial,
             tune.arm, tune.gpu, tune.cpu3, tune.cached, tune.aux, tune.skip, tune.players, tune.stage);
    report(world);
    snprintf(world, sizeof(world), "CAST ticks=%d stocks=%d kinds=%d,%d,%d,%d", tune.ticks, tune.stocks,
             tune.kinds[0], tune.kinds[1], tune.kinds[2], tune.kinds[3]);
    report(world);
    skin_probe();
#else
    report("WORLD v2 requested=848x480 display=960x544 linear");
#endif
#ifdef VITA_STADIUM_480_CHECK
    report("PIXELS START");
#endif
#endif
#ifdef VITA_STADIUM_CPU
    report("CPU v1 run=runClocks boundaries=PACE");
#endif
#ifdef VITA_STADIUM_MOTION
    motion_fd = sceIoOpen("ux0:data/MLNAT0001-motion.bin", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (motion_fd < 0) fail("MOTION open");
    report("MOTION v1 slot=0 bytes=92");
#endif
#endif
    benchmark_main = sceKernelGetThreadId();
    char line[112];
    if (benchmark_main < 0) {
        snprintf(line, sizeof(line), "BENCH WATCH main_rc=%08x create_rc=skipped start_rc=skipped",
                 (unsigned)benchmark_main);
        report(line);
        benchmark_external_watch("main");
        return;
    }
    SceUID thread = sceKernelCreateThread("Stadium watchdog", benchmark_watch,
                                          0x10000100, 0x10000, 0, 0, NULL);
    if (thread < 0) {
        snprintf(line, sizeof(line), "BENCH WATCH create_rc=%08x start_rc=skipped", (unsigned)thread);
        report(line);
        benchmark_external_watch("create");
        return;
    }
    int start = sceKernelStartThread(thread, 0, NULL);
    snprintf(line, sizeof(line), "BENCH WATCH create_rc=%08x start_rc=%08x",
             (unsigned)thread, (unsigned)start);
    report(line);
    if (start < 0) {
        sceKernelDeleteThread(thread);
        benchmark_external_watch("start");
        return;
    }
    uint64_t wait_start = sceKernelGetProcessTimeWide();
    while (__atomic_load_n(&benchmark_watch_state, __ATOMIC_ACQUIRE) == WatchStarting) {
        if (sceKernelGetProcessTimeWide() - wait_start >= 5000000 ||
            sceKernelDelayThread(1000) < 0) {
            benchmark_external_watch("not-ready");
            return;
        }
    }
    if (__atomic_load_n(&benchmark_watch_state, __ATOMIC_ACQUIRE) == WatchReady)
        report("BENCH WATCH ready");
    else benchmark_external_watch("worker");
}

static void benchmark_complete(const char* marker)
{
    BENCH_PHASE("drain");
    retire_stadium_frame();
    if (sceGxmDisplayQueueFinish() < 0) fail("benchmark display drain");
    if (__atomic_exchange_n(&benchmark_finished, 1, __ATOMIC_ACQ_REL)) return;
#ifdef MATCH_PROFILE
    profile_finish();
#endif
#ifdef VITA_STADIUM_MOTION
    motion_flush();
    if (sceIoClose(motion_fd) < 0 || !motion_total || !motion_draws) fail("MOTION incomplete");
    char summary[96];
    snprintf(summary, sizeof(summary), "MOTION DONE ticks=%u draws=%u", motion_total, motion_draws);
    report(summary);
#endif
    report(marker);
    sceKernelExitProcess(0);
}

void benchmark_vs_mode(void)
{
    if (gm_GetCurrentGameMode() != GM_VS || benchmark_matches) fail("benchmark mode");
    gm_SetGameModeStateId(gmVsMode_State_Vs);
}

void benchmark_vs_setup(int kind)
{
#ifdef VITA_STADIUM_CLOAK
    if (kind != GS_VS) fail("CLOAK match ended before 720");
#else
    if (!benchmark_full && kind != GS_VS) fail("BENCH short match ended before 5400");
#endif
    if (kind == GS_RESULTS && benchmark_frames && !manual_match) {
        report("BENCH RESULTS");
        return;
    }
    if (kind == GS_SUDDEN_DEATH && benchmark_matches == 1 && benchmark_frames) {
        report("BENCH SUDDEN DEATH");
        return;
    }
    if (kind != GS_VS || benchmark_matches) fail("benchmark scene order");
    // No-file defaults load trophy metadata from the main heap created by preloadState.
    report("BENCH VS heap ready");
    gmMainLib_8015FA34(LbCardResult_NoFile);
    report("BENCH defaults ready");
    *HSD_RandSeedPtr = benchmark_seed;
    GameRules* rules = gmMainLib_GetGameRules();
    rules->mode = MatchKind_Stock;
    rules->stock_count = BENCH_STOCKS;
    rules->stock_time_limit = 0;
    gmMainLib_GetGamePrefs()->item_freq = 2;

    // Run the selection handoffs for audio and preload, not the menu scenes.
    GameModeState* css = &gm_Mode_Vs_States[gmVsMode_State_Css];
    GameModeState* sss = &gm_Mode_Vs_States[gmVsMode_State_Sss];
    css->on_enter(css);
    CSSData* selection = gm_GetGameModeStateExitData(css);
    selection->pending_scene_change = 0;
    selection->vs.start.rules.is_teams = false;
    struct GameCache* cache = &lbDvd_GetPreloadCacheScene()->game_cache;
    for (int i = 0; i < BENCH_PLAYERS; ++i) {
        struct PlayerInitData* p = &selection->vs.start.players[i];
        p->slot_type = Gm_PKind_Cpu;
        p->ckind = BENCH_KIND(i);
        p->cpu_level = 9;
        p->color = BENCH_COLOR(i);
        cache->entries[i].char_id = p->ckind;
        cache->entries[i].color = p->color;
    }
    lbDvd_80018254();
    css->on_exit(css);
    sss->on_enter(sss);
    SSSData* stage = gm_GetGameModeStateExitData(sss);
    stage->start_game = true;
    stage->vs.start.rules.stkind = BENCH_STAGE;
    cache->stkind = BENCH_STAGE;
    lbDvd_80018254();
    sss->on_exit(sss);
    report("BENCH selection ready");
}
#endif

#ifdef VITA_CLASSIC_SMOKE
void classic_failure(int frame, int voice)
{
    char line[120];
    snprintf(line, sizeof(line), "CLASSIC failure scene=%d frame=%d voice=%d us=%llu",
             gm_GetCurrentSceneIndex(), frame, voice, (unsigned long long)sceKernelGetProcessTimeWide());
    report(line);
}

void classic_award(int row, int id, int value)
{
    char line[96];
    snprintf(line, sizeof(line), "CLASSIC award row=%d id=%d points=%d", row, id, value);
    report(line);
}

void classic_score(int prior, int time, int damage, int bonus, int special, int earned)
{
    char line[160];
    snprintf(line, sizeof(line),
             "CLASSIC score prior=%d time=%d damage=%d bonus=%d special=%d earned=%d",
             prior, time, damage, bonus, special, earned);
    report(line);
}

static void classic_scanout(int page, unsigned age)
{
    SceDisplayFrameBuf frame = { .size = sizeof(frame) };
    if (sceGxmDisplayQueueFinish() || sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !frame.base || frame.width != 960 || frame.height != 544 || frame.pitch != 960)
        fail("Classic scanout");
    char path[80];
    snprintf(path, sizeof(path), "ux0:data/classic-%d-%u.rgba", page, age);
    (void)*(volatile unsigned*)frame.base;
    FILE* out = fopen(path, "wb");
    if (!out) fail("Classic capture open");
    size_t bytes = frame.pitch * frame.height * 4;
    size_t written = fwrite(frame.base, 1, bytes, out);
    if (fclose(out)) fail("Classic capture close");
    if (written != bytes) fail("Classic capture write");
    report(path);
}

bool classic_single_step;
unsigned classic_round = 1;

#ifdef VITA_CLASSIC_BENCHMARK
static unsigned classic_samples, classic_rounds;
static bool classic_forced;

static struct BossFrame {
    unsigned age, phase, end, dt, ticks, update, draw, ground, fighters, objects, particles,
             sprites, runs, ready, join, slot, hud, finish, swap, dvd, logs;
} boss_frames[2048];
static unsigned boss_used;

static void write_boss_frames(void)
{
    append_log("BOSS_COLUMNS age phase end dt ticks update draw ground fighters objects particles sprites runs ready join slot hud finish swap dvd logs");
    for (unsigned i = 0; i < boss_used; ++i) {
        const struct BossFrame* b = &boss_frames[i];
        char line[256];
        snprintf(line, sizeof(line), "BOSS_FRAME %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u",
                 b->age, b->phase, b->end, b->dt, b->ticks, b->update, b->draw, b->ground,
                 b->fighters, b->objects, b->particles, b->sprites, b->runs, b->ready, b->join,
                 b->slot, b->hud, b->finish, b->swap, b->dvd, b->logs);
        append_log(line);
    }
}

static void classic_measure(int page, unsigned age)
{
    static int previous = -1, stage;
    static const char* phase;
    static uint64_t start, last;
    static unsigned frames, peak, slow, tick_start, tick_last;
    static unsigned update, draw, dvd, logs, last_dvd, last_logs, transition;
    static struct ManualTimes prior;
    static unsigned prior_ticks;
    uint64_t now = sceKernelGetProcessTimeWide();
    unsigned log_time = classic_log_us;
    const char* next = "scene";
    unsigned tick = 0;
    if (page != previous) {
        classic_forced = false;
        classic_samples = 0;
    }
    if (manual_match) {
        VsSceneController* vs = gmVs_GetSceneController();
        tick = vs->state.frame_count;
        HSD_GObj* obj = Player_GetEntity(0);
        Fighter* player = obj ? obj->user_data : NULL;
        if (vs->state.unk_0) next = "result";
        else if (classic_forced) next = "forced";
        else if (!vs->state.hud_enabled || !tick || !player || player->input_disabled)
            next = "intro";
        else next = "play";
        if (page == 381 && !vs->state.unk_0) {
            extern int classic_hand_phase(void);
            int hand = classic_hand_phase();
            if (hand <= 2) next = "entrance";
            if (hand >= 6) {
                next = "death";
                if (boss_used == ARRAY_SIZE(boss_frames)) fail("Classic boss trace full");
                // PACE resets after its 120th presentation, not on a hand phase change.
                if (!pace.frames) {
                    prior = (struct ManualTimes){0};
                    prior_ticks = 0;
                }
#define DELTA(field) (manual_times.field - prior.field)
                boss_frames[boss_used++] = (struct BossFrame){
                    age, hand, (unsigned)now, now - last, pace.ticks - prior_ticks,
                    pace.draw_start - pace.update_start, now - pace.draw_start,
                    DELTA(ground), DELTA(fighters), DELTA(objects), DELTA(particles),
                    DELTA(spark_count), DELTA(spark_draws), DELTA(spark_wait), DELTA(worker_wait),
                    DELTA(slot_wait), DELTA(hud), DELTA(finish), DELTA(swap),
                    menu_dvd_us - last_dvd, log_time - last_logs
                };
#undef DELTA
            }
            prior = manual_times;
            prior_ticks = pace.ticks;
        }
    }
    bool changed = previous != page || !phase || strcmp(phase, next);
    if (changed || frames == 120) {
        if (frames) {
            char line[384];
            snprintf(line, sizeof(line),
                     "SAMPLE page=%d stage=%d phase=%s frames=%u ticks=%u us=%llu max_us=%u over20ms=%u arm=%d gpu=%d bus=%d xbar=%d update_us=%u draw_us=%u dvd_us=%u log_us=%u transition_us=%u",
                     previous, stage, phase, frames, tick_last - tick_start,
                     (unsigned long long)(last - start), peak, slow, scePowerGetArmClockFrequency(),
                     scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency(),
                     update, draw, dvd, logs, transition);
            report(line);
        }
        start = changed ? now : last;
        tick_start = changed ? tick : tick_last;
        frames = peak = slow = 0;
        update = draw = dvd = logs = 0;
        transition = changed && last ? now - last : 0;
    }
    if (!changed) {
        unsigned dt = now - last;
        update += pace.draw_start - pace.update_start;
        draw += now - pace.draw_start;
        dvd += menu_dvd_us - last_dvd;
        logs += log_time - last_logs;
        if (dt > peak) peak = dt;
        slow += dt > 20000;
        ++frames;
        if (!strcmp(next, "play")) {
            ++classic_samples;
            if (page >= 301 && page <= 381 && (page - 301) % 8 == 0)
                classic_rounds |= 1u << ((page - 301) / 8);
        }
    }
    previous = page;
    last_dvd = menu_dvd_us;
    last_logs = log_time;
    stage = manual_match ? vs_stage : -1;
    phase = next;
    last = now;
    tick_last = tick;
}
#endif

static void classic_input(void)
{
    extern unsigned card_buttons;
    extern int test_css_right, test_css_vertical;
    extern float test_css_cursor_x(void), test_css_cursor_y(void);
    static unsigned age, total;
    static int previous = -1;
    static bool picked, played, capture, extended, fox;
    static unsigned ending_step;
    static int capture_scene;
    static uint64_t started;
    int mode = gm_GetCurrentGameMode();
    bool clear = manual_match && gmVs_GetSceneController()->state.unk_0 == 2;
    int page = mode == GM_CLASSIC_GOVER ? 600 + gm_GetCurrentSceneIndex() :
               mode == GM_CHALLENGER_APPROACH ? 610 + gm_GetCurrentSceneIndex() :
               manual_match ? (clear ? 500 : 300) + gm_GetCurrentSceneIndex() :
               menu_active == ClassicPanel ? 400 + gm_GetCurrentSceneIndex() : menu_active == CharacterSelect ? 200 :
               menu_active == SharedMenu ? 100 + mn_804A04F0.cur_menu : mode;
    card_buttons = test_css_right = test_css_vertical = 0;
#ifdef VITA_CLASSIC_BENCHMARK
    extended = true;
    if (++total > 54000) fail("Classic benchmark timeout");
    classic_measure(page, page == previous ? age + 1 : 1);
#else
    if (++total > (extended ? 36000 : 2400)) fail("Classic input timeout");
    if (total == 1) {
        FILE* marker = fopen("ux0:data/classic-images", "rb");
        capture = marker != NULL;
        if (marker) {
            int stage = fgetc(marker);
            if (stage != EOF) capture_scene = (stage - 1) * 8;
            fclose(marker);
        }
        marker = fopen("ux0:data/classic-extended", "rb");
        extended = marker != NULL;
        if (marker) {
            fox = fgetc(marker) == 1;
            int round = fgetc(marker);
            if (round != EOF) {
                if (round < 1 || round > 11) fail("Classic round selector");
                classic_round = round;
            }
            fclose(marker);
        }
    }
#endif
    bool images = capture && gm_GetCurrentSceneIndex() >= capture_scene &&
                  (!extended || gm_GetCurrentSceneIndex() >= 16);
    classic_single_step = (capture && page == 600) ||
                          (images && (page == 424 || page == 317 || page == 325 ||
                                      page == 341 || page == 456 || page == 381));
    if (previous != page) {
        char line[120];
        if (previous >= 300) {
            snprintf(line, sizeof(line), "CLASSIC page=%d frames=%u us=%llu images=%d",
                     previous, age, (unsigned long long)(sceKernelGetProcessTimeWide() - started), capture);
            report(line);
        }
        started = sceKernelGetProcessTimeWide();
        snprintf(line, sizeof(line), "CLASSIC probe mode=%d page=%d", mode, page);
        report(line);
        previous = page;
        age = 0;
    }
    ++age;
#ifdef VITA_CLASSIC_BENCHMARK
    if (age == 1 || age % 120 == 0 || (clear && (age == 270 || age == 273)))
        classic_audio_sample(page, age);
    if (age == 1 || age % 360 == 0) flush_classic_log();
#endif
    if (mode == GM_CHALLENGER_APPROACH) {
        if (ending_step != 4 || page < 610 || page > 612)
            fail("unexpected Classic reward scene");
        if (page == 611) {
#ifdef VITA_CLASSIC_BENCHMARK
            if (!clear && classic_samples >= 180 && !classic_forced) {
                HSD_GObj* cpu = Player_GetEntity(1);
                if (!cpu || Player_GetPlayerSlotType(1) != Gm_PKind_Cpu)
                    fail("Classic missing challenger");
                Fighter* fp = cpu->user_data;
                fp->cur_pos.y = fp->coll_data.cur_pos.y = stage_info.blast_zone.bottom - 50;
                classic_forced = true;
                report("CLASSIC challenger CPU below blast zone");
            }
#endif
        } else if (age % 60 < 3 && age >= (page == 610 ? 240 : 60)) {
            card_buttons = SCE_CTRL_START;
        }
        return;
    }
    if (mode == GM_CLASSIC_GOVER) {
        if (age == 1) {
            if (page != 600 + ending_step || ending_step >= 4) fail("Classic ending order");
            ++ending_step;
        }
        if (capture && page == 601) {
            extern int classic_staff_frame(void);
            static const unsigned times[] = {30, 300, 900, 1800, 2820, 4200, 4800};
            static unsigned next;
            if (next < sizeof(times) / sizeof(times[0]) && classic_staff_frame() >= (int)times[next]) {
                classic_scanout(page, classic_staff_frame());
                ++next;
            }
        } else if (capture && (age == 60 || age == 180 ||
                              (page == 600 && (age % 40 == 0 || age == 121 || age == 481))))
            classic_scanout(page, age);
#ifdef VITA_CLASSIC_BENCHMARK
        if (page == 603 && age == 300) {
            if (classic_rounds != 0x7ff) fail("missing Classic gameplay round");
            report("CLASSIC 11 rounds through Congratulations");
        }
#endif
        // Toy Fall advances after the last camera cut; Start would skip it.
        if (page == 603 && age >= 300 && age % 60 < 3)
            card_buttons = SCE_CTRL_START;
        return;
    }
    if (images && (menu_active == ClassicPanel || clear) &&
        (age == 12 || age == 24 || age == 40 ||
         (page == 424 && ((age >= 13 && age <= 23) || (age >= 46 && age <= 54)))))
        classic_scanout(page, age);
    if (clear) {
        if (age == 1) {
            char line[100];
            if (page == 517) {
                extern unsigned classic_failure_pairs;
                snprintf(line, sizeof(line), "CLASSIC failure mixed_pairs=%u clear_us=%llu",
                         __atomic_load_n(&classic_failure_pairs, __ATOMIC_RELAXED),
                         (unsigned long long)sceKernelGetProcessTimeWide());
                report(line);
            }
            snprintf(line, sizeof(line), "CLASSIC clear outcome=%d stocks=%d,%d",
                     gmVs_GetSceneController()->state.match_result, Player_GetStocks(0), Player_GetStocks(1));
            report(line);
        }
        if (images && (age == 80 || age == 180 || age == 240)) classic_scanout(page, age);
        if (age >= 270 && age % 30 < 3) card_buttons = SCE_CTRL_START;
        return;
    }
    if (menu_active == ClassicPanel) {
        if (images && page == 456) {
            extern unsigned classic_tile_updates;
            if ((classic_tile_updates >= 1 && classic_tile_updates <= 4) ||
                (classic_tile_updates >= 33 && classic_tile_updates <= 36) ||
                (classic_tile_updates >= 73 && classic_tile_updates <= 76)) {
                char line[80];
                extern unsigned classic_tiles_drawn;
                snprintf(line, sizeof(line), "CLASSIC team age=%u updates=%u drawn=%u",
                         age, classic_tile_updates, classic_tiles_drawn);
                report(line);
                classic_scanout(page, age);
            }
        }
        if (images && page == 424 && age <= 55) {
            extern unsigned classic_route_frame(void);
            unsigned frame = classic_route_frame();
            char line[80];
            snprintf(line, sizeof(line), "CLASSIC route age=%u loop=%u hold=%u",
                     age, frame & 255, frame >> 8);
            report(line);
        }
        if (images && (age == 70 || age == 110)) classic_scanout(page, age);
    } else if (manual_match) {
        if (images && page == 325 && (age == 60 || age == 120)) classic_scanout(page, age);
        if (images && age == 210 && page != 381) classic_scanout(page, age);
        if (mode != GM_CLASSIC) fail("Classic fight mode");
        if (extended && page == 381) {
            extern int classic_hand_phase(void);
            static int last_phase = -1;
            static unsigned phase_age;
            int phase = classic_hand_phase();
            bool changed = phase != last_phase;
            if (changed) {
                last_phase = phase;
                phase_age = 0;
            }
            ++phase_age;
            HSD_GObj* master = Player_GetEntity(2);
            HSD_GObj* crazy = Player_GetEntity(1);
            Fighter* mh = master ? master->user_data : NULL;
            Fighter* ch = crazy ? crazy->user_data : NULL;
            Fighter* player = Player_GetEntity(0)->user_data;
            if (images && phase <= 1 && !(phase_age % 30)) {
                Fighter* hand = phase == 1 ? ch : mh;
                if (hand) {
                    CommandInfo* cmd = &hand->x3E4_fighterCmdScript;
                    char state[144];
                    snprintf(state, sizeof(state), "CLASSIC entry age=%u frame=%d wait=%d loops=%u left=%u invisible=%d",
                             age, (int)hand->cur_anim_frame, (int)cmd->timer, cmd->loop_count,
                             cmd->loop_count ? (unsigned)cmd->event_return[cmd->loop_count - 1] : 0, hand->invisible);
                    report(state);
                }
                for (int link = 0; link < 16; ++link) {
                    HSD_Particle* head = hsd_804D0908[link];
                    if (!head) continue;
                    unsigned count = 0;
                    unsigned stars = 0;
                    for (HSD_Particle* p = head; p; p = p->next) {
                        ++count;
                        if (!p->bank && p->cmdList == ptclref_804D0E5C[0][570]->cmdList) {
                            head = p;
                            ++stars;
                        }
                    }
                    char line[160];
                    snprintf(line, sizeof(line), "CLASSIC particles age=%u link=%d count=%u stars=%u bank=%u tex=%u kind=%x size=%d pos=%d,%d,%d",
                             age, link, count, stars, head->bank, head->texGroup, head->kind, (int)(head->size * 100),
                             (int)head->pos.x, (int)head->pos.y, (int)head->pos.z);
                    report(line);
                }
            }
            if (changed || age % 30 == 0 || ((phase == 4 || phase == 5) && phase_age <= 45 && phase_age % 5 == 0)) {
                Vec3 eye, at;
                Camera_GetTransformPosition(&eye);
                Camera_GetTransformInterest(&at);
                char line[200];
                snprintf(line, sizeof(line), "CLASSIC boss age=%u phase=%d tick=%u us=%llu eye=%d,%d,%d at=%d,%d,%d MH=%d,%d CH=%d,%d P1=%d",
                         age, phase, phase_age, (unsigned long long)(sceKernelGetProcessTimeWide() - started),
                         (int)eye.x, (int)eye.y, (int)eye.z, (int)at.x, (int)at.y, (int)at.z,
                         mh ? Player_GetRemainingHP(2) : -1, mh ? mh->motion_id : -1,
                         ch ? Player_GetRemainingHP(1) : -1, ch ? ch->motion_id : -1, player->motion_id);
                report(line);
            }
#ifdef VITA_CLASSIC_BENCHMARK
            bool lower_hp = classic_samples >= 150 && !classic_forced;
#else
            bool lower_hp = phase_age == 45;
#endif
            if (mh && phase == 3 && lower_hp && Player_GetRemainingHP(2) > Player_GetOtherStamina(2) / 2) {
#ifdef VITA_CLASSIC_BENCHMARK
                classic_forced = true;
#endif
                mh->dmg.x1830_percent = Player_GetOtherStamina(2) / 2 + 1;
                Player_SetHPByIndex(2, 0, mh->dmg.x1830_percent);
                report("CLASSIC boss crossed half HP");
            }
            if (phase == 4 || phase == 5) {
                Fighter* target = phase == 4 ? ch : mh;
                int slot = phase == 4 ? 1 : 2;
                if (target && phase_age == 30 && Player_GetRemainingHP(slot) > 1) {
                    target->dmg.x1830_percent = Player_GetOtherStamina(slot) - 1;
                    Player_SetHPByIndex(slot, 0, target->dmg.x1830_percent);
                }
                if (target && phase_age % 90 == 31 && Player_GetRemainingHP(slot) == 1) {
                    // Place P1 within neutral-air reach; normal controller input
                    // and fighter collision must deliver the finishing damage.
                    ftCo_Fall_Enter(player->gobj);
                    player->self_vel = (Vec3){0};
                    player->cur_pos = target->cur_pos;
                    player->cur_pos.y -= 5;
                    player->coll_data.cur_pos = player->coll_data.prev_pos = player->cur_pos;
                    report(phase == 4 ? "CLASSIC attack Crazy Hand" : "CLASSIC attack Master Hand");
                }
                if (phase_age % 90 == 32 || phase_age % 90 == 33) card_buttons = SCE_CTRL_CROSS;
            }
            if (images && (age == 45 || age == 60 || age == 75 || age == 210 || (age >= 240 && age <= 242) ||
                           (age >= 270 && age <= 272) || age == 325 || age == 385 || age == 440 ||
                           (phase == 1 && ((phase_age >= 230 && phase_age <= 232) || phase_age == 365)) ||
                           (phase == 4 && phase_age == 15) ||
                           (phase == 6 && phase_age == 160) ||
                           (phase == 7 && (phase_age == 38 || phase_age == 300 ||
                                           phase_age == 560 || phase_age == 900))))
                classic_scanout(page, age);
            if (age >= 2400) fail("Classic boss fight timeout");
            return;
        }
        if (extended && page == 357) {
#ifdef VITA_CLASSIC_BENCHMARK
            if (classic_samples >= 180 && (!classic_forced || age % 120 == 0)) {
                classic_forced = true;
                report("CLASSIC team CPU below blast zone");
#else
            if (age >= 240 && age % 120 == 0) {
#endif
                for (int i = 1; i < 4; ++i) {
                    HSD_GObj* cpu = Player_GetEntity(i);
                    if (!cpu || Player_GetPlayerSlotType(i) != Gm_PKind_Cpu) continue;
                    Fighter* fp = cpu->user_data;
                    fp->cur_pos.y = fp->coll_data.cur_pos.y = stage_info.blast_zone.bottom - 50;
                }
            }
            return;
        }
        if (extended && page == 365) {
            if (age >= 90) test_css_right = 1;
            if (images && (age == 80 || age == 150 || age == 300)) classic_scanout(page, age);
            return;
        }
        if (page == 301 || (extended && (page == 309 || page == 325 ||
                                        page == 333 || page == 349 || page == 373))) {
            bool teams = page == 309 || page == 333;
            if (demo_players != (teams ? 4 : 2)) fail("Classic fight setup");
#ifdef VITA_CLASSIC_BENCHMARK
            if (classic_samples >= 180 && !classic_forced) {
                classic_forced = true;
#else
            if (age == 240) {
#endif
                int opponents = 0;
                for (int i = 1; i < demo_players; ++i) {
                    if (teams && Player_GetTeam(i) == Player_GetTeam(0)) continue;
                    HSD_GObj* cpu = Player_GetEntity(i);
                    if (!cpu || Player_GetPlayerSlotType(i) != Gm_PKind_Cpu)
                        fail("Classic missing CPU");
                    Fighter* fp = cpu->user_data;
                    fp->cur_pos.y = fp->coll_data.cur_pos.y = stage_info.blast_zone.bottom - 50;
                    ++opponents;
                }
                if (opponents != (page == 309 ? 2 : 1)) fail("Classic opponent count");
                report("CLASSIC probe CPU below blast zone");
            }
            return;
        }
        if (extended && page == 317) {
            if ((age % 20 == 0 && age <= 320) || age % 600 == 0) {
                int remaining, count;
                Ground_801C1DE4(&remaining, &count);
                char line[100];
                Fighter* mario = Player_GetEntity(0)->user_data;
                snprintf(line, sizeof(line), "CLASSIC targets age=%u remaining=%d/%d seconds=%d pos=%d,%d action=%d",
                         age, remaining, count, gmVs_GetSceneController()->state.timer_seconds,
                         (int)mario->cur_pos.x, (int)mario->cur_pos.y, mario->motion_id);
                report(line);
            }
            if ((age >= 85 && age < 120) || (age >= 160 && age < 270)) test_css_right = 1;
            if (age == 96 || age == 97) card_buttons = SCE_CTRL_CROSS;
            if (images && (age == 80 || age == 110 || age == 140 || age == 180 ||
                           (age >= 248 && age <= 280 && age % 4 == 0)))
                classic_scanout(page, age);
            return;
        }
        if (extended && page == 341) {
            if (demo_players != 1) fail("Classic trophy setup");
            if (age >= 90 && age < 110) test_css_right = 1;
            if (age == 94 || age == 95) card_buttons = SCE_CTRL_SQUARE;
#ifndef VITA_CLASSIC_BENCHMARK
            Ground* stage = Ground_GetMapGObj(1)->user_data;
            if (age == 1 || age % 40 == 0) {
                char line[96];
                snprintf(line, sizeof(line), "CLASSIC Snag age=%u spawned=%d caught=%d missed=%d",
                         age, stage->u.figureget.x4, stage->u.figureget.x8, stage->u.figureget.xC);
                report(line);
            }
            if (age % 20 == 0) {
                Fighter* player = Player_GetEntity(0)->user_data;
                char line[128];
                snprintf(line, sizeof(line), "CLASSIC Snag player age=%u pos=%d,%d action=%d",
                         age, (int)player->cur_pos.x, (int)player->cur_pos.y, player->motion_id);
                report(line);
            }
#endif
            if (images && (age == 40 || age == 80 || age == 120 || age == 320 || age == 500))
                classic_scanout(page, age);
            return;
        }
        if (page != 309 || demo_players != 4) fail("Classic team battle setup");
        if (age == 240) {
            played = true;
            report("CLASSIC probe team battle 240 frames");
        }
        if (age >= 240 && age < 244) card_buttons = SCE_CTRL_START;
        if (age >= 285 && age < 300)
            card_buttons = SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER | SCE_CTRL_START;
    } else if (menu_active == CharacterSelect) {
        if (mode != GM_CLASSIC) fail("Classic character select mode");
        if (age == 1 && classic_round != 1) {
            char line[64];
            snprintf(line, sizeof(line), "CLASSIC debug round=%u", classic_round);
            report(line);
        }
        if (age < 60) return;
        if (picked) {
            if (age % 60 < 3) card_buttons = SCE_CTRL_START;
            return;
        }
        float dx = -23.5f - test_css_cursor_x(), dy = (fox ? 11.5f : 18.5f) - test_css_cursor_y();
        if (fabsf(dx) > 1.2f) test_css_right = dx > 0 ? 1 : -1;
        else if (fabsf(dy) > 1.2f) test_css_vertical = dy > 0 ? 1 : -1;
        else {
            card_buttons = SCE_CTRL_CROSS;
            picked = true;
        }
    } else if (menu_active == SharedMenu) {
        if (age < 60) return;
        if (extended && picked) {
            if (ending_step != 4 || mode != GM_MENU ||
                (gm_GetPreviousGameMode() != GM_CLASSIC_GOVER &&
                 gm_GetPreviousGameMode() != GM_CHALLENGER_APPROACH))
                fail("Classic returned before ending completed");
#ifdef VITA_CLASSIC_BENCHMARK
            classic_audio_sample(page, age);
            write_boss_frames();
            report("NATIVE PASS Classic ending and menu return");
            while (true) sceKernelDelayThread(1000000);
#else
            report("NATIVE PASS Classic ending and menu return");
            sceKernelExitProcess(0);
#endif
        }
        if (played) {
            if (mode != GM_MENU || gm_GetPreviousGameMode() != GM_CLASSIC)
                fail("Classic return mode");
            report("NATIVE PASS Classic team battle and menu return");
            sceKernelExitProcess(0);
        }
        if (age % 60 < 3) {
            int menu = mn_804A04F0.cur_menu;
            if (menu != MENU_KIND_MAIN && menu != MENU_KIND_1P && menu != MENU_KIND_REG)
                fail("Classic unexpected menu");
            card_buttons = mn_804A04F0.hovered_selection ? SCE_CTRL_UP : SCE_CTRL_CROSS;
        }
    } else if ((mode == GM_OPENING_MV || mode == GM_TITLE) && age >= 90 && age % 60 < 3) {
        card_buttons = SCE_CTRL_START;
    }
}
#endif

#ifdef VITA_ADVENTURE_BENCHMARK
unsigned trophy_event;
unsigned trophy_seed;
static bool trophy_visual;
static bool trophy_heap_probe;
bool trophy_candidate;
static unsigned trophy_limit;

static void trophy_capture(unsigned age)
{
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceGxmDisplayQueueFinish() || sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
        fail("trophy scanout");
    char path[96];
    snprintf(path, sizeof(path), "ux0:data/MLNAT0001-%u.rgba", age);
    FILE* out = fopen(path, "wb");
    if (!out) fail("trophy capture open");
    unsigned row[480];
    for (unsigned y = 0; y < 544; y += 2) {
        for (unsigned x = 0; x < 480; ++x)
            row[x] = ((volatile unsigned*)fb.base)[y * fb.pitch + 2 * x];
        if (fwrite(row, 1, sizeof(row), out) != sizeof(row)) fail("trophy capture write");
    }
    if (fclose(out)) fail("trophy capture close");
    report(path);
}
static unsigned adventure_encounter;
static bool adventure_teams;

static void adventure_input(uint64_t now)
{
    extern unsigned card_buttons;
    extern int test_css_right, test_css_vertical;
    extern float test_css_cursor_x(void), test_css_cursor_y(void);
    static unsigned age, total, encounter, frames, worst, slow;
    static int prev_mode = -1, prev_scene, prev_panel, prev_menu, prev_phase;
    static bool picked, forced;
    static int route = GM_EVENT;
    static uint64_t start, last;
    char line[224];
    card_buttons = test_css_right = test_css_vertical = 0;
    if (++total == 1) {
        FILE* probe = fopen("ux0:data/MLNAT0001.perf", "rb");
        if (!probe) fail("missing event selection");
        trophy_event = fgetc(probe);
        int sample = fgetc(probe);
        trophy_visual = sample == 1 || sample == 6;
        trophy_heap_probe = sample == 3;
        trophy_candidate = sample == 5 || sample == 6;
        trophy_limit = trophy_event == 47 && (trophy_visual || sample == 4 || sample == 5) ? 90 :
                       trophy_visual ? 120 : 300;
        trophy_seed = trophy_event == 14 ? 17028 : trophy_event == 26 ? 63 : sample == 2 ? 3569 : 14709;
        if (fclose(probe)) fail("route selection close");
        if (!trophy_event) {
            if (sample != GM_ADVENTURE && sample != GM_ALLSTAR &&
                (sample < GM_HOME_RUN_CONTEST || sample > GM_CRUEL_VS))
                fail("invalid one-player selection");
            route = sample;
            trophy_limit = ~0u;
            trophy_visual = trophy_heap_probe = trophy_candidate = false;
            snprintf(line, sizeof(line), "ROUTE mode=%d", route);
        } else {
            if (sample < 0 || sample > 6 ||
                (trophy_event != 14 && trophy_event != 26 && trophy_event != 47))
                fail("invalid trophy selection");
            snprintf(line, sizeof(line), "TROPHY event=%u", trophy_event);
        }
        report(line);
    }
    int mode = gm_GetCurrentGameMode(), scene = gm_GetCurrentSceneIndex();
    int menu = menu_active == SharedMenu ? mn_804A04F0.cur_menu : -1;
    bool mushroom = manual_match && stage_info.grkind == Gr_Kind_KinokoRoute;
    bool wave = false;
    if (mushroom && !gmVs_GetSceneController()->state.unk_0) {
        Ground* controller = Ground_GetMapGObj(3)->user_data;
        wave = controller->u.kinokoroute2.phase == 2;
    }
    if (!manual_match || encounter != adventure_encounter || (mushroom && !wave)) forced = false;
    int phase = !manual_match ? 0 : gmVs_GetSceneController()->state.unk_0 ? 1 :
                gmVs_GetSceneController()->state.frame_count < 120 ? 2 : forced ? 4 : wave ? 5 : 3;
    bool stadium = route >= GM_HOME_RUN_CONTEST && route <= GM_CRUEL_VS;
    if (manual_match && (mode == GM_EVENT || stadium) && phase != 1) {
        VsSceneController* vs = gmVs_GetSceneController();
        HSD_GObj* obj = Player_GetEntity(0);
        Fighter* fp = obj ? obj->user_data : NULL;
        phase = vs->state.hud_enabled && vs->state.frame_count && fp && !fp->input_disabled ? 3 : 2;
    }
    bool changed = mode != prev_mode || scene != prev_scene || menu_active != prev_panel ||
                   menu != prev_menu || encounter != adventure_encounter || phase != prev_phase;
    static unsigned active;
    static unsigned window_ticks, window_update, window_dispatch;
    if (changed || total % 180 == 0 || active == trophy_limit)
        classic_audio_sample(prev_phase == 3 ? (trophy_event ? trophy_event : (unsigned)route) : 0, active);
    if (changed || frames == 120 || active == trophy_limit) {
        if (frames) {
            snprintf(line, sizeof(line),
                     "ROUTE encounter=%u mode=%d scene=%d phase=%d frames=%u us=%llu max_us=%u over20ms=%u arm=%d gpu=%d bus=%d xbar=%d",
                     encounter, prev_mode, prev_scene, prev_phase, frames,
                     (unsigned long long)(last - start), worst, slow, scePowerGetArmClockFrequency(),
                     scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
            report(line);
            if (prev_phase == 3) {
                snprintf(line, sizeof(line), "TROPHY window frames=%u ticks=%u update=%u dispatch=%u candidate=%u",
                         frames, window_ticks, window_update, window_dispatch, trophy_candidate);
                report(line);
            }
        }
        window_ticks = window_update = window_dispatch = 0;
        frames = worst = slow = 0;
        start = changed ? now : last;
    }
    if (changed) {
        encounter = adventure_encounter;
        prev_mode = mode;
        prev_scene = scene;
        prev_menu = menu;
        prev_panel = menu_active;
        prev_phase = phase;
        age = 0;
        snprintf(line, sizeof(line), "ROUTE begin encounter=%u mode=%d scene=%d menu=%d phase=%d stage=%d",
                 encounter, mode, scene, menu, phase, manual_match ? vs_stage : -1);
        report(line);
    } else {
        window_ticks += trophy_ticks;
        window_update += trophy_update_us;
        window_dispatch += trophy_dispatch_us;
        unsigned dt = now - last;
        if (dt > worst) worst = dt;
        slow += dt > 20000;
        ++frames;
    }
    last = now;
    trophy_dispatch_us = 0;
    if (route == GM_EVENT && (active == trophy_limit || (manual_match && phase == 1 && active))) {
        snprintf(line,sizeof(line),"TROPHY end event=%u active=%u phase=%d",trophy_event,active,phase);
        report(line);
        apply_clocks();
        report("NATIVE PASS targeted performance sample");
        while (true) sceKernelDelayThread(1000000);
    }
    if (++age > 10800 || total > 180000) fail("one-player route timeout");
    bool pulse = age >= 60 && age % 60 < 3;
    if (manual_match && route == GM_EVENT) {
        if (mode != GM_EVENT || gm_801BEB80() != trophy_event - 1 ||
            vs_stage != 201 + trophy_event ||
            stage_info.grkind != (trophy_event == 14 ? Gr_Kind_Figure1 :
                                  trophy_event == 26 ? Gr_Kind_Figure2 : Gr_Kind_Figure3))
            fail("wrong trophy event or stage");
        if (phase == 3) {
            if (!changed) ++active;
            if (active % 30 == 0) {
                long available = OSCheckHeap(HSD_GetHeap());
                snprintf(line, sizeof(line), "TROPHY heap active=%u free=%ld", active, available);
                report(line);
                if (available < 2 * 1024 * 1024) fail("unsafe event heap");
            }
            if (trophy_heap_probe) {
                // Reproduce the device's long frame intervals in an untimed emulator run.
                sceKernelDelayThread(active == 90 ? 310000 : 88000);
            }
            if (trophy_visual && (active == 40 || active == 110)) trophy_capture(active);
            if (age == 1) {
                snprintf(line, sizeof(line), "TROPHY live event=%u mode=%d stage=%d ground=%d players=%u",
                         trophy_event,mode,vs_stage,stage_info.grkind,demo_players);
                report(line);
            }
            if (active % 90 < 2) card_buttons = SCE_CTRL_CROSS;
            if (active % 90 == 45) card_buttons = SCE_CTRL_SQUARE;
        }
        return;
    }
    if (manual_match) {
        if (mode != route) fail("unexpected gameplay route");
        if (phase == 3 && !changed) ++active;
        if (stadium) {
            if (phase == 1 && pulse) card_buttons = SCE_CTRL_START;
            if (phase != 3) return;
            if (age == 1) {
                snprintf(line, sizeof(line), "STADIUM live mode=%d stage=%d ground=%d players=%u",
                         mode, vs_stage, stage_info.grkind, demo_players);
                report(line);
            }
            if (age % 45 == 2) card_buttons = SCE_CTRL_CROSS;
            if (age % 90 == 30) card_buttons = SCE_CTRL_SQUARE;
            if (route != GM_HOME_RUN_CONTEST && age > 300 && age % 60 == 1) {
                for (int i = 0; i < 4; ++i) {
                    if ((route == GM_10MAN_VS || route == GM_100MAN_VS) != (i != 0)) continue;
                    HSD_GObj* obj = Player_GetEntity(i);
                    if (!obj) continue;
                    Fighter* fp = obj->user_data;
                    fp->cur_pos.y = fp->coll_data.cur_pos.y = stage_info.blast_zone.bottom - 50;
                }
            }
            return;
        }
        if (phase < 3) {
            if (phase == 1 && pulse) card_buttons = SCE_CTRL_START;
            return;
        }
        HSD_GObj* human = Player_GetEntity(0);
        if (human && (age == 1 || age == 60 || age % 120 == 0 || (age < 300 && age % 15 == 0))) {
            Fighter* fp = human->user_data;
            snprintf(line, sizeof(line), "ROUTE player age=%u pos=%d,%d action=%d stocks=%d",
                     age, (int)fp->cur_pos.x, (int)fp->cur_pos.y, fp->motion_id, Player_GetStocks(0));
            report(line);
        }
        if (route != GM_ADVENTURE) {
            if (mode != route) fail("wrong one-player mode");
            if (age < 60) test_css_right = 1;
            if (age == 60 || age == 61) card_buttons = SCE_CTRL_CROSS;
            if (age == 301) report("ROUTE gameplay sample complete");
            if (route == GM_ALLSTAR && encounter == 3 && age == 120) {
                report("NATIVE PASS one-player progression");
                sceKernelExitProcess(0);
            }
        }
        if ((mushroom && !wave) || stage_info.grkind == Gr_Kind_ShrineRoute ||
            stage_info.grkind == Gr_Kind_ZebesRoute || stage_info.grkind == Gr_Kind_BigBlueRoute) {
            test_css_right = 1;
            static unsigned jump;
            if (age == 1) jump = 0;
            if (human && jump > 32 && ((Fighter*)human->user_data)->ground_or_air == GA_Ground)
                jump = 0;
            if (jump < 9 || (jump >= 23 && jump < 30)) {
                test_css_vertical = 1;
                card_buttons = SCE_CTRL_SQUARE;
            }
            ++jump;
        }
        if ((!mushroom || wave) && (forced || age >= 301) && age % 60 == 1) {
            for (int i = 1; i < 4; ++i) {
                if (Player_GetPlayerSlotType(i) != Gm_PKind_Cpu ||
                    (adventure_teams && Player_GetTeam(i) == Player_GetTeam(0))) continue;
                HSD_GObj* cpu = Player_GetEntity(i);
                if (!cpu) continue;
                Fighter* fp = cpu->user_data;
                fp->cur_pos.y = fp->coll_data.cur_pos.y = stage_info.blast_zone.bottom - 50;
                if (!forced) report("ROUTE CPU below blast zone");
                forced = true;
            }
        }
    } else if (menu_active == CharacterSelect) {
        if (age < 60) return;
        if (stadium && encounter) {
            if (!active || mode != route) fail("early Stadium return");
            card_buttons = SCE_CTRL_CIRCLE;
            return;
        }
        if (picked) {
            if (pulse) card_buttons = SCE_CTRL_START;
            return;
        }
        float dx = -23.5f - test_css_cursor_x(), dy = 18.5f - test_css_cursor_y();
        if (fabsf(dx) > 1.2f) test_css_right = dx > 0 ? 1 : -1;
        else if (fabsf(dy) > 1.2f) test_css_vertical = dy > 0 ? 1 : -1;
        else {
            card_buttons = SCE_CTRL_CROSS;
            picked = true;
        }
    } else if (menu_active == SharedMenu && pulse) {
        if (route == GM_ALLSTAR && menu == MENU_KIND_MAIN)
            gmMainLib_8015EDE4();
        if (encounter) {
            if (stadium && menu == (route == GM_HOME_RUN_CONTEST ? MENU_KIND_STADIUM : MENU_KIND_MULTI_VS)) {
                if (!active || gm_GetPreviousGameMode() != route) fail("wrong Stadium return");
                report("NATIVE PASS Stadium gameplay and menu return");
                while (true) sceKernelDelayThread(1000000);
            }
            if (route == GM_EVENT && menu == MENU_KIND_EVENT) {
                report("NATIVE PASS Event return");
                sceKernelExitProcess(0);
            }
            if (gm_GetPreviousGameMode() != GM_ADVENTURE_GOVER) fail("early Adventure return");
            report("NATIVE PASS Adventure ending and menu return");
            sceKernelExitProcess(0);
        }
        int target = menu == MENU_KIND_REG ? (route == GM_ALLSTAR ? SEL_REG_ALLSTAR : SEL_REG_ADVENTURE) :
                     menu == MENU_KIND_1P && route == GM_EVENT ? SEL_1P_EVENT : 0;
        if (stadium && menu == MENU_KIND_1P) target = SEL_1P_STADIUM;
        if (stadium && menu == MENU_KIND_STADIUM)
            target = route == GM_HOME_RUN_CONTEST ? SEL_STADIUM_HOMERUN : SEL_STADIUM_MULTIMAN;
        if (stadium && menu == MENU_KIND_MULTI_VS) {
            extern unsigned test_multiman_cursor(void);
            card_buttons = test_multiman_cursor() == (unsigned)(route - GM_10MAN_VS) ?
                           SCE_CTRL_CROSS : SCE_CTRL_RIGHT;
            return;
        }
        int hover = mn_804A04F0.hovered_selection;
        card_buttons = menu == MENU_KIND_EVENT || hover == target ? SCE_CTRL_CROSS :
                       hover < target ? SCE_CTRL_DOWN : SCE_CTRL_UP;
    } else if (pulse && (mode == GM_OPENING_MV || mode == GM_TITLE || mode == GM_ADVENTURE_GOVER ||
                         (stadium && menu_active == ResultsPanel) ||
                         (mode == GM_ADVENTURE && menu_active == ResultsPanel && age >= 180))) {
        card_buttons = SCE_CTRL_START;
    }
}
#endif

void manual_present_end(void)
{
    BENCH_PHASE("pace");
    uint64_t now = sceKernelGetProcessTimeWide();
    pace.draw += now - pace.draw_start;
#ifdef MATCH_PROFILE
    match_metric(ProfileDraw, now - pace.draw_start);
    if (manual_match && trace_start) vp_frame_mark(&profile, ProfileFrame);
#endif
    if (menu_active == SharedMenu) menu_interval(now);
#ifdef VITA_REGULAR_ENDING
    static bool showing_intro;
    if (menu_active == ClassicPanel && !showing_intro && gm_GetCurrentGameMode() == GM_CLASSIC) {
        extern void classic_next_opponents(unsigned);
        classic_next_opponents(gm_GetCurrentSceneIndex() / 8);
    }
    showing_intro = menu_active == ClassicPanel;
#endif
#ifdef VITA_CLASSIC_SMOKE
    classic_input();
#endif
#ifdef VITA_ADVENTURE_BENCHMARK
    adventure_input(now);
#endif
#ifdef VITA_MENU_HANDOFF
    if (menu_active || menu_title_active()) record_menu_present(now);
    drive_menu_trial(now);
#else
    if (menu_active == SharedMenu || menu_active == CharacterSelect || menu_active == StageSelect)
        record_menu_present(now);
#endif
    ++pace.frames;
#ifdef VITA_STADIUM_BENCHMARK
    // Partition the same interval as PACE, including gaps between updates.
    unsigned elapsed = now - (pace.previous_end ? pace.previous_end : pace.start);
    pace.previous_end = now;
    ++pace.frame_bins[(elapsed > 16667) + (elapsed > 20000) +
                      (elapsed > 33333) + (elapsed > 50000)];
    if (elapsed > pace.max_frame_us) pace.max_frame_us = elapsed;
    unsigned sim = __atomic_load_n(&benchmark_sim, __ATOMIC_RELAXED);
#ifdef VITA_STADIUM_CLOAK
    bool short_done = manual_match && sim >= 720;
    if (benchmark_refracted) {
        if (!cloak_presents) report("CLOAK P2 refracted");
        ++cloak_presents;
        benchmark_refracted = 0;
    }
#else
    bool short_done = !benchmark_full && manual_match && sim >= BENCH_TICKS;
#endif
    if (pace.frames == 120 || short_done) {
#else
    if (pace.frames == 120) {
#endif
#ifdef VITA_STADIUM_CPU
        struct CpuSample cpu_end[2];
        if (manual_match) sample_threads(cpu_end);
#endif
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_CPU) || defined(VITA_STADIUM_PREP) || defined(VITA_STADIUM_480)
        char line[1792];
#else
        char line[1024];
#endif
        int len = snprintf(line, sizeof(line),
                 "PACE menu=%d stage=%d frames=%u ticks=%u us=%llu update=%u draw=%u "
                 "feed=%u ground=%u fighters=%u objects=%u particles=%u world_wait=%u "
                 "hud=%u finish=%u swap=%u arm=%d gpu=%d bus=%d xbar=%d "
                 "elements=%u unique=%u lit=%u reused=%u ground_saved=%u ground_indices=%u fighter_indices=%u samples=%u "
                 "indexed=%u adjacent=%u matrix_saved=%u tint_saved=%u slot_wait=%u slot_reuses=%u "
                 "proc_gr=%u proc_ft=%u proc_it=%u proc_ef=%u proc_other=%u fighter_lit=%u bone_saved=%u "
                 "worker_lit=%u worker_wait=%u early_lit=%u early_us=%u direct_lit=%u ground_dynamic=%u "
                 "early_refract=%u ground_refresh=%u",
                 menu_active, manual_match ? vs_stage : -1, pace.frames, pace.ticks,
                 (unsigned long long)(now - pace.start), pace.update, pace.draw,
                 manual_times.feed, manual_times.ground, manual_times.fighters,
                 manual_times.objects, manual_times.particles, manual_times.world_wait,
                 manual_times.hud, manual_times.finish, manual_times.swap,
                 scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(),
                 scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency(),
                 manual_times.elements, manual_times.unique, manual_times.lit, manual_times.reused,
                 manual_times.ground_saved, manual_times.ground_indices, manual_times.fighter_indices,
                 pace.samples, manual_times.indexed, manual_times.adjacent, manual_times.matrix_saved,
                 manual_times.tint_saved, manual_times.slot_wait, manual_times.slot_reuses,
                 pace.ground, pace.fighter, pace.item, pace.effect, pace.other, manual_times.fighter_lit,
                 manual_times.bone_saved, manual_times.worker_lit, manual_times.worker_wait,
                 manual_times.early_lit, manual_times.early_us, manual_times.direct_lit,
                 manual_times.ground_dynamic, manual_times.early_refract, manual_times.ground_refresh);
        if (len < 0 || (unsigned)len >= sizeof(line)) fail("PACE format");
        if (manual_times.title_frames) {
            int extra = snprintf(line + len, sizeof(line) - len,
                " title_frames=%u title_begin_us=%u title_resolve_us=%u",
                manual_times.title_frames, manual_times.title_begin_us, manual_times.title_resolve_us);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE title format");
            len += extra;
        }
#ifdef VITA_STADIUM_480
        if (manual_match) {
            int extra = snprintf(line + len, sizeof(line) - len,
                " world_w=%u world_h=%u upscales=%u composite_us=%u",
                manual_times.world_width, manual_times.world_height,
                manual_times.upscales, manual_times.composite_us);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE world format");
#ifdef VITA_MIX_WORKER
            extern unsigned vita_audio_us, vita_mix_us, vita_mix_wait_us, vita_audio_blocks;
            static unsigned base[4];
            unsigned now_audio[4] = {vita_audio_us, __atomic_load_n(&vita_mix_us, __ATOMIC_RELAXED),
                                     vita_mix_wait_us, vita_audio_blocks};
            len += extra;
            extra = snprintf(line + len, sizeof(line) - len,
                " audio_us=%u mix_us=%u mix_wait=%u audio_blocks=%u",
                now_audio[0] - base[0], now_audio[1] - base[1], now_audio[2] - base[2], now_audio[3] - base[3]);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE audio format");
            memcpy(base, now_audio, sizeof(base));
            extern unsigned vita_sync_us, vita_callback_us;
            extern int vita_mix_mask;
            static unsigned parts[2];
            len += extra;
            extra = snprintf(line + len, sizeof(line) - len,
                " t_sync=%u t_cb=%u mix_mask=%d gpu_cam=%u gpu_world=%u gpu_disp=%u t_pose=%u t_pal=%u t_vert=%u"
                " g_cb=%u g_model=%u g_submit=%u g_calls=%u g_batches=%u"
                " f_ground=%u f_fighters=%u f_objects=%u f_particles=%u g_a=%u g_c=%u g_miss=%u"
                " f_pre=%u f_cpu=%u f_mid=%u",
                vita_sync_us - parts[0], vita_callback_us - parts[1], vita_mix_mask,
                manual_times.gpu_cam, manual_times.gpu_world, manual_times.gpu_disp,
                manual_times.t_pose, manual_times.t_pal, manual_times.t_vert,
                manual_times.g_cb, manual_times.g_model, manual_times.g_submit,
                manual_times.g_calls, manual_times.g_batches,
                manual_times.f_ground, manual_times.f_fighters, manual_times.f_objects,
                manual_times.f_particles, manual_times.g_a, manual_times.g_c, manual_times.g_miss,
                manual_times.f_pre, manual_times.f_cpu, manual_times.f_mid);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE tune format");
            parts[0] = vita_sync_us;
            parts[1] = vita_callback_us;
#endif
        }
#endif
#ifdef VITA_STADIUM_PREP
        if (manual_match) {
            int extra = snprintf(line + len, sizeof(line) - len,
                " prep_frames=%u prep_us=%u prep_stage=%u prep_objects=%u stage_used=%u objects_used=%u prep_full=%u",
                manual_times.prep_frames, manual_times.prep_us, manual_times.prep_stage,
                manual_times.prep_objects, manual_times.stage_used, manual_times.objects_used,
                manual_times.prep_full);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE prep format");
        }
#endif
#ifdef VITA_STADIUM_CPU
        if (manual_match) append_threads(line, sizeof(line), len, cpu_end);
#endif
#ifdef VITA_STADIUM_ANGLES
        int extra = snprintf(line + len, sizeof(line) - len, " angle_hit=%u angle_miss=%u",
                             manual_times.angle_hit, manual_times.angle_miss);
        if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE angle format");
#endif
#ifdef VITA_STADIUM_MOTION
        motion_flush();
#endif
#ifdef VITA_STADIUM_PROFILE
        if (manual_match) append_profile(line, sizeof(line), len);
#endif
        if (menu_active == SharedMenu) {
            int extra = snprintf(line + len, sizeof(line) - len,
                     " main_n=%u main_us=%u main_worst12=%u vs_n=%u vs_us=%u vs_worst12=%u transition_max=%u",
                     pace.main.intervals, pace.main.us, pace.main.worst12,
                     pace.vs.intervals, pace.vs.us, pace.vs.worst12, pace.transition_max);
            if (extra < 0 || (unsigned)extra >= sizeof(line) - len) fail("PACE menu format");
        }
#ifndef VITA_MIX_WORKER
        if (manual_movie_active()) {
            if (movie_log_used + len + 1 >= sizeof(movie_log)) fail("intro PACE capacity");
            memcpy(movie_log + movie_log_used, line, len);
            movie_log_used += len;
            movie_log[movie_log_used++] = '\n';
        } else
#endif
        if (menu_active == CharacterSelect || menu_active == StageSelect) report_menu(line);
        else report(line);
#ifdef VITA_STADIUM_BENCHMARK
        if (manual_match && !menu_active) {
            int n = snprintf(line, sizeof(line),
                "COST frames=%u max_us=%u le16667=%u to20000=%u to33333=%u to50000=%u over50000=%u "
                "item_us=%u accessory_us=%u effect_us=%u "
                "fountain_setup=%u fountain_bind=%u fountain_stars=%u fountain_halo=%u "
                "item_models=%u item_lit=%u item_reused=%u",
                pace.frames, pace.max_frame_us, pace.frame_bins[0], pace.frame_bins[1],
                pace.frame_bins[2], pace.frame_bins[3], pace.frame_bins[4],
                manual_times.item_us, manual_times.accessory_us, manual_times.effect_us,
                manual_times.fountain_setup, manual_times.fountain_bind,
                manual_times.fountain_stars, manual_times.fountain_halo,
                manual_times.item_models, manual_times.item_lit, manual_times.item_reused);
            if (n < 0 || (unsigned)n >= sizeof(line)) fail("COST format");
            report(line);
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_480_CHECK)
            if (tune.aux & 134217728) {
                n = snprintf(line, sizeof(line), "PROCS sim=%u samples=%u dropped=%u anchor=%08x state=%08x",
                             sim, pace.samples, pace.dropped, (unsigned)manual_present_end, pace.state_hash);
                for (unsigned i = 0; i < ARRAY_SIZE(pace.costs); ++i) {
                    const struct ProcCost* c = &pace.costs[i];
                    if (!c->calls) continue;
                    if (sizeof(line) - n < 64) {
                        report(line);
                        n = snprintf(line, sizeof(line), "PROCS_MORE");
                    }
                    n += snprintf(line + n, sizeof(line) - n, " %08x:%u:%u:%u",
                                  c->address, c->link, c->calls, c->us);
                }
                report(line);
            }
#endif
        }
#endif
        // A short dip can straddle a report boundary, but never a page change.
        reset_window();
    }
#ifdef VITA_STADIUM_BENCHMARK
    __atomic_add_fetch(&benchmark_present, 1, __ATOMIC_RELEASE);
    if (__atomic_load_n(&benchmark_watch_state, __ATOMIC_ACQUIRE) == WatchFailed)
        benchmark_external_watch("worker");
    if (manual_match) {
        ++benchmark_frames;
        if (short_done) {
            char line[96];
#ifdef VITA_STADIUM_CLOAK
            if (!cloak_triggered || !cloak_presents) fail("CLOAK missing refraction");
            snprintf(line, sizeof(line), "CLOAK DONE sim=%u presents=%u refracted_frames=%u",
                     sim, benchmark_frames, cloak_presents);
#else
            snprintf(line, sizeof(line), "BENCH SHORT DONE sim=%u presents=%u", sim, benchmark_frames);
#endif
            benchmark_complete(line);
        }
    }
    else if (menu_active != ResultsPanel || !benchmark_frames) fail("benchmark presentation");
    else if (benchmark_full && ++benchmark_results == 240)
        benchmark_complete("BENCH DONE results=240");
    BENCH_PHASE("scheduler");
#endif
}

void manual_timing_reset(int scene, uint64_t exit_start, uint64_t drained)
{
#if defined(VITA_REGULAR_ENDING) && !defined(VITA_CLASSIC_SMOKE) && !defined(VITA_CLASSIC_BENCHMARK)
    if (scene != ClassicPanel) flush_classic_log();
#endif
    handoff.from = scene;
    handoff.exit_start = exit_start;
    handoff.drained = drained;
    handoff.released = sceKernelGetProcessTimeWide();
    handoff.follow = 0;
#ifdef VITA_MENU_HANDOFF
    card_buttons = 0;
    menu_age = 0;
#else
    if (scene != SharedMenu && scene != CharacterSelect) handoff.last = 0;
#endif
    memset(&menu_history, 0, sizeof(menu_history));
    reset_window();
}
#endif
int vita_vs_active(void)
{
    return vs_stock;
}

bool vita_vs_stage_supported(int stage)
{
    return stage >= St_Kind_Izumi && stage <= St_Kind_Last &&
           stage != St_Kind_Akaneia && stage != St_Kind_Icetop;
}

static bool manual_special_vs(int mode)
{
    switch (mode) {
    case GM_STAMINA_VS: case GM_SUPER_SUDDEN_DEATH_VS:
    case GM_GIANT_VS: case GM_TINY_VS: case GM_INVISIBLE_VS:
    case GM_CAMERA_VS: case GM_SINGLE_BUTTON_VS:
    case GM_LIGHTNING_VS: case GM_SLOMO_VS:
        return true;
    default:
        return false;
    }
}
#endif

void demo_rules(StartMeleeData* md)
{
    int mode = gm_GetCurrentGameMode();
    bool vs_mode = mode == GM_VS;
#ifdef STOCK_CALLBACKS
    bool single_player = mode == GM_TARGET_TEST || (mode >= GM_HOME_RUN_CONTEST && mode <= GM_CRUEL_VS) ||
                         mode == GM_ADVENTURE || mode == GM_ALLSTAR || mode == GM_EVENT ||
                         mode == GM_CHALLENGER_APPROACH;
    vs_mode |= manual_vs && (manual_special_vs(mode) || mode == GM_TRAINING || mode == GM_CLASSIC || single_player);
#endif
    if (vs_mode) {
#ifdef STOCK_CALLBACKS
        if (manual_vs) {
            if (!md) fail("missing match rules");
#ifdef VITA_ADVENTURE_BENCHMARK
            ++adventure_encounter;
            adventure_teams = md->rules.is_teams;
#endif
            if (mode == GM_CLASSIC) {
                // Classic uses external matchup IDs, not the stage-select IDs.
                int scene = gm_GetCurrentSceneIndex();
                int stage = md->rules.stkind;
                if (scene == 17 && Stage_8022519C(stage) == Gr_Kind_TMario) {
                    report("CLASSIC Mario targets");
                } else if (scene == 17 && Stage_8022519C(stage) == Gr_Kind_TFox) {
                    report("CLASSIC Fox targets");
                } else if ((scene == 1 || scene == 25 || scene == 49) && stage >= 86 && stage <= 124)
                    report(scene == 1 ? "CLASSIC first match" : "CLASSIC singles");
                else if (scene == 9 && stage >= 125 && stage <= 153) report("CLASSIC doubles");
                else if (scene == 33 && stage >= 155 && stage <= 164) report("CLASSIC giant");
                else if (scene == 41 && stage == 83 && Stage_8022519C(stage) == Gr_Kind_FigureGet)
                    report("CLASSIC Snag the Trophies");
                else if (scene == 57 && md->rules.is_teams) report("CLASSIC team battle");
                else if (scene == 65 && stage == 82 && Stage_8022519C(stage) == Gr_Kind_Pushon)
                    report("CLASSIC Race to the Finish");
                else if (scene == 73 && stage == 175) report("CLASSIC metal");
                else if (scene == 81 && stage == 176) report("CLASSIC Master Hand");
                else fail("unsupported Classic round");
            } else if (single_player) {
                if ((unsigned) Stage_8022519C(md->rules.stkind) >= 111) fail("invalid one-player stage");
            } else if ((!md->rules.is_vs && mode != GM_STAMINA_VS &&
                        mode != GM_TRAINING && !md->rules.x6) ||
                !vita_vs_stage_supported(md->rules.stkind))
                fail("manual VS stage not supported");
            vs_stage = md->rules.stkind;
            vs_stock = vs_results = vs_live = true;
            placed_slots = selected_slots = rendered_frames = 0;
            demo_players = 0;
            char line[144];
#ifdef VITA_STADIUM_BENCHMARK
            if (!benchmark_matches) {
                if (vs_stage != BENCH_STAGE || !md->rules.is_stock ||
                    md->rules.match_kind != MatchKind_Stock || md->rules.is_teams ||
                    md->rules.item_freq != 2) fail("benchmark rules");
                for (int i = 0; i < 6; ++i) {
                    const struct PlayerInitData* p = &md->players[i];
                    if (i >= BENCH_PLAYERS ? p->slot_type != Gm_PKind_NA :
                        p->slot_type != Gm_PKind_Cpu || p->ckind != BENCH_KIND(i) ||
                        p->color != BENCH_COLOR(i) || p->cpu_level != 9 || p->stocks != BENCH_STOCKS)
                        fail("benchmark lineup");
                }
                *HSD_RandSeedPtr = benchmark_seed;
                snprintf(line, sizeof(line), "MATCH RNG seed=%08x", benchmark_seed);
                report(line);
            }
            if (++benchmark_matches > 2) fail("benchmark match count");
#endif
#ifdef VITA_TRACE_MATCH
            FILE* replay = fopen("ux0:data/MLVSM0001.seed", "rb");
            if (replay) {
                u32 seed;
                bool valid = fread(&seed, sizeof(seed), 1, replay) == 1 &&
                             fgetc(replay) == EOF && !ferror(replay);
                if (fclose(replay) || !valid) fail("invalid match seed");
                *HSD_RandSeedPtr = seed;
            } else if (errno != ENOENT) {
                fail("match seed open");
            }
            snprintf(line, sizeof(line), "MATCH RNG seed=%08x", *HSD_RandSeedPtr);
            report(line);
#endif
            snprintf(line, sizeof(line), "MANUAL VS stage=%d match=%d teams=%d items=%d",
                     vs_stage, md->rules.match_kind, md->rules.is_teams, md->rules.item_freq);
            report(line);
            for (int i = 0; i < 6; ++i) {
                const struct PlayerInitData* player = &md->players[i];
                if (player->slot_type == Gm_PKind_NA) continue;
                if (i >= 4 || (player->slot_type != Gm_PKind_Human && player->slot_type != Gm_PKind_Cpu))
                    fail("manual VS player slot");
                selected_slots |= 1u << i;
                ++demo_players;
                snprintf(line, sizeof(line), "MANUAL P%d %s kind=%d color=%d level=%d stocks=%d",
                         i+1, player->slot_type == Gm_PKind_Human ? "human" : "CPU",
                         player->ckind, player->color, player->cpu_level, player->stocks);
                report(line);
            }
            if (!demo_players) fail("match has no players");
            if (!single_player && mode != GM_TRAINING && mode != GM_CLASSIC && demo_players < 2)
                fail("manual VS needs two players");
            return;
        }
#endif
        if (!vs_stock || !md || !md->rules.is_vs || !md->rules.is_stock ||
            md->rules.match_kind != MatchKind_Stock || md->rules.is_teams ||
            md->rules.item_freq != -1 || md->rules.stkind != vs_stage)
            fail("VS start rules or stage");
        for (int i = 0; i < 6; ++i) {
            if (i >= 2) {
                if (md->players[i].slot_type != Gm_PKind_NA) fail("extra VS player");
            } else if (md->players[i].slot_type != Gm_PKind_Cpu || md->players[i].cpu_level != 9 ||
                       md->players[i].stocks != 4 || md->players[i].ckind != vs_fighter(i))
                fail("VS start players");
        }
        demo_players = 2;
        // The CSS shares Zelda's icon. CPU slots cannot hold A during VS loading.
        if (vs_pair == &needles) {
            md->players[0].ckind = CKind_Seak;
            report("VS CPU starting form Sheik");
        }
        char line[96];
        snprintf(line, sizeof(line), "VS GS_VS %s CPUs=9,9 stocks=4,4 items=off stage=%d",
                 vs_pair ? vs_pair->name : vs_specials ? "Bowser vs Mewtwo" : vs_charges ? "Samus vs Donkey Kong" :
                 vs_projectiles ? "Dr Mario vs Yoshi" : "Mario vs Captain Falcon", vs_stage);
        report(line);
#ifndef STOCK_CALLBACKS
        fail("VS requires the stock callback target");
#endif
        return;
    }
#ifdef STOCK_CALLBACKS
    if (!demo_stock || md->rules.stkind != St_Kind_PStadium ||
        md->players[0].ckind != CKind_Captain || md->players[1].ckind != CKind_Link)
        fail("stock callback roster");
#endif
    if (!demo_stock) return;
    demo_players = 2;
    md->rules.match_kind = MatchKind_Stock;
    md->rules.is_stock = true;
    md->rules.is_teams = false;
    md->rules.x4_2 = md->rules.x5_1 = false;
    md->rules.item_freq = -1;
    md->rules.x20 = 0;
    for (int i = 0; i < 6; ++i) {
        if (i < demo_players) md->players[i].stocks = 4;
        else md->players[i].slot_type = Gm_PKind_NA;
    }
}
unsigned card_buttons;
static struct GameCache demo_cache;
static unsigned demo_start;
static uint64_t demo_first, demo_last, demo_worst, demo_window, demo_recent[30];
static unsigned demo_frames;
const PreloadCache* test_demo_cache(void);

void test_demo_preload(void)
{
#ifdef STOCK_CALLBACKS
    if (manual_vs) return;
#endif
    if (card_route >= 10 && gm_GetCurrentGameMode() == GM_TITLE && (!demo_start || card_route == 11)) {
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

static unsigned check_stage_tree(HSD_JObj* joint, unsigned* joints, unsigned* draws)
{
    unsigned textures = 0;
    for (; joint; joint = joint->next) {
        if (++*joints > 64) fail("demo stage joint chain");
        for (HSD_DObj* draw = joint->u.dobj; draw; draw = draw->next) {
            if (++*draws > 34 || !draw->pobj || !draw->mobj || !draw->mobj->tobj ||
                !draw->mobj->tobj->imagedesc)
                fail("demo stage draw");
            unsigned layers = 0;
            for (HSD_TObj* tex = draw->mobj->tobj; tex; tex = tex->next) {
                if (++layers > 2) fail("demo stage texture chain");
                ++textures;
                if (!tex->imagedesc || !stage_texture_ready(tex)) fail("demo stage texture upload");
                if (tex->imagedesc->format == GX_TF_C8 &&
                    (!tex->tlut || !tex->tlut->n_entries || tex->tlut->n_entries > 256 ||
                     (stage_info.grkind == Gr_Kind_Corneria && tex->tlut->n_entries != 256)))
                    fail("demo stage palette");
            }
        }
        textures += check_stage_tree(joint->child, joints, draws);
    }
    return textures;
}

static void capture_choice(unsigned age);

bool test_demo_spawn_ready(void)
{
    extern CameraUnkGlobals cm_803BCCA0;
    if (cm_803BCCA0.x40 != Ground_801C20D0() || !p_ftCommonData ||
        !ft_804D6580 || !ft_804D6588 || !ft_804D6588->mat ||
        memcmp(&ft_804D6588->mat->diffuse, &p_ftCommonData->x7D8, sizeof(GXColor)) ||
        fighter_alloc_data.size != sizeof(Fighter) || fighter_x59C_alloc_data.size != 0x8000)
        fail("demo fighter initialization");
    report("DEMO camera tilt and fighter pools, lights and materials initialized");
    if (vs_stock || stage_info.grkind != Gr_Kind_Corneria) {
        StageBlastZone* camera = &stage_info.cam_info.cam_bounds;
        StageBlastZone* blast = &stage_info.blast_zone;
        if (!stage_info.x280[0x97] || !stage_info.x280[0x98] ||
            !(blast->left < blast->right && blast->bottom < blast->top))
            fail("demo blast zone");
        if (stage_info.grkind != Gr_Kind_PStadium &&
            (!stage_info.x280[0x94] || !stage_info.x280[0x95] || !stage_info.x280[0x96] ||
             !(camera->left < camera->right && camera->bottom < camera->top)))
            fail("demo camera bounds");
    }
    for (int i = 0; i < (vs_stock ? 4 : demo_players); ++i) {
        if (!stage_info.x280[i]) {
            if (vs_stock || (stage_info.grkind != Gr_Kind_Corneria && stage_info.grkind != Gr_Kind_Kongo))
                fail("missing demo spawn point");
            report("DEMO spawn pending later stage objects");
            return false;
        }
    }
#ifdef STOCK_CALLBACKS
    if (vs_stock) {
        extern unsigned stock_stage_start(const Vec3*, int, uint64_t, uint64_t*);
        if (stage_info.grkind != Stage_8022519C(vs_stage)) fail("VS stage mapping");
        Vec3 spawns[4], points[4];
        bool solo = stage_info.grkind == Gr_Kind_TMario || stage_info.grkind == Gr_Kind_TFox ||
                    stage_info.grkind == Gr_Kind_FigureGet ||
                    stage_info.grkind == Gr_Kind_Pushon || stage_info.grkind == Gr_Kind_Heal ||
                    stage_info.grkind == Gr_Kind_ZebesRoute || stage_info.grkind == Gr_Kind_BigBlueRoute;
        if (demo_players < (solo ? 1 : 2) || demo_players > 4) fail("VS player count");
        unsigned slots = selected_slots ? selected_slots : (1u << demo_players) - 1;
        int count = 0;
        for (int i = 0; i < 4; ++i) {
            if (!Ground_801C2D24(i, &points[i])) fail("VS camera spawn");
            for (int j = 0; j < i; ++j)
                if (points[i].x == points[j].x && points[i].y == points[j].y)
                    fail("duplicate VS spawn");
            if (slots & (1u << i)) spawns[count++] = points[i];
        }
        if (count != demo_players || slots & ~15u) fail("VS camera slots");
        uint64_t prepared, registered = 0;
        unsigned batches = stock_stage_start(spawns, demo_players, sceKernelGetProcessTimeWide(), &prepared);
        for (unsigned i = 0; i < ARRAY_SIZE(stage_info.map_gobjs); ++i)
            if (stage_info.map_gobjs[i]) registered |= 1ULL << i;
#ifdef VITA_DEBUG_FRAME_DUMP
        if (vs_stage_images) {
            extern void stock_stage_present(uint64_t);
            route_capture = 44;
            for (int i = 0; i < 7; ++i) {
                if (i) stock_stage_present(sceKernelGetProcessTimeWide());
                capture_choice(0);
            }
            route_capture = 0;
        }
#endif
        char line[128];
        snprintf(line, sizeof(line), "VS pre-spawn stage=%d prepared=%llx registered=%llx batches=%u",
                 vs_stage, (unsigned long long)prepared, (unsigned long long)registered, batches);
        report(line);
    }
#endif
    return true;
}

void test_demo_spawn(int slot, int point)
{
    if (point == -1) point = slot;
    StaticPlayer* player = Player_GetPtrForSlot(slot);
    Vec3 pos = player->player_poses.byIndex[player->transformed[0]];
    Vec3 expected;
    float facing = Player_GetFacingDirection(slot);
    if ((unsigned) point >= 4 || !Ground_801C2D24(point, &expected) ||
        pos.x != expected.x || pos.y != expected.y || pos.z != expected.z ||
        (facing != 1 && facing != -1) || Player_GetUnk45(slot) > 4)
        fail("demo player placement");
    placed_slots |= 1u << slot;
    char line[96];
    snprintf(line, sizeof(line), "DEMO spawn slot=%d point=%d facing=%d", slot, point, (int) facing);
    report(line);
}

unsigned demo_script_ticks[4];

#ifdef VITA_DEBUG_FRAME_DUMP
#ifdef MANUAL_VS_HARDWARE
#error Frame dumps are restricted to isolated visual diagnostics
#endif
static void save_model_frame(const char* name, int index, const void* pixels)
{
    char path[64];
    snprintf(path, sizeof(path), "ux0:data/%s-%d.rgba", name, index);
    FILE* out = fopen(path, "wb");
    if (!out || fwrite(pixels, 960 * 544 * 4, 1, out) != 1 || fclose(out))
        fail("model capture");
}
#endif

#ifdef STOCK_CALLBACKS
static int final_stocks[2];

bool test_vs_handoff(void)
{
    return vs_results;
}

static void stock_players(HSD_GObj** fighters, Fighter** owners)
{
    for (int i = 0; i < 2; ++i) {
        HSD_GObj* gobj = fighters[i] = Player_GetEntity(i);
        if (!gobj || !gobj->user_data || !gobj->hsd_obj || Player_GetStocks(i) != 4 ||
            !gm_8016B094() || gm_GetFFAOutcome() != OUTCOME_NONE)
            fail("stock fighter registration");
        Fighter* fp = owners[i] = gobj->user_data;
        if (fp->costume_id != Player_GetCostumeId(i)) fail("VS fighter costume mismatch");
        char line[96];
        snprintf(line, sizeof(line), "VS slot=%d kind=%d selected=%d costume=%d", i,
                 fp->kind, Player_GetCostumeId(i), fp->costume_id);
        report(line);
        if (fp->gobj != gobj || fp->player_idx != i || fp->is_sub_fighter ||
            !fp->x20_actionStateList || !fp->x8AC_animSkeleton || !fp->parts ||
            !ftCo_IsCpuControlled(fp) || fp->cpu.level != 9 || !fp->input_disabled)
            fail("stock fighter creation");
    }
    report("STOCK original fighters registered");
}

static u64 stock_mask = ~((1ULL << HSD_GOBJ_PLINK_FIGHTER) |
                 (1ULL << HSD_GOBJ_PLINK_ITEM) |
                 (1ULL << HSD_GOBJ_PLINK_EFFECT_UNK0) |
                 (1ULL << HSD_GOBJ_PLINK_EFFECT_UNK1) |
                 (1ULL << 0xE) | // lbBgFlash_Proc
                 (1ULL << 0x17)); // sfx_setupCrowdSFX

static void stock_wind_tick(HSD_GObj* unused)
{
    (void)unused;
    // Only replace Stadium map 2's force step while ground processes are masked.
    if (HSD_GObjLibInitData.unk_2 == &stock_mask && (stock_mask & (1ULL << HSD_GOBJ_PLINK_GROUND))) {
        lb_800115F4();
    }
}

static HSD_GObj* live_fighters[8];
static Fighter* live_owners[4];
static int live_slots[4];
static unsigned live_count;
static bool rotating_team;

static void manual_players(void)
{
    live_count = 0;
    rotating_team = gm_GetCurrentGameMode() == GM_CLASSIC && gm_GetCurrentSceneIndex() == 57;
#ifdef VITA_ONE_PLAYER
    int mode = gm_GetCurrentGameMode();
    if (mode == GM_ADVENTURE || (mode >= GM_10MAN_VS && mode <= GM_CRUEL_VS)) rotating_team = true;
#endif
    for (int slot = 0; slot < 4; ++slot) {
        if (!(selected_slots & (1u << slot))) continue;
        HSD_GObj* obj = Player_GetEntity(slot);
        if (rotating_team && slot && !obj) {
            live_slots[slot] = slot;
            continue;
        }
        Fighter* fp = obj ? obj->user_data : NULL;
        if (!fp || fp->gobj != obj || !obj->hsd_obj || fp->player_idx != slot ||
            fp->costume_id != Player_GetCostumeId(slot) || fp->is_sub_fighter) {
            char reason[128];
            snprintf(reason, sizeof(reason), "P%d entity=%d owner=%d model=%d index=%d costume=%d/%d sub=%d",
                     slot+1, !!obj, fp && fp->gobj == obj, obj && obj->hsd_obj, fp ? fp->player_idx : -1,
                     fp ? fp->costume_id : -1, Player_GetCostumeId(slot), fp && fp->is_sub_fighter);
            report(reason);
            fail("manual VS fighter registration");
        }
        live_slots[rotating_team ? slot : live_count] = slot;
        live_owners[live_count] = fp;
        live_fighters[live_count++] = obj;
        char line[112];
        snprintf(line, sizeof(line), "MANUAL registered P%d fighter=%d costume=%d port=%d type=%d",
                 slot+1, fp->kind, fp->costume_id, Player_GetPadPort(slot), Player_GetPlayerSlotType(slot));
        report(line);
    }
    int owners = live_count;
    for (int i = 0; i < owners; ++i) {
        if (live_owners[i]->kind != Ft_Kind_Popo) continue;
        HSD_GObj* partner = Player_GetEntityAtIndex(live_slots[i], 1);
        Fighter* nana = partner ? partner->user_data : NULL;
        if (!nana || nana->kind != Ft_Kind_Nana || !nana->is_sub_fighter ||
            nana->player_idx != live_slots[i]) fail("manual VS partner registration");
        live_fighters[live_count++] = partner;
    }
}

// The original five-sample queue merges ticks when a GXM frame takes over 83 ms.
// Preserve the latest sample across the same boundary as HSD_PAD_FLUSH_QUEUE_LEAVE1.
static void manual_pad_queue(bool playing)
{
    static HSD_PadData match_queue[30];
    BOOL level = OSDisableInterrupts();
    PadLibData* p = &HSD_PadLibData;
    HSD_PadFlushQueue(HSD_PAD_FLUSH_QUEUE_LEAVE1);
    HSD_PadData* queue = playing ? match_queue : gmMain_8046B108;
    if (p->qcount) queue[0] = p->queue[p->qread];
    p->queue = queue;
    p->qnum = playing ? ARRAY_SIZE(match_queue) : ARRAY_SIZE(gmMain_8046B108);
    p->qread = 0;
    p->qwrite = p->qcount;
    OSRestoreInterrupts(level);
}

void manual_vs_release(void)
{
    if (!manual_match) return;
    BENCH_PHASE("release");
    extern void demo_release(void);
    extern void vita_wait_pad_release(void);
    vita_wait_pad_release();
    manual_pad_queue(false);
    if_802F7E7C();
    ifTime_Reset();
    demo_release();
    memset(live_fighters, 0, sizeof(live_fighters));
    memset(live_owners, 0, sizeof(live_owners));
    live_count = 0;
    vs_stock = vs_results = vs_live = manual_match = false;
    report("MANUAL VS released");
}
static bool release_shadow;
static bool release_punch, release_shot;
static unsigned special_ticks[2];
static enum { Setup, Approach, Guarding, Punching, Broken } impact_phase;
static const float punch_range = 14;

void test_vs_special_input(Fighter* fp)
{
    if (manual_vs) return;
    if (vs_pair == &ice && fp->kind == Ft_Kind_Nana && (fp->cpu.buttons & HSD_PAD_B))
        report("VS Nana received B");
    if ((!vs_specials && !vs_charges && !vs_falcon && !vs_projectiles && !vs_pair && !vs_impact) ||
        fp->player_idx >= 2 || fp->input_disabled || fp->is_sub_fighter) return;
    unsigned* ticks = &special_ticks[fp->player_idx];
    fp->cpu.lstick.x = fp->cpu.lstick.y = fp->cpu.cstick.x = fp->cpu.cstick.y = 0;
    fp->cpu.ltrigger = fp->cpu.rtrigger = 0;
    fp->cpu.buttons = 0;
    if (vs_impact) {
        Fighter* mario = live_owners[0];
        Fighter* falcon = live_owners[1];
        if (impact_phase == Approach) {
            float dx = live_owners[1 - fp->player_idx]->cur_pos.x - fp->cur_pos.x;
            if (fp->cur_pos.y > 5) fp->cpu.lstick.y = -100;
            else if (fabsf(dx) > punch_range) fp->cpu.lstick.x = dx > 0 ? 72 : -72;
        } else if (impact_phase == Guarding || impact_phase == Punching) {
            if (fp == mario) fp->cpu.ltrigger = 255;
            // Account for guard drain during the punch's 52-frame startup.
            if (fp == falcon && impact_phase == Guarding &&
                mario->motion_id == ftCo_MS_Guard && mario->shield_health <= 28) {
                fp->cpu.buttons = HSD_PAD_B;
                impact_phase = Punching;
                report("SHIELD Falcon B");
            }
        }
        return;
    }
    if (vs_falcon && fp->kind != Ft_Kind_Captain) return;
    if (!*ticks && fp->motion_id != ftCo_MS_Wait) return;
    ++*ticks;
    if (vs_pair) {
        if (vs_pair == &ice) {
            static bool fired;
            if (!fp->player_idx && !fired && *ticks >= 32) {
                Fighter* nana = live_fighters[2]->user_data;
                if (nana->cpu.xFA_b7 && nana->motion_id == ftCo_MS_Wait) {
                    fp->cpu.buttons = HSD_PAD_B;
                    report("VS Popo B with partner following");
                    fired = true;
                }
            }
            return;
        }
        if (vs_pair == &cutter || vs_pair == &fire || vs_pair == &needles) {
            if (fp->player_idx && vs_pair == &needles) return;
            unsigned start = fp->player_idx ? 170 : 32;
            unsigned duration = fp->kind == Ft_Kind_Zelda ? 50 : fp->kind == Ft_Kind_Seak ? 65 :
                                fp->kind == Ft_Kind_Purin ? 22 : 1;
            if (*ticks >= start && *ticks < start + duration) {
                fp->cpu.buttons = HSD_PAD_B;
                if (fp->kind == Ft_Kind_Kirby) fp->cpu.lstick.y = 100;
                if (fp->kind == Ft_Kind_Peach) fp->cpu.lstick.x = -100;
                if (fp->kind == Ft_Kind_Zelda && *ticks == start) fp->cpu.lstick.x = 100;
            }
            return;
        }
        if (vs_pair == &rush || vs_pair == &thunder) {
            unsigned start = fp->player_idx ? 180 : 32;
            if (*ticks >= start && *ticks < start + (fp->kind == Ft_Kind_Luigi ? 36 : 1)) {
                fp->cpu.buttons = HSD_PAD_B;
                if (fp->kind == Ft_Kind_Luigi) fp->cpu.lstick.x = -100;
                if (fp->kind == Ft_Kind_Ness) fp->cpu.lstick.y = 100;
            }
            return;
        }
        unsigned start = 32 + (vs_pair == &swords || vs_pair == &bows ? 110 : 75) * fp->player_idx;
        unsigned duration = vs_pair == &swords || vs_pair == &bows ? 55 : 1;
        if (*ticks >= start && *ticks < start + duration) fp->cpu.buttons = HSD_PAD_B;
        return;
    }
    if (vs_projectiles) {
        // Let the Go overlay clear before the held egg is sampled.
        if (*ticks == 32) {
            if (fp->kind == Ft_Kind_Yoshi) fp->cpu.lstick.y = 100;
            fp->cpu.buttons = HSD_PAD_B;
        }
        return;
    }
    if (*ticks == 2 || (fp->kind == Ft_Kind_Donkey && release_punch && fp->u.dk.x222C &&
                        fp->motion_id == ftCo_MS_Wait) ||
        (fp->kind == Ft_Kind_Samus && release_shot && fp->u.ss.x2230 && fp->motion_id == ftCo_MS_Wait) ||
        (fp->kind == Ft_Kind_Koopa && *ticks > 2 && !release_shadow) ||
        (fp->kind == Ft_Kind_Mewtwo && release_shadow && fp->motion_id == ftMt_MS_SpecialNLoopFull))
        fp->cpu.buttons = HSD_PAD_B;
}

#ifdef VITA_DEBUG_FRAME_DUMP
static void* vs_scanout(void)
{
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
        fail("VS scanout");
    (void)*(volatile unsigned*)fb.base;
    return fb.base;
}

static void save_vs_frame(const char* name, int index, const void* base)
{
    static unsigned pixels[960 * 544];
    memcpy(pixels, base, sizeof(pixels));
    save_model_frame(name, index, pixels);
}
#else
#define save_vs_frame(...) ((void)0)
#endif

#include <melee/ft/kinds/ftCommon/ftCo_ShieldBreakFly.h>
#include <melee/ft/ftdevice.h>
int shield_input;
void shield_impact(Fighter* fp)
{
    char line[100];
    snprintf(line,sizeof(line),"SHIELD impact break slot=%d damage=%d hitlag=%d",fp->player_idx,
             fp->x19A0_shieldDamageTaken,fp->x19A4);
    report(line);
    if (vs_shield) shield_input = 3;
}

void shield_attack_break(Fighter* fp)
{
    if (!vs_impact) return;
    char line[160];
    snprintf(line, sizeof(line), "SHIELD pl_8003E058 attacker=%d sub=%d victim=%d sub=%d damage=%d hitlag=%d source=%d",
             fp->x19BC_shieldDamageTaken3, fp->x221F_b6, fp->player_idx, fp->is_sub_fighter,
             fp->x19A0_shieldDamageTaken, fp->x19A4, fp->x19A8 == live_fighters[1]);
    report(line);
    if (impact_phase != Punching || fp != live_owners[0] || fp->player_idx != 0 ||
        fp->is_sub_fighter || fp->x19BC_shieldDamageTaken3 != 1 || fp->x221F_b6 ||
        fp->x19A8 != live_fighters[1] || live_owners[1]->motion_id != ftCa_MS_SpecialN ||
        fp->x19A0_shieldDamageTaken <= 0 || fp->x19A4 <= 0)
        fail("invalid shield impact");
    impact_phase = Broken;
}

static bool shield_test(unsigned tick)
{
    static unsigned start, seen[2], high[2], low[2] = {255,255};
    static bool dual;
    static int prev[2] = {-1,-1};
    extern void shield_control(Fighter*);
    extern void stock_screen_position(Vec3, int*, int*);
    if (!start) {
        if (live_owners[0]->ground_or_air || live_owners[1]->ground_or_air) return false;
        start = tick;
        if (vs_impact) {
            report("SHIELD attack approach");
            impact_phase = Approach;
        } else if (!dual) {
            report("SHIELD single held trigger");
            shield_input = 1;
        } else {
            report("SHIELD diagnostic direct dual break flight");
            for (int i = 0; i < 2; ++i) ftCo_80098B20(live_fighters[i]);
        }
        return false;
    }
    if (vs_impact) {
        Fighter* a = live_owners[0];
        Fighter* b = live_owners[1];
        float dx = a->cur_pos.x - b->cur_pos.x;
        if (impact_phase == Approach && fabsf(dx) <= punch_range && a->motion_id == ftCo_MS_Wait &&
            b->motion_id == ftCo_MS_Wait && fabsf(a->cur_pos.y - b->cur_pos.y) < 1 &&
            dx * b->facing_dir > 0) {
            report("SHIELD attack guard");
            impact_phase = Guarding;
        }
        if (Player_GetDamage(0) || Player_GetDamage(1)) fail("unshielded hit");
        if (impact_phase != Broken && a->motion_id == ftCo_MS_ShieldBreakFly)
            fail("missing attack break");
    } else if (!dual && live_owners[0]->motion_id == ftCo_MS_ShieldBreakFly) shield_input = 3;
    for (int i = 0; i < 2; ++i) {
        Fighter* fp = live_owners[i];
        if (Player_GetEntity(i) != live_fighters[i] || fp->gobj != live_fighters[i] ||
            Player_GetStocks(i) != 4) fail("shield owner changed");
        ColorOverlay* c = ftCo_800C0658(fp);
        unsigned alpha = c->x7C_color_enable ? c->x2C_hex.a : 0;
        int x,y;
        stock_screen_position(fp->cur_pos,&x,&y);
        if (prev[i] != fp->motion_id || tick-start < 20 || (c->x28_colanim.i == 2 && !high[i]) ||
            (shield_input < 3 && impact_phase != Broken && (tick-start)%30 == 0)) {
            char line[160];
            snprintf(line,sizeof(line),"SHIELD slot=%d t=%u state=%d anim=%d alpha=%u timer=%.1f pos=%d,%d hp=%.2f",
                     i,tick-start,fp->motion_id,c->x28_colanim.i,alpha,fp->grab_timer,x,y,fp->shield_health);
            report(line);
            prev[i] = fp->motion_id;
        }
        if (!dual && i == 1) {
            if (fp->motion_id >= ftCo_MS_ShieldBreakFly && fp->motion_id <= ftCo_MS_Furafura)
                fail("other fighter broke");
            continue;
        }
        int index = dual ? i : 2;
        if (c->x28_colanim.i == 2 && alpha && fp->motion_id == ftCo_MS_ShieldBreakFly) {
#ifdef VITA_DEBUG_FRAME_DUMP
            if (!high[i]) {
                save_vs_frame("shield",index,vs_scanout());
                shield_control(fp);
                save_vs_frame("control",index,vs_scanout());
                shield_control(NULL);
            }
#endif
            if (alpha > high[i]) high[i] = alpha;
            if (alpha < low[i]) low[i] = alpha;
        }
        if (!(seen[i]&1) && fp->motion_id == ftCo_MS_Furafura) {
            save_vs_frame("dizzy",index,vs_scanout());
            seen[i] |= 1;
        } else if (seen[i] == 1 && fp->motion_id == ftCo_MS_Wait &&
                   c->x28_colanim.i != 2 && !alpha && fp->grab_timer <= 0) {
#ifdef VITA_DEBUG_FRAME_DUMP
            save_vs_frame("recovered",index,vs_scanout());
            shield_control(fp);
            save_vs_frame("clear",index,vs_scanout());
            shield_control(NULL);
#endif
            seen[i] |= 2;
        }
    }
    if (tick-start > 1100) fail("shield timeout");
    if (!dual && seen[0] == 3) {
        if (high[0] <= low[0]) fail("single pulse missing");
        if (vs_impact) {
            if (impact_phase != Broken || live_owners[1]->motion_id != ftCo_MS_Wait)
                fail("attack recovery");
            report("SHIELD attack recovered");
            return true;
        }
        report("SHIELD single recovered");
        dual = true;
        start = seen[0] = high[0] = 0;
        low[0] = 255;
        prev[0] = prev[1] = -1;
        return false;
    }
    if (seen[0] != 3 || seen[1] != 3) return false;
    if (high[0] <= low[0] || high[1] <= low[1]) fail("shield pulse missing");
    report("SHIELD both owners pulsed and recovered");
    return true;
}

static bool charge_hit;

static unsigned punch_models(Fighter* owner, unsigned bank, unsigned first, unsigned count)
{
    unsigned active = 0;
    EF_EffectDesc* descs = efAsync_DatEntries[bank].data;
    if (!descs) fail("missing punch bank");
    for (int link = HSD_GOBJ_PLINK_EFFECT_UNK0; link <= HSD_GOBJ_PLINK_EFFECT_UNK1; ++link) {
        for (HSD_GObj* g = HSD_GObjPLinkHead[link]; g; g = g->next) {
            if (g->obj_kind != HSD_GObj_JObjKind || !g->hsd_obj || !g->user_data) continue;
            HSD_JObj* root = g->hsd_obj;
            EF_Effect* effect = g->user_data;
            for (unsigned i = 0; i < count; ++i) {
                if ((HSD_Joint*)root->id != descs[first + i].model_desc.joint) continue;
                if (effect->parent_gobj != owner->gobj || !effect->attach_jobj)
                    fail("punch attachment owner");
                active |= 1u << i;
            }
        }
    }
    return active;
}

static void falcon_test(unsigned tick, const void* base, Fighter* fp)
{
    static bool attached, released;
    unsigned models = punch_models(fp, 4, 0, 2);
    if (fp->motion_id == ftCa_MS_SpecialN && models == 3) {
        if (!attached) {
            save_vs_frame("vs-falcon-start", 0, base);
            report("VS Falcon Punch 4000 and 4001 attached");
            attached = true;
        } else if (!released && fp->cur_anim_frame >= 52) {
            save_vs_frame("vs-falcon-release", 0, base);
            released = true;
        }
    } else if (released && !models && fp->motion_id == ftCo_MS_Wait) {
        save_vs_frame("vs-falcon-end", 0, base);
        report("NATIVE PASS VS Falcon Punch recovery");
        sceKernelExitProcess(0);
    }
    if (tick > 400) fail("Falcon Punch timeout");
}

void test_charge_hit(Item_GObj* gobj)
{
    Item* item = gobj->user_data;
    if (vs_charges && item->kind == It_Kind_Samus_Charge && item->owner == live_fighters[0])
        charge_hit = true;
}

static void charge_test(unsigned tick, const void* base, Fighter* samus, Fighter* dk)
{
    static bool charging, launched, impact;
    Item* shot = NULL;
    bool held = false;
    for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g; g = g->next) {
        Item* item = g->user_data;
        if (item && item->kind == It_Kind_Samus_Charge) {
            shot = item;
            held = samus->u.ss.x222C == g;
        }
    }
    int charge = samus->u.ss.x2230, swings = dk->u.dk.x222C;
    int max_swings = dk->x2CC->SpecialN.x2C_MAX_ARM_SWINGS;
    unsigned punch = punch_models(dk, 8, 2, 1);
    char line[160];
    snprintf(line, sizeof(line), "VS charges tick=%u motion=%d,%d charge=%d swings=%d held=%d shot=%d vx=%.2f punch=%u",
             tick, samus->motion_id, dk->motion_id, charge, swings, held,
             shot ? shot->msid : -1, shot ? shot->x40_vel.x : 0.f, punch);
    report(line);
    if (!charging && held && charge > 0 && swings > 0 &&
        samus->motion_id == ftSs_MS_SpecialNHold && dk->motion_id == ftDk_MS_SpecialNLoop) {
        save_vs_frame("vs-windup", 0, base);
        charging = true;
    } else if (charging && !release_punch && charge == ((ftSs_DatAttrs*)samus->dat_attrs)->x18 &&
               swings == max_swings && samus->motion_id == ftCo_MS_Wait && dk->motion_id == ftCo_MS_Wait) {
        save_vs_frame("vs-charged", 0, base);
        release_punch = true;
    } else if (release_punch && !release_shot && punch && dk->motion_id == ftDk_MS_SpecialNFull &&
               !swings && dk->mv.dk.specialn.xC == max_swings && dk->mv.dk.specialn.x8 == 2) {
        save_vs_frame("vs-punch", 0, base);
        release_shot = true;
    } else if (release_shot && !launched && !charge && !samus->u.ss.x222C &&
               shot && shot->msid > 0 && shot->x40_vel.x > 0 && fabsf(shot->pos.x) < 12) {
        extern void stock_screen_position(Vec3, int*, int*);
        int x, y;
        stock_screen_position(shot->pos, &x, &y);
        snprintf(line, sizeof(line), "VS Charge Shot center=%d,%d", x, y);
        report(line);
        save_vs_frame("vs-shot", 0, base);
#ifdef VITA_DEBUG_FRAME_DUMP
        extern void stock_article_control(uint64_t);
        stock_article_control(sceKernelGetProcessTimeWide());
        save_vs_frame("vs-shot-control", 0, vs_scanout());
#endif
        launched = true;
    } else if (launched && !impact && charge_hit && Player_GetDamage(1) > 0 &&
               dk->dmg.x18c4_source_ply == 0) {
        save_vs_frame("vs-impact", 0, base);
        report("VS Samus Charge Shot damaged DK");
        impact = true;
    } else if (impact && !shot && !punch && !samus->u.ss.x222C && !charge && !swings &&
               samus->motion_id == ftCo_MS_Wait && dk->motion_id == ftCo_MS_Wait) {
        save_vs_frame("vs-cleared", 0, base);
        report("NATIVE PASS VS charge cleanup");
        sceKernelExitProcess(0);
    }
    if (tick > 800) fail("VS charge cleanup timeout");
}

static unsigned particle_ticks, burst_start, burst_id, projectile_recovery;
static bool burst_created, burst_cleared;

void test_pill_burst(Item_GObj* g, Vec3* pos)
{
    if (!vs_projectiles || ((Item*)g->user_data)->kind != It_Kind_DrMario_Vitamin) return;
    if (burst_created) fail("VS duplicate pill burst");
    HSD_PSCmdList* script = ptclref_804D0E5C[0][93];
    for (HSD_Generator* gen = hsd_804D78FC; gen; gen = gen->next) {
        if (gen->bank || gen->linkNo || gen->cmdList != script->cmdList ||
            gen->pos.x != pos->x || gen->pos.y != pos->y || gen->pos.z != pos->z) continue;
        burst_id = gen->idnum;
        burst_created = true;
        return;
    }
    fail("VS missing pill burst generator");
}

void test_particle_tick(void)
{
    if (!vs_projectiles) return;
    ++particle_ticks;
    if (!burst_created) return;
    HSD_PSCmdList* script = ptclref_804D0E5C[0][93];
    bool generator = false;
    for (HSD_Generator* gen = hsd_804D78FC; gen; gen = gen->next)
        if (!gen->bank && !gen->linkNo && gen->idnum == burst_id) generator = true;
    for (HSD_Particle* p = hsd_804D0908[0]; p; p = p->next) {
        if (p->bank || p->cmdList != script->cmdList) continue;
        if (p->idnum != burst_id || burst_cleared) fail("VS pill burst respawn");
        if (!burst_start) burst_start = particle_ticks;
        char line[112];
        snprintf(line, sizeof(line), "VS burst id=%u age=%u life=%u pose=%u", burst_id,
                 particle_ticks - burst_start, p->life, p->poseNum);
        report(line);
        return;
    }
    if (burst_start && !generator && !burst_cleared) {
        char line[96];
        snprintf(line, sizeof(line), "VS burst cleared id=%u age=%u", burst_id, particle_ticks - burst_start);
        report(line);
        burst_cleared = true;
    }
    if (projectile_recovery && particle_ticks - projectile_recovery == 13) {
        if (generator || !burst_cleared) fail("VS projectile particle cleanup");
        report("VS projectile cleanup +13");
    }
}

static void projectile_test(unsigned tick, const void* base, Fighter* dr, Fighter* yoshi)
{
    static bool registered, pill, held, thrown;
    extern HSD_Archive* vita_rigid_article(Item*);
    if (!registered) {
        Article** table = it_804D6D38;
        unsigned first = It_Kind_Section_Monster_Character_Misc_Start;
        if (!table || dr->kind != Ft_Kind_DrMario || yoshi->kind != Ft_Kind_Yoshi ||
            table[It_Kind_DrMario_Vitamin - first] != dr->ft_data->x48_items[1].article ||
            table[It_Kind_DrMario_Sheet - first] != dr->ft_data->x48_items[3].article ||
            table[It_Kind_Yoshi_EggThrow - first] != yoshi->ft_data->x48_items[0].article ||
            table[It_Kind_Yoshi_Star - first] != yoshi->ft_data->x48_items[1].article ||
            table[It_Kind_Yoshi_EggLay - first] != yoshi->ft_data->x48_items[2].article ||
            !yoshi->x5AC.xC[0] || !yoshi->x5AC.xC[1] || !(((ftYoshiAttributes*)yoshi->dat_attrs)->xC > 0))
            fail("VS projectile OnLoad");
        report("VS five articles registered and Yoshi material animation loaded");
        registered = true;
    }
    bool active = false;
    for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g; g = g->next) {
        Item* item = g->user_data;
        if (!item || (item->kind != It_Kind_DrMario_Vitamin && item->kind != It_Kind_Yoshi_EggThrow)) continue;
        active = true;
        if (!g->hsd_obj || !vita_rigid_article(item)) fail("VS projectile model");
        if (!pill && item->kind == It_Kind_DrMario_Vitamin &&
            item->owner == live_fighters[0] && item->x40_vel.x > 0 && item->pos.x > dr->cur_pos.x + 12) {
            save_vs_frame("vs-pill", 0, base);
            report("VS Dr Mario pill released");
            pill = true;
        }
        if (item->kind != It_Kind_Yoshi_EggThrow) continue;
        if (!held && yoshi->u.ys.x2238 == g && item->msid == 0) {
            save_vs_frame("vs-egg-held", 0, base);
            report("VS Yoshi egg held");
            held = true;
        } else if (held && !thrown && !yoshi->u.ys.x2238 && item->msid == 1 && item->x40_vel.y > 0) {
            save_vs_frame("vs-egg-flight", 0, base);
            report("VS Yoshi egg released");
            thrown = true;
        }
    }
    if (pill && thrown && !active && !yoshi->u.ys.x2238 &&
        dr->motion_id == ftCo_MS_Wait && yoshi->motion_id == ftCo_MS_Wait) {
        if (!projectile_recovery) {
            save_vs_frame("vs-projectiles-end", 0, base);
            projectile_recovery = particle_ticks;
        }
        if (particle_ticks - projectile_recovery < 13 && tick <= 450) return;
        if (!burst_cleared || particle_ticks - projectile_recovery < 13) fail("VS projectile particle cleanup");
        save_vs_frame("vs-projectiles-clear", 0, base);
        report("NATIVE PASS VS projectile recovery");
        sceKernelExitProcess(0);
    }
    if (tick > 450) fail("VS projectile recovery timeout");
}

static void paired_shots(unsigned tick, const void* base, Fighter* a, Fighter* b)
{
    static bool launched[2], attached[2];
    static unsigned down_ticks;
    Fighter* fighters[] = { a, b };
    extern HSD_Archive* vita_rigid_article(Item*);
    bool active = false;
    if (vs_pair == &cutter) {
        if (b->motion_id == ftPr_MS_SpecialNLoop) attached[1] = true;
        if (attached[1] && !launched[1] && (b->motion_id == ftPr_MS_SpecialNRelease ||
            b->motion_id == ftPr_MS_SpecialAirNChargeRelease)) {
            save_vs_frame("vs-shot-right", 0, base);
            report("VS Rollout released");
            launched[1] = true;
        }
    }
    if (vs_pair == &fire && !launched[1] &&
        (b->motion_id == ftPe_MS_SpecialSJump || b->motion_id == ftPe_MS_SpecialAirSJump)) {
        save_vs_frame("vs-shot-right", 0, base);
        report("VS Peach Bomber jump");
        launched[1] = true;
    }
    if (vs_pair == &ice) {
        Fighter* nana = live_fighters[2]->user_data;
        active = nana->motion_id != ftCo_MS_Wait;
    }
    if (vs_pair == &rush) {
        static int previous = -1;
        if (a->motion_id == ftCo_MS_DownWaitU || a->motion_id == ftCo_MS_DownWaitD) {
            if (!down_ticks) down_ticks = (unsigned)p_ftCommonData->x424;
        }
        if (down_ticks && previous != a->motion_id) {
            char line[96];
            snprintf(line, sizeof(line), "VS Ganondorf tick=%u motion=%d frame=%.1f", tick,
                     a->motion_id, a->cur_anim_frame);
            report(line);
            previous = a->motion_id;
        }
        unsigned models = punch_models(a, 19, 0, 2);
        active = models != 0;
        if (!launched[0] && a->motion_id == ftCa_MS_SpecialN && models == 3 && a->cur_anim_frame >= 68) {
            save_vs_frame("vs-shot-left", 0, base);
            report("VS Warlock Punch attached");
            launched[0] = true;
        }
        if (b->motion_id == ftLg_MS_SpecialSHold) attached[1] = true;
        if (attached[1] && !launched[1] &&
            (b->motion_id == ftLg_MS_SpecialAirS2 || b->motion_id == ftLg_MS_SpecialAirS ||
             b->motion_id == ftLg_MS_SpecialAirSMisfire) && b->self_vel.x < 0) {
            save_vs_frame("vs-shot-right", 0, base);
            if (b->mv.lg.SpecialS.isMisfire) report("VS Green Missile misfire");
            report("VS Green Missile launched");
            launched[1] = true;
        }
    }
    if (vs_pair == &swords) {
        static bool before;
        if (!before && special_ticks[0] >= 20) {
            save_vs_frame("vs-before-charge", 0, base);
            before = true;
        }
        for (int i = 0; i < 2; ++i) {
            Fighter* fp = fighters[i];
            if (!attached[i] && fp->motion_id == ftMs_MS_SpecialNLoop && fp->mv.ms.specialn.cur_frame > 10) {
                save_vs_frame(i ? "vs-hold-right" : "vs-hold-left", 0, base);
                attached[i] = true;
            }
            if (attached[i] && !launched[i] &&
                (fp->motion_id == ftMs_MS_SpecialNEnd0 || fp->motion_id == ftMs_MS_SpecialNEnd1) &&
                fp->cur_anim_frame >= 8) {
                save_vs_frame(i ? "vs-shot-right" : "vs-shot-left", 0, base);
                report(i ? "VS Roy released" : "VS Marth released");
                launched[i] = true;
            }
        }
    }
    for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g; g = g->next) {
        Item* item = g->user_data;
        if (!item) continue;
        if (vs_pair == &ice || vs_pair == &cutter || vs_pair == &fire || vs_pair == &needles) {
            int slot = 0;
            const char* marker;
            if (vs_pair == &ice && item->kind == It_Kind_IceClimber_Ice) {
                slot = item->owner == live_fighters[2];
                if (!slot && item->owner != live_fighters[0]) fail("VS Ice Shot owner");
                active = true;
                if (!item->xDD4_itemVar.climbersice.x8_b0 || !item->x40_vel.x) continue;
                marker = slot ? "VS Nana owned ice" : "VS Popo owned ice";
            } else if (vs_pair == &cutter && item->kind == It_Kind_Kirby_CBeam) {
                marker = "VS Kirby owned beam";
            } else if (vs_pair == &fire && item->kind == It_Kind_Zelda_DinFire) {
                marker = "VS Zelda owned fire";
            } else if (vs_pair == &fire && (item->kind == It_Kind_Zelda_DinFire_Explode ||
                       item->kind == It_Kind_Peach_Explode)) {
                active = true;
                if (!attached[0] && item->kind == It_Kind_Zelda_DinFire_Explode &&
                    item->xDD4_itemVar.zeldadinfireexplode.xDDC == live_fighters[0]) {
                    save_vs_frame("vs-fire-explosion", 0, base);
                    report("VS Zelda owned explosion");
                    attached[0] = true;
                }
                continue;
            } else if (vs_pair == &needles && (item->kind == It_Kind_Seak_NeedleHeld ||
                       item->kind == It_Kind_Seak_NeedleThrow)) {
                slot = item->kind == It_Kind_Seak_NeedleThrow;
                marker = slot ? "VS Sheik threw needle" : "VS Sheik held needles";
            } else continue;
            active = true;
            if (launched[slot] || (vs_pair != &ice && item->owner != live_fighters[0])) continue;
            if (vs_pair != &fire && (!g->hsd_obj || !vita_rigid_article(item))) fail("VS missing move model");
            if (vs_pair == &fire && a->u.zd.x222C != g) continue;
            save_vs_frame(slot ? "vs-shot-right" : "vs-shot-left", 0, base);
            report(marker);
            launched[slot] = true;
            continue;
        }
        if (vs_pair == &thunder) {
            bool chef = item->kind == It_Kind_GameWatch_Chef;
            if (!chef && (item->kind < It_Kind_Ness_PKThunder || item->kind > It_Kind_Ness_PKThunder4)) continue;
            active = true;
            if (!g->hsd_obj || !vita_rigid_article(item)) fail("VS missing thunder or chef model");
            if (!launched[chef] && item->owner == live_fighters[chef] &&
                (chef ? item->x40_vel.x < 0 : item->kind == It_Kind_Ness_PKThunder &&
                 item->pos.y > a->cur_pos.y + 17)) {
                save_vs_frame(chef ? "vs-shot-right" : "vs-shot-left", 0, base);
                report(chef ? "VS owned Chef projectile" : "VS owned PK Thunder");
                launched[chef] = true;
            }
            continue;
        }
        if (vs_pair == &rush || vs_pair == &swords) continue;
        for (int slot = 0; slot < 2; ++slot) {
            int kind = item->kind;
            bool gun = vs_pair == &blasters && kind == It_Kind_Fox_Blaster + slot;
            bool bow = vs_pair == &bows && kind == It_Kind_Link_Bow + slot;
            bool air = vs_pair == &jolts && kind == It_Kind_Pikachu_TJolt_Air + 2 * slot;
            int shot = vs_pair == &blasters ? It_Kind_Fox_Laser + slot :
                       vs_pair == &bows ? It_Kind_Link_Arrow + slot : It_Kind_Pikachu_TJolt_Ground + 2 * slot;
            if (!gun && !bow && !air && kind != shot) continue;
            active = true;
            if ((vs_pair != &jolts || air) && (!g->hsd_obj || !vita_rigid_article(item)))
                fail("VS missing paired model");
            if (gun) {
                if (fighters[slot]->u.fx.x222C_blasterGObj == g) attached[slot] = true;
                continue;
            }
            if (bow) {
                if (!attached[slot] && fighters[slot]->u.lk.x14 == g && fighters[slot]->u.lk.arrow_gobj) {
                    save_vs_frame(slot ? "vs-hold-right" : "vs-hold-left", 0, base);
                    attached[slot] = true;
                }
                continue;
            }
            if (launched[slot] || item->owner != live_fighters[slot] ||
                (vs_pair != &jolts && !attached[slot]) ||
                (vs_pair == &bows && (fighters[slot]->u.lk.arrow_gobj || item->x40_vel.x == 0)) ||
                fabsf(item->pos.x - fighters[slot]->cur_pos.x) < 12) continue;
            char line[100];
            snprintf(line, sizeof(line), "VS shot owner=%d kind=%d tick=%u x=%.2f vx=%.2f",
                     slot, kind, tick, item->pos.x, item->x40_vel.x);
            report(line);
            save_vs_frame(slot ? "vs-shot-right" : "vs-shot-left", 0, base);
            launched[slot] = true;
        }
    }
    if (launched[0] && launched[1] && !active && a->motion_id == ftCo_MS_Wait && b->motion_id == ftCo_MS_Wait) {
        static unsigned recovered;
        if (!recovered) {
            save_vs_frame("vs-pair-end", 0, base);
            recovered = special_ticks[0];
        }
        if (vs_pair == &swords) {
            unsigned elapsed = special_ticks[0] - recovered;
            if (elapsed == 30) save_vs_frame("vs-wait-30", 0, base);
            if (elapsed < 60 && tick <= 650) return;
            if (elapsed < 60) fail("VS sword recovery timeout");
            save_vs_frame("vs-wait-60", 0, base);
        }
        report("NATIVE PASS VS paired recovery");
        sceKernelExitProcess(0);
    }
    // A misfire can knock Ganondorf down. Leave the stick neutral for auto-stand.
    if (tick > 650 + down_ticks) {
        char line[128];
        snprintf(line, sizeof(line), "VS timeout motion=%d,%d stocks=%d,%d active=%d launched=%d,%d",
                 a->motion_id, b->motion_id, Player_GetStocks(0), Player_GetStocks(1),
                 active, launched[0], launched[1]);
        report(line);
        fail("VS paired recovery timeout");
    }
}

#ifdef VITA_TRACE_MATCH
unsigned match_calls[24];

static unsigned trace_bits(float value)
{
    unsigned bits;
    memcpy(&bits, &value, sizeof(bits));
    return bits;
}

void trace_item_damage(Item* item, Fighter* fp, float damage, float slope, float bias,
                       float raw, float modified, float scaled)
{
    char line[384];
    snprintf(line, sizeof(line),
             "ITEM HIT sim=%u item=%d fighter=%d hit=%08x speed_flag=%u vel=%08x,%08x,%08x slope=%08x bias=%08x raw=%08x f3=%08x behavior=%08x scaled=%08x",
             gmVs_GetSceneController()->state.frame_count, item->kind, fp->kind,
             trace_bits(damage), (unsigned)item->xDC8_word.flags.x14,
             trace_bits(item->x40_vel.x), trace_bits(item->x40_vel.y), trace_bits(item->x40_vel.z),
             trace_bits(slope), trace_bits(bias), trace_bits(raw), trace_bits(modified),
             trace_bits(fp->dmg.x182c_behavior), trace_bits(scaled));
    report(line);
    for (int i = 0; i < demo_players; ++i) {
        Fighter* owner = live_owners[i];
        snprintf(line, sizeof(line), "ITEM OWNER slot=%d fighter=%d held=%d secondary=%d",
                 live_slots[i], owner->kind, trace_item_kind(owner->item_gobj), trace_item_kind(owner->x1978));
        report(line);
    }
}

static void trace_match(unsigned tick, unsigned frame)
{
    VsSceneController* vs = gmVs_GetSceneController();
    static unsigned last_tick;
    if (frame && vs->state.match_result == OUTCOME_NONE &&
        tick - last_tick < 60 && vs->state.timer_seconds > 1) return;
    last_tick = tick;
    char line[384];
    snprintf(line, sizeof(line),
             "PLAY sim=%u tick=%u present=%u outcome=%d us=%llu pause=%d timer_seconds=%u timer_frames=%u mask=%llx calls5,7,8,9,11,12,15,16,18=%u,%u,%u,%u,%u,%u,%u,%u,%u",
             vs->state.frame_count, tick, frame, vs->state.match_result,
             (unsigned long long)sceKernelGetProcessTimeWide(), gm_GetDbPauseFlag(1),
             vs->state.timer_seconds, (unsigned)vs->state.unk_2C,
             (unsigned long long)*HSD_GObjLibInitData.unk_2,
             match_calls[5], match_calls[7], match_calls[8], match_calls[9],
             match_calls[11], match_calls[12], match_calls[15], match_calls[16], match_calls[18]);
    report(line);
    if (stage_info.grkind == Gr_Kind_PStadium) {
        extern unsigned trace_zoom_count, trace_zoom_us, trace_world_us;
        extern unsigned trace_camera_bytes, trace_world_bytes, trace_display_bytes;
        Ground* display = Ground_GetMapGObj(1)->user_data;
        Ground* stage = Ground_GetMapGObj(2)->user_data;
        Ground* active = stage->u.stadium.xE4 ? stage->u.stadium.xE4->user_data : NULL;
        snprintf(line, sizeof(line),
                 "STADIUM mode=%d active=%d next=%d phase=%d zoom_count=%u zoom_us=%u world_us=%u camera_bytes=%u world_bytes=%u display_bytes=%u",
                 display->u.display.xE4, active ? active->map_id : -1,
                 stage->u.stadium.xDE, stage->u.stadium.xDC,
                 trace_zoom_count, trace_zoom_us, trace_world_us,
                 trace_camera_bytes, trace_world_bytes, trace_display_bytes);
        report(line);
    }
    for (int i = 0; i < demo_players; ++i) {
        Fighter* fp = live_owners[i];
        int slot = live_slots[i];
        snprintf(line, sizeof(line), "COMBAT slot=%d dmg=%d stocks=%d motion=%d anim=0x%08x x=0x%08x y=0x%08x held=%d secondary=%d",
                 slot, Player_GetDamage(slot), Player_GetStocks(slot), fp->motion_id,
                 trace_bits(fp->cur_anim_frame), trace_bits(fp->cur_pos.x), trace_bits(fp->cur_pos.y),
                 trace_item_kind(fp->item_gobj), trace_item_kind(fp->x1978));
        report(line);
    }
}

void trace_results(void* data)
{
    ResultsMatchInfo* results = data;
    MatchEnd* end = &results->match_end;
    char line[128];
    snprintf(line, sizeof(line), "RESULTS enter outcome=%d frames=%u winners=%d winner_slot=%d",
             end->outcome, end->frame_count, end->n_winners, end->n_winners ? end->winners[0] : -1);
    report(line);
}
#endif

#ifdef VITA_STADIUM_BURST
#include <psp2/io/fcntl.h>
#include <psp2/kernel/sysmem.h>
#include <stdatomic.h>

enum { BurstLength = 6, BurstFrames = 3 * BurstLength, BurstSlots = 3, ImageBytes = 960 * 544 * 4 };
static struct {
    SceUID thread, block;
    unsigned char* pixels;
    atomic_uint head, tail, stop, error;
    unsigned attempts, slots[BurstSlots];
    struct {
        unsigned frame, sim, tick, acquire_us, copy_us;
        bool dropped;
    } ids[BurstFrames];
} burst;

static int write_burst(SceSize argc, void* argv)
{
    report("BURST armed Ready, GO, opening panel; six attempts each, three slots");
    unsigned tail = 0;
    for (;;) {
        unsigned stop = atomic_load(&burst.stop);
        if (tail == atomic_load(&burst.head)) {
            if (stop) return 0;
            sceKernelDelayThread(1000);
            continue;
        }
        unsigned slot = tail % BurstSlots, id = burst.slots[slot];
        char path[96];
        snprintf(path, sizeof(path), "ux0:data/p%05u-s%05u.rgba", burst.ids[id].frame, burst.ids[id].sim);
        int fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        int bytes = 0;
        while (fd >= 0 && bytes < ImageBytes * 2) {
            int n = sceIoWrite(fd, burst.pixels + slot * ImageBytes * 2 + bytes, ImageBytes * 2 - bytes);
            if (n <= 0) break;
            bytes += n;
        }
        if (fd < 0 || sceIoClose(fd) < 0 || bytes != ImageBytes * 2) {
            atomic_store(&burst.error, id + 1);
            return -1;
        }
        atomic_store(&burst.tail, ++tail);
        char line[144];
        snprintf(line, sizeof(line), "BURST present=%u sim=%u tick=%u acquire_us=%u copy_us=%u saved",
                 burst.ids[id].frame, burst.ids[id].sim, burst.ids[id].tick,
                 burst.ids[id].acquire_us, burst.ids[id].copy_us);
        report(line);
    }
}

void finish_stadium_burst(void)
{
    if (!burst.pixels) return;
    atomic_store(&burst.stop, 1);
    int status;
    if (sceKernelWaitThreadEnd(burst.thread, &status, NULL) < 0 ||
        sceKernelDeleteThread(burst.thread) < 0 || sceKernelFreeMemBlock(burst.block) < 0)
        fail("burst teardown");
    unsigned error = atomic_load(&burst.error);
    for (unsigned i = 0; i < burst.attempts; ++i) {
        if (!burst.ids[i].dropped && (!error || i+1 < error)) continue;
        char line[144];
        snprintf(line, sizeof(line), "BURST present=%u sim=%u acquire_us=%u copy_us=%u %s",
                 burst.ids[i].frame, burst.ids[i].sim, burst.ids[i].acquire_us, burst.ids[i].copy_us,
                 burst.ids[i].dropped ? "dropped" : error == i+1 ? "write failed" :
                 "unwritten");
        report(line);
    }
    if (status || error || atomic_load(&burst.tail) != atomic_load(&burst.head)) fail("burst write");
    memset(&burst, 0, sizeof(burst));
}

static void capture_stadium(unsigned tick, unsigned frame)
{
    if (stage_info.grkind != Gr_Kind_PStadium) return;
    if (atomic_load(&burst.error)) finish_stadium_burst();
    unsigned sim = gmVs_GetSceneController()->state.frame_count;
    if (!burst.pixels) {
        burst.block = sceKernelAllocMemBlock("Stadium burst", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                                              BurstSlots * ImageBytes * 2, NULL);
        if (burst.block < 0 || sceKernelGetMemBlockBase(burst.block, (void**)&burst.pixels) < 0)
            fail("burst allocation");
        burst.thread = sceKernelCreateThread("Stadium writer", write_burst, 0x10000101, 0x10000, 0, 0, NULL);
        if (burst.thread < 0) fail("burst thread creation");
        if (sceKernelStartThread(burst.thread, 0, NULL) < 0) fail("burst thread start");
    }
    if (burst.attempts == BurstFrames ||
        (burst.attempts >= BurstLength && !sim) ||
        (burst.attempts >= 2 * BurstLength && sim < 240)) return;
    unsigned id = burst.attempts++, head = atomic_load(&burst.head);
    burst.ids[id].frame = frame;
    burst.ids[id].sim = sim;
    burst.ids[id].tick = tick;
    if (head - atomic_load(&burst.tail) == BurstSlots) {
        burst.ids[id].dropped = true;
        if (burst.attempts == BurstFrames) atomic_store(&burst.stop, 1);
        return;
    }
    unsigned slot = head % BurstSlots;
    unsigned char* dst = burst.pixels + slot * ImageBytes * 2;
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    uint64_t start = sceKernelGetProcessTimeWide();
    if (sceGxmDisplayQueueFinish() || sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        fb.width != 960 || fb.height != 544 || fb.pitch != 960 || !fb.base)
        fail("burst scanout");
    uint64_t acquired = sceKernelGetProcessTimeWide();
    extern void* stadium_world_pixels(void);
    memcpy(dst, fb.base, ImageBytes);
    memcpy(dst + ImageBytes, stadium_world_pixels(), ImageBytes);
    burst.ids[id].acquire_us = acquired - start;
    burst.ids[id].copy_us = sceKernelGetProcessTimeWide() - acquired;
    burst.slots[slot] = id;
    atomic_store(&burst.head, head + 1);
    if (burst.attempts == BurstFrames) atomic_store(&burst.stop, 1);
}
#endif

#ifdef VITA_STADIUM_480_CHECK
#ifdef VITA_STADIUM_FAST
unsigned fixed_camera_tick(void)
{
    if (!(tune.aux & 262144)) return 0;
    return (tune.aux & 524288) ? 2070 : 1500;
}

static unsigned capture_tick(unsigned sample)
{
    if (!tune.stage) return sample ? 720 : 180;
    if (tune.stage == St_Kind_GreatBay && (tune.aux & 8388608)) {
        HSD_GObj* turtle = Ground_GetMapGObj(1);
        Ground* gp = turtle ? turtle->user_data : NULL;
        int phase = (tune.aux & 16777216) ? 2 : 1;
        if (!gp || gp->u.greatbay.xC4 != phase ||
            gp->u.greatbay.xC6 < (sample ? 180 : 150))
            return ~0u;
        return gmVs_GetSceneController()->state.frame_count;
    }
    if (tune.stage == St_Kind_PStadium && (tune.aux & 2097152))
        return sample ? 4500 : (tune.aux & 4194304) ? 4499 : 3900;
    unsigned fixed = fixed_camera_tick();
    if (fixed) return fixed + ((tune.aux & 4194304) ? 6 : 30) * sample;
    return sample ? 2100 : 1500;
}

bool capture_tick_ready(void)
{
    if (!(tune.aux & 256) || !tune.stage || !manual_vs) return false;
    // Match the number of camera updates as well as the simulation tick.
    // This single-step mode is only for capture builds, never FPS measurements.
    if (tune.aux & 16384) return true;
    unsigned sim = gmVs_GetSceneController()->state.frame_count;
    return sim == capture_tick(0) || sim == capture_tick(1);
}
#endif
static void capture_world_display(unsigned sim)
{
    static unsigned sample;
#ifdef VITA_STADIUM_FAST
    // Other stages are captured later, once the opening camera and lights have settled.
    if (sim < capture_tick(sample)) return;
    if (stage_info.grkind == Gr_Kind_GreatBay) {
        HSD_GObj* obj = Ground_GetMapGObj(1);
        if (!obj || !obj->user_data) fail("missing Great Bay turtle");
        Ground* turtle = obj->user_data;
        char state[96];
        snprintf(state, sizeof(state), "TURTLE sim=%u phase=%d timer=%d", sim,
                 turtle->u.greatbay.xC4, turtle->u.greatbay.xC6);
        report(state);
    }
    if (stage_info.grkind == Gr_Kind_PStadium) {
        Ground* display = Ground_GetMapGObj(1)->user_data;
        Ground* stage = Ground_GetMapGObj(2)->user_data;
        Ground* active = stage->u.stadium.xE4 ? stage->u.stadium.xE4->user_data : NULL;
        char state[128];
        snprintf(state, sizeof(state), "SCREEN sim=%u mode=%d active=%d next=%d phase=%d",
                 sim, display->u.display.xE4, active ? active->map_id : -1,
                 stage->u.stadium.xDE, stage->u.stadium.xDC);
        report(state);
    }
#else
    if (sim < (sample ? 720 : 180)) return;
#endif
    BENCH_PHASE("pixels");
#ifdef MATCH_PROFILE
    match_metric(ProfilePixels, sim);
    uint64_t stamp = sceKernelGetProcessTimeWide();
#endif
    retire_stadium_frame();
    extern void vita2d_wait_rendering_done(void);
    vita2d_wait_rendering_done();
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceGxmDisplayQueueFinish() || sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        fb.width != 960 || fb.height != 544 || fb.pitch != 960 || !fb.base ||
        fb.pixelformat != SCE_DISPLAY_PIXELFORMAT_A8B8G8R8)
        fail("pixels scanout");
#ifdef MATCH_PROFILE
    match_metric(ProfileScanout, sceKernelGetProcessTimeWide() - stamp);
#endif
    extern void* stadium_world_pixels(void);
    const u32* buffers[] = {stadium_world_pixels(), fb.base};
    // Stages without a world target: record the display twice (run at 960x544).
    if (!buffers[0]) buffers[0] = fb.base;
#ifdef VITA_WORLD_W
    const unsigned counts[] = {tune.w * tune.h, 960 * 544};
#else
    const unsigned counts[] = {848 * 480, 960 * 544};
#endif
    unsigned visible[2] = {0};
    char line[160];
    snprintf(line, sizeof(line), "ux0:data/MLNAT0001-pixels-%u.bin", sample);
#ifdef MATCH_PROFILE
    stamp = sceKernelGetProcessTimeWide();
#endif
    FILE* file = fopen(line, "wb");
    if (!file) fail("pixels open");
#ifdef MATCH_PROFILE
    match_metric(ProfileOpen, sceKernelGetProcessTimeWide() - stamp);
#endif
    for (unsigned i = 0; i < 2; ++i) {
#ifdef MATCH_PROFILE
        stamp = sceKernelGetProcessTimeWide();
#endif
        for (unsigned j = 0; j < counts[i]; ++j)
            visible[i] += (buffers[i][j] & 0xf0f0f0) != 0;
#ifdef MATCH_PROFILE
        match_metric(ProfileScan, sceKernelGetProcessTimeWide() - stamp);
        stamp = sceKernelGetProcessTimeWide();
#endif
        if (fwrite(buffers[i], sizeof(u32), counts[i], file) != counts[i]) fail("pixels write");
#ifdef MATCH_PROFILE
        match_metric(ProfileWrite, sceKernelGetProcessTimeWide() - stamp);
#endif
    }
#ifdef MATCH_PROFILE
    stamp = sceKernelGetProcessTimeWide();
#endif
    if (fclose(file)) fail("pixels close");
#ifdef MATCH_PROFILE
    match_metric(ProfileClose, sceKernelGetProcessTimeWide() - stamp);
#endif
    snprintf(line, sizeof(line), "PIXELS sample=%u sim=%u present=%u world_lit=%u display_lit=%u",
             sample, sim, benchmark_frames + 1, visible[0], visible[1]);
    report(line);
    if (++sample == 2) benchmark_complete("PIXELS DONE samples=2");
}
#endif

#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_BENCHMARK)
// Measuring only (tune aux bit 128): follow every fighter each present. Report
// when one turns metal, and report his last four seconds when he hangs in the air.
static void float_watch(unsigned tick)
{
    if (!(tune.aux & 128)) return;
    enum { History = 256 };
    static struct FloatSample {
        unsigned tick, flags;
        int action, air, item;
        float y, vy, kb, gravity, fall;
    } ring[4][History];
    static unsigned at[4], still[4], reports;
    static float last_y[4];
    static int last_metal[4] = {-1, -1, -1, -1};
    char line[224];
    for (int slot = 0; slot < 4; ++slot) {
        HSD_GObj* player = Player_GetEntity(slot);
        Fighter* fp = player ? player->user_data : NULL;
        if (!fp) continue;
        struct FloatSample now = {
            tick, (!!fp->is_sleeping) | (!!fp->invisible << 1) | (!!fp->is_metal << 3) | (!!fp->x197C << 4) |
                  (!!fp->x1984_heldItemSpec << 5),
            fp->motion_id, fp->ground_or_air, fp->item_gobj != NULL,
            fp->cur_pos.y, fp->self_vel.y, fp->x8c_kb_vel.y, fp->co_attrs.gravity, fp->co_attrs.terminal_velocity
        };
        ring[slot][at[slot]++ % History] = now;
        if (last_metal[slot] != -1 && last_metal[slot] != fp->is_metal) {
            snprintf(line, sizeof(line), "FLOAT metal slot=%d tick=%u now=%d action=%d air=%d y=%.2f vy=%.3f"
                     " gravity=%.4f fall=%.3f timer=%d health=%d scale=%.3f",
                     slot, tick, fp->is_metal, now.action, now.air, now.y, now.vy, now.gravity, now.fall,
                     (int)fp->metal_timer, (int)fp->metal_health, fp->x34_scale.y);
            report(line);
        }
        last_metal[slot] = fp->is_metal;
        bool hanging = now.air == GA_Air && !fp->is_sleeping && fabsf(now.y - last_y[slot]) < 0.01f;
        still[slot] = hanging ? still[slot] + 1 : 0;
        last_y[slot] = now.y;
        if (still[slot] != 90 || reports >= 4) continue;
        ++reports;
        snprintf(line, sizeof(line), "FLOAT hang slot=%d tick=%u action=%d y=%.2f gravity=%.4f fall=%.3f metal=%d",
                 slot, tick, now.action, now.y, now.gravity, now.fall, fp->is_metal);
        report(line);
        for (unsigned back = History; back; back -= 4) {
            if (back > at[slot]) continue;
            const struct FloatSample* s = &ring[slot][(at[slot] - back) % History];
            snprintf(line, sizeof(line), "FLOAT h slot=%d tick=%u action=%d air=%d item=%d flags=%x y=%.2f vy=%.3f"
                     " kb=%.3f gravity=%.4f fall=%.3f",
                     slot, s->tick, s->action, s->air, s->item, s->flags, s->y, s->vy, s->kb, s->gravity, s->fall);
            report(line);
        }
    }
}
#endif

void test_vs_present(unsigned tick, unsigned frame)
{
    if (manual_vs) {
#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_BENCHMARK)
        float_watch(tick);
#endif
#ifdef VITA_STADIUM_BENCHMARK
        __atomic_store_n(&benchmark_tick, tick, __ATOMIC_RELAXED);
        __atomic_store_n(&benchmark_sim, gmVs_GetSceneController()->state.frame_count, __ATOMIC_RELAXED);
        static unsigned next_tick = 540;
        if (tick >= next_tick && next_tick <= 900) {
            char checkpoint[96];
            snprintf(checkpoint, sizeof(checkpoint), "BENCH DRAW tick=%u present=%u rng=%08x",
                     tick, benchmark_frames, *HSD_RandSeedPtr);
            report(checkpoint);
            next_tick += 60;
        }
#endif
#ifdef VITA_TRACE_MATCH
        trace_match(tick, frame);
#endif
        extern void stock_vs_present(HSD_GObj**, uint64_t, unsigned*, unsigned*);
        unsigned accessories, effects;
        if (rotating_team || (gm_GetCurrentGameMode() == GM_CLASSIC && gm_GetCurrentSceneIndex() == 81)) {
            extern void stock_team_roster(HSD_GObj**, unsigned);
            live_count = 0;
            for (int slot = 0; slot < 4; ++slot) {
                HSD_GObj* obj = Player_GetEntity(slot);
                if (!obj) continue;
                live_fighters[live_count++] = obj;
                HSD_GObj* partner = Player_GetEntityAtIndex(slot, 1);
                if (partner && partner != obj) live_fighters[live_count++] = partner;
            }
            stock_team_roster(live_fighters, live_count);
        }
        stock_vs_present(live_fighters, sceKernelGetProcessTimeWide(), &accessories, &effects);
#ifdef VITA_STADIUM_480_CHECK
        capture_world_display(__atomic_load_n(&benchmark_sim, __ATOMIC_RELAXED));
#endif
#ifdef VITA_STADIUM_BURST
        capture_stadium(tick, frame);
#endif
        if (!rendered_frames++) {
            char line[96];
            snprintf(line, sizeof(line), "MANUAL VS displayed stage=%d ground=%d players=%d",
                     vs_stage, stage_info.grkind, demo_players);
            report(line);
        }
        return;
    }
    static bool entry, ready, go, hit, rebirth;
    static float last_x[2];
    static int captures;
    Fighter* a = live_owners[0];
    Fighter* b = live_owners[1];
    unsigned accessories, effects;
    extern void stock_vs_present(HSD_GObj**, uint64_t, unsigned*, unsigned*);
    stock_vs_present(live_fighters, sceKernelGetProcessTimeWide(), &accessories, &effects);
#ifdef VITA_DEBUG_FRAME_DUMP
    void* base = vs_scanout();
#else
    void* base = NULL;
#endif
    if (vs_pair) {
        paired_shots(tick, base, a, b);
        return;
    }
    if (vs_projectiles) {
        projectile_test(tick, base, a, b);
        return;
    }
    if (vs_falcon) {
        falcon_test(tick, base, b);
        return;
    }
    if (vs_charges) {
        charge_test(tick, base, a, b);
        return;
    }
    if (vs_specials) {
        static bool flames, charging, full, launched;
        bool flame = false, shadow = false;
        Item* ball = NULL;
        for (HSD_GObj* g = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_ITEM]; g; g = g->next) {
            Item* item = g->user_data;
            flame |= item && item->kind == It_Kind_Koopa_Flame;
            if (item && item->kind == It_Kind_Mewtwo_ShadowBall) {
                ball = item;
                shadow = g == b->u.mt.x2230_shadowHeldGObj;
            }
        }
        bool fire = flame && a->motion_id == ftKp_MS_SpecialN;
        bool charge = shadow && b->motion_id == ftMt_MS_SpecialNLoop && b->u.mt.x2234_shadowBallCharge > 0;
        bool charged = shadow && b->motion_id == ftMt_MS_SpecialNLoopFull;
        if (!(frame % 5) || (fire && !flames) || (charge && !charging) || charged) {
            char line[128];
            snprintf(line, sizeof(line), "VS specials tick=%u motion=%d,%d flame=%d shadow=%d charge=%d",
                     tick, a->motion_id, b->motion_id, flame, shadow, b->u.mt.x2234_shadowBallCharge);
            report(line);
        }
        if (fire && !flames) {
            save_vs_frame("vs-flame", 0, base);
            flames = true;
        } else if (charge && flames && !charging) {
            save_vs_frame("vs-charge", 0, base);
            charging = true;
        } else if (charged && charging && !full) {
            save_vs_frame("vs-full", 0, base);
            full = true;
        } else if (charged && full && !release_shadow) {
            save_vs_frame("vs-full-next", 0, base);
            release_shadow = true;
        } else if (release_shadow && !launched && ball && !b->u.mt.x2230_shadowHeldGObj &&
                   !b->u.mt.x2234_shadowBallCharge && ball->msid > 0 && ball->x40_vel.x < 0 &&
                   ball->pos.x < b->cur_pos.x - 12) {
            save_vs_frame("vs-release", 0, base);
            char line[96];
            snprintf(line, sizeof(line), "VS release tick=%u state=%d x=%.2f vx=%.2f",
                     tick, ball->msid, ball->pos.x, ball->x40_vel.x);
            report(line);
            launched = true;
        } else if (launched && !ball && !flame && !b->u.mt.x2230_shadowHeldGObj &&
                   !b->u.mt.x2234_shadowBallCharge) {
            save_vs_frame("vs-cleanup", 0, base);
            report("VS special articles removed");
            report("NATIVE PASS VS special articles");
            sceKernelExitProcess(0);
        }
        if (tick > 550) fail("VS special articles timeout");
        return;
    }
    const char* phase = NULL;
    if (!entry && tick >= 25 && accessories >= 2 && effects) {
        phase = "vs-entry";
        entry = true;
    } else if (!ready && tick >= 45 && ifStatus_803F9628[3].x0) {
        phase = "vs-ready";
        ready = true;
    } else if (!go && ifStatus_803F9628[4].x0) {
        phase = "vs-go";
        go = true;
    } else if (!hit && (Player_GetDamage(0) > 0 || Player_GetDamage(1) > 0)) {
        phase = "vs-hit";
        hit = true;
    } else if (!rebirth && accessories) {
        // A CPU can leave RebirthWait between presentations. Capture the
        // platform during the last quarter of its descent as well.
        for (int slot = 0; slot < 2; ++slot) {
            Fighter* fp = live_owners[slot];
            if (!fp->x20A0_accessory || Player_GetStocks(slot) >= 4) continue;
            if (fp->motion_id == ftCo_MS_RebirthWait ||
                (fp->motion_id == ftCo_MS_Rebirth && fp->mv.co.common.x0 <= 15)) {
                phase = "vs-rebirth";
                rebirth = true;
                break;
            }
        }
    }
    if (phase) {
        save_vs_frame(phase, 0, base);
#ifdef VITA_DEBUG_FRAME_DUMP
        if (vs_exchange && !strcmp(phase, "vs-entry")) {
            extern void stock_entry_detail(uint64_t);
            stock_entry_detail(sceKernelGetProcessTimeWide());
            save_vs_frame("vs-entry-detail", 0, vs_scanout());
        }
#endif
        char line[160];
        snprintf(line, sizeof(line), "%s tick=%u accessories=%u effects=%u damage=%d,%d stocks=%d,%d",
                 phase, tick, accessories, effects, (int)Player_GetDamage(0), (int)Player_GetDamage(1),
                 Player_GetStocks(0), Player_GetStocks(1));
        report(line);
    }
    if (captures < 3 && go && !ifStatus_803F9628[4].x0 &&
        !a->input_disabled && !b->input_disabled && demo_script_ticks[0] && demo_script_ticks[1]) {
        static char samples[3][144];
        static float first_x[2];
        static unsigned previous_frame;
        extern void stock_screen_position(Vec3, int*, int*);
        int ax, ay, bx, by;
        stock_screen_position(a->cur_pos, &ax, &ay);
        stock_screen_position(b->cur_pos, &bx, &by);
        if (frame != previous_frame + 1)
            captures = 0;
        if (!vs_shield && captures) {
            bool stalled = fabsf(a->cur_pos.x - last_x[0]) < .1f ||
                           fabsf(b->cur_pos.x - last_x[1]) < .1f;
            bool returned = captures == 2 && (fabsf(a->cur_pos.x - first_x[0]) < .5f ||
                                              fabsf(b->cur_pos.x - first_x[1]) < .5f);
            if (stalled || returned) captures = 0;
        }
        previous_frame = frame;
        if (!captures) {
            first_x[0] = a->cur_pos.x;
            first_x[1] = b->cur_pos.x;
        }
        save_vs_frame("vs-live", captures, base);
        snprintf(samples[captures], sizeof(samples[0]), "VS present=%u tick=%u x=%.2f,%.2f motion=%d,%d screen=%d,%d,%d,%d",
                 frame, tick, a->cur_pos.x, b->cur_pos.x, a->motion_id, b->motion_id, ax, ay, bx, by);
        if (++captures == 3) {
            report(vs_shield ? "SHIELD setup ready" : "STOCK both CPUs moved");
            for (int i = 0; i < 3; ++i) report(samples[i]);
        }
    }
    if (captures == 3 && (vs_shield ? shield_test(tick) : (!vs_exchange || (hit && rebirth)))) {
        report(vs_shield ? "NATIVE PASS VS shield recovery" : "NATIVE PASS VS movement");
        sceKernelExitProcess(0);
        __builtin_unreachable();
    }
    last_x[0] = a->cur_pos.x;
    last_x[1] = b->cur_pos.x;
    if (frame % 100 == 0) {
        char line[128];
        snprintf(line, sizeof(line), "VS frame=%u tick=%u motion=%d,%d damage=%d,%d stocks=%d,%d",
                 frame, tick, a->motion_id, b->motion_id, (int)Player_GetDamage(0),
                 (int)Player_GetDamage(1), Player_GetStocks(0), Player_GetStocks(1));
        report(line);
    }
    if (tick >= 500 && captures < 3) fail("VS scene movement timeout");
    if (tick >= 18000) fail("VS scene rebirth timeout");
}

static void check_stock_movement(void (*on_frame)(void))
{
    HSD_GObj* fighters[2];
    Fighter* owners[2];
    bool idle[2] = {false}, moved[2] = {false};
    stock_players(fighters, owners);
    u64* saved = HSD_GObjLibInitData.unk_2;
    HSD_GObjLibInitData.unk_2 = &stock_mask;
    bool enabled = false, movement = false, damage = false;
    int previous[2] = { -1, -1 };
    int stocks[2] = { 4, 4 };
    int motion_start[2] = { 0 };
    bool awaiting_rebirth[2] = { false };
    bool eliminated = false;
    for (int tick = 0; tick < (vs_stock ? 18000 : 210); ++tick) {
        Vec3 before[2];
        float percent[2];
        for (int i = 0; i < 2; ++i) {
            before[i] = owners[i]->cur_pos;
            percent[i] = owners[i]->dmg.x1830_percent;
        }
        if (on_frame) on_frame();
        HSD_GObj_RunProcs();
        for (int i = 0; i < 2; ++i) {
            if (Player_GetEntity(i) != fighters[i] || fighters[i]->user_data != owners[i] ||
                owners[i]->gobj != fighters[i] || !fighters[i]->hsd_obj)
                fail("stock fighter detached");
            Fighter* fp = fighters[i]->user_data;
            if (vs_stock && Player_GetStocks(i) != stocks[i]) {
                if (Player_GetStocks(i) != stocks[i] - 1 || awaiting_rebirth[i])
                    fail("VS unexpected stock transition");
                char line[96];
                snprintf(line, sizeof(line), "VS tick=%d slot=%d stocks=%d->%d motion=%d",
                         tick, i, stocks[i], Player_GetStocks(i), fp->motion_id);
                report(line);
                stocks[i] = Player_GetStocks(i);
                awaiting_rebirth[i] = stocks[i] > 0;
            }
            if (awaiting_rebirth[i] && fp->motion_id == ftCo_MS_Rebirth)
                awaiting_rebirth[i] = false;
            if (previous[i] != fp->motion_id) {
                motion_start[i] = tick;
                char line[112];
                snprintf(line, sizeof(line), "STOCK tick=%d slot=%d motion=%d frame=%.1f pos=%.1f,%.1f",
                         tick, i, fp->motion_id, fp->cur_anim_frame, fp->cur_pos.x, fp->cur_pos.y);
                report(line);
                previous[i] = fp->motion_id;
            }
            if (vs_stock && fp->motion_id == ftCo_MS_LandingAirN &&
                tick - motion_start[i] >= 120) {
                char line[144];
                snprintf(line, sizeof(line), "VS stalled landing slot=%d frame=%.3f rate=%g lag=%.1f remaining=%d",
                         i, fp->cur_anim_frame, fp->frame_speed_mul, fp->co_attrs.landingairn_lag,
                         ftAnim_IsFramesRemaining(fighters[i]));
                report(line);
                fail("VS neutral-air landing did not finish");
            }
            if (!isfinite(fp->cur_pos.x) || !isfinite(fp->cur_pos.y) ||
                !isfinite(fp->cur_anim_frame) || !isfinite(fp->dmg.x1830_percent))
                fail("stock motion values");
            if (vs_stock && enabled && fp->dmg.x1830_percent > percent[i]) {
                char line[128];
                snprintf(line, sizeof(line), "VS tick=%d slot=%d damage=%.1f->%.1f source=%d stocks=%d",
                         tick, i, percent[i], fp->dmg.x1830_percent, fp->dmg.x18c4_source_ply,
                         Player_GetStocks(i));
                report(line);
                if (fp->dmg.x18c4_source_ply == 1 - i &&
                    fp->dmg.x18C0 == owners[1 - i]->x8_spawnNum)
                    damage = true;
            }
            bool walking = fp->motion_id >= ftCo_MS_WalkSlow && fp->motion_id <= ftCo_MS_WalkFast;
            if (!enabled && fp->motion_id == ftCo_MS_Wait && fp->cur_anim_frame > 0)
                idle[i] = true;
            if (enabled && fp->cur_pos.x != before[i].x &&
                (walking || fp->motion_id == ftCo_MS_Dash || fp->motion_id == ftCo_MS_Run))
                moved[i] = true;
        }
        if (!enabled && idle[0] && idle[1]) {
            report("STOCK both Wait animations advanced");
            ftLib_EnableAllInput();
            if (on_frame) fn_8016B784(0);
            enabled = true;
        }
        if (!movement && moved[0] && moved[1] && demo_script_ticks[0] && demo_script_ticks[1]) {
            movement = true;
            report("STOCK both CPUs moved");
        }
        if (movement && !vs_stock) break;
        if (vs_stock && gm_GetFFAOutcome() == OUTCOME_ELIMINATION) {
            if ((stocks[0] == 0) == (stocks[1] == 0)) fail("VS no sole survivor");
            char line[96];
            snprintf(line, sizeof(line), "VS elimination tick=%d winner=%d stocks=%d,%d",
                     tick, stocks[0] ? 0 : 1, stocks[0], stocks[1]);
            report(line);
            memcpy(final_stocks, stocks, sizeof(stocks));
            eliminated = true;
            break;
        }
        if (vs_stock && !damage && tick == 899) break;
        if (!movement && tick == 209) break;
    }
    HSD_GObjLibInitData.unk_2 = saved;
    for (int i = 0; i < 2; ++i) {
        char line[128];
        snprintf(line, sizeof(line), "STOCK slot=%d idle=%d moved=%d script_ticks=%u stocks=%d",
                 i, idle[i], moved[i], demo_script_ticks[i], Player_GetStocks(i));
        report(line);
        if (!idle[i] || !moved[i] || !demo_script_ticks[i]) fail("stock CPU movement incomplete");
    }
    if (vs_stock && !damage) fail("VS no opponent damage within 900 ticks");
    if (vs_stock && !eliminated) fail("VS no elimination within 18000 ticks");
}

static bool interface_preloaded;

void native_match_interface(void)
{
    interface_preloaded = lbArchive_80016F80(ifAll_GetArchive(), "IfAll");
    if (!*ifAll_GetArchive()) fail("VS interface archive");
    ifAll_802F390C();
}

bool test_vs_controller(void (*on_frame)(void))
{
    if (!vs_results || (on_frame != gm_Scene_Vs_OnFrame && on_frame != gm_Scene_Training_OnFrame) ||
        (!manual_vs && placed_slots != 3u) ||
        stage_info.grkind != (manual_vs ? Stage_8022519C(vs_stage) : Gr_Kind_PStadium))
        fail("VS controller route");
    report("VS controller start");
    if (vs_live) {
        if (manual_vs) manual_players();
        else stock_players(live_fighters, live_owners);
        if (vs_pair == &ice) {
            HSD_GObj* partner = live_fighters[2] = Player_GetEntityAtIndex(0, 1);
            Fighter* nana = partner ? partner->user_data : NULL;
            if (!nana || !nana->is_sub_fighter || nana->player_idx || nana->kind != Ft_Kind_Nana ||
                nana->gobj != partner || live_owners[0]->kind != Ft_Kind_Popo)
                fail("VS Climbers partner");
            report("VS separate Popo and Nana");
        }
        if (!manual_vs) {
            HSD_GObj* wind = GObj_Create(HSD_GOBJ_CLASS_STAGE, 0xE, 0);
            if (!wind || !HSD_GObj_SetupProc(wind, stock_wind_tick, 4))
                fail("stock wind process");
        }
        extern void stock_vs_hud(HSD_Archive*, const int*, int, int, bool, bool);
        stock_vs_hud(*ifAll_GetArchive(), manual_vs ? live_slots : NULL, demo_players,
                     manual_vs ? (rotating_team ? demo_players : live_count) : (live_fighters[2] ? 3 : 2),
                     gmVs_GetSceneController()->start.is_stock, interface_preloaded);
        report("VS countdown started");
        manual_match = manual_vs;
        if (manual_match) {
#ifdef VITA_TRACE_MATCH
            memset(match_calls, 0, sizeof(match_calls));
#endif
            manual_pad_queue(true);
        } else {
            // Only the bounded fighter probe lacks a complete scene scheduler.
            stock_mask &= ~((1ULL << 15) | (1ULL << 16));
            HSD_GObjLibInitData.unk_2 = &stock_mask;
        }
        return true;
    }
    check_stock_movement(on_frame);
    VsSceneController* vs = gmVs_GetSceneController();
    on_frame();
    if (vs->state.match_result != OUTCOME_ELIMINATION || vs->state.unk_0 != 1)
        fail("VS controller elimination");
    report("VS controller elimination");
    for (int i = 0; i < 300 && vs->state.unk_0 == 1; ++i)
        on_frame();
    if (vs->state.unk_0 != 3) fail("VS controller exit delay");
    on_frame();
    report("VS controller exit requested");
    return false;
}

__attribute__((noreturn)) void test_vs_results(void* data)
{
    ResultsMatchInfo* results = data;
    if (!vs_results || results != &gmVsMelee_ResultsEnterData ||
        gm_GetCurrentGameMode() != GM_VS)
        fail("VS results scene");
    MatchEnd* end = &results->match_end;
    if (memcmp(end, &gmVsMelee_VsExitInfo.match_end, sizeof(*end)) ||
        end->outcome != OUTCOME_ELIMINATION || end->match_kind != 1 || end->is_teams ||
        end->n_winners != 1 || end->winners[0] != (final_stocks[0] ? 0 : 1) || !end->frame_count)
        fail("VS results outcome");
    for (int i = 0; i < 2; ++i)
        if (end->player_standings[i].stocks != final_stocks[i] ||
            end->player_standings[i].pkind != Gm_PKind_Cpu ||
            end->player_standings[i].ckind != (i ? CKind_Captain : CKind_Mario))
            fail("VS results standings");
    char line[128];
    snprintf(line, sizeof(line), "VS GS_RESULTS outcome=%d winner=%d stocks=%d,%d frames=%u",
             end->outcome, end->winners[0], end->player_standings[0].stocks,
             end->player_standings[1].stocks, end->frame_count);
    report(line);
    report("NATIVE PASS VS results handoff");
    sceKernelExitProcess(0);
    __builtin_unreachable();
}
#else
static bool demo_walking(FtMotionId motion)
{
    return motion >= ftCo_MS_WalkSlow && motion <= ftCo_MS_WalkFast;
}

void bind_demo_pose(Fighter* fp, FtMotionId motion)
{
    MotionState* state = &fp->x1C_actionStateList[motion];
    if ((unsigned) state->anim_id >= fp->x58C || !fp->x24[state->anim_id].x14)
        fail("demo motion index");
    HSD_JObjRemoveAnimAll(fp->x8AC_animSkeleton);
    ftAnim_8006FB88(fp, FtPart_TransN, fp->x108_costume_joint->child);
    ftData_80085CD8(fp, fp, state->anim_id);
    if (!fp->x590 || fp->x5A4 != fp->x24[state->anim_id].x14 ||
        !(lbAnim_8001E8F8(fp->x590) >= (motion == ftCo_MS_Fall ? 3 : 1)))
        fail("demo motion load");
    fp->motion_id = motion;
    fp->cur_anim_frame = 0;
    if (state->phys_cb) fp->phys_cb = state->phys_cb;
    else if (demo_walking(motion)) fp->phys_cb = ftWalkCommon_800E0060;
    else fp->phys_cb = ft_80084F3C;
    FigaTree* tree = fp->x590;
    FigaTrack* track = tree->tracks;
    s8* node = tree->nodes;
    unsigned parts = ftPartsTable[fp->kind]->parts_num;
    if (!fp->x8AC_animSkeleton || !fp->parts || parts > MAX_FT_PARTS)
        fail("demo interpolation skeleton");
    for (unsigned i = 0; i < parts; ++i) {
        HSD_JObj* joint = fp->parts[i].x4_jobj2;
        if (ftParts_8007506C(fp->kind, i)) continue;
        if (!joint || *node < 0 || joint->u.dobj) fail("demo motion joint mapping");
        lbAnim_8001E6D8(joint, tree, track, *node);
        track += *node++;
    }
    if (*node != -1) fail("demo motion node count");
    HSD_JObjReqAnimAll(fp->x8AC_animSkeleton, 0);
}

static void demo_ground_input(HSD_GObj* gobj)
{
    Fighter* fp = gobj->user_data;
    if (fp->motion_id == ftCo_MS_KneeBend) {
        ftCo_KneeBend_Check_ShortHop(gobj);
        return;
    }
    if (fp->ground_or_air != GA_Ground || fp->motion_id == ftCo_MS_Landing) return;
    ftCo_JumpInput jump = ftCo_Jump_GetInput(gobj);
    if (jump) {
        ftCo_KneeBend_Enter(gobj, jump);
        return;
    }
    if (fp->motion_id == ftCo_MS_Turn) {
        ftCo_Turn_IASA(gobj);
        return;
    }
    if (fp->motion_id != ftCo_MS_Wait && !demo_walking(fp->motion_id)) return;
    if (ftCo_Dash_CheckInput(gobj) || ftCo_Turn_CheckInput(gobj)) return;
    FtMotionId next = ftCo_MS_Wait;
    if (ftWalkCommon_800DFC70(gobj)) {
        if (fp->is_metal || fp->x34_scale.y != 1 || fp->x197C)
            fail("demo unsupported walk modifier");
        fp->mv.co.walk.accel_mul = 1;
        next = ftCo_MS_WalkSlow + ftWalkCommon_GetWalkType(gobj);
    }
    if (next != fp->motion_id) bind_demo_pose(fp, next);
}

static void advance_demo_pose(HSD_GObj* gobj)
{
    Fighter* fp = gobj->user_data;
    if (fp->is_sleeping) return;
    if (fp->motion_id == ftCo_MS_Turn) ftCo_Turn_Anim_Inner(gobj);
    bool ended = fp->cur_anim_frame >= lbAnim_8001E8F8(fp->x590);
    if (fp->motion_id == ftCo_MS_KneeBend &&
        (ended || fp->cur_anim_frame >= fp->co_attrs.jump_startup_time)) {
        ftCo_Jump_Enter(gobj);
    } else if (ended && fp->ground_or_air == GA_Air) {
        ftCommon_ClampAirDrift(fp);
        bind_demo_pose(fp, ftCo_MS_Fall);
    } else if (ended) {
        bind_demo_pose(fp, demo_walking(fp->motion_id) ? fp->motion_id : ftCo_MS_Wait);
    }
    HSD_JObjAnimAll(fp->x8AC_animSkeleton);
    ++fp->cur_anim_frame;
}

static void demo_floor(Fighter* fp, Vec3 before)
{
    CollData* cd = &fp->coll_data;
    Vec3 contact;
    cd->prev_pos = before;
    cd->cur_pos = fp->cur_pos;
    if (fp->ground_or_air == GA_Ground) {
        float dy;
        cd->floor.index = mpLib_8004DD90_Floor(cd->floor.index, &fp->cur_pos, &dy,
                                               &cd->floor.flags, &cd->floor.normal);
        if (cd->floor.index < 0) {
            ftCommon_8007D5D4(fp);
            bind_demo_pose(fp, ftCo_MS_Fall);
        } else {
            fp->cur_pos.y += dy;
            cd->cur_pos = fp->cur_pos;
        }
        return;
    }
    if (fp->self_vel.y + fp->x8c_kb_vel.y >= 0) return;
    if (!mpCheckFloor(before.x, before.y, fp->cur_pos.x, fp->cur_pos.y, 0,
                      &contact, &cd->floor.index, &cd->floor.flags, &cd->floor.normal,
                      cd->floor_skip, -1, -1, NULL, NULL)) return;
    fp->cur_pos.y = cd->cur_pos.y = contact.y;
    FtMotionId motion = fp->self_vel.y > ftCo_800D0EC8(fp) ? ftCo_MS_Wait : ftCo_MS_Landing;
    ftCommon_8007D6A4(fp);
    bind_demo_pose(fp, motion);
}

static void check_fall_pose(Fighter* fp, Vec3* rotation, int tick)
{
    unsigned parts = ftPartsTable[fp->kind]->parts_num;
    unsigned changed = 0;
    for (unsigned i = 0; i < parts; ++i) {
        HSD_JObj* joint = fp->parts[i].x4_jobj2;
        if (!joint || !joint->aobj) continue;
        if (!isfinite(joint->rotate.x) || !isfinite(joint->rotate.y) || !isfinite(joint->rotate.z))
            fail("demo Fall rotation");
        if (!tick) {
            rotation[i] = (Vec3){joint->rotate.x, joint->rotate.y, joint->rotate.z};
        } else if (rotation[i].x != joint->rotate.x || rotation[i].y != joint->rotate.y ||
                   rotation[i].z != joint->rotate.z) ++changed;
    }
    if (tick != 2) return;
    if (!changed) fail("demo Fall pose did not advance");
    char line[96];
    snprintf(line, sizeof(line), "DEMO Fall slot=%d parts=%u rotations_changed=%u",
             fp->player_idx, parts, changed);
    report(line);
}

extern void demo_prepare(HSD_GObj** fighters, int count);
extern void demo_draw(uint64_t frame_start, float* minima);
extern void demo_release(void);
extern unsigned demo_item_view(int angle);
extern void demo_castle_probe(void (*capture)(int, int, int, unsigned));

#ifdef VITA_DEBUG_FRAME_DUMP
static void castle_capture(int slot, int phase, int tick, unsigned bases)
{
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
        fail("Castle scanout");
    char line[96];
    snprintf(line, sizeof(line), "CASTLE switch=%d phase=%d tick=%d bases=%u", 20-slot, phase, tick, bases);
    report(line);
    save_model_frame("castle", slot*5 + phase, fb.base);
}
#endif
extern GXColor demo_panel_color(unsigned);

static void check_demo_movement(void)
{
    HSD_GObj* fighters[4];
    for (int i = 0; i < demo_players; ++i) {
        HSD_GObj* gobj = fighters[i] = Player_GetEntityAtIndex(i, 0);
        if (demo_stock && (Player_GetEntity(i) != gobj || Player_GetStocks(i) != 4 ||
                           !gm_8016B094() || gm_GetFFAOutcome() != OUTCOME_NONE))
            fail("stock match registration");
        if (!gobj || gobj->classifier != HSD_GOBJ_CLASS_FIGHTER || gobj->p_link != HSD_GOBJ_PLINK_FIGHTER ||
            gobj->user_data_remove_func != Fighter_Unload_8006DABC)
            fail("demo fighter ownership");
        Fighter* fp = gobj->user_data;
        if (!fp || fp->gobj != gobj || fp->player_idx != i || fp->is_sub_fighter ||
            fp->kind != Player_80032610(i, false) || fp->costume_id != Player_GetCostumeId(i) ||
            fp->ft_data != gFtDataList[fp->kind] || fp->x24 != fp->ft_data->xC ||
            fp->x1C_actionStateList != ftData_MotionStateList || !fp->dat_attrs_backup ||
            fp->co_attrs.gravity != fp->ft_data->x0->gravity)
            fail("demo fighter initialization");
        Fighter_UnkInitReset_80067C98(fp);
        fp->x34_scale.y = fp->x34_scale.x;
        ftCo_800C09B4(gobj);
        ftCommon_8007E2FC(gobj);
        ft_80081B38(gobj);
        ftCommon_8007D5D4(fp);
        Vec3 pos;
        Player_LoadPlayerCoords(i, &pos);
        if (fp->cur_pos.x != pos.x || fp->cur_pos.y != pos.y ||
            fp->facing_dir != Player_GetFacingDirection(i) || fp->shield_health != 60 ||
            !(p_ftCommonData->x88 > 0 && p_ftCommonData->x88 <= 1))
            fail("demo fighter reset");
        ftCo_800A101C(fp, Player_GetCpuType(i), Player_GetCpuLevel(i), 0);
        float jump = fp->co_attrs.jump_v_initial_velocity * fp->co_attrs.air_jump_v_multiplier;
        float height = jump * jump / (2.0 * fp->co_attrs.gravity);
        if (!ftCo_IsCpuControlled(fp) || fp->cpu.kind != 4 || fp->cpu.level != 9 ||
            fp->cpu.x98.x != pos.x || fp->cpu.x98.y != pos.y || fp->cpu.x558 != height ||
            fp->cpu.write_pos != fp->cpu.buffer || fp->cpu.x34 < 25 || fp->cpu.x34 > 40)
            fail("demo CPU initialization");
        if (demo_stock) continue;
        if (!HSD_GObj_SetupProc(gobj, advance_demo_pose, 1) ||
            !HSD_GObj_SetupProc(gobj, Fighter_procCpu, 2) ||
            !HSD_GObj_SetupProc(gobj, Fighter_procInput, 3))
            fail("demo CPU callbacks");
        if (!fp->x59C || !fp->x5A0 || fp->x59C == fp->x5A0)
            fail("demo Fall motion buffers");
        bind_demo_pose(fp, ftCo_MS_Fall);
        fp->input_cb = demo_ground_input;
        if (!fp->phys_cb || !HSD_GObj_SetupProc(gobj, Fighter_procUpdate, 4))
            fail("demo Fall callback");
    }
    demo_prepare(fighters, demo_players);
    if (demo_stock) report("STOCK start CPUs=2 level=9 stocks=4,4 items=off");
    bool stadium = stage_info.grkind == Gr_Kind_PStadium;
    bool effects_replay = stadium && demo_replay;
    u32 effects_seed = 1;
    // Only run the fighter process link; stage and item setup is incomplete.
    u64 mask = ~(1ULL << HSD_GOBJ_PLINK_FIGHTER);
    u64* saved = HSD_GObjLibInitData.unk_2;
    HSD_GObjLibInitData.unk_2 = &mask;
    Vec3 rotation[4][MAX_FT_PARTS];
    unsigned drift[4] = {0}, inputs[4] = {0}, walk[4] = {0};
    unsigned dash[4] = {0}, targets[4] = {0}, jumps[4] = {0};
    const int frames = route_capture == 25 ? (effects_replay ? 193 : 90) : 210;
    uint64_t start = 0, sim_us = 0, draw_us = 0;
    for (int tick = 0; tick < frames; ++tick) {
        uint64_t frame_start = sceKernelGetProcessTimeWide();
        if (tick == 30) start = frame_start;
        Vec3 before[4];
        float vy[4];
        int cpu_tick[4];
        for (int i = 0; i < demo_players; ++i) {
            Fighter* fp = fighters[i]->user_data;
            before[i] = fp->cur_pos;
            vy[i] = fp->self_vel.y;
            cpu_tick[i] = fp->cpu.x7C;
        }
        if (stadium) {
            // Seed 1 triggers the first launch. Preserve the CPU stream on replay.
            u32 seed = *HSD_RandSeedPtr;
            if (effects_replay) *HSD_RandSeedPtr = effects_seed;
            unsigned before_gen = numActiveGenerators;
            if (!effects_replay || !tick) grStadium_801D1E20();
            if (effects_replay && !tick && numActiveGenerators != before_gen + 1)
                fail("Stadium fireworks generator");
            if (numActiveGenerators > before_gen) {
                char line[96];
                snprintf(line, sizeof(line), "DEMO Stadium launch tick=%d replay=%d", tick, effects_replay);
                report(line);
            }
            efLib_particles_proc_main(NULL);
            if (effects_replay) {
                effects_seed = *HSD_RandSeedPtr;
                *HSD_RandSeedPtr = seed;
            }
            if (route_capture == 25 && !(tick % 8)) {
                GXColor c = demo_panel_color(0), strip = demo_panel_color(1);
                unsigned n = 0;
                HSD_Particle* head = hsd_804D0908[0];
                for (HSD_Particle* p = head; p; p = p->next) ++n;
                char line[160];
                snprintf(line, sizeof(line), "DEMO Stadium tick=%d panel=%u,%u,%u strip=%u particles=%u kind=%x y=%.1f",
                         tick, c.r,c.g,c.b,strip.r,n,head ? head->kind : 0,head ? head->pos.y : 0);
                report(line);
            }
        }
        if (!demo_stock) HSD_GObj_RunProcs();
        for (int i = 0; i < demo_players; ++i) {
            Fighter* fp = fighters[i]->user_data;
            if (demo_stock) continue;
            if (tick <= 2) check_fall_pose(fp, rotation[i], tick);
            if (fp->cpu.x7C != cpu_tick[i] + 1 || (!tick && fp->cpu.x84 != 1))
                fail("demo CPU decision tick");
            if (fp->input.held_buttons[0] || fp->input.lstick[0].x || fp->input.lstick[0].y)
                ++inputs[i];
            if (fp->ground_or_air == GA_Air) {
                if (fp->cur_pos.y != before[i].y + fp->self_vel.y ||
                    fp->cur_pos.x != before[i].x + fp->self_vel.x)
                    fail("demo airborne integration");
                if (fp->motion_id == ftCo_MS_Fall &&
                    (fp->self_vel.y > vy[i] || (!tick && fp->self_vel.y != -fp->co_attrs.gravity)))
                    fail("demo Fall gravity");
                if ((fp->motion_id == ftCo_MS_JumpF || fp->motion_id == ftCo_MS_JumpB) &&
                    fp->cur_anim_frame == 1 && fp->cur_pos.y > before[i].y) ++jumps[i];
            }
            if (fp->ground_or_air == GA_Air && fp->input.lstick[0].x &&
                fp->cur_pos.x != before[i].x) ++drift[i];
            if (demo_walking(fp->motion_id) && fp->cur_pos.x != before[i].x) ++walk[i];
            if (fp->motion_id == ftCo_MS_Dash && fp->cur_pos.x != before[i].x) ++dash[i];
            if (fp->cpu.x44 && fp->cpu.x44 != fp) ++targets[i];
            demo_floor(fp, before[i]);
            // Input and floor callbacks can replace the motion after the
            // animation process. Evaluate its first key before skinning.
            if (fp->cur_anim_frame == 0) {
                HSD_JObjAnimAll(fp->x8AC_animSkeleton);
                ++fp->cur_anim_frame;
            }
            if (effects_replay && route_capture == 25 && (tick < 3 || fp->cur_anim_frame <= 1)) {
                unsigned pending = 0, animated = 0;
                for (unsigned part = 0; part < ftPartsTable[fp->kind]->parts_num; ++part) {
                    HSD_JObj* joint = fp->parts[part].x4_jobj2;
                    if (!joint || !joint->aobj) continue;
                    ++animated;
                    if (joint->aobj->flags & AOBJ_FIRST_PLAY) ++pending;
                }
                char line[128];
                snprintf(line, sizeof(line), "DEMO pose tick=%d slot=%d motion=%d frame=%d pending=%u/%u",
                         tick, i, fp->motion_id, (int)fp->cur_anim_frame, pending, animated);
                report(line);
                if (!animated || pending) fail("unevaluated demo pose before draw");
            }
            if (!isfinite(fp->cur_pos.x) || !isfinite(fp->cur_pos.y))
                fail("demo fighter position");
        }
        uint64_t draw_start = sceKernelGetProcessTimeWide();
        float minima[4] = {1e6f,1e6f,1e6f,1e6f};
        bool sample = !demo_stock && route_capture == 25 && (tick == 6 || tick == 45 || tick == 89);
        demo_draw(frame_start, sample ? minima : NULL);
        if (sample) {
            for (int i = 0; i < demo_players; ++i) {
                Fighter* fp = fighters[i]->user_data;
                float dy = 0;
                bool grounded = fp->ground_or_air == GA_Ground;
                if (grounded && mpLib_8004DD90_Floor(fp->coll_data.floor.index, &fp->cur_pos,
                                                      &dy, NULL, NULL) < 0) fail("demo ground sample");
                char line[192];
                snprintf(line, sizeof(line), "DEMO contact tick=%d slot=%d kind=%d grounded=%d line=%d group=%d motion=%d x=%.2f root=%.2f dy=%.2f mesh=%.2f scale=%.2f",
                         tick, i, fp->kind, grounded, fp->coll_data.floor.index,
                         grounded ? mpJointFromLine(fp->coll_data.floor.index) : -1, fp->motion_id,
                         fp->cur_pos.x, fp->cur_pos.y, dy, minima[i], ftCommon_GetModelScale(fp));
                report(line);
            }
        }
        if (tick >= 30) {
            sim_us += draw_start - frame_start;
            draw_us += sceKernelGetProcessTimeWide() - draw_start;
        }
#ifdef VITA_DEBUG_FRAME_DUMP
        if (route_capture == 25) {
            SceDisplayFrameBuf fb = { .size = sizeof(fb) };
            if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
                !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
                fail("demo scanout");
            (void)*(volatile unsigned*)fb.base;
            if (tick != 6 && tick != 89 && !(effects_replay && (tick <= 2 || (tick >= 7 && tick <= 14) ||
                tick == 32 || tick == 64 ||
                tick == 80 || tick == 96 || tick == 112 || tick == 128 || tick == 144 ||
                tick == 160 || tick == 176 || tick == 192))) continue;
            save_model_frame("demo", tick, fb.base);
        }
#endif
    }
    if (route_capture != 25) {
        char line[144];
        snprintf(line, sizeof(line), "DEMO capture=off ticks=%d presents=%d elapsed_us=%llu sim_us=%llu draw_present_us=%llu",
                 frames - 30, frames - 30, (unsigned long long)(sceKernelGetProcessTimeWide() - start),
                 (unsigned long long)sim_us, (unsigned long long)draw_us);
        report(line);
    }
    HSD_GObjLibInitData.unk_2 = saved;
    if (stadium) {
        for (int i = 0; i < 512 && (hsd_804D0908[0] || numActiveGenerators); ++i)
            efLib_particles_proc_main(NULL);
        if (hsd_804D0908[0] || numActiveGenerators || numActivePSAppSRT)
            fail("Stadium fireworks cleanup");
    }
#ifdef VITA_DEBUG_FRAME_DUMP
    if (demo_stage_override == St_Kind_Castle && route_capture == 25)
        demo_castle_probe(castle_capture);
    demo_release();
    if (item_images) {
        for (int angle = 0; angle < 8; ++angle) {
            unsigned bases = demo_item_view(angle);
            char line[64];
            snprintf(line, sizeof(line), "ITEM view=%d bases=%u", angle, bases);
            report(line);
            SceDisplayFrameBuf fb = { .size = sizeof(fb) };
            if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
                !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
                fail("item scanout");
            save_model_frame("items", angle, fb.base);
        }
    }
#endif
    report("DEMO textures released");
    for (int i = 0; i < demo_players; ++i) {
        char line[160];
        Fighter* fp = fighters[i]->user_data;
        snprintf(line, sizeof(line), "DEMO CPU slot=%d script_ticks=%u input_ticks=%u target=%u drift=%u walk=%u dash=%u jumps=%u motion=%d floor=%d",
                 i, demo_script_ticks[i], inputs[i], targets[i], drift[i], walk[i], dash[i], jumps[i],
                 fp->motion_id, fp->coll_data.floor.index);
        report(line);
        if (!demo_stock && !demo_script_ticks[i]) fail("demo CPU script inactive");
        for (int j = 1; j >= 0; --j) {
            HSD_GObj* entity = Player_GetEntityAtIndex(i, j);
            if (entity) HSD_GObjFree(entity);
            if (Player_GetEntityAtIndex(i, j)) fail("demo fighter detach");
        }
    }
    if (fighter_alloc_data.used || fighter_dat_attrs_alloc_data.used || fighter_x59C_alloc_data.used ||
        fighter_parts_alloc_data.used || fighter_dobj_list_alloc_data.used)
        fail("demo fighter pool leak");
    report(demo_stock ? "STOCK two CPU objects released" : "DEMO four CPU objects level=9 released");
}
#endif

static void check_demo_fighter(int slot)
{
    int kind = Player_80032610(slot, false);
    int color = Player_GetCostumeId(slot);
    if ((unsigned) kind >= Ft_Kind_Max ||
        (unsigned) color >= CostumeListsForeachCharacter[kind].numCostumes)
        fail("demo fighter mapping");
    ftData_8008572C(kind);
    ftData_80085820(kind, color);
    ftData_80085A14(kind);
    UnkCostumeStruct* costume = &CostumeListsForeachCharacter[kind].costume_list[color];
    ftData* data = gFtDataList[kind];
    ftCo_DatAttrs* attrs = data->x0;
    ftData_UnkCountStruct* motions = &ftData_Table_Unk0[kind];
    if (!costume->x14_archive || !costume->joint ||
        !motions->data || attrs->max_jumps < 2 || attrs->max_jumps > 6 ||
        !(attrs->gravity > 0 && attrs->terminal_velocity > attrs->gravity && attrs->weight > 0))
        fail("demo fighter data");
    unsigned bound = 0;
    for (int i = 0; i < motions->count; ++i) {
        Fighter_WaitAnimData* anim = &data->xC[i];
        if (!anim->x8) continue;
        if (anim->x14 != (uintptr_t) motions->data + anim->x4 || anim->x8 < 32)
            fail("demo fighter motion binding");
        // AJ preloads use ARAM offsets, not ARM pointers.
        if (anim->x14 >= ARGetSize() || (u32) anim->x8 > ARGetSize() - anim->x14)
            fail("demo fighter motion ARAM range");
        u32 size;
        memcpy(&size, vita_aram() + anim->x14, sizeof(size));
        if (__builtin_bswap32(size) != (u32) anim->x8)
            fail("demo fighter motion header");
        ++bound;
    }
    if (!bound) fail("demo fighter motions");
    char line[128];
    snprintf(line, sizeof(line), "DEMO fighter slot=%d kind=%d costume=%d jumps=%d motions=%u/%d",
             slot, kind, color, attrs->max_jumps, bound, motions->count);
    report(line);
}

__attribute__((noreturn)) void test_demo_entry(StartMeleeData* md)
{
#ifdef STOCK_CALLBACKS
    if (manual_vs) fail("manual VS missed live scene handoff");
    if (vs_stock) {
        if (placed_slots != 3 || stage_info.grkind != Stage_8022519C(vs_stage))
            fail("VS stage placements");
        for (int i = 0; i < 2; ++i) {
            if (Player_GetPlayerCharacter(i) != md->players[i].ckind ||
                Player_GetCostumeId(i) != md->players[i].color ||
                Player_GetPlayerSlotType(i) != Gm_PKind_Cpu || Player_GetCpuLevel(i) != 9)
                fail("VS active CPU data");
        }
        check_stock_movement(NULL);
        report("NATIVE PASS VS stock winner");
        sceKernelExitProcess(0);
        __builtin_unreachable();
    }
#endif
    uint64_t setup = sceKernelGetProcessTimeWide();
    if (!demo_start || demo_frames < 31 || (card_route == 8 && demo_frames < 600) ||
        gm_GetCurrentGameMode() != GM_OPENING_MV || gm_GetCurrentSceneIndex() != 1 ||
        (card_route == 9 && gm_804D67EC != 6130) || !title_draws || !background_draws || !md ||
        md->rules.stkind != demo_cache.stkind || md->rules.game_speed != 1.0f ||
        !md->rules.disable_pausing || md->rules.timer_enabled || md->rules.time_limit ||
        !md->rules.on_match_start)
        fail("demo title timeout or rules");
    for (int i = 0; i < demo_players; ++i) {
        if (md->players[i].ckind != demo_cache.entries[i].char_id ||
            md->players[i].color != demo_cache.entries[i].color ||
            md->players[i].slot_type != Gm_PKind_Cpu || md->players[i].cpu_level != 9 ||
            md->players[i].cpu_kind != 4 || Player_GetPlayerSlotType(i) != Gm_PKind_Cpu ||
            Player_GetPlayerCharacter(i) != md->players[i].ckind ||
            Player_GetCostumeId(i) != md->players[i].color ||
            Player_GetCpuLevel(i) != 9 || Player_GetCpuType(i) != 4)
            fail("demo CPU selection");
    }
    for (int i = demo_players; i < 6; ++i)
        if (Player_GetPlayerSlotType(i) != Gm_PKind_NA) fail("extra demo players");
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
    if (stage_info.grkind == Gr_Kind_Castle) {
        HSD_GObj* background = stage_info.map_gobjs[4];
        if (!background || !background->proc || !background->render_cb || background->gx_link != 3 ||
            !background->hsd_obj || !background->user_data)
            fail("demo Castle background registration");
        HSD_JObj* tree = ((HSD_JObj*) background->hsd_obj)->child;
        joints = draws = 0;
        unsigned textures = check_stage_tree(tree, &joints, &draws);
        unsigned animated_joints = 0;
        for (HSD_JObj* child = tree ? tree->child : NULL; child; child = child->next) {
            if (!child->aobj) continue;
            unsigned tracks = 0;
            for (HSD_FObj* f = child->aobj->fobj; f; f = f->next)
                if (++tracks > 3 || !f->ad_head || !f->length) fail("demo Castle track");
            if (tracks != 3) fail("demo Castle joint tracks");
            ++animated_joints;
        }
        if (joints != 5 || draws != 17 || textures != 20 || animated_joints != 3)
            fail("demo Castle background animation");
        report("DEMO Castle object=4 joints=5 draw_objects=17 textures=20 animated_joints=3 tracks=9");
    }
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
    for (int i = 0; i < demo_players; ++i) check_demo_fighter(i);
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
    if ((placed_slots || demo_stock) && placed_slots != (1u << demo_players)-1) fail("incomplete demo placements");
#ifdef STOCK_CALLBACKS
    check_stock_movement(NULL);
    report("NATIVE PASS stock CPU movement only");
#else
    if (placed_slots) check_demo_movement();
    report(demo_stock ? "NATIVE PASS stock HUD initialization only" : placed_slots ? "NATIVE PASS demo four fighter pose and physics probe" :
                          "NATIVE PASS demo four fighter archives");
#endif
    sceKernelExitProcess(0);
    __builtin_unreachable();
}
static int decision = -1, choice = -1;
static unsigned since, visited, confirmations;
static uint64_t route_first, route_last, route_max;
static uint64_t movie_interval, movie_first, movie_last, movie_max;
static struct { unsigned count; uint64_t us, max; } phases[3];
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

// One-off: when ux0:data/MLNAT0001.unlock exists, a manual boot unlocks every
// character, stage, event, feature and trophy with the game's own routines,
// has the game write its save, and exits.
static bool unlock_pending;
static void unlock_everything(int result)
{
    extern void gm_80164F18(void);
    extern void gm_8016468C(void);
    extern void gm_8017297C(void);
    extern void gm_801741FC(void);
    extern void lbCardGame_SaveChanges(void);
    char line[128];
    if (result != LbCardResult_Ready) {
        snprintf(line, sizeof(line), "UNLOCK FAIL load result=%d", result);
        report(line);
        sceKernelExitProcess(0);
    }
    gmMainLib_GetCardData()->save_data.x186C = 0xFF;
    gm_80164F18();
    gm_8016468C();
    gm_8017297C();
    gm_801741FC();
    // Toy_SetUnlockState's own bookkeeping, without the trophy archive it also reads.
    u16* trophies = gmMainLib_GetTrophyFlags();
    for (int id = 0; id < 293; ++id) {
        if ((u8)trophies[id]) continue;
        trophies[id] = ((trophies[id] ^ 0x8000) & 0xFF00) + 1;
        ++*gmMainLib_GetTrophyCount();
    }
    unlock_pending = true;
    lbCardGame_SaveChanges();
    report("UNLOCK applied, save requested");
}

void test_load_result(int result)
{
    if (manual_vs) {
        FILE* unlock = fopen("ux0:data/MLNAT0001.unlock", "rb");
        if (unlock) {
            fclose(unlock);
            unlock_everything(result);
        }
        return;
    }
    char line[96];
    u32* matches = gmMainLib_GetTimeMatchTotal();
    snprintf(line, sizeof(line), "LOAD result=%d time_matches=%u", result, (unsigned)*matches);
    if (card_route) report(line);
    if (card_route == 5) {
        if (result != LbCardResult_NoFile || *matches) fail("seed defaults");
        *matches = 37;
    } else if (card_route == 6 || card_route >= 8) {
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
        card_log("save LB", result, result);
        if (unlock_pending) {
            char line[128];
            snprintf(line, sizeof(line), "UNLOCK %s save=%d characters=%04x stages=%04x features=%02x trophies=%d",
                     result ? "FAIL" : "DONE", result, *gmMainLib_GetUnlockedCharactersBitmaskPtr(),
                     *gmMainLib_8015EDA4(), gmMainLib_GetCardData()->save_data.x186C, *gmMainLib_GetTrophyCount());
            report(line);
            sceKernelDelayThread(1000000);
            sceKernelExitProcess(0);
        }
    } else {
        save_prev = route_last;
        save_start = sceKernelGetProcessTimeWide();
    }
}

static unsigned menu_frames;
static const unsigned menu_capture_frames[] = {60, 330, 390, 510, 570, 990, 1050, 1110, 80, 100, 120};
static struct FrameCosts menu_entry_costs;
static void capture_choice(unsigned age)
{
#ifdef VITA_DEBUG_FRAME_DUMP
    static bool second_title;
    if (route_capture >= 25 && card_route != 12) {
        if (menu_frames < menu_capture_frames[route_capture - 25]) return;
    }
    if (route_capture >= 20) {
        static unsigned reads;
        if ((route_capture == 20 && movie_packets < 130) ||
            (route_capture == 21 && !mark_draws) ||
            (route_capture == 22 && !title_draws) ||
            (route_capture == 23 && gm_804D67EC < 5350) ||
            (route_capture == 24 && (!background_draws || gm_804D67EC < (second_title ? 5620 : 5570)))) return;
        age = 32 + reads++;
        if (age == 38) reads = 0;
    } else if (decision != route_capture || choice) return;
    if (age < 32 || age > 38) return;
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch != 960)
        fail("choice scanout");
    (void)*(volatile unsigned*)fb.base;
    if (age != 38) return;
    char path[64];
    snprintf(path, sizeof(path), "ux0:data/card-%d-%d.rgba", route_capture, second_title);
    FILE* out = fopen(path, "wb");
    if (!out || fwrite(fb.base, 960 * 544 * 4, 1, out) != 1 || fclose(out))
        fail("choice capture");
    if (card_route == 12) return;
    if (route_capture >= 25) {
        snprintf(path, sizeof(path), "CAPTURE menu=%u selection=%u frame=%u",
                 mn_804A04F0.cur_menu, mn_804A04F0.hovered_selection, menu_frames);
        report(path);
    } else if (route_capture >= 20) {
        snprintf(path, sizeof(path), "CAPTURE tick=%u packets=%u", gm_804D67EC, movie_packets);
        report(path);
        if (route_capture == 24 && !second_title) {
            second_title = true;
            return;
        }
    }
    AIReset();
    report(route_capture >= 25 ? "NATIVE PASS menu image" :
           route_capture >= 20 ? "NATIVE PASS movie image" : "NATIVE PASS card image");
    sceKernelExitProcess(0);
#else
    (void)age;
    fail("image route requires an isolated debug build");
#endif
}

int test_css_right, test_css_vertical;
int test_stick_strength = 127;
unsigned test_css_back_ticks;
static unsigned css_selection;
static int css_watch;
static const unsigned css_modes[] = {
    GM_VS, GM_STAMINA_VS, GM_SUPER_SUDDEN_DEATH_VS, GM_GIANT_VS, GM_TINY_VS,
    GM_INVISIBLE_VS, GM_CAMERA_VS, GM_SINGLE_BUTTON_VS, GM_LIGHTNING_VS, GM_SLOMO_VS,
    GM_TRAINING, GM_TARGET_TEST, GM_HOME_RUN_CONTEST,
    GM_10MAN_VS, GM_100MAN_VS, GM_3MIN_VS, GM_15MIN_VS, GM_ENDLESS_VS, GM_CRUEL_VS,
    GM_CLASSIC, GM_ADVENTURE, GM_ALLSTAR,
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
        if (phase == 3 && now - begin < 250000) card_buttons = SCE_CTRL_CROSS;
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
    return mn_804A04F0.cur_menu == MENU_KIND_MULTI_VS ? test_multiman_cursor() :
                                                       mn_804A04F0.hovered_selection;
}

static void vs_stock_input(unsigned frame)
{
    extern float test_css_cursor_x(void), test_css_cursor_y(void);
    extern void test_css_slot(int, unsigned*, unsigned*, unsigned*, unsigned*);
    extern void test_css_token(int, float*, float*);
    extern void test_css_cpu(int, float*, float*, unsigned*, unsigned*, unsigned*);
    enum { FirstFighter, FirstCpu, SecondCpu, SecondFighter, FirstLevel, SecondLevel, Rules, Items, Resume };
    unsigned first_icon = vs_projectiles ? 0 : vs_specials ? 3 : vs_charges ? 14 : 1;
    unsigned second_icon = vs_projectiles ? 5 : vs_specials ? 21 : vs_charges ? 6 : 7;
    if (vs_pair) {
        first_icon = vs_pair->icon[0];
        second_icon = vs_pair->icon[1];
    }
    static unsigned step, released;
    if (frame < 55 || frame < released) return;
    if (step >= Rules && (mn_804A04F0.cur_menu == MENU_KIND_RULES ||
                          mn_804A04F0.cur_menu == MENU_KIND_RULES_ITEMS)) {
        unsigned row = mn_804A04F0.hovered_selection;
        unsigned value = mn_804A04F0.confirmed_selection;
        GameRules* rules = gmMainLib_GetGameRules();
        char line[128];
        snprintf(line, sizeof(line), "VS rules menu=%u row=%u value=%u mode=%u stocks=%u items=%u",
                 mn_804A04F0.cur_menu, row, value, rules->mode, rules->stock_count,
                 gmMainLib_GetGamePrefs()->item_freq);
        report(line);
        if (frame > 900) fail("VS rules timeout");
        if (step == Resume) {
            if (rules->mode != 1 || rules->stock_count != 4 ||
                gmMainLib_GetGamePrefs()->item_freq != 0xff) fail("VS rules not applied");
            card_buttons = SCE_CTRL_START;
        } else if (mn_804A04F0.cur_menu == MENU_KIND_RULES_ITEMS) {
            if (rules->mode != 1 || rules->stock_count != 4) fail("VS stock settings");
            step = Items;
            if (row == 0) card_buttons = SCE_CTRL_UP;
            else if (row != 31) fail("VS item frequency row");
            else if (value) card_buttons = SCE_CTRL_RIGHT;
            else {
                card_buttons = SCE_CTRL_START;
                step = Resume;
            }
        } else if (step == Rules) {
            if ((!row && value != 1) || (row == 1 && value != 4)) card_buttons = SCE_CTRL_RIGHT;
            else card_buttons = row == 5 ? SCE_CTRL_CROSS : SCE_CTRL_DOWN;
        }
        released = frame + 12;
        return;
    }
    float x = test_css_cursor_x(), y = test_css_cursor_y();
    unsigned kind, icon, held, hidden;
    int port = step == SecondCpu || step == SecondFighter || step == SecondLevel;
    test_css_slot(port, &kind, &icon, &held, &hidden);
    if (frame > 720 || frame == released || frame % 60 == 0) {
        char line[128];
        snprintf(line, sizeof(line), "VS CSS step=%u port=%d cursor=%d,%d kind=%u icon=%u held=%u hidden=%u",
                 step, port, (int)x, (int)y, kind, icon, held, hidden);
        report(line);
        if (frame > 720) fail("VS character selection timeout");
    }
    if ((step == FirstFighter && kind == 0 && icon == first_icon && !held && !hidden) ||
        (step == FirstCpu && kind == 1 && icon == first_icon) || (step == SecondCpu && kind == 1) ||
        (step == SecondFighter && kind == 1 && icon == second_icon && !held && !hidden)) {
        ++step;
        return;
    }
    float tx = 0, ty = 24;
    if (step == FirstFighter) {
        tx = vs_projectiles ? -30.5f : vs_specials ? -9.5f : vs_charges ? 4.5f : -23.5f;
        ty = vs_charges ? 11.5f : 18.5f;
        if (vs_pair) { tx = vs_pair->x[0]; ty = vs_pair->y[0]; }
    } else if (step == FirstCpu || step == SecondCpu) {
        tx = port ? -16 : -32;
        ty = -2.2f;
    } else if (step == SecondFighter) {
        if (held) {
            tx = vs_projectiles ? 4.5f : vs_specials ? -2.7f : vs_charges ? 11.3f : 18.3f;
            ty = vs_specials ? 4.5f : 18.5f;
            if (vs_pair) { tx = vs_pair->x[1]; ty = vs_pair->y[1]; }
        } else {
            test_css_token(port, &tx, &ty);
        }
    } else if (step == FirstLevel || step == SecondLevel) {
        unsigned level, grabbed, fighter;
        test_css_cpu(port, &tx, &ty, &level, &grabbed, &fighter);
        if (kind != 1 || fighter != vs_fighter(port))
            fail("VS CPU fighter selection");
        if (level == 9 && !grabbed) {
            if (vs_pair) report(vs_pair->level[port]);
            else if (vs_specials) report(port ? "VS Mewtwo CPU level 9" : "VS Bowser CPU level 9");
            else if (vs_charges) report(port ? "VS Donkey Kong CPU level 9" : "VS Samus CPU level 9");
            else if (vs_projectiles) report(port ? "VS Yoshi CPU level 9" : "VS Dr Mario CPU level 9");
            else report(port ? "VS Captain Falcon CPU level 9" : "VS Mario CPU level 9");
            ++step;
            return;
        }
        if (grabbed && level < 9) {
            test_css_right = 1;
            return;
        }
    }
    float dx = tx - x, dy = ty - y;
    if (fabsf(dx) > 1.2f) test_css_right = dx > 0 ? 1 : -1;
    else if (fabsf(dy) > 1.2f) test_css_vertical = dy > 0 ? 1 : -1;
    else if ((step != FirstFighter || (held && icon == first_icon)) &&
             (step != SecondFighter || !held || icon == second_icon)) {
        card_buttons = SCE_CTRL_CROSS;
        released = frame + 12;
    }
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
    if (mode >= GM_CLASSIC && mode <= GM_ALLSTAR) {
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
    test_stick_strength = 127;
    if (menu_active == StageSelect && vs_stock) {
        extern int test_stage_target(int, float*, float*, Vec3*);
        static unsigned stage_frames, hover_frames, fountain_frames;
        static uint64_t hold_until;
        static bool selected;
        if (++stage_frames == 1) report("VS GS_SSS");
        if ((!hold_until && stage_frames > 360) || (hold_until && now > hold_until + 5000000ULL))
            fail("VS stage select timeout");
        if (vs_stage_images && stage_frames >= 54 && stage_frames <= 60) {
            route_capture = 41;
            capture_choice(0);
            route_capture = 0;
        }
        if (stage_frames < (vs_stage_images ? 61 : 30) || selected) return;
        float dx, dy;
        bool fountain = vs_stage_images && vs_stage != St_Kind_Izumi && fountain_frames < 48;
        Vec3 cursor;
        int target = fountain ? St_Kind_Izumi : vs_stage;
        int hovered = test_stage_target(target, &dx, &dy, &cursor);
        if (hovered) {
            if (fountain) {
                if (!fountain_frames) report("VS Fountain hovered");
                if (++fountain_frames >= 42) {
                    route_capture = 43;
                    capture_choice(0);
                    route_capture = 0;
                }
                return;
            }
            if (vs_watch && !hold_until) {
                report("VS watching selected stage for 45 seconds");
                hold_until = now + 45000000ULL;
            }
            if (vs_stage_images && ++hover_frames <= 60) {
                if (hover_frames >= 54) {
                    route_capture = 42;
                    capture_choice(0);
                    route_capture = 0;
                }
                return;
            }
            if (now < hold_until) return;
            report("VS target stage hovered");
            card_buttons = SCE_CTRL_CROSS;
            selected = true;
        } else if (stage_frames % 3) {
            // Let the previous stick sample reach the cursor process before steering again.
            return;
        } else {
            // A full pulse can cross an entire icon between cursor samples.
            if (fabsf(dx) < 8 && fabsf(dy) < 8) test_stick_strength = 45;
            if (dx) test_css_right = dx > 0 ? 1 : -1;
            if (dy) test_css_vertical = dy > 0 ? 1 : -1;
            if (vs_stage_images) {
                char line[96];
                snprintf(line, sizeof(line), "VS stage target=%d cursor100=%d,%d stick=%d,%d",
                         target, (int)(100*cursor.x), (int)(100*cursor.y), test_css_right, test_css_vertical);
                report(line);
            }
        }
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
        if (vs_stock) {
            vs_stock_input(frames);
            return;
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
        if (vs_specials && menu_frames == 1) gm_UnlockCKind(CKind_Mewtwo);
        if (vs_projectiles && menu_frames == 1) gm_UnlockCKind(CKind_DrMario);
        if (vs_pair && menu_frames == 1) gm_UnlockCKind(vs_pair->kind[1]);
        if (vs_pair == &swords && menu_frames == 1) gm_UnlockCKind(CKind_Mars);
        if (vs_pair == &rush && menu_frames == 1) gm_UnlockCKind(CKind_Ganon);
        if (mode == GM_ALLSTAR && menu_frames == 1) {
            gmMainLib_8015EDE4();
            report("CSS disposable All-Star unlock");
        }
        unsigned confirm = css_selection ? 7 + css_selection : 4;
        if (menu == MENU_KIND_1P) confirm = 4;
        if (menu == MENU_KIND_REG) confirm = 4 + selection;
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
        if (!loaded || !demo_start || gm_GetCurrentGameMode() != GM_MENU ||
            gm_GetPreviousGameMode() != GM_TITLE) fail("menu dispatch");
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
    card_buttons = 0;
    if (card_route == 11) return;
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
    AIReset();
    report("NATIVE PASS menu navigation");
    sceKernelExitProcess(0);
}

void test_decision(int next, int selected)
{
    if (manual_vs) return;
    if (next == decision && selected == choice) return;
    if (card_route && !route_capture && event_count < 32) {
        snprintf(route_events[event_count++], sizeof(route_events[0]),
                 "CARD decision=%d choice=%d frame=%u previous=%d:%d intervals=%u us=%llu max_us=%llu over20=%u",
                 next, selected, presents, decision, choice, presents > since + 32 ? presents - since - 32 : 0,
                 (unsigned long long)(last-first), (unsigned long long)longest, over20);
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
    const char* names[] = {"MODEL", "SLIDE", "BACKGROUND"};
    for (unsigned i = 0; i < 3; ++i) {
        snprintf(line, sizeof(line), "%s intervals=%u us=%llu max_us=%llu", names[i],
                 phases[i].count, (unsigned long long)phases[i].us, (unsigned long long)phases[i].max);
        report(line);
        if (!phases[i].count) fail("missing opening phase");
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
#endif

void test_presented(uint64_t now)
{
    ++presents;
#ifdef DIRECT_NOTICE
    if (manual_vs) return;
    if (card_route) {
        if (menu_active) {
            if (vs_watch && menu_active != StageSelect) sceKernelDelayThread(30000);
            if (card_route == 12) css_presented(now);
            else menu_presented(now);
            return;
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
            if (movie_draws != last_draws) {
                if (!last_draws) {
                    movie_interval = delta;
                    movie_first = now;
                } else if (delta > movie_max) movie_max = delta;
                movie_last = now;
                last_draws = movie_draws;
            }
            if (movie_draws && ((gm_804D67EC >= 950 && gm_804D67EC < 974) || gm_804D67EC >= 5130)) {
                unsigned phase = background_draws ? 2 : gm_804D67EC >= 5130 ? 1 : 0;
                ++phases[phase].count;
                phases[phase].us += delta;
                if (delta > phases[phase].max) phases[phase].max = delta;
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
        if (card_route >= 10) menu_entry_costs = costs;
        if (save_start && !save_frame) save_frame = now;
        if (route_capture && route_capture < 25) capture_choice(age);
        card_buttons = 0;
        static unsigned skip_start;
        if ((card_route == 8 || card_route >= 10) && movie_draws >= (vs_watch ? 300 : 60) && !skip_start) {
            if (!loaded || (visited & (1u << 5))) fail("demo save load");
            skip_start = presents;
            report(card_route >= 10 ? "MENU opening Start" : "DEMO opening Start");
        }
        if (skip_start && presents - skip_start < 2) card_buttons = SCE_CTRL_START;
        if ((card_route == 10 || card_route == 12) && demo_start && demo_frames >= 60 && demo_frames < 62)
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
#ifdef VITA_DEBUG_FRAME_DUMP
    SceDisplayFrameBuf frame = { .size = sizeof(frame) };
    if (sceDisplayGetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 ||
        !frame.base || frame.width != 960 || frame.height != 544 || frame.pitch != 960)
        fail("card scanout");
    FILE* out = fopen("ux0:data/card.rgba", "wb");
    if (!out || fwrite(frame.base, 960 * 544 * 4, 1, out) != 1 || fclose(out))
        fail("card capture");
#endif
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
#ifdef VITA_MENU_HANDOFF
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "w");
    if (!log || fclose(log)) sceKernelExitProcess(1);
    report(VITA_MENU_HANDOFF ? "MENU START pooled" : "MENU START control");
#endif
#ifdef VITA_STADIUM_BENCHMARK
    benchmark_start = sceKernelGetProcessTimeWide();
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "w");
    if (!log || fclose(log)) sceKernelExitProcess(1);
    benchmark_begin();
#endif
    report("NATIVE START");
#if defined(MANUAL_VS_HARDWARE) && defined(VITA_STADIUM_FAST) && !defined(VITA_STADIUM_BENCHMARK)
    apply_clocks();
#endif
#ifdef DIRECT_NOTICE
#ifdef MANUAL_VS_HARDWARE
    card_route = 18;
#else
    FILE* route = fopen("ux0:data/MLNAT0001.route", "rb");
    if (route) {
        card_route = fgetc(route);
        route_capture = fgetc(route);
        vita_cpu3 = fgetc(route) == 1;
        if (card_route == 8 || card_route == 9) {
            int stage = fgetc(route);
            if (stage != EOF && stage != 0) {
                if ((card_route != 8 && card_route != 9) ||
                    (stage != St_Kind_Castle && stage != St_Kind_Izumi &&
                     stage != St_Kind_Zebes && stage != St_Kind_Story &&
                     stage != St_Kind_PStadium && stage != St_Kind_GreatBay))
                    fail("demo stage override");
                demo_stage_override = stage;
            }
            demo_replay = fgetc(route) == 1;
            demo_stock = fgetc(route) == 1;
            item_images = fgetc(route) == 1;
            if (item_images && (card_route != 8 || route_capture != 25 || demo_stock || demo_replay))
                fail("item capture route");
            if (demo_stock && (demo_replay || stage != St_Kind_PStadium)) fail("stock match route");
            if (demo_replay && stage != St_Kind_GreatBay && stage != St_Kind_PStadium)
                fail("demo replay stage");
        }
        if (card_route == 12) {
            css_selection = fgetc(route);
            css_watch = fgetc(route) == 1;
            vs_stock = fgetc(route) == 1;
            vs_stage_images = vs_stock && fgetc(route) == 1;
            int watch = fgetc(route);
            vs_watch = vs_stock && watch == 1;
            if (vs_stock) {
                int stage = fgetc(route);
                if (stage != EOF) vs_stage = stage;
                int controller = fgetc(route);
                vs_exchange = controller == 3;
                vs_specials = controller == 4;
                vs_impact = controller == 15;
                vs_shield = controller == 5 || vs_impact;
                // Keep both CPUs neutral until the held-trigger setup frames are captured.
                if (controller == 5) shield_input = 3;
                vs_charges = controller == 6;
                vs_falcon = controller == 7;
                vs_projectiles = controller == 8;
                vs_pair = controller == 9 ? &blasters : controller == 10 ? &jolts :
                          controller == 11 ? &bows : controller == 12 ? &swords :
                          controller == 13 ? &rush : controller == 14 ? &thunder :
                          controller == 16 ? &cutter : controller == 17 ? &ice :
                          controller == 18 ? &fire : controller == 19 ? &needles : NULL;
                vs_live = controller == 2 || vs_exchange || vs_specials || vs_shield || vs_charges || vs_falcon || vs_projectiles || vs_pair;
                vs_results = controller == 1 || vs_live;
                if (vs_watch && (vs_stage_images || vs_live)) fail("VS watch capture conflict");
                if (!vita_vs_stage_supported(vs_stage))
                    fail("VS unsupported stage probe");
            }
            if (vs_stock && (css_selection || css_watch || route_capture)) fail("VS stock input route");
            if (css_selection >= ARRAY_SIZE(css_modes)) fail("CSS mode selection");
        }
        if (card_route == 12 ? (route_capture != 0 && route_capture != 36 &&
                               !(route_capture == 37 && css_selection == 0)) :
            route_capture != 0 && route_capture != 7 && route_capture != 8 &&
            route_capture != 19 && (route_capture < 20 || route_capture >= 25 + (int)ARRAY_SIZE(menu_capture_frames)))
            fail("card image route");
        if (fclose(route) || card_route < 0 || (card_route > 12 && card_route != 18) ||
            (card_route == 18 && route_capture)) fail("card route");
    }
#endif
    manual_vs = card_route == 18;
#ifdef MANUAL_VS_HARDWARE
    if (!manual_vs || !live_movie()) fail("manual VS fast paths disabled");
#endif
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
