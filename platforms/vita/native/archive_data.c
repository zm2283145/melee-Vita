#include <dolphin.h>
#include <stdint.h>
#include <string.h>
#include <melee/sc/types.h>
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/wobj.h>

// Convert metadata and pointer slots before HSD relocates them.
void vita_prepare_archive(u32* words, size_t size)
{
    if (!words || size < 32 || (uintptr_t) words % 4)
        OSPanic(__FILE__, __LINE__, "invalid archive buffer");
    for (unsigned i = 0; i < 5; ++i) words[i] = __builtin_bswap32(words[i]);
    u32 bytes = words[1], reloc = words[2], roots = words[3];
    uint64_t end = 32ULL + bytes + 4ULL * reloc + 8ULL * roots;
    if (words[0] != size || bytes < 4 || bytes % 4 || words[4] || end >= size)
        OSPanic(__FILE__, __LINE__, "archive header");
    u32* data = words + 8;
    u32* table = data + bytes / 4;
    for (unsigned i = 0; i < reloc + 2 * roots; ++i)
        table[i] = __builtin_bswap32(table[i]);
    u32 message_table = UINT32_MAX;
    for (unsigned i = 0; i < roots; ++i) {
        u32* entry = table + reloc + 2 * i;
        if (entry[0] >= bytes || entry[1] >= size - end ||
            !memchr((u8*) words + end + entry[1], 0, size - end - entry[1]))
            OSPanic(__FILE__, __LINE__, "public symbol");
        if (!strcmp((char*) words + end + entry[1], "SIS_MessageData"))
            message_table = entry[0];
    }
    for (unsigned i = 0; i < reloc; ++i) {
        if (table[i] % 4 || table[i] > bytes - 4)
            OSPanic(__FILE__, __LINE__, "relocation offset");
        u32* slot = data + table[i] / 4;
        *slot = __builtin_bswap32(*slot);
        // SdMsgBox.usd's first SIS pointer marks the end; it is not a glyph.
        if (*slot > bytes || (*slot == bytes && table[i] != message_table))
            OSPanic(__FILE__, __LINE__, "relocation target");
    }
}

static void require_range(HSD_Archive* archive, const void* ptr, size_t size)
{
    uintptr_t offset = (uintptr_t) ptr - (uintptr_t) archive->data;
    if (offset % 4 || size > archive->header.data_size || offset > archive->header.data_size - size)
        OSPanic(__FILE__, __LINE__, "scene descriptor outside archive");
}

static void swap_floats(void* data, unsigned count)
{
    u8* p = data;
    for (unsigned i = 0; i < count; ++i, p += 4) {
        u32 word;
        memcpy(&word, p, 4);
        word = __builtin_bswap32(word);
        memcpy(p, &word, 4);
    }
}

// NtMemAc and NtMsgWin use a perspective camera and two static world points.
void vita_notice_camera(HSD_Archive* archive)
{
    SceneDesc* scene = HSD_ArchiveGetPublicAddress(archive, "ScNtcCommon_scene_data");
    if (!scene) return;
    require_range(archive, scene, sizeof(*scene));
    require_range(archive, scene->cameras, sizeof(*scene->cameras));
    require_range(archive, scene->cameras[0].desc, sizeof(HSD_CameraDescPerspective));
    HSD_CameraDescPerspective* camera = &scene->cameras[0].desc->perspective;
    _Static_assert(sizeof(*camera) == 0x38 && offsetof(HSD_CameraDescPerspective, eyepos) == 0x18,
                   "notice camera ABI");
    if (camera->class_name || camera->flags || camera->up_vector ||
        __builtin_bswap16(camera->projection_type) != PROJ_PERSPECTIVE ||
        camera->eyepos == camera->interest)
        OSPanic(__FILE__, __LINE__, "unsupported notice camera");
    for (unsigned i = 4; i < 0x18; i += 2) {
        u16 word;
        memcpy(&word, (u8*) camera + i, 2);
        word = __builtin_bswap16(word);
        memcpy((u8*) camera + i, &word, 2);
    }
    swap_floats(&camera->roll, 1);
    swap_floats(&camera->nnear, 4);
    HSD_WObjDesc* points[] = { camera->eyepos, camera->interest };
    for (unsigned i = 0; i < 2; ++i) {
        require_range(archive, points[i], sizeof(*points[i]));
        if (points[i]->class_name || points[i]->robjdesc)
            OSPanic(__FILE__, __LINE__, "unsupported notice camera point");
        swap_floats(&points[i]->pos, 3);
    }
}
