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
static _Alignas(32) u8 menu_bytes[OSRoundUp32B(2155311)];
#ifdef MANUAL_VS_HARDWARE
static _Alignas(32) u8 stage_select_bytes[OSRoundUp32B(636811)];
#endif
#ifdef VITA_REGULAR_ENDING
static struct {
    void* dst;
    s32 offset, length, relay;
} loading;
static void finish_load(DVDFileInfo* file);
static _Alignas(32) u8 intro_bytes[OSRoundUp32B(296654)], route_bytes[OSRoundUp32B(21336)];
static _Alignas(32) u8 clear_bytes[OSRoundUp32B(185685)], common_bytes[OSRoundUp32B(149101)];
static _Alignas(32) u8 next_anim[2][2 * 1024 * 1024];
static struct {
    unsigned address, size, filled;
} upcoming[2];
static int upcoming_busy, upcoming_queued;
#endif
static struct {
    const char* name;
    u8* bytes;
    u32 size, address, filled;
    bool optional;
} css_files[] = {
#if VITA_MENU_HANDOFF
    { "MnMaAll.usd", menu_bytes, 2155311 },
#endif
    { "MnSlChr.usd", select_bytes, 3811401 },
    { "MnExtAll.usd", extra_bytes, 1315321 },
#ifdef MANUAL_VS_HARDWARE
    { "MnSlMap.usd", stage_select_bytes, 636811 },
#endif
#ifdef VITA_REGULAR_ENDING
    { "IrAls.usd", intro_bytes, 296654, .optional = true },
    { "IrRdMap.usd", route_bytes, 21336, .optional = true },
    { "GmRegClr.usd", clear_bytes, 185685, .optional = true },
    { "PlCo.dat", common_bytes, 149101, .optional = true },
#endif
};
unsigned css_cache_bytes;

#ifdef VITA_REGULAR_ENDING
void classic_prefetch(const char* first, const char* second)
{
    if (!preload.start || __atomic_load_n(&upcoming_busy, __ATOMIC_ACQUIRE)) return;
    const char* names[] = {first, second};
    memset(upcoming, 0, sizeof(upcoming));
    for (unsigned i = 0; i < ARRAY_SIZE(upcoming); ++i) {
        if (!names[i]) continue;
        DVDFileInfo file;
        int entry = DVDConvertPathToEntrynum(names[i]);
        if (entry < 0 || !DVDFastOpen(entry, &file)) continue;
        if (file.length <= sizeof(next_anim[i])) {
            upcoming[i].address = file.startAddr;
            upcoming[i].size = OSRoundUp32B(file.length);
        }
        DVDClose(&file);
    }
    if (!upcoming[0].size && !upcoming[1].size) return;
    __atomic_store_n(&upcoming_busy, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&upcoming_queued, 1, __ATOMIC_RELEASE);
    if (sceKernelSignalSema(preload.start, 1) < 0)
        OSPanic(__FILE__, __LINE__, "Classic preload submission");
}
#endif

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
        u32 chunk = css_files[i].optional ? 64 * 1024 : 128 * 1024;
        for (u32 pos = 0; pos < end; ) {
            u32 n = end - pos;
            if (n > chunk) n = chunk;
            if (sceIoPread(source, css_files[i].bytes + pos, n, css_files[i].address + pos) != (int)n) {
                if (css_files[i].optional) {
                    OSReport("Classic preload miss: %s at %u\n", css_files[i].name, pos);
                    break;
                }
                OSPanic(__FILE__, __LINE__, "CSS prefetch %s at %u", css_files[i].name, pos);
            }
            pos += n;
            __atomic_store_n(&css_files[i].filled, pos, __ATOMIC_RELEASE);
#ifdef VITA_REGULAR_ENDING
            if (sceKernelDelayThread(1000) < 0) OSPanic(__FILE__, __LINE__, "CSS preload pacing");
#endif
        }
    }
    for (;;) {
        if (sceKernelWaitSema(preload.start, 1, NULL) < 0)
            OSPanic(__FILE__, __LINE__, "preload wait");
#ifdef VITA_REGULAR_ENDING
        if (__atomic_exchange_n(&upcoming_queued, 0, __ATOMIC_ACQUIRE)) {
            for (unsigned i = 0; i < ARRAY_SIZE(upcoming); ++i) {
                for (unsigned pos = 0; pos < upcoming[i].size;) {
                    unsigned n = upcoming[i].size - pos;
                    if (n > 128 * 1024) n = 128 * 1024;
                    if (sceIoPread(source, next_anim[i] + pos, n, upcoming[i].address + pos) != (int)n) {
                        OSReport("Classic preload miss at %u\n", upcoming[i].address + pos);
                        break;
                    }
                    pos += n;
                    __atomic_store_n(&upcoming[i].filled, pos, __ATOMIC_RELEASE);
                    // Give foreground audio and scene reads a turn on the card.
                    sceKernelDelayThread(16000);
                }
            }
            __atomic_store_n(&upcoming_busy, 0, __ATOMIC_RELEASE);
            continue;
        }
#endif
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
    preload.start = sceKernelCreateSema("DVD start", 0, 0, 2, NULL);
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
#ifdef VITA_REGULAR_ENDING
        if (loading.dst) {
            enabled = FALSE;
            finish_load(file);
            enabled = TRUE;
        }
#endif
#endif
        pending_read = NULL;
        enabled = FALSE;
        file->callback(read_result, file);
        enabled = TRUE;
    }
}

#ifdef DIRECT_NOTICE
extern int card_route, menu_active;
unsigned menu_dvd_us;
static u32 title_address;
static u8 title_bytes[OSRoundUp32B(276257)];
static bool title_cached;
static u32 menu_address, menu_filled;
#endif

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
    bool measure_menu = menu_active != 0;
#ifdef MANUAL_VS_HARDWARE
    // Incoming scene archives are read before their menu ID is installed.
    measure_menu |= manual_vs;
#endif
    uint64_t before = title_return.start || measure_menu ? sceKernelGetProcessTimeWide() : 0;
    bool title = live_movie() && title_address && file->startAddr == title_address &&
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
#ifdef VITA_REGULAR_ENDING
        for (unsigned i = 0; i < ARRAY_SIZE(upcoming); ++i)
            if (upcoming[i].address == file->startAddr &&
                (u32)offset + length <= __atomic_load_n(&upcoming[i].filled, __ATOMIC_ACQUIRE))
                prefetched = next_anim[i] + offset;
#endif
    }
    if (prefetched) {
        memcpy(dst, prefetched, length);
        if (menu) css_menu_hits += length;
        else css_cache_bytes += length;
    } else if (menu && (u32)offset + length <= menu_filled) {
        memcpy(dst, menu_bytes + offset, length);
        css_menu_hits += length;
    } else if (cached) {
        memcpy(dst, title_bytes, length);
    } else
#endif
    {
        SceOff address = (SceOff)file->startAddr + offset;
#ifdef VITA_REGULAR_ENDING
        if (loading.dst && pending_read == file) {
            for (long pos = 0; pos < length; ) {
                long n = MIN(length - pos, 64 * 1024);
                if (sceIoPread(disc, (u8*)dst + pos, n, address + pos) != n) return -1;
                pos += n;
                vita_audio_pump();
            }
        } else
#endif
        if (sceIoPread(disc, dst, length, address) != length) return -1;
#ifdef DIRECT_NOTICE
        // HSD relocates and swaps the caller's copy in place.
        if (title) {
            memcpy(title_bytes, dst, length);
            title_cached = true;
        }
#if !VITA_MENU_HANDOFF
        // During prefetch only the worker may write menu_bytes.
        if (menu && (u32)offset == menu_filled) {
            memcpy(menu_bytes + offset, dst, length);
            menu_filled += length;
        }
#endif
#endif
    }
#ifdef DIRECT_NOTICE
    if (measure_menu) menu_dvd_us += sceKernelGetProcessTimeWide() - before;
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
#ifdef VITA_REGULAR_ENDING
// AX can queue another HPS request. Wait for the outer interrupt restore so
// DevCom is busy and the new request cannot replace the active transfer.
static void finish_load(DVDFileInfo* file)
{
    vita_audio_pump();
    void* dst = loading.relay ? relay_bytes : loading.dst;
    s32 n = DVDReadPrio(file, dst, loading.length, loading.offset, 2);
    if (n != loading.length) OSPanic(__FILE__, __LINE__, "DevCom load %d at %d", loading.length, loading.offset);
    if (loading.relay) {
        relay_end = n;
        n = relay_pos = loading.relay;
        relay_next = (SceOff)file->startAddr + loading.offset + n;
        memcpy(loading.dst, relay_bytes, n);
    }
    file->cb.transferredSize = read_result = n;
    loading.dst = NULL;
}
#endif

void vita_read_devcom(BOOL cache, size_t remaining, DVDFileInfo* file, void* dst, s32 length, s32 offset,
                      DVDCallback callback, s32 priority)
{
    bool background = cache && live_css && menu_active == CharacterSelect;
    bool foreground = false;
#ifdef VITA_REGULAR_ENDING
    foreground = manual_vs && !background && length > 0;
#endif
    if (!background && !foreground) {
        if (!DVDReadAsyncPrio(file, dst, length, offset, callback, priority))
            OSPanic(__FILE__, __LINE__, "DevCom read");
        return;
    }
    if (pending_read || !callback || !valid_read(file, dst, length, offset))
        OSPanic(__FILE__, __LINE__, "invalid preload request");
    if (background && !preload.start) OSPanic(__FILE__, __LINE__, "missing CSS worker");
    file->cb.transferredSize = 0;
    file->callback = callback;
    pending_read = file;
#ifdef VITA_REGULAR_ENDING
    // Only combine relay reads outside CSS, where the worker is not using
    // relay_bytes. Keep DevCom's original 16 KiB callback boundaries.
    if (foreground && (!remaining || !preload.start || menu_active == CharacterSelect)) {
        loading = (typeof(loading)){dst, offset, length, 0};
        return;
    }
#endif
    SceOff address = (SceOff)file->startAddr + offset;
    if (remaining && address == relay_next && (u32)length <= relay_end - relay_pos) {
        memcpy(dst, relay_bytes + relay_pos, length);
        relay_pos += length;
        relay_next += length;
        file->cb.transferredSize = read_result = length;
        return;
    }
#ifdef VITA_REGULAR_ENDING
    if (foreground) {
        u32 span = remaining < sizeof(relay_bytes) ? remaining : sizeof(relay_bytes);
        if (span < (u32)length || !valid_read(file, dst, span, offset))
            OSPanic(__FILE__, __LINE__, "DevCom relay read");
        loading = (typeof(loading)){dst, offset, span, length};
        return;
    }
#endif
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
