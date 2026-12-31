#include <dolphin.h>
#include <dolphin/card.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include "icon.inc"

// Only the disposable test profile owns these files. Game filenames never
// become paths.
enum { Sector = CARD_SYSTEM_BLOCK_SIZE, Capacity = (1024 - CARD_NUM_SYSTEM_BLOCK) * Sector };
static struct {
    CARDStat stat;
    char path[80];
    SceUID fd;
    u32 position;
    BOOL open;
} slots[CARD_MAX_FILE];
static BOOL mounted, pending;
static CARDCallback completion;
static s32 transferred;
#ifdef DIRECT_NOTICE
extern int card_route;
void card_log(const char* operation, int raw, int result);
#ifdef VITA_MATCH_STORAGE
#define CARD_FILE(name) "ux0:data/MLNAT0001-card/" name
#else
extern bool manual_profile;
#define CARD_FILE(name) (manual_profile ? "ux0:data/MLNAT0001-test/" name : "ux0:data/MLNAT0001-card/" name)
#endif
#define payload CARD_FILE("game.bin")
#define directory CARD_FILE("game.dir")
static int publish, discovered, invalid;
extern char filename[];

static int io_error(const char* operation, int raw)
{
    card_log(operation, raw, CARD_RESULT_IOERROR);
    return CARD_RESULT_IOERROR;
}

// Physical ux0 rejects O_CREAT | O_EXCL. Reserve a private staging directory
// first; never open an existing save for initialization or truncate it.
static SceUID create_slot_file(const char* path)
{
    const char* lock = CARD_FILE("creating");
    const char* temp = CARD_FILE("creating/new");
    int result = sceIoMkdir(lock, 0777);
    if (result < 0) return io_error("reserve", result);
    SceIoStat st;
    result = sceIoGetstat(path, &st);
    if ((u32)result != 0x80010002u) {
        io_error("destination not absent", result);
        result = CARD_RESULT_IOERROR;
    } else {
        SceUID fd = sceIoOpen(temp, SCE_O_WRONLY | SCE_O_CREAT, 0777);
        result = fd < 0 ? fd : sceIoClose(fd);
        if (result >= 0) result = sceIoRename(temp, path);
        if (result < 0) {
            io_error("stage file", result);
            if (fd >= 0 && sceIoRemove(temp) < 0) OSPanic(__FILE__, __LINE__, "cleanup staged card");
        }
    }
    int removed = sceIoRmdir(lock);
    if (removed < 0) return io_error("release", removed);
    if (result < 0) return result;
    return sceIoOpen(path, SCE_O_RDWR, 0);
}

// Only the isolated Rev 2 game slot persists. The directory stores no paths
// or pointers, and the original HSD reader still validates the payload.
static int discover(void)
{
    if (discovered) return invalid ? CARD_RESULT_BROKEN : CARD_RESULT_READY;
    discovered = 1;
    struct stat data, meta;
    int missing = stat(payload, &data);
    if (missing && errno != ENOENT) goto broken;
    if (stat(directory, &meta)) {
        if (missing && errno == ENOENT) return CARD_RESULT_READY;
        goto broken;
    }
    if (missing || meta.st_size != sizeof(CARDStat)) goto broken;
    SceUID fd = sceIoOpen(directory, SCE_O_RDONLY, 0);
    if (fd < 0) goto broken;
    CARDStat st;
    int bytes = sceIoRead(fd, &st, sizeof(st));
    if (sceIoClose(fd) < 0 || bytes != sizeof(st) ||
        strncmp(st.fileName, filename, CARD_FILENAME_MAX) ||
        memcmp(st.gameName, DVDGetCurrentDiskID()->gameName, 4) ||
        memcmp(st.company, DVDGetCurrentDiskID()->company, 2) ||
        !st.length || st.length > Capacity || st.length % Sector ||
        data.st_size != st.length || st.iconAddr >= Sector ||
        st.commentAddr > st.length - CARD_COMMENT_SIZE) goto broken;
    slots[0].stat = st;
    strcpy(slots[0].path, payload);
    return CARD_RESULT_READY;
broken:
    invalid = 1;
    return CARD_RESULT_BROKEN;
}

static int publish_slot(void)
{
    SceUID fd = create_slot_file(directory);
    if (fd < 0) return io_error("directory create", fd);
    int bytes = sceIoWrite(fd, &slots[0].stat, sizeof(CARDStat));
    int closed = sceIoClose(fd);
    if (bytes != sizeof(CARDStat)) return io_error("directory write", bytes);
    if (closed < 0) return io_error("directory close", closed);
    publish = 0;
    return CARD_RESULT_READY;
}

unsigned create_us, transfer_us, card_transfers;
unsigned write_us, position_us, seeks, opens;
static struct {
    SceUID thread, fd;
    int done, slot, fault;
    u32 size;
    char path[80];
} create;
#else
static int io_error(const char* operation, int raw) { return CARD_RESULT_IOERROR; }
#endif

static SceUID prepare_file(const char* path, u32 size)
{
#ifdef DIRECT_NOTICE
    SceUID fd = create_slot_file(path);
#else
    SceUID fd = sceIoOpen(path, SCE_O_RDWR | SCE_O_CREAT | SCE_O_EXCL, 0600);
#endif
    if (fd < 0) return io_error("payload create", fd);
    static const u8 blank[Sector] = { [0 ... Sector-1] = 0xff };
    u32 off = 0;
    while (off < size) {
        int bytes = sceIoWrite(fd, blank, Sector);
        if (bytes != Sector) {
            io_error("payload allocate", bytes);
            break;
        }
        off += Sector;
    }
    int closed = sceIoClose(fd);
    if (closed < 0) io_error("payload close", closed);
    else if (off == size) {
        fd = sceIoOpen(path, SCE_O_RDWR, 0);
        if (fd >= 0) return fd;
        io_error("payload reopen", fd);
    }
    if (sceIoRemove(path) < 0) OSPanic(__FILE__, __LINE__, "test file cleanup");
    return -1;
}

#ifdef DIRECT_NOTICE
static int prepare_worker(SceSize size, void* args)
{
    u64 start = sceKernelGetProcessTimeWide();
    if (create.fault) {
        create.fd = sceIoOpen(create.path, SCE_O_RDONLY, 0);
        if (create.fd >= 0) OSPanic(__FILE__, __LINE__, "unexpected existing test file");
        io_error("injected open", create.fd);
    } else {
        create.fd = prepare_file(create.path, create.size);
    }
    create_us += sceKernelGetProcessTimeWide() - start;
    __atomic_store_n(&create.done, 1, __ATOMIC_RELEASE);
    return 0;
}
#endif

static int ready(int chan)
{
    if (chan != 0 || !mounted) return CARD_RESULT_NOCARD;
    return pending ? CARD_RESULT_BUSY : CARD_RESULT_READY;
}

static int finish(CARDCallback cb, int bytes)
{
    transferred = bytes;
    completion = cb;
    pending = TRUE;
    return CARD_RESULT_READY;
}

void vita_card_dispatch(void)
{
    while (pending) {
        int result = CARD_RESULT_READY;
#ifdef DIRECT_NOTICE
        if (create.thread) {
            if (!__atomic_load_n(&create.done, __ATOMIC_ACQUIRE)) return;
            int status;
            if (sceKernelWaitThreadEnd(create.thread, &status, NULL) < 0 || status ||
                sceKernelDeleteThread(create.thread) < 0)
                OSPanic(__FILE__, __LINE__, "card worker shutdown");
            create.thread = 0;
            int i = create.slot;
            if (create.fd < 0) {
                memset(&slots[i], 0, sizeof(slots[i]));
                result = CARD_RESULT_IOERROR;
            } else {
                slots[i].fd = create.fd;
                slots[i].open = TRUE;
                publish = 1;
            }
        }
#endif
        CARDCallback cb = completion;
        completion = NULL;
        pending = FALSE;
        if (cb) cb(0, result);
    }
}

s32 CARDMountAsync(s32 chan, void* work, CARDCallback detach, CARDCallback cb)
{
    if (!CARDProbe(chan)) return CARD_RESULT_NOCARD;
    if (!work) return CARD_RESULT_FATAL_ERROR;
    if (pending || mounted) return CARD_RESULT_BUSY;
#ifdef DIRECT_NOTICE
    int result = discover();
    if (result) return result;
#endif
    mounted = TRUE;
    return finish(cb, 0);
}

static int close_slot(int i)
{
    if (!slots[i].open) return CARD_RESULT_READY;
    slots[i].open = FALSE;
    int closed = sceIoClose(slots[i].fd);
    return closed < 0 ? io_error("slot close", closed) : CARD_RESULT_READY;
}

s32 CARDUnmount(s32 chan)
{
    int result = ready(chan);
    if (result) return result;
    for (int i = 0; i < CARD_MAX_FILE; ++i)
        if (close_slot(i)) return CARD_RESULT_IOERROR;
    mounted = FALSE;
#ifdef DIRECT_NOTICE
    if (publish) return publish_slot();
#endif
    return CARD_RESULT_READY;
}

s32 CARDFreeBlocks(s32 chan, s32* bytes, s32* files)
{
    int result = ready(chan);
    if (result) return result;
    int space = Capacity, count = CARD_MAX_FILE;
    for (int i = 0; i < CARD_MAX_FILE; ++i) {
        if (!slots[i].path[0]) continue;
        space -= slots[i].stat.length;
        --count;
    }
    if (bytes) *bytes = space;
    if (files) *files = count;
    return space < 0 ? CARD_RESULT_BROKEN : CARD_RESULT_READY;
}

s32 CARDCheckAsync(s32 chan, CARDCallback cb)
{
    int result = CARDFreeBlocks(chan, NULL, NULL);
    if (result) return result;
    for (int i = 0; i < CARD_MAX_FILE; ++i)
        if (slots[i].path[0] && (!slots[i].stat.length || slots[i].stat.length % Sector))
            return CARD_RESULT_BROKEN;
    return finish(cb, 0);
}

static int erase(int i)
{
    if (close_slot(i)) return CARD_RESULT_IOERROR;
#ifdef DIRECT_NOTICE
    if (slots[i].path[0] && !publish && sceIoRemove(directory) < 0) return CARD_RESULT_IOERROR;
    publish = 0;
#endif
    if (slots[i].path[0] && sceIoRemove(slots[i].path) < 0) return CARD_RESULT_IOERROR;
    memset(&slots[i], 0, sizeof(slots[i]));
    return CARD_RESULT_READY;
}

s32 CARDFormatAsync(s32 chan, CARDCallback cb)
{
    int result = ready(chan);
    if (result) return result;
    for (int i = 0; i < CARD_MAX_FILE; ++i)
        if (erase(i)) return CARD_RESULT_IOERROR;
    return finish(cb, 0);
}

static int find(int chan, const char* name)
{
    int result = ready(chan);
    if (result) return result;
    if (!name || !*name) return CARD_RESULT_FATAL_ERROR;
    if (strnlen(name, CARD_FILENAME_MAX + 1) > CARD_FILENAME_MAX)
        return CARD_RESULT_NAMETOOLONG;
    for (int i = 0; i < CARD_MAX_FILE; ++i)
        if (slots[i].path[0] && !strncmp(name, slots[i].stat.fileName, CARD_FILENAME_MAX)) return i;
    return CARD_RESULT_NOFILE;
}

static int lookup(int chan, int i)
{
    int result = ready(chan);
    if (result) return result;
    return i >= 0 && i < CARD_MAX_FILE && slots[i].path[0] ? CARD_RESULT_READY : CARD_RESULT_NOFILE;
}

s32 CARDFastOpen(s32 chan, s32 i, CARDFileInfo* file)
{
    int result = lookup(chan, i);
    if (result) return result;
    if (!file) return CARD_RESULT_FATAL_ERROR;
    *file = (CARDFileInfo) { .chan = chan, .fileNo = i };
    return CARD_RESULT_READY;
}

s32 CARDOpen(s32 chan, const char* name, CARDFileInfo* file)
{
    int i = find(chan, name);
    return i < 0 ? i : CARDFastOpen(chan, i, file);
}

s32 CARDClose(CARDFileInfo* file)
{
    if (!file) return CARD_RESULT_FATAL_ERROR;
    int result = lookup(file->chan, file->fileNo);
    // Logical files can be reopened between consecutive sectors. Keep the
    // private slot descriptor until unmount or erase, not the caller's handle.
    if (!result) file->chan = -1;
    return result;
}

s32 CARDCreateAsync(s32 chan, const char* name, u32 size, CARDFileInfo* file, CARDCallback cb)
{
    int result = find(chan, name);
    if (result != CARD_RESULT_NOFILE) return result < 0 ? result : CARD_RESULT_EXIST;
    if (!file || !size || size % Sector) return CARD_RESULT_FATAL_ERROR;
    s32 bytes;
    result = CARDFreeBlocks(chan, &bytes, NULL);
    if (result) return result;
    if (size > (u32) bytes) return CARD_RESULT_INSSPACE;
    for (int i = 0; i < CARD_MAX_FILE; ++i) {
        if (slots[i].path[0]) continue;
        char path[sizeof(slots[i].path)];
#ifdef DIRECT_NOTICE
        if (i || invalid || strncmp(name, filename, CARD_FILENAME_MAX)) {
            card_log("slot rejected", i, CARD_RESULT_NOENT);
            return CARD_RESULT_NOENT;
        }
        strcpy(path, payload);
        if (card_route == 3) card_log("create bytes", size, CARD_RESULT_READY);
        create.slot = i;
        create.size = size;
        create.fault = card_route == 4;
        create.done = 0;
        strcpy(create.path, path);
        create.thread = sceKernelCreateThread("Card create", prepare_worker, 0x10000100, 0x10000, 0, 0, NULL);
        int started = create.thread < 0 ? create.thread : sceKernelStartThread(create.thread, 0, NULL);
        if (started < 0) {
            io_error(create.thread < 0 ? "worker create" : "worker start", started);
            if (create.thread >= 0 && sceKernelDeleteThread(create.thread) < 0)
                OSPanic(__FILE__, __LINE__, "card worker cleanup");
            create.thread = 0;
            return CARD_RESULT_IOERROR;
        }
#else
        snprintf(path, sizeof(path), "ux0:data/MLNAT0001-card/test-%u-%d.bin",
                 (unsigned)sceKernelGetProcessTimeWide(), i);
        slots[i].fd = prepare_file(path, size);
        if (slots[i].fd < 0) return io_error("transfer open", slots[i].fd);
        slots[i].open = TRUE;
#endif
        strcpy(slots[i].path, path);
        CARDStat* st = &slots[i].stat;
        strncpy(st->fileName, name, CARD_FILENAME_MAX);
        memcpy(st->gameName, DVDGetCurrentDiskID()->gameName, sizeof(st->gameName));
        memcpy(st->company, DVDGetCurrentDiskID()->company, sizeof(st->company));
        st->length = size;
        st->time = OSTicksToSeconds(OSGetTime());
        st->iconAddr = st->commentAddr = 0xffffffff;
        *file = (CARDFileInfo) { .chan = chan, .fileNo = i };
        return finish(cb, 0);
    }
    return CARD_RESULT_NOENT;
}

s32 CARDDeleteAsync(s32 chan, char* name, CARDCallback cb)
{
    int i = find(chan, name);
    if (i < 0) return i;
    if (erase(i)) return CARD_RESULT_IOERROR;
    return finish(cb, 0);
}

s32 CARDRenameAsync(s32 chan, const char* from, const char* to, CARDCallback cb)
{
    int i = find(chan, from);
    if (i < 0) return i;
    int result = find(chan, to);
    if (result != CARD_RESULT_NOFILE) return result < 0 ? result : CARD_RESULT_EXIST;
    strncpy(slots[i].stat.fileName, to, CARD_FILENAME_MAX);
    return finish(cb, 0);
}

s32 CARDGetStatus(s32 chan, s32 i, CARDStat* st)
{
    int result = lookup(chan, i);
    if (result) return result;
    if (!st) return CARD_RESULT_FATAL_ERROR;
    *st = slots[i].stat;
    CARDDir dir = { .iconAddr = st->iconAddr, .iconFormat = st->iconFormat,
                    .bannerFormat = st->bannerFormat };
    UpdateIconOffsets(&dir, st);
    return CARD_RESULT_READY;
}

s32 CARDSetStatusAsync(s32 chan, s32 i, CARDStat* st, CARDCallback cb)
{
    int result = lookup(chan, i);
    if (result) return result;
    CARDStat* dst = &slots[i].stat;
    if (!st || (st->iconAddr != 0xffffffff && st->iconAddr >= Sector) ||
        (st->commentAddr != 0xffffffff && st->commentAddr > dst->length - CARD_COMMENT_SIZE))
        return CARD_RESULT_FATAL_ERROR;
    dst->bannerFormat = st->bannerFormat;
    dst->iconAddr = st->iconAddr;
    dst->iconFormat = st->iconFormat;
    dst->iconSpeed = st->iconSpeed;
    dst->commentAddr = st->commentAddr;
    dst->time = OSTicksToSeconds(OSGetTime());
    return finish(cb, 0);
}

static int transfer(CARDFileInfo* file, void* buf, int len, int off, CARDCallback cb, BOOL write)
{
    if (!file || !buf) return CARD_RESULT_FATAL_ERROR;
    int result = lookup(file->chan, file->fileNo);
    if (result) return result;
    int i = file->fileNo, unit = write ? Sector : CARD_READ_SIZE;
    if (off < 0 || len <= 0 || off % unit || len % unit ||
        (u32) off > slots[i].stat.length || (u32) len > slots[i].stat.length - off)
        return CARD_RESULT_LIMIT;
#ifdef DIRECT_NOTICE
    u64 start = sceKernelGetProcessTimeWide();
#endif
    if (!slots[i].open) {
#ifdef DIRECT_NOTICE
        ++opens;
#endif
        slots[i].fd = sceIoOpen(slots[i].path, SCE_O_RDWR, 0);
        if (slots[i].fd < 0) return io_error("transfer open", slots[i].fd);
        slots[i].position = 0;
        slots[i].open = TRUE;
    }
    SceUID fd = slots[i].fd;
    // The card queue serializes requests; this descriptor has no other users.
    if (slots[i].position != (u32)off) {
        int position = sceIoLseek32(fd, off, SCE_SEEK_SET);
        if (position != off) return io_error("seek", position);
        slots[i].position = off;
#ifdef DIRECT_NOTICE
        ++seeks;
#endif
    }
#ifdef DIRECT_NOTICE
    u64 io_start = sceKernelGetProcessTimeWide();
    position_us += io_start - start;
#endif
    int bytes = write ? sceIoWrite(fd, buf, len) : sceIoRead(fd, buf, len);
    if (bytes > 0) slots[i].position += bytes;
    if (bytes != len) return io_error(write ? "write" : "read", bytes);
#ifdef DIRECT_NOTICE
    u64 end = sceKernelGetProcessTimeWide();
    transfer_us += end - start;
    if (write) write_us += end - io_start;
    ++card_transfers;
#endif
    if (write) slots[i].stat.time = OSTicksToSeconds(OSGetTime());
    file->offset = off + len;
    file->length = 0;
    return finish(cb, len);
}

s32 CARDReadAsync(CARDFileInfo* file, void* buf, s32 len, s32 off, CARDCallback cb)
{
    return transfer(file, buf, len, off, cb, FALSE);
}

s32 CARDWriteAsync(CARDFileInfo* file, void* buf, s32 len, s32 off, CARDCallback cb)
{
    return transfer(file, buf, len, off, cb, TRUE);
}

long CARDGetXferredBytes(long chan) { return chan == 0 && mounted ? transferred : CARD_RESULT_NOCARD; }
