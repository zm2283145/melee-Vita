#include <dolphin.h>
#include <dolphin/card.h>
#include <dolphin/db.h>
#include <dolphin/os.h>
#include <dolphin/os/OSAlarm.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#pragma push_macro("TRUE")
#pragma push_macro("FALSE")
#include <sysdolphin/baselib/sislib_font.h>
#pragma pop_macro("FALSE")
#pragma pop_macro("TRUE")
#include <psp2/ctrl.h>
#include <psp2/appmgr.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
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
#ifdef DIRECT_NOTICE
#include "notice.h"
#include <psp2/kernel/threadmgr.h>
#endif

DBInterface* __DBInterface;
enum { MemSize = 24 * 1024 * 1024, DiscSize = 1459978240 };
u8* vita_mem1;
static OSTime epoch;
static u32 first_vblank;
static SceUID disc = -1;
static const char* disc_path = "ux0:data/GALE01.iso";
#ifdef DIRECT_NOTICE
extern bool manual_profile;
#define card_dir (manual_profile ? "ux0:data/MLNAT0001-test" : "ux0:data/MLNAT0001-card")
#else
static const char card_dir[] = "ux0:data/MLNAT0001-card";
#endif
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

#ifdef DIRECT_NOTICE
static void (*input_tick)(void);
static uint64_t input_epoch, input_period, input_count;

void vita_input_schedule(s64 period, void (*tick)(void))
{
    if (period < 0 || (!!period != !!tick)) OSPanic(__FILE__, __LINE__, "input timer");
    input_tick = tick;
    input_epoch = sceKernelGetProcessTimeWide();
    input_period = period;
    input_count = 1;
}
#endif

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
#ifdef DIRECT_NOTICE
    // Retain fractional microseconds across samples. Never discard an elapsed tick.
    uint64_t now = sceKernelGetProcessTimeWide();
    while (input_tick && now - input_epoch >= OSTicksToMicroseconds(input_count * input_period)) {
        ++input_count;
        input_tick();
    }
#endif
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

#ifdef DIRECT_NOTICE
// DevCom owns a single active transfer. Its state-2 preload allocation
// stays pinned across changes to the selection until the callback runs.
static struct {
    SceUID start;
    BOOL active, done, draining;
    uint64_t resume;
    void* dst;
    SceOff offset;
    s32 length, result, relay_length;
    unsigned us;
} preload;
unsigned css_reads, css_read_us, css_read_bytes;
unsigned css_relay_reads, css_relay_bytes, css_menu_hits;
// Coalesce consecutive ISO reads without changing DevCom's 16 KiB ARQ transfers.
static _Alignas(32) u8 relay_bytes[128 * 1024];
static SceOff relay_next;
static unsigned relay_pos, relay_end;
static _Alignas(32) u8 select_bytes[OSRoundUp32B(3811401)], extra_bytes[OSRoundUp32B(1315321)];
static struct {
    const char* name;
    u8* bytes;
    u32 size, address, filled;
} css_files[] = {
    { "MnSlChr.usd", select_bytes, 3811401 },
    { "MnExtAll.usd", extra_bytes, 1315321 },
};
unsigned css_cache_bytes;

static int preload_worker(SceSize size, void* args)
{
    BOOL first = TRUE;
    // Keep the stream decoder and prefetcher on independent file cursors.
    SceUID source = sceIoOpen(disc_path, SCE_O_RDONLY, 0);
    if (source < 0 || sceIoLseek(source, 0, SCE_SEEK_END) != DiscSize)
        OSPanic(__FILE__, __LINE__, "CSS worker ISO");
    // Publish only complete prefixes. A fast menu exit can still read the
    // uncached tail directly from the ISO without waiting for this worker.
    for (unsigned i = 0; i < ARRAY_SIZE(css_files); ++i) {
        if (!css_files[i].address) continue;
        u32 end = OSRoundUp32B(css_files[i].size);
        for (u32 pos = 0; pos < end; ) {
            u32 n = end - pos;
            if (n > 128 * 1024) n = 128 * 1024;
            if (sceIoPread(source, css_files[i].bytes + pos, n, css_files[i].address + pos) != (int)n)
                OSPanic(__FILE__, __LINE__, "CSS prefetch %s at %u", css_files[i].name, pos);
            pos += n;
            __atomic_store_n(&css_files[i].filled, pos, __ATOMIC_RELEASE);
        }
    }
    for (;;) {
        if (sceKernelWaitSema(preload.start, 1, NULL) < 0)
            OSPanic(__FILE__, __LINE__, "preload wait");
        uint64_t before = sceKernelGetProcessTimeWide();
        if (first && css_stress && preload.relay_length) {
            sceKernelDelayThread(4000000);
            first = FALSE;
        }
        preload.result = sceIoPread(source, preload.relay_length ? relay_bytes : preload.dst,
                                    preload.length, preload.offset);
        preload.us = sceKernelGetProcessTimeWide() - before;
        __atomic_store_n(&preload.done, TRUE, __ATOMIC_RELEASE);
    }
}

void css_read_frame(void)
{
    preload.resume = 0;
    if (preload.start) return;
    preload.start = sceKernelCreateSema("DVD start", 0, 0, 1, NULL);
    SceUID thread = sceKernelCreateThread("DVD preload", preload_worker, 0x10000101,
                                          0x10000, 0, 0, NULL);
    if (preload.start < 0 || thread < 0 || sceKernelStartThread(thread, 0, NULL) < 0)
        OSPanic(__FILE__, __LINE__, "preload worker");
}

static BOOL read_ready(DVDFileInfo* file)
{
    if (!preload.active) return TRUE;
    if (!__atomic_load_n(&preload.done, __ATOMIC_ACQUIRE)) return FALSE;
    // One worker completion per presentation. Synchronous game waits must
    // still make progress even if they stop presenting frames.
    if (!preload.draining && preload.resume && sceKernelGetProcessTimeWide() < preload.resume)
        return FALSE;
    if (preload.result != preload.length)
        OSPanic(__FILE__, __LINE__, "preload read %d/%d at %u",
                preload.result, preload.length, (unsigned)preload.offset);
    preload.resume = sceKernelGetProcessTimeWide() + 33333;
    preload.active = FALSE;
    ++css_reads;
    css_read_us += preload.us;
    css_read_bytes += preload.length;
    if (preload.relay_length) {
        ++css_relay_reads;
        css_relay_bytes += preload.length;
        relay_pos = preload.relay_length;
        relay_end = preload.length;
        relay_next = preload.offset + relay_pos;
        memcpy(preload.dst, relay_bytes, relay_pos);
        preload.result = preload.relay_length;
    }
    file->cb.transferredSize = read_result = preload.result;
    return TRUE;
}
#endif

static void dispatch_reads(void)
{
    while (pending_read) {
        DVDFileInfo* file = pending_read;
#ifdef DIRECT_NOTICE
        if (!read_ready(file)) return;
#endif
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
    MARK(start);
    if (sceDisplayWaitVblankStart() < 0) OSPanic(__FILE__, __LINE__, "vblank");
    CHARGE(wait, start);
    u32 count = VIGetRetraceCount();
    BOOL previous = OSDisableInterrupts();
    if (PreCB) PreCB(count);
#ifndef DIRECT_NOTICE
    vita_vi_latch();
#endif
    if (PostCB) PostCB(count);
    OSRestoreInterrupts(previous);
}

void __DVDFSInit(void);

TextGlyphTexture HSD_SisLib_FontAtlas[287] __attribute__((aligned(32)));

static void load_sis_atlas(u32 dol)
{
    // GALE01 symbols.txt: 0x8040CD40, 287 tiled 32x32 I4 glyphs.
    const u32 address = 0x8040cd40, size = sizeof(HSD_SisLib_FontAtlas);
    u32 sections[54];
    if (dol > DiscSize - sizeof(sections) || sceIoPread(disc, sections, sizeof(sections), dol) != sizeof(sections))
        OSPanic(__FILE__, __LINE__, "DOL header");
    for (int i = 7; i < 18; ++i) {
        u32 base = __builtin_bswap32(sections[18 + i]);
        u32 length = __builtin_bswap32(sections[36 + i]);
        if (base > address || length < size || address - base > length - size) continue;
        uint64_t offset = (uint64_t) dol + __builtin_bswap32(sections[i]) + (address - base);
        if (offset > DiscSize - size || sceIoPread(disc, HSD_SisLib_FontAtlas, size, offset) != (int)size)
            OSPanic(__FILE__, __LINE__, "SIS atlas read");
        u32 crc = ~0u;
        for (u32 j = 0; j < size; ++j) {
            crc ^= ((const u8*) HSD_SisLib_FontAtlas)[j];
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        }
        if (~crc != 0xc51d945bu) OSPanic(__FILE__, __LINE__, "Rev 2 SIS atlas mismatch");
        return;
    }
    OSPanic(__FILE__, __LINE__, "missing SIS atlas section");
}

#ifdef DIRECT_NOTICE
extern int card_route, menu_active;
unsigned menu_dvd_us;
static u32 title_address;
static u8 title_bytes[OSRoundUp32B(276257)];
static bool title_cached;
static u32 menu_address, menu_filled;
static u8 menu_bytes[OSRoundUp32B(2155311)];
#endif

void DVDInit(void)
{
    if (disc >= 0) return;
    OSBootInfo* info = (OSBootInfo*) vita_mem1;
    disc = sceIoOpen(disc_path, SCE_O_RDONLY, 0);
    // sceIoOpen returns a Vita errno code, not libc's -1.
    if ((u32)disc == 0x80010002u) {
        disc_path = "ux0:data/melee/GALE01.iso";
        disc = sceIoOpen(disc_path, SCE_O_RDONLY, 0);
    }
    u32 header[3];
    if (disc < 0 || sceIoLseek(disc, 0, SCE_SEEK_END) != DiscSize ||
        sceIoPread(disc, &info->DVDDiskID, 32, 0) != 32 ||
        memcmp(&info->DVDDiskID, "GALE01\0\2", 8) ||
        sceIoPread(disc, header, sizeof(header), 0x420) != sizeof(header))
        OSPanic(__FILE__, __LINE__, "GALE01 Rev 2 disc");
    load_sis_atlas(__builtin_bswap32(header[0]));
    u32 offset = __builtin_bswap32(header[1]), size = __builtin_bswap32(header[2]);
    if (size < 12 || size > 1024 * 1024 || offset > DiscSize - size)
        OSPanic(__FILE__, __LINE__, "disc table range");
    u32* table = OSAllocFromArenaHi(size, 32);
    if (sceIoPread(disc, table, size, offset) != (int)size)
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
#ifdef DIRECT_NOTICE
        } else if (entry[2] == 276257 && !strcmp((char*)table + name, "GmTtAll.usd")) {
            title_address = entry[1];
        } else if (entry[2] == 2155311 && !strcmp((char*)table + name, "MnMaAll.usd")) {
            menu_address = entry[1];
        } else {
            for (unsigned k = 0; k < ARRAY_SIZE(css_files); ++k)
                if (entry[2] == css_files[k].size && !strcmp((char*)table + name, css_files[k].name))
                    css_files[k].address = entry[1];
#endif
        }
    }
    info->FSTLocation = table;
    info->FSTMaxLength = size;
    info->arenaHi = OSGetArenaHi();
    // Dolphin OSInit enables long filenames before DVDFS handles disc paths.
    extern unsigned long __DVDLongFileNameFlag;
    __DVDLongFileNameFlag = 1;
    __DVDFSInit();
}

DVDDiskID* DVDGetCurrentDiskID(void) { return &((OSBootInfo*) vita_mem1)->DVDDiskID; }

static BOOL valid_read(DVDFileInfo* file, void* dst, long length, long offset)
{
    return file && dst && offset >= 0 && length >= 0 && (u32)offset <= file->length &&
           (u32)length <= OSRoundUp32B(file->length) - offset && disc >= 0;
}

long DVDReadPrio(DVDFileInfo* file, void* dst, long length, long offset, long priority)
{
    (void) priority;
    if (!valid_read(file, dst, length, offset)) return -1;
#ifdef DIRECT_NOTICE
    uint64_t before = title_return.start || menu_active ? sceKernelGetProcessTimeWide() : 0;
    bool title = card_route == 3 && title_address && file->startAddr == title_address &&
                 !offset && length == sizeof(title_bytes);
    bool cached = title && title_cached;
    bool menu = live_css && menu_address && file->startAddr == menu_address &&
                (u32)offset + length <= sizeof(menu_bytes);
    const u8* prefetched = NULL;
    if (live_css) {
        for (unsigned i = 0; i < ARRAY_SIZE(css_files); ++i)
            if (css_files[i].address == file->startAddr &&
                (u32)offset + length <= __atomic_load_n(&css_files[i].filled, __ATOMIC_ACQUIRE))
                prefetched = css_files[i].bytes + offset;
    }
    if (prefetched) {
        memcpy(dst, prefetched, length);
        css_cache_bytes += length;
    } else if (menu && (u32)offset + length <= menu_filled) {
        memcpy(dst, menu_bytes + offset, length);
        css_menu_hits += length;
    } else if (cached) {
        memcpy(dst, title_bytes, length);
    } else
#endif
    {
        if (sceIoPread(disc, dst, length, (SceOff)file->startAddr + offset) != length) return -1;
#ifdef DIRECT_NOTICE
        // HSD relocates and swaps the caller's copy in place.
        if (title) {
            memcpy(title_bytes, dst, length);
            title_cached = true;
        }
        if (menu && (u32)offset == menu_filled) {
            memcpy(menu_bytes + offset, dst, length);
            menu_filled += length;
        }
#endif
    }
#ifdef DIRECT_NOTICE
    if (menu_active) menu_dvd_us += sceKernelGetProcessTimeWide() - before;
    if (title_return.start) {
        ++title_return.reads;
        title_return.cached_reads += cached;
        title_return.bytes += length;
        title_return.read_us += sceKernelGetProcessTimeWide() - before;
    }
#endif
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
    if (disc < 0) OSPanic(__FILE__, __LINE__, "ISO unavailable");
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

#ifdef DIRECT_NOTICE
void vita_read_devcom(BOOL cache, size_t remaining, DVDFileInfo* file, void* dst, s32 length, s32 offset,
                      DVDCallback callback, s32 priority)
{
    if (!cache || !live_css || menu_active != CharacterSelect) {
        if (!DVDReadAsyncPrio(file, dst, length, offset, callback, priority))
            OSPanic(__FILE__, __LINE__, "DevCom read");
        return;
    }
    if (pending_read || !callback || !valid_read(file, dst, length, offset))
        OSPanic(__FILE__, __LINE__, "invalid preload request");
    if (!preload.start) OSPanic(__FILE__, __LINE__, "missing CSS worker");
    file->cb.transferredSize = 0;
    file->callback = callback;
    pending_read = file;
    SceOff address = (SceOff)file->startAddr + offset;
    if (remaining && address == relay_next && (u32)length <= relay_end - relay_pos) {
        memcpy(dst, relay_bytes + relay_pos, length);
        relay_pos += length;
        relay_next += length;
        file->cb.transferredSize = read_result = length;
        return;
    }
    preload.dst = dst;
    preload.relay_length = remaining ? length : 0;
    preload.length = remaining ? (remaining < sizeof(relay_bytes) ? remaining : sizeof(relay_bytes)) : (u32)length;
    if (preload.length < length || !valid_read(file, dst, preload.length, offset))
        OSPanic(__FILE__, __LINE__, "invalid preload span");
    preload.offset = address;
    __atomic_store_n(&preload.done, FALSE, __ATOMIC_RELAXED);
    preload.active = TRUE;
    if (sceKernelSignalSema(preload.start, 1) < 0)
        OSPanic(__FILE__, __LINE__, "preload submission");
}

void css_drain_reads(void)
{
    if (css_stress && (!preload.active || !preload.relay_length || css_relay_reads))
        OSPanic(__FILE__, __LINE__, "expected pending first CSS relay at exit");
    preload.draining = TRUE;
    while (preload.active) {
        if (!enabled) OSPanic(__FILE__, __LINE__, "preload drain with interrupts disabled");
        OSRestoreInterrupts(TRUE);
        if (preload.active) sceKernelDelayThread(200);
    }
    preload.draining = FALSE;
}
#endif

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
static uint64_t sample_interval, next_sample;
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
    sample_interval = 1000 * ms;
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
    uint64_t now = sceKernelGetProcessTimeWide();
    if (now >= next_sample) {
        if (sceCtrlPeekBufferPositive(0, &sample, 1) != 1) {
            pads->err = PAD_ERR_NOT_READY;
            return 0;
        }
        next_sample = now + sample_interval;
    }
    SceCtrlData pad = sample;
#ifdef DIRECT_NOTICE
    extern unsigned card_buttons;
    extern int test_css_right, test_css_vertical;
    if (test_css_right) pad.lx = 255;
    if (test_css_vertical) pad.ly = test_css_vertical > 0 ? 0 : 255;
    pad.buttons |= card_buttons;
#endif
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
