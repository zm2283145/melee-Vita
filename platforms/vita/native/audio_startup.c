#include "audio_startup.h"
#include "display_copy.h"
#include <dolphin.h>
#include <dolphin/ai.h>
#include <dolphin/ar.h>
#include <psp2/audioout.h>
#include <psp2/kernel/sysmem.h>
#ifdef VITA_MIXER
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#ifdef DIRECT_NOTICE
#include "notice.h"
struct MovieAudio movie_audio;
#endif
#endif
#include <string.h>

static ARQCallback __AR_Callback;
static u8* aram;
static u32* stack_base;
static int completion, dispatching;

const u8* vita_aram(void) { return aram; }

// Keep the Dolphin allocator's debug bounds checks active in this port.
#undef ASSERTMSGLINE
#define ASSERTMSGLINE(line, cond, msg) do { if (!(cond)) OSPanic("ar.c", line, "%s", msg); } while (0)
#define ARFree ar_free
#define ARAlloc ar_alloc
#include <aram.inc>
#undef ARAlloc
#undef ARFree

u32 ARInit(u32* stack, u32 entries)
{
    if (__AR_init_flag) return ARGetBaseAddress();
    if (!stack || !entries) OSPanic(__FILE__, __LINE__, "invalid ARAM stack");
    __AR_Size = 16 * 1024 * 1024;
    void* base;
    SceUID id = sceKernelAllocMemBlock("ARAM", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                                       __AR_Size, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0)
        OSPanic(__FILE__, __LINE__, "ARAM allocation");
    aram = base;
    memset(aram, 0, __AR_Size);
    __AR_StackPointer = ARGetBaseAddress();
    __AR_FreeBlocks = entries;
    stack_base = __AR_BlockLength = stack;
    __AR_init_flag = 1;
    return __AR_StackPointer;
}

u32 ARAlloc(u32 length)
{
    if (!aram) OSPanic(__FILE__, __LINE__, "ARAM not initialized");
    return ar_alloc(length);
}

u32 ARFree(u32* length)
{
    if (__AR_BlockLength == stack_base) OSPanic(__FILE__, __LINE__, "ARAM underflow");
    return ar_free(length);
}

void ARStartDMA(u32 type, u32 address, u32 offset, u32 length)
{
    if (!aram || completion || type > ARAM_DIR_ARAM_TO_MRAM || !address ||
        ((address | offset | length) & 31) || offset > __AR_Size || length > __AR_Size - offset)
        OSPanic(__FILE__, __LINE__, "invalid ARAM transfer");
    if (type == ARAM_DIR_MRAM_TO_ARAM)
        memcpy(aram + offset, (const void*) address, length);
    else
        memcpy((void*) address, aram + offset, length);
    completion = 1;
    vita_ar_dispatch();
}

// ARQ publishes the pending request *after* ARStartDMA. Wait for its outer
// interrupt restore, and drain successive chunks without recursive callbacks.
void vita_ar_dispatch(void)
{
    if (!completion || dispatching) return;
    BOOL previous = OSDisableInterrupts();
    if (!previous) return;
    dispatching = 1;
    while (completion) {
        completion = 0;
        if (__AR_Callback) __AR_Callback(NULL);
    }
    dispatching = 0;
    OSRestoreInterrupts(previous);
}

static int stream = -1, dsp = -1;
static int volume[2];
static u32 dsp_rate;

static void set_volume(int channel, u8 value)
{
    volume[channel] = value * SCE_AUDIO_OUT_MAX_VOL / 255;
    if (sceAudioOutSetVolume(stream, channel ? SCE_AUDIO_VOLUME_FLAG_R_CH :
                             SCE_AUDIO_VOLUME_FLAG_L_CH, volume) < 0)
        OSPanic(__FILE__, __LINE__, "stream volume");
}

void AISetStreamVolLeft(u8 value) { set_volume(0, value); }
void AISetStreamVolRight(u8 value) { set_volume(1, value); }

static void open_dsp(u32 rate)
{
    int hz = rate == AI_SAMPLERATE_32KHZ ? 32000 : 48000;
#ifdef VITA_MIXER
    int samples = VitaPacket;
#else
    int samples = 64;
#endif
    dsp = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_VOICE, samples, hz, SCE_AUDIO_OUT_MODE_STEREO);
    if (dsp < 0) OSPanic(__FILE__, __LINE__, "DSP open %d Hz: %08x", hz, dsp);
    dsp_rate = rate;
}

void AIInit(u8* stack)
{
    if (dsp >= 0) return;
    if (stack) OSPanic(__FILE__, __LINE__, "alternate AI stack unsupported");
    stream = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, 512, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (stream < 0) OSPanic(__FILE__, __LINE__, "stream open: %08x", stream);
    open_dsp(AI_SAMPLERATE_32KHZ);
    AISetStreamVolRight(0);
    AISetStreamVolLeft(0);
}

BOOL AICheckInit(void)
{
    return dsp >= 0 && stream >= 0;
}

u32 OSGetSoundMode(void)
{
    if (!AICheckInit()) OSPanic(__FILE__, __LINE__, "no stereo output");
    return OS_SOUND_MODE_STEREO;
}

#ifdef VITA_MIXER
// Only copied PCM crosses threads. Game callbacks and voice ownership stay
// on the game thread; a full queue applies backpressure rather than dropping audio.
enum { QueueSize = 6 };
static struct {
    SceUID thread, free, ready;
    unsigned write, queued;
    struct { s16 pcm[VitaPacket * 2]; int stop, movie, menu; } slots[QueueSize];
} output;

int vita_audio_full(void)
{
    unsigned limit = 4;
#ifdef DIRECT_NOTICE
    if ((menu_active && card_route == 3) || live_lottery()) limit = QueueSize;
#endif
    return __atomic_load_n(&output.queued, __ATOMIC_ACQUIRE) >= limit;
}

#ifdef DIRECT_NOTICE
static struct MenuAudio menu_pcm;

unsigned vita_audio_lead_us(void)
{
    return ((menu_active && card_route == 3) || live_lottery()) ? (QueueSize - 1) * 10000 : 0;
}

void vita_menu_audio_sample(struct MenuAudio* sample)
{
#define TAKE(field) sample->field = __atomic_exchange_n(&menu_pcm.field, 0, __ATOMIC_RELAXED)
    TAKE(blocks);
    TAKE(silent);
    TAKE(clipped);
    TAKE(peak);
    TAKE(late);
    TAKE(max_gap_us);
    TAKE(starved);
    TAKE(max_wait_us);
#undef TAKE
}

static void maximum(unsigned* value, unsigned n)
{
    unsigned old = __atomic_load_n(value, __ATOMIC_RELAXED);
    while (n > old && !__atomic_compare_exchange_n(value, &old, n, false,
                                                   __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
}

static void measure_pcm(const s16* pcm, unsigned wait, unsigned gap)
{
    unsigned peak = 0, clipped = 0;
    for (unsigned i = 0; i < VitaPacket * 2; ++i) {
        unsigned level = pcm[i] < 0 ? -pcm[i] : pcm[i];
        if (level > peak) peak = level;
        clipped += pcm[i] == -32768 || pcm[i] == 32767;
    }
    __atomic_add_fetch(&menu_pcm.blocks, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&menu_pcm.silent, !peak, __ATOMIC_RELAXED);
    __atomic_add_fetch(&menu_pcm.clipped, clipped, __ATOMIC_RELAXED);
    __atomic_add_fetch(&menu_pcm.late, gap > 15000, __ATOMIC_RELAXED);
    __atomic_add_fetch(&menu_pcm.starved, wait > 10000, __ATOMIC_RELAXED);
    maximum(&menu_pcm.peak, peak);
    maximum(&menu_pcm.max_gap_us, gap);
    maximum(&menu_pcm.max_wait_us, wait);
}
#endif

static int output_thread(SceSize size, void* args)
{
#ifdef DIRECT_NOTICE
    u64 previous = 0;
#endif
    for (unsigned i = 0; ; i = (i + 1) % QueueSize) {
#ifdef DIRECT_NOTICE
        u64 start = sceKernelGetProcessTimeWide();
#endif
        if (sceKernelWaitSema(output.ready, 1, NULL) < 0)
            OSPanic(__FILE__, __LINE__, "audio queue wait");
        if (output.slots[i].stop) return 0;
#ifdef DIRECT_NOTICE
        unsigned wait = sceKernelGetProcessTimeWide() - start;
#endif
        if (sceAudioOutOutput(dsp, output.slots[i].pcm) < 0)
            OSPanic(__FILE__, __LINE__, "Vita PCM output");
#ifdef DIRECT_NOTICE
        if (output.slots[i].menu) {
            u64 now = sceKernelGetProcessTimeWide();
            measure_pcm(output.slots[i].pcm, wait, previous ? now - previous : 0);
            previous = now;
        } else {
            previous = 0;
        }
        if (output.slots[i].movie) {
            struct MovieAudio* a = &movie_audio;
            u64 now = sceKernelGetProcessTimeWide();
            if (!a->blocks) a->first = now;
            else if (now - a->last > a->max_gap_us) a->max_gap_us = now - a->last;
            ++a->blocks;
            a->last = now;
            unsigned j = 0;
            while (j < VitaPacket * 2 && !output.slots[i].pcm[j]) ++j;
            if (j < VitaPacket * 2) {
                ++a->nonzero;
                a->last_nonzero = now;
                a->silent = 0;
            } else if (++a->silent > a->longest_silence) a->longest_silence = a->silent;
        }
#endif
        __atomic_sub_fetch(&output.queued, 1, __ATOMIC_RELEASE);
        if (sceKernelSignalSema(output.free, 1) < 0)
            OSPanic(__FILE__, __LINE__, "audio queue release");
    }

}

int vita_cpu3, vita_pcm_mask, vita_pcm_set, vita_pcm_read;

static SceUID new_worker(void)
{
    return sceKernelCreateThread("Vita PCM", output_thread, 0x10000100, 0x10000, 0, 0, NULL);
}

static SceUID pcm_worker(void)
{
    SceUID id = new_worker();
    if (id < 0) return id;
    vita_pcm_mask = sceKernelGetThreadCpuAffinityMask(id);
    if (!vita_cpu3 || vita_pcm_mask < 0) return id;
    vita_pcm_set = sceKernelChangeThreadCpuAffinityMask(id, SCE_KERNEL_CPU_MASK_SYSTEM);
    vita_pcm_read = sceKernelGetThreadCpuAffinityMask(id);
    if (vita_pcm_set >= 0 && vita_pcm_read == SCE_KERNEL_CPU_MASK_SYSTEM) {
        vita_pcm_mask = vita_pcm_read;
        return id;
    }
    // A fresh dormant thread gets the scheduler default even if the setter misreported.
    if (sceKernelDeleteThread(id) < 0) OSPanic(__FILE__, __LINE__, "PCM affinity cleanup");
    id = new_worker();
    if (id >= 0) vita_pcm_mask = sceKernelGetThreadCpuAffinityMask(id);
    return id;
}

static void enqueue(const s16* samples)
{
    if (sceKernelWaitSema(output.free, 1, NULL) < 0)
        OSPanic(__FILE__, __LINE__, "audio backpressure");
    unsigned i = output.write;
    output.slots[i].stop = !samples;
    if (samples) {
#ifdef DIRECT_NOTICE
        output.slots[i].movie = movie_draws != 0;
        output.slots[i].menu = (menu_active && card_route == 3) || live_lottery();
#endif
        memcpy(output.slots[i].pcm, samples, sizeof(output.slots[i].pcm));
        __atomic_add_fetch(&output.queued, 1, __ATOMIC_RELEASE);
    }
    output.write = (i + 1) % QueueSize;
    if (sceKernelSignalSema(output.ready, 1) < 0)
        OSPanic(__FILE__, __LINE__, "audio queue signal");
}

void vita_audio_drain(void)
{
    if (!output.thread) return;
    enqueue(NULL);
    int status;
    if (sceKernelWaitThreadEnd(output.thread, &status, NULL) < 0 || status ||
        sceKernelDeleteThread(output.thread) < 0 || sceKernelDeleteSema(output.ready) < 0 ||
        sceKernelDeleteSema(output.free) < 0)
        OSPanic(__FILE__, __LINE__, "audio worker shutdown");
    output.thread = 0;
}
#endif

void vita_audio_submit(const s16* samples)
{
    MARK(start);
#ifdef VITA_MIXER
    if (!output.thread) {
        output.write = 0;
        output.free = sceKernelCreateSema("PCM space", 0, QueueSize, QueueSize, NULL);
        output.ready = sceKernelCreateSema("PCM ready", 0, 0, QueueSize, NULL);
        output.thread = pcm_worker();
        if (output.free < 0 || output.ready < 0 || output.thread < 0 ||
            sceKernelStartThread(output.thread, 0, NULL) < 0)
            OSPanic(__FILE__, __LINE__, "audio worker startup");
    }
    enqueue(samples);
#else
    if (sceAudioOutOutput(dsp, samples) < 0)
        OSPanic(__FILE__, __LINE__, "AX audio output");
#endif
    CHARGE(output, start);
}

void AISetDSPSampleRate(u32 rate)
{
    if (rate != AI_SAMPLERATE_32KHZ && rate != AI_SAMPLERATE_48KHZ)
        OSPanic(__FILE__, __LINE__, "invalid DSP rate %u", rate);
    if (dsp < 0) OSPanic(__FILE__, __LINE__, "DSP port closed");
    if (rate == dsp_rate) return;
#ifdef VITA_MIXER
    vita_audio_drain();
#endif
    // Stock Vita3K rejects switching back to 32 kHz via SetConfig.
    if (sceAudioOutReleasePort(dsp) < 0) OSPanic(__FILE__, __LINE__, "DSP release");
    open_dsp(rate);
}

u32 AIGetDSPSampleRate(void)
{
    if (dsp < 0) OSPanic(__FILE__, __LINE__, "DSP port closed");
    return dsp_rate;
}

void AIReset(void)
{
    if (dsp < 0) return;
#ifdef VITA_MIXER
    AIStopDMA();
#endif
    if (sceAudioOutReleasePort(dsp) < 0 || sceAudioOutReleasePort(stream) < 0)
        OSPanic(__FILE__, __LINE__, "audio port release");
    dsp = stream = -1;
}
