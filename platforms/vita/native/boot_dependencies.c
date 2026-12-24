#include <melee/gm/gmboot.c>
#include <melee/gm/gmevent.h>
#include <melee/lb/lbarchive.h>
#include <sysdolphin/baselib/archive.h>
#include <dolphin/card.h>
#include <dolphin/pad.h>
#include <dolphin/vi.h>
#include <psp2/kernel/processmgr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static void alarm_fired(OSAlarm* alarm, OSContext* context)
{
    ++fired;
}

int main(void)
{
    report("NATIVE START");
    startup();
    if (DbLevel != DbLKind_Master || !arena_size) fail("launch settings");
    OSAlarm alarm;
    OSCreateAlarm(&alarm);
    OSSetAlarm(&alarm, OSMillisecondsToTicks(1), alarm_fired);
    OSTime before = OSGetTime();
    u32 retrace = VIGetRetraceCount();
    VIWaitForRetrace();
    VIWaitForRetrace();
    if (fired != 1) fail("alarm");
    PADStatus pads[PAD_MAX_CONTROLLERS];
    PADRead(pads);
    PADClamp(pads);
    if (OSGetTime() <= before || VIGetRetraceCount() == retrace || pads[0].err ||
        !CARDProbe(0) || CARDProbe(1) || DVDConvertPathToEntrynum("/usa.ini") < 0 ||
        DVDConvertPathToEntrynum("/develop.ini") >= 0) fail("startup services");
    report("NATIVE STARTUP HSD parameters");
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
    report("NATIVE PASS boot-dependencies");
    sceKernelExitProcess(0);
    return 0;
}
