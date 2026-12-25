#include <dolphin.h>
#include <dolphin/ax.h>
#include <dolphin/ai.h>
#include <dolphin/ar.h>
#include <__ax.h>
#include "audio_startup.h"
#include "display_copy.h"
#include <psp2/kernel/processmgr.h>
#include <string.h>

enum { Samples = 160 };
_Static_assert(sizeof(AXPB) == 0xc0, "AX parameter block stride");

#ifdef VITA_MIXER
enum { PortSamples = VitaPacket };
static uint64_t next_block;
static void (*frame_callback)(void);
static s16 buffers[2][Samples * 2];
u32 __AXClMode;
#else
enum { PortSamples = 64 };
static DSPTaskInfo* bound;
static DSPTaskInfo* active;
static BOOL initialized, address_pending, busy;
static AIDCallback callback;
static OSTime deadline;
#endif
static BOOL running, polling;
static const s16* dma;
static const s16* last;
static u32 frames;
static s16 packet[PortSamples * 2];
static unsigned filled;
#ifdef DIRECT_NOTICE
unsigned bank_pairs;
unsigned stream_wraps, stream_stops;
static u32 stream_base;
static struct { u32 stride, end; } stream_blocks[3];

void vita_stream_packet(u32 base, u32 index, u32 bytes, u32 end)
{
    if (index >= 3 || base > ARGetSize() - 0x30000 || end >= bytes)
        OSPanic(__FILE__, __LINE__, "stereo HPS packet bounds");
    stream_base = base * 2;
    stream_blocks[index].stride = bytes;
    stream_blocks[index].end = end;
}

static int stream_address(u32 pos)
{
    return stream_base && pos - stream_base < 0x60000;
}

static u32 stream_end(u32 pos)
{
    u32 index = (pos - stream_base) >> 17;
    u32 start = stream_base + (index << 17);
    u32 stride = stream_blocks[index].stride;
    if (!stride || pos - start >= 2 * stride)
        OSPanic(__FILE__, __LINE__, "HPS channel bounds");
    return start + (pos - start >= stride ? stride : 0) + stream_blocks[index].end;
}
#endif

static u32 pair(u16 hi, u16 lo) { return ((u32) hi << 16) | lo; }

static s16 clip(int value)
{
    return value < -32768 ? -32768 : value > 32767 ? 32767 : value;
}

static s16 bank_sample(AXPB* pb, const u8* data, u32* pos, u32* end, u32 loop)
{
    AXPBADPCM* decoder = &pb->adpcm;
    if (!(*pos & 15)) {
        decoder->pred_scale = data[*pos >> 1];
        *pos += 2;
    }
    if (*pos > *end || (*pos & 15) < 2 || decoder->pred_scale >= 128)
        OSPanic(__FILE__, __LINE__, "invalid bank frame %x/%x scale=%x", *pos, *end, decoder->pred_scale);
    unsigned predictor = decoder->pred_scale >> 4;
    int scale = 1 << (decoder->pred_scale & 15);
    u8 byte = data[*pos >> 1];
    int delta = (*pos & 1) ? byte & 15 : byte >> 4;
    if (delta >= 8) delta -= 16;
    s64 value = (s64)delta * scale * 2048 + 1024 +
                (s64)(s16)decoder->a[predictor][0] * (s16)decoder->yn1 +
                (s64)(s16)decoder->a[predictor][1] * (s16)decoder->yn2;
    s16 sample = clip(value >> 11);
    decoder->yn2 = decoder->yn1;
    decoder->yn1 = sample;
    if ((*pos)++ == *end) {
#ifdef DIRECT_NOTICE
        if (stream_address(*end)) {
            ++stream_wraps;
            stream_stops += !pb->addr.loopFlag;
            // A 5 ms mix block can straddle a ring transition before the
            // original master clock has updated the voice's end address.
            if (pb->addr.loopFlag && stream_address(loop)) *end = stream_end(loop);
        }
#endif
        if (!pb->addr.loopFlag) {
            // Until the synth retires this voice it still polls the packet
            // index. A non-looping voice has no valid next packet.
            *pos = *end;
            pb->state = 0;
        } else {
            *pos = loop;
            decoder->pred_scale = pb->adpcmLoop.loop_pred_scale;
            decoder->yn1 = pb->adpcmLoop.loop_yn1;
            decoder->yn2 = pb->adpcmLoop.loop_yn2;
        }
    }
    return sample;
}

static void mix(AXPB* pb, s32* stereo, long* aux[2])
{
    AXPBADDR* a = &pb->addr;
    for (int i = 0; i < 5; ++i)
        if (pb->update.updNum[i]) OSPanic(__FILE__, __LINE__, "AX subframe update");
    if (!pb->state) return;
    int bank = a->format == 0 && !pb->adpcm.gain && pb->srcSelect == 0;
    int pcm = a->format == 10 && pb->adpcm.gain == 0x800 && pb->srcSelect == 2;
    AXPBITD* itd = &pb->itd;
    if (pb->state != 1 || (!pcm && !bank) || itd->flag > 1 || pb->fir.numCoefs ||
        (pb->mixerCtrl & ~3) || pb->type)
        OSPanic(__FILE__, __LINE__, "voice fmt=%u src=%u mix=%u gain=%u state=%u type=%u itd=%u fir=%u",
                a->format, pb->srcSelect, pb->mixerCtrl, pb->adpcm.gain, pb->state,
                pb->type, pb->itd.flag, pb->fir.numCoefs);
    u32 pos = pair(a->currentAddressHi, a->currentAddressLo);
    u32 end = pair(a->endAddressHi, a->endAddressLo);
    u32 loop = pair(a->loopAddressHi, a->loopAddressLo);
    u32 ratio = pair(pb->src.ratioHi, pb->src.ratioLo);
#ifdef DIRECT_NOTICE
    if (bank && stream_address(pos)) end = stream_end(pos);
#endif
    if (pos > end || end >= (bank ? ARGetSize() * 2 : ARGetSize() / 2) ||
        (a->loopFlag && (bank ? loop >= ARGetSize() * 2 : loop > end)) ||
        (bank && (!ratio || ratio > 0x40000)))
        OSPanic(__FILE__, __LINE__, "voice range %x/%x ratio=%x", pos, end, ratio);
    const u8* data = vita_aram();
    AXPBITDBUFFER* delay = (AXPBITDBUFFER*)pair(itd->bufferHi, itd->bufferLo);
    if (itd->flag && (!delay || itd->shiftL >= 32 || itd->shiftR >= 32 ||
                      itd->targetShiftL >= 32 || itd->targetShiftR >= 32))
        OSPanic(__FILE__, __LINE__, "invalid stereo delay");
    for (int i = 0; i < Samples; ++i) {
        s16 sample;
        if (bank) {
            // Linear pitch conversion retains phase and history between packets.
            u32 phase = pb->src.currentAddressFrac + ratio;
            u16* history = pb->src.last_samples;
            while (phase >= 65536 && pb->state) {
                history[0] = history[1];
                history[1] = bank_sample(pb, data, &pos, &end, loop);
                phase -= 65536;
            }
            pb->src.currentAddressFrac = phase;
            sample = !pb->state ? (s16)history[1] :
                     (s16)history[0] + (((s64)(s16)history[1] - (s16)history[0]) * phase >> 16);
        } else {
            sample = (s16) ((data[2 * pos] << 8) | data[2 * pos + 1]);
        }
        int value = clip((sample * pb->ve.currentVolume) >> 15);
        pb->ve.currentVolume += pb->ve.currentDelta;
        int left = value, right = value;
        if (itd->flag) {
            // A 160-sample packet spans exactly five turns of the delay line.
            delay->data[i & 31] = value;
            int l = itd->shiftL + (itd->targetShiftL - itd->shiftL) * (i + 1) / Samples;
            int r = itd->shiftR + (itd->targetShiftR - itd->shiftR) * (i + 1) / Samples;
            left = delay->data[(i - l) & 31];
            right = delay->data[(i - r) & 31];
        }
        pb->dpop.aL = clip((left * pb->mix.vL) >> 15);
        pb->dpop.aR = clip((right * pb->mix.vR) >> 15);
#ifdef DIRECT_NOTICE
        if (bank && (pb->dpop.aL || pb->dpop.aR)) ++bank_pairs;
#endif
        stereo[2 * i] += pb->dpop.aL;
        stereo[2 * i + 1] += pb->dpop.aR;
        if (aux[0]) {
            aux[0][i] += (left * pb->mix.vAuxAL) >> 15;
            aux[0][Samples + i] += (right * pb->mix.vAuxAR) >> 15;
        }
        if (aux[1]) {
            aux[1][i] += (left * pb->mix.vAuxBL) >> 15;
            aux[1][Samples + i] += (right * pb->mix.vAuxBR) >> 15;
        }
        if (bank) {
            if (!pb->state) break;
        } else if (pos == end) {
            pos = loop;
            if (!a->loopFlag) {
                pb->state = 0;
                break;
            }
        } else {
            ++pos;
        }
    }
    if (itd->flag) {
        itd->shiftL = itd->targetShiftL;
        itd->shiftR = itd->targetShiftR;
        if (!pb->state) memset(delay, 0, sizeof(*delay));
    }
    a->currentAddressHi = pos >> 16;
    a->currentAddressLo = pos;
}

static void stereo_frame(s16* out, long* aux[2], long* returns[2])
{
    AXPB* voices = __AXGetPBs();
    AXSPB* studio = (AXSPB*) __AXGetStudio();
    s32 stereo[Samples * 2];
    s32 left, right;
    memcpy(&left, &studio->dpopLHi, sizeof(left));
    memcpy(&right, &studio->dpopRHi, sizeof(right));
    for (int i = 0; i < Samples; ++i) {
        stereo[2 * i] = left + i * studio->dpopLDelta;
        stereo[2 * i + 1] = right + i * studio->dpopRDelta;
    }
    for (int i = 0; i < AX_MAX_VOICES; ++i) mix(&voices[i], stereo, aux);
    for (int bus = 0; bus < 2; ++bus) {
        if (!returns[bus]) continue;
        for (int i = 0; i < Samples; ++i) {
            stereo[2 * i] += returns[bus][i];
            stereo[2 * i + 1] += returns[bus][Samples + i];
        }
    }
    for (int i = 0; i < Samples * 2; ++i) out[i] = clip(stereo[i]);
    last = out;
    ++frames;
}

#ifdef VITA_MIXER
static long* sends[2];
static long* returns[2];

static void route(void)
{
    u32 src[2], dst[2];
    __AXGetAuxAInput(&src[0]);
    __AXGetAuxBInput(&src[1]);
    __AXGetAuxAOutput(&dst[0]);
    __AXGetAuxBOutput(&dst[1]);
    for (int i = 0; i < 2; ++i) {
        sends[i] = (long*)src[i];
        returns[i] = src[i] ? (long*)dst[i] : NULL;
    }
}

// Retain the source voice-stealing threshold for stereo and enabled aux buses.
u32 __AXGetCommandListCycles(void)
{
    return 0x1A9 + 0x2E44 + 0x546 + 0x2710 + 2 + 0xDED * (!!sends[0] + !!sends[1]);
}

void AXRegisterCallback(void (*cb)(void)) { frame_callback = cb; }

void __AXOutInit(void)
{
    if (running || !AICheckInit() || !vita_aram()) OSPanic(__FILE__, __LINE__, "mixer startup");
    frames = filled = 0;
    last = NULL;
    frame_callback = NULL;
    route();
    next_block = sceKernelGetProcessTimeWide() + 5000;
    running = TRUE;
}

void __AXOutQuit(void)
{
    AIStopDMA();
    frame_callback = NULL;
}

static void render_block(void)
{
    if (__AXClMode) OSPanic(__FILE__, __LINE__, "unsupported audio layout");
    __AXSyncPBs(0);
    __AXPrintStudio();
    for (int i = 0; i < 2; ++i)
        if (sends[i]) memset(sends[i], 0, Samples * 3 * sizeof(long));
    stereo_frame(buffers[frames & 1], sends, returns);
    __AXServiceCallbackStack();
    __AXProcessAux();
    if (frame_callback) frame_callback();
    route();
    dma = last;
}
#else
// Reference target only: AXCL's default stereo list.
static void execute(const u16* cl)
{
    AXPB* voices = __AXGetPBs();
    AXSPB* studio = (AXSPB*) __AXGetStudio();
    if (!cl || cl[0] != 0 || pair(cl[1], cl[2]) != (u32) studio ||
        cl[3] != 7 || cl[6] != 2 || pair(cl[7], cl[8]) != (u32) voices ||
        cl[9] != 3) OSPanic(__FILE__, __LINE__, "unsupported AX list");
    s32* surround = (s32*) pair(cl[4], cl[5]);
    long* aux[2] = { NULL, NULL };
    long* returns[2] = { NULL, NULL };
    const u16* cmd = cl + 10;
    for (int bus = 0; bus < 2; ++bus) {
        if (*cmd != 4 + bus) continue;
        aux[bus] = (long*) pair(cmd[1], cmd[2]);
        returns[bus] = (long*) pair(cmd[3], cmd[4]);
        memset(aux[bus], 0, Samples * 3 * sizeof(long));
        cmd += 5;
    }
    if (*cmd != 14 || pair(cmd[1], cmd[2]) != (u32) surround || cmd[5] != 15)
        OSPanic(__FILE__, __LINE__, "unsupported AX output");
    s16* out = (s16*) pair(cmd[3], cmd[4]);
    for (int i = 0; i < Samples; ++i)
        if (surround[i]) OSPanic(__FILE__, __LINE__, "AX surround");
    stereo_frame(out, aux, returns);
}

void vita_ax_bind(DSPTaskInfo* task)
{
    if (bound || !task) OSPanic(__FILE__, __LINE__, "AX binding");
    bound = task;
}

BOOL DSPCheckInit(void) { return initialized; }

void DSPInit(void)
{
    if (!AICheckInit() || !vita_aram()) OSPanic(__FILE__, __LINE__, "AX devices");
    initialized = TRUE;
    frames = filled = 0;
    last = NULL;
}

DSPTaskInfo* DSPAddTask(DSPTaskInfo* task)
{
    if (!initialized || active || !task || task != bound || !task->init_cb ||
        !task->res_cb || !task->dram_mmem_addr || task->dram_length != 0x2000 ||
        task->dsp_init_vector != 0x10 || task->dsp_resume_vector != 0x30)
        OSPanic(__FILE__, __LINE__, "invalid AX task");
    memset(task->dram_mmem_addr, 0, task->dram_length);
    active = task;
    task->state = 1;
    task->flags = 1;
    task->init_cb(task);
    return task;
}

DSPTaskInfo* DSPAssertTask(DSPTaskInfo* task)
{
    if (!active || task != active || !busy) OSPanic(__FILE__, __LINE__, "AX scheduling");
    return active;
}

u32 DSPCheckMailToDSP(void) { return busy; }

void DSPSendMailToDSP(u32 mail)
{
    if (!active || busy) OSPanic(__FILE__, __LINE__, "AX task unavailable");
    if (!address_pending) {
        if (mail != 0xBABE0180) OSPanic(__FILE__, __LINE__, "AX mailbox header");
        address_pending = TRUE;
        return;
    }
    address_pending = FALSE;
    busy = TRUE;
    execute((const u16*) mail);
    busy = FALSE;
    active->res_cb(active);
}

AIDCallback AIRegisterDMACallback(AIDCallback next)
{
    AIDCallback old = callback;
    callback = next;
    return old;
}

void AIInitDMA(u32 address, u32 bytes)
{
    if (!address || bytes != Samples * 4) OSPanic(__FILE__, __LINE__, "AX DMA buffer");
    dma = (const s16*) address;
}
#endif

static void submit(void)
{
    if (AIGetDSPSampleRate() != AI_SAMPLERATE_32KHZ)
        OSPanic(__FILE__, __LINE__, "AX DMA rate");
    for (int i = 0; i < Samples * 2; ++i) {
        packet[filled++] = dma[i];
        if (filled == PortSamples * 2) {
            vita_audio_submit(packet);
            filled = 0;
        }
    }
}

#ifndef VITA_MIXER
void AIStartDMA(void)
{
    if (!active || !dma || !callback || running) OSPanic(__FILE__, __LINE__, "AX DMA start");
    deadline = OSGetTime() + OSMillisecondsToTicks(5);
    submit();
    running = TRUE;
}
#endif

void AIStopDMA(void)
{
    running = FALSE;
    if (filled) {
        memset(packet + filled, 0, sizeof(packet) - filled * sizeof(s16));
        vita_audio_submit(packet);
        filled = 0;
    }
    dma = NULL;
#ifdef VITA_MIXER
    vita_audio_drain();
#endif
}

void vita_audio_poll(void)
{
    if (!running || polling) return;
#ifdef VITA_MIXER
    // Defer work, without advancing the clock, while the device owns all slots.
    unsigned lead = 0;
#ifdef DIRECT_NOTICE
    // Keep callbacks on the game thread, but cover a slow menu render before
    // it blocks that thread. Never skip or repeat a mixer block.
    lead = vita_audio_lead_us();
#endif
    if (sceKernelGetProcessTimeWide() + lead < next_block || vita_audio_full()) return;
#else
    if (OSGetTime() < deadline) return;
#endif
    MARK(audio);
    polling = TRUE;
    BOOL level = OSDisableInterrupts();
    if (level) {
#ifdef VITA_MIXER
        next_block += 5000;
        render_block();
#else
        deadline += OSMillisecondsToTicks(5);
        callback();
        if (dma != last) OSPanic(__FILE__, __LINE__, "AX buffer rotation");
#endif
        submit();
    }
    OSRestoreInterrupts(level);
    polling = FALSE;
    CHARGE(audio, audio);
}

#ifdef DIRECT_NOTICE
void vita_audio_refill(void)
{
    // One poll produces at most 5 ms. Catch up at a frame boundary, never
    // inside an interrupt callback or beyond one queue's worth of work.
    for (unsigned i = 0; i < 1 + vita_audio_lead_us() / 5000; ++i) {
        unsigned before = frames;
        vita_audio_poll();
        if (frames == before) break;
    }
}
#endif

u32 vita_audio_frames(void) { return frames; }
const s16* vita_audio_last(void) { return last; }
