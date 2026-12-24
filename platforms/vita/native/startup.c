#include <dolphin.h>
#include <dolphin/card.h>
#include <dolphin/db.h>
#include <dolphin/os.h>
#include <dolphin/os/OSAlarm.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#include <psp2/ctrl.h>
#include <psp2/appmgr.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <db.inc>
#include "display_copy.h"
#include "audio_startup.h"

DBInterface* __DBInterface;
enum { MemSize = 24 * 1024 * 1024, DiscSize = 1459978240 };
u8* vita_mem1;
static OSTime epoch;
static u32 first_vblank;
static FILE* disc;
static const char card_dir[] = "ux0:data/MLNAT0001-card";
static unsigned long reset_code;
static u32 progressive;

u32 OSGetProgressiveMode(void) { return progressive; }

void OSSetProgressiveMode(u32 mode)
{
    if (mode > 1) OSPanic(__FILE__, __LINE__, "invalid progressive preference");
    progressive = mode;
}

void vita_launch(int argc, char** argv)
{
    for (int i = 0; i < argc; ++i)
        if (!strcmp(argv[i], "--os-restart")) reset_code = 0x80000000;
}

unsigned long OSGetResetCode(void) { return reset_code; }

void OSResetSystem(int reset, u32 code, BOOL force_menu)
{
    if (force_menu || code || (reset != OS_RESET_RESTART && reset != OS_RESET_HOTRESET))
        OSPanic(__FILE__, __LINE__, "unsupported reset request");
    char* args[] = { "app0:eboot.bin", reset == OS_RESET_RESTART ? "--os-restart" : NULL, NULL };
    int result = sceAppMgrLoadExec(args[0], args, NULL);
    OSPanic(__FILE__, __LINE__, "LoadExec returned %d", result);
}

void OSPanic(const char* file, int line, const char* format, ...)
{
    va_list args;
    va_start(args, format);
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
    if (log) {
        fprintf(log, "NATIVE FAIL %s:%d ", file, line);
        vfprintf(log, format, args);
        fputc('\n', log);
        fclose(log);
    }
    va_end(args);
    exit(1);
}

static OSTime elapsed(void)
{
    return OSMicrosecondsToTicks(sceKernelGetProcessTimeWide());
}

void OSInit(void)
{
    if (vita_mem1) return;
    SceUID block = sceKernelAllocMemBlock("MEM1", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                                          MemSize, NULL);
    void* base;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0)
        OSPanic(__FILE__, __LINE__, "MEM1 allocation");
    vita_mem1 = base;
    memset(base, 0, MemSize);
    __DBInterface = (DBInterface*) (vita_mem1 + OS_DBINTERFACE_ADDR);
    OSBootInfo* info = base;
    info->memorySize = MemSize;
    info->arenaLo = vita_mem1 + 0x3100;
    info->arenaHi = vita_mem1 + MemSize;
    OSSetArenaLo(info->arenaLo);
    OSSetArenaHi(info->arenaHi);
    __OSBusClock = 162000000;
    __OSCoreClock = 486000000;
    time_t now = time(NULL);
    if (now == (time_t) -1) OSPanic(__FILE__, __LINE__, "RTC");
    epoch = OSSecondsToTicks((OSTime) now - 946684800) - elapsed();
}

u32 OSGetPhysicalMemSize(void) { return ((OSBootInfo*) vita_mem1)->memorySize; }
u32 OSGetConsoleSimulatedMemSize(void) { return OSGetPhysicalMemSize(); }
OSTime OSGetTime(void) { return epoch + elapsed(); }
OSTick OSGetTick(void) { return (OSTick) OSGetTime(); }

static OSTime deadline;
static BOOL enabled, initialized, delivering;

static void SetTimer(OSAlarm* alarm) { deadline = alarm->fire; }
static OSTime __OSGetSystemTime(void) { return elapsed(); }
static OSTime __OSTimeToSystemTime(OSTime time) { return time - epoch; }

#include <alarms.inc>

void OSInitAlarm(void)
{
    if (initialized) return;
    AlarmQueue.head = AlarmQueue.tail = NULL;
    enabled = initialized = TRUE;
}

// Deliver only on the game thread. A handler may cancel or rearm itself.
static void poll_alarms(void)
{
    if (!enabled || delivering) return;
    delivering = TRUE;
    while (AlarmQueue.head && elapsed() >= deadline) {
        OSAlarm* alarm = AlarmQueue.head;
        OSAlarmHandler handler = alarm->handler;
        OSCancelAlarm(alarm);
        if (alarm->period > 0) InsertAlarm(alarm, 0, handler);
        handler(alarm, NULL);
    }
    delivering = FALSE;
}

BOOL OSDisableInterrupts(void)
{
    BOOL previous = enabled;
    enabled = FALSE;
    return previous;
}

static DVDFileInfo* pending_read;
static s32 read_result;
void vita_card_dispatch(void);

static void dispatch_reads(void)
{
    while (pending_read) {
        DVDFileInfo* file = pending_read;
        pending_read = NULL;
        enabled = FALSE;
        file->callback(read_result, file);
        enabled = TRUE;
    }
}

BOOL OSRestoreInterrupts(BOOL level)
{
    BOOL previous = enabled;
    enabled = level;
    if (level) {
        enabled = FALSE;
        vita_card_dispatch();
        enabled = TRUE;
        dispatch_reads();
        vita_ar_dispatch();
        vita_audio_poll();
    }
    poll_alarms();
    return previous;
}

static VIRetraceCallback PreCB, PostCB;
#include <retrace.inc>

void VIInit(void)
{
    int count = sceDisplayGetVcount();
    if (count < 0) OSPanic(__FILE__, __LINE__, "display counter");
    first_vblank = count;
    PreCB = PostCB = NULL;
}

u32 VIGetRetraceCount(void)
{
    int count = sceDisplayGetVcount();
    if (count < 0) OSPanic(__FILE__, __LINE__, "display counter");
    return (u32) count - first_vblank;
}

void VIWaitForRetrace(void)
{
    if (sceDisplayWaitVblankStart() < 0) OSPanic(__FILE__, __LINE__, "vblank");
    u32 count = VIGetRetraceCount();
    BOOL previous = OSDisableInterrupts();
    if (PreCB) PreCB(count);
    vita_vi_latch();
    if (PostCB) PostCB(count);
    OSRestoreInterrupts(previous);
}

void __DVDFSInit(void);

void DVDInit(void)
{
    if (disc) return;
    OSBootInfo* info = (OSBootInfo*) vita_mem1;
    disc = fopen("ux0:data/GALE01.iso", "rb");
    u32 header[2];
    if (!disc || fseek(disc, 0, SEEK_END) || ftell(disc) != DiscSize ||
        fseek(disc, 0, SEEK_SET) || fread(&info->DVDDiskID, 32, 1, disc) != 1 ||
        memcmp(&info->DVDDiskID, "GALE01\0\2", 8) || fseek(disc, 0x424, SEEK_SET) ||
        fread(header, sizeof(header), 1, disc) != 1)
        OSPanic(__FILE__, __LINE__, "GALE01 Rev 2 disc");
    u32 offset = __builtin_bswap32(header[0]), size = __builtin_bswap32(header[1]);
    if (size < 12 || size > 1024 * 1024 || offset > DiscSize - size)
        OSPanic(__FILE__, __LINE__, "disc table range");
    u32* table = OSAllocFromArenaHi(size, 32);
    if (fseek(disc, offset, SEEK_SET) || fread(table, size, 1, disc) != 1)
        OSPanic(__FILE__, __LINE__, "disc table read");
    u32 count = __builtin_bswap32(table[2]);
    if (!count || count > (size - 1) / 12 || __builtin_bswap32(table[0]) >> 24 != 1)
        OSPanic(__FILE__, __LINE__, "disc root");
    for (u32 i = 0; i < count; ++i) {
        u32* entry = table + 3 * i;
        for (int j = 0; j < 3; ++j) entry[j] = __builtin_bswap32(entry[j]);
        u32 name = count * 12 + (entry[0] & 0xffffff);
        if (name >= size || !memchr((u8*) table + name, 0, size - name))
            OSPanic(__FILE__, __LINE__, "disc filename");
        if (entry[0] >> 24) {
            if (entry[1] > i || entry[2] <= i || entry[2] > count)
                OSPanic(__FILE__, __LINE__, "disc directory");
        } else if (entry[1] > DiscSize || entry[2] > DiscSize - entry[1]) {
            OSPanic(__FILE__, __LINE__, "disc file");
        }
    }
    info->FSTLocation = table;
    info->FSTMaxLength = size;
    info->arenaHi = OSGetArenaHi();
    __DVDFSInit();
}

DVDDiskID* DVDGetCurrentDiskID(void) { return &((OSBootInfo*) vita_mem1)->DVDDiskID; }

long DVDReadPrio(DVDFileInfo* file, void* dst, long length, long offset, long priority)
{
    (void) priority;
    if (!file || !dst || offset < 0 || length < 0 || (u32) offset > file->length ||
        (u32) length > OSRoundUp32B(file->length) - offset || !disc ||
        fseek(disc, file->startAddr + offset, SEEK_SET) ||
        fread(dst, 1, length, disc) != (size_t) length) return -1;
    file->cb.transferredSize = length;
    return length;
}

BOOL DVDClose(DVDFileInfo* file)
{
    if (!file || pending_read == file) return FALSE;
    file->callback = NULL;
    file->length = 0;
    return TRUE;
}

BOOL vita_dvd_pending(void)
{
    if (!disc || ferror(disc)) OSPanic(__FILE__, __LINE__, "ISO unavailable");
    BOOL previous = OSDisableInterrupts();
    OSRestoreInterrupts(previous);
    return pending_read != NULL;
}

BOOL DVDReadAsyncPrio(DVDFileInfo* file, void* dst, s32 length, s32 offset,
                      DVDCallback callback, s32 priority)
{
    if (pending_read || !file || !callback) return FALSE;
    read_result = DVDReadPrio(file, dst, length, offset, priority);
    if (read_result != length) OSPanic(__FILE__, __LINE__, "DVD read %d at %d", length, offset);
    file->callback = callback;
    pending_read = file;
    return TRUE;
}

// ARQ and AX share CPU memory on Vita, not a separate DMA cache domain.
void DCStoreRange(void* addr, u32 length)
{
    if (length && !addr) OSPanic(__FILE__, __LINE__, "invalid cache range");
    __atomic_thread_fence(__ATOMIC_RELEASE);
}

void DCInvalidateRange(void* addr, u32 length)
{
    if (length && !addr) OSPanic(__FILE__, __LINE__, "invalid cache range");
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
}

void DCFlushRangeNoSync(void* addr, u32 length) { DCStoreRange(addr, length); }

void DCFlushRange(void* addr, u32 length)
{
    DCStoreRange(addr, length);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
}

static u32 pad_spec = PAD_SPEC_5;
static OSTime sample_interval, next_sample;
static SceCtrlData sample;

void PADSetSpec(u32 spec)
{
    if (spec != PAD_SPEC_5) OSPanic(__FILE__, __LINE__, "unsupported PAD spec %u", spec);
    pad_spec = spec;
}

unsigned long PADGetSpec(void) { return pad_spec; }

void PADSetSamplingRate(unsigned long ms)
{
    if (ms > 11) OSPanic(__FILE__, __LINE__, "PAD sampling interval");
    sample_interval = OSMillisecondsToTicks(ms);
    next_sample = 0;
}

int PADReset(unsigned long mask)
{
    if (!(mask & PAD_CHAN0_BIT)) return FALSE;
    next_sample = 0;
    return sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE) >= 0;
}

BOOL PADInit(void)
{
    if (!PADReset(PAD_CHAN0_BIT))
        OSPanic(__FILE__, __LINE__, "controller sampling");
    return TRUE;
}

BOOL OSGetResetSwitchState(void)
{
    const u32 chord = SCE_CTRL_START | SCE_CTRL_SELECT | SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER;
    return (sample.buttons & chord) == chord;
}

void PADControlMotor(s32 channel, u32 command)
{
    if (channel < 0 || channel >= PAD_MAX_CONTROLLERS || command > PAD_MOTOR_STOP_HARD)
        OSPanic(__FILE__, __LINE__, "PAD motor request");
    // PADRead advertises no motor on the built-in pad, and no external pads.
    if (command == PAD_MOTOR_RUMBLE)
        OSPanic(__FILE__, __LINE__, "no controller motor");
}

static s8 axis(int value) { return value < -127 ? -127 : value > 127 ? 127 : value; }

u32 PADRead(PADStatus* pads)
{
    memset(pads, 0, sizeof(*pads) * PAD_MAX_CONTROLLERS);
    for (int i = 1; i < PAD_MAX_CONTROLLERS; ++i) pads[i].err = PAD_ERR_NO_CONTROLLER;
    OSTime now = OSGetTime();
    if (now >= next_sample) {
        if (sceCtrlPeekBufferPositive(0, &sample, 1) != 1) {
            pads->err = PAD_ERR_NOT_READY;
            return 0;
        }
        next_sample = now + sample_interval;
    }
    SceCtrlData pad = sample;
    static const struct { u32 key; u16 button; } map[] = {
        {SCE_CTRL_UP, PAD_BUTTON_UP}, {SCE_CTRL_DOWN, PAD_BUTTON_DOWN},
        {SCE_CTRL_LEFT, PAD_BUTTON_LEFT}, {SCE_CTRL_RIGHT, PAD_BUTTON_RIGHT},
        {SCE_CTRL_CROSS, PAD_BUTTON_A}, {SCE_CTRL_CIRCLE, PAD_BUTTON_B},
        {SCE_CTRL_SQUARE, PAD_BUTTON_X}, {SCE_CTRL_TRIANGLE, PAD_BUTTON_Y},
        {SCE_CTRL_LTRIGGER, PAD_TRIGGER_L}, {SCE_CTRL_RTRIGGER, PAD_TRIGGER_R},
        {SCE_CTRL_SELECT, PAD_TRIGGER_Z}, {SCE_CTRL_START, PAD_BUTTON_START},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(map); ++i)
        if (pad.buttons & map[i].key) pads->button |= map[i].button;
    pads->stickX = axis(pad.lx - 128);
    pads->stickY = axis(128 - pad.ly);
    pads->substickX = axis(pad.rx - 128);
    pads->substickY = axis(128 - pad.ry);
    pads->triggerLeft = pads->button & PAD_TRIGGER_L ? 255 : 0;
    pads->triggerRight = pads->button & PAD_TRIGGER_R ? 255 : 0;
    pads->analogA = pads->button & PAD_BUTTON_A ? 255 : 0;
    pads->analogB = pads->button & PAD_BUTTON_B ? 255 : 0;
    return 0; // The built-in controls have no rumble motor.
}

BOOL CARDProbe(long channel)
{
    struct stat st;
    return channel == 0 && !stat(card_dir, &st) && S_ISDIR(st.st_mode);
}

s32 CARDProbeEx(s32 channel, s32* size, s32* sector)
{
    if (!CARDProbe(channel)) return CARD_RESULT_NOCARD;
    if (size) *size = 64; // 8 MiB virtual card, reported in megabits.
    if (sector) *sector = 8192;
    return CARD_RESULT_READY;
}

void CARDInit(void)
{
    if ((mkdir(card_dir, 0700) && errno != EEXIST) || !CARDProbe(0))
        OSPanic(__FILE__, __LINE__, "isolated card directory");
}
