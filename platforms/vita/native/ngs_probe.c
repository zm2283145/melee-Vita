/* Standalone PCM comparison. No game data, audio port or gameplay callbacks. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <psp2/ngs.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include "match/ax_native.c"

enum { Voices = 8, Frames = 256, Rounds = 100 };
static FILE* log_file;
static AXPB voices[AX_MAX_VOICES];
static AXSPB studio;
static u8 aram[2][2560 * 2];
static s16 pcm[2][3840] __attribute__((aligned(64)));
static s16 output[Frames * 2] __attribute__((aligned(64)));

AXPB* __AXGetPBs(void) { return voices; }
u32 __AXGetStudio(void) { return (u32)&studio; }
u32 ARGetSize(void) { return sizeof(aram); }
const u8* vita_aram(void) { return &aram[0][0]; }

static void fail(const char* what, unsigned code)
{
    fprintf(log_file, "FAIL %s %08x\n", what, code);
    fclose(log_file);
    exit(1);
}

void OSPanic(const char* file, int line, const char* msg, ...)
{
    (void)file;
    fail(msg, line);
    __builtin_unreachable();
}

#define CHECK(call) do { int rc = (call); if (rc) fail(#call, rc); } while (0)

/* VitaSDK exposes the lock but not the PCM layout. See Vita3K
 * vita3k/ngs/include/ngs/modules/player.h. Check the live size before use. */
typedef struct {
    SceNgsParamsDescriptor descriptor;
    struct {
        const s16* samples;
        int bytes;
        short loops, next;
    } buffers[4];
    float frequency, scalar;
    int lead, limit, start;
    signed char channels, map[2], format, reserved, first, pad[2];
} Player;
_Static_assert(sizeof(Player) == 84, "NGS PCM parameter layout");

static SceNgsHSynSystem synth;

static SceNgsHRack rack(const SceNgsVoiceDefinition* def, int count, int channels)
{
    SceNgsRackDescription desc = { def, count, channels, Voices, 1, NULL };
    SceNgsBufferInfo mem = { 0 };
    SceNgsHRack result;
    CHECK(sceNgsRackGetRequiredMemorySize(synth, &desc, &mem.size));
    mem.data = memalign(64, mem.size);
    if (!mem.data) fail("rack allocation", mem.size);
    CHECK(sceNgsRackInit(synth, &mem, &desc, &result));
    return result;
}

static SceNgsHVoice init_voice(SceNgsHRack rack_id, int index)
{
    SceNgsHVoice voice;
    CHECK(sceNgsRackGetVoiceHandle(rack_id, index, &voice));
    CHECK(sceNgsVoiceInit(voice, NULL, SCE_NGS_VOICE_INIT_ALL));
    return voice;
}

static void play(SceNgsHVoice voice, SceNgsHVoice master, int side)
{
    SceNgsModuleID module = 0;
    SceNgsBufferInfo block = { 0 };
    CHECK(sceNgsVoiceGetModuleType(voice, 0, &module));
    CHECK(sceNgsVoiceLockParams(voice, 0, module, &block));
    if (!block.data || block.size != sizeof(Player)) fail("player size", block.size);
    Player* p = block.data;
    /* Firmware returns a versioned interface ID, not just the module ID. */
    SceNgsParamsID interface = p->descriptor.id;
    *p = (Player){
        .descriptor = { interface, sizeof(Player) },
        .buffers = { { pcm[side], sizeof(pcm[side]), -1, -1 } },
        .frequency = 48000, .scalar = 1, .channels = 1
    };
    int result = sceNgsVoiceUnlockParams(voice, 0);
    if (result == (int)SCE_NGS_ERROR_PARAM_OUT_OF_RANGE) {
        char reason[128] = { 0 };
        CHECK(sceNgsVoiceGetParamsOutOfRange(voice, 0, reason));
        fprintf(log_file, "player %.127s\n", reason);
    }
    if (result) fail("player unlock", result);
    SceNgsPatchSetupInfo route = { voice, 0, 0, master, 0 };
    SceNgsHPatch patch;
    CHECK(sceNgsPatchCreateRouting(&route, &patch));
    SceNgsVolumeMatrix gains = { 0 };
    gains.matrix[0][side] = 0.5f;
    CHECK(sceNgsVoicePatchSetVolumesMatrix(patch, &gains));
    CHECK(sceNgsVoicePlay(voice));
}

static void check_pcm(const char* name, int frames, int rate)
{
    for (int ch = 0; ch < 2; ++ch) {
        int changes = 0, peak = 0, bad = 0;
        int half = rate / (1000 << ch);
        int level = abs(output[ch]);
        for (int i = 0; i < frames; ++i) {
            int value = output[2*i + ch];
            if (i && (value < 0) != (output[2*i + ch - 2] < 0)) ++changes;
            if (abs(value) > peak) peak = abs(value);
            if (abs(abs(value) - level) > 8 ||
                (i >= half && abs(value + output[2*(i-half) + ch]) > 8)) ++bad;
        }
        fprintf(log_file, "%s ch=%d peak=%d transitions=%d bad=%d\n",
                name, ch, peak, changes, bad);
        /* Vita3K expands mono to stereo with -3 dB per channel. */
        if (bad || (abs(peak - 8192) > 8 &&
                    !(rate == 48000 && abs(peak - 5793) <= 8))) fail("stereo PCM", ch);
    }
}

static void clocks(void)
{
    fprintf(log_file, "clocks=%d/%d/%d/%d\n", scePowerGetArmClockFrequency(),
            scePowerGetGpuClockFrequency(), scePowerGetBusClockFrequency(),
            scePowerGetGpuXbarClockFrequency());
}

int main(void)
{
    log_file = fopen("ux0:data/ngs-pcm-probe.log", "w");
    if (!log_file) return 1;
    setvbuf(log_file, NULL, _IONBF, 0);
    clocks();
    for (int ch = 0; ch < 2; ++ch) {
        for (int i = 0; i < 3840; ++i)
            pcm[ch][i] = (i / (48 >> ch)) & 1 ? -4096 : 4096;
        for (int i = 0; i < 2560; ++i) {
            aram[ch][2*i] = (i / (32 >> ch)) & 1 ? 0xf0 : 0x10;
            aram[ch][2*i+1] = 0;
        }
    }
    for (int i = 0; i < Voices; ++i) {
        AXPB* v = &voices[i];
        v->state = v->addr.loopFlag = 1;
        v->addr.format = 10;
        v->srcSelect = 2;
        v->adpcm.gain = 0x800;
        v->ve.currentVolume = 0x8000;
        v->addr.loopAddressLo = v->addr.currentAddressLo = (i & 1) * 2560;
        v->addr.endAddressLo = v->addr.loopAddressLo + 2559;
        if (i & 1) v->mix.vR = 0x4000;
        else v->mix.vL = 0x4000;
    }
    long* dry[2] = { NULL, NULL };
    stereo_frame(output, dry, dry);
    check_pcm("AX", Samples, 32000);
    u64 start = sceKernelGetProcessTimeWide();
    for (int i = 0; i < Rounds * 16; ++i) stereo_frame(output, dry, dry);
    fprintf(log_file, "AX 8000ms us=%llu\n", (unsigned long long)(sceKernelGetProcessTimeWide() - start));
    check_pcm("AX", Samples, 32000);
    clocks();
    CHECK(sceSysmoduleLoadModule(SCE_SYSMODULE_NGS));
    SceNgsSystemInitParams params = { 2, Voices + 1, Frames, 48000, 0 };
    SceSize size = 0;
    CHECK(sceNgsSystemGetRequiredMemorySize(&params, &size));
    void* memory = memalign(64, size);
    if (!memory) fail("system allocation", size);
    CHECK(sceNgsSystemInit(memory, size, &params, &synth));
    SceNgsHRack bus = rack(sceNgsVoiceDefGetMasterBuss(), 1, 2);
    SceNgsHRack players = rack(sceNgsVoiceDefGetSimpleVoice(), Voices, 1);
    SceNgsHVoice master = init_voice(bus, 0);
    CHECK(sceNgsVoicePlay(master));
    for (int i = 0; i < Voices; ++i) play(init_voice(players, i), master, i & 1);
    memset(output, 0, sizeof(output));
    for (int i = 0; i < 16; ++i) {
        CHECK(sceNgsSystemUpdate(synth));
        CHECK(sceNgsVoiceGetStateData(master, 1, output, sizeof(output)));
        if (i == 1 || i == 15) check_pcm("NGS", Frames, 48000);
    }
    start = sceKernelGetProcessTimeWide();
    for (int i = 0; i < Rounds * 15; ++i) {
        CHECK(sceNgsSystemUpdate(synth));
        CHECK(sceNgsVoiceGetStateData(master, 1, output, sizeof(output)));
    }
    fprintf(log_file, "NGS 8000ms us=%llu\n", (unsigned long long)(sceKernelGetProcessTimeWide() - start));
    check_pcm("NGS", Frames, 48000);
    clocks();
    CHECK(sceNgsRackRelease(players, NULL));
    CHECK(sceNgsRackRelease(bus, NULL));
    CHECK(sceNgsSystemRelease(synth));
    CHECK(sceSysmoduleUnloadModule(SCE_SYSMODULE_NGS));
    fprintf(log_file, "PASS\n");
    return fclose(log_file) != 0;
}
