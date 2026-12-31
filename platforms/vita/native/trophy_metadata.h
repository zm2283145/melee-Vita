#pragma once
#include <melee/ty/types.h>

static void trophy_files(HSD_Archive* a, ToyModelFile* files)
{
    if (a->header.file_size != 25112 || a->header.data_size != 25032)
        OSPanic(__FILE__, __LINE__, "unexpected trophy filenames revision");
    for (unsigned us = 0; us < 2; ++us) {
        unsigned count = us ? 5 : TY_TROPHY_COUNT;
        if (us) files = HSD_ArchiveGetPublicAddress(a, "tyModelFileUsTbl");
        require_range(a, files, count * sizeof(*files));
        for (unsigned i = 0; i < count; ++i) {
            ToyModelFile* file = &files[i];
            swap_words(&file->trophy_id, 1);
            if ((unsigned)file->trophy_id >= TY_TROPHY_COUNT ||
                !memchr(file->archive_name, 0, sizeof(file->archive_name)) ||
                !memchr(file->symbol_name, 0, sizeof(file->symbol_name)))
                OSPanic(__FILE__, __LINE__, "invalid trophy filename entry");
        }
    }
}

static void trophy_metadata(HSD_Archive* a, TrophyData* models)
{
    if (a->header.file_size != 19347 || a->header.data_size != 19144)
        OSPanic(__FILE__, __LINE__, "unexpected trophy metadata revision");
    TrophyData* variants = HSD_ArchiveGetPublicAddress(a, "tyInitModelDTbl");
    require_range(a, models, (TY_TROPHY_COUNT + 1) * sizeof(*models));
    require_range(a, variants, 6 * sizeof(*variants));
    for (unsigned i = 0; i <= TY_TROPHY_COUNT; ++i) {
        swap_words(&models[i], 8);
        if (models[i].id != (i == TY_TROPHY_COUNT ? -1 : (int)i))
            OSPanic(__FILE__, __LINE__, "unexpected trophy roster");
    }
    for (unsigned i = 0; i < 6; ++i) swap_words(&variants[i], 8);
    if (variants[5].id != -1) OSPanic(__FILE__, __LINE__, "trophy variant terminator");

    const struct { const char* name; unsigned count; } lists[] = {
        {"tyNoGetUsTbl", 2}, {"tyExpDifferentTbl", 6}, {"tyModelSortTbl", (TY_TROPHY_COUNT + 1) * 6},
    };
    for (unsigned i = 0; i < ARRAY_SIZE(lists); ++i) {
        u16* values = HSD_ArchiveGetPublicAddress(a, lists[i].name);
        require_range(a, values, lists[i].count * sizeof(*values));
        for (unsigned j = 0; j < lists[i].count; ++j) values[j] = __builtin_bswap16(values[j]);
    }
    // The base display table contains one duplicate ID. Keep the original
    // order: the display room takes the first match after checking overrides.
    for (int us = 0; us < 2; ++us) {
        TyDspEntry* entries = HSD_ArchiveGetPublicAddress(a, us ? "tyDisplayModelUsTbl" : "tyDisplayModelTbl");
        unsigned count = us ? 5 : TY_TROPHY_COUNT + 2;
        require_range(a, entries, count * sizeof(*entries));
        for (unsigned i = 0; i < count; ++i) {
            swap_words(&entries[i].x00, 1);
            swap_words(&entries[i].x08, 2);
        }
        if (entries[count - 1].x00 != -1) OSPanic(__FILE__, __LINE__, "trophy display terminator");
    }
}
