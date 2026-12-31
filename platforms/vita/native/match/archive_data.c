#include <dolphin.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <melee/sc/types.h>
#include <melee/gm/gm_181A.h>
#ifdef VITA_ONE_PLAYER
#include <melee/gm/gmevent.h>
#endif
#include <melee/gr/grcastle.h>
#include <melee/gr/grizumi.h>
#include <melee/gr/grmutecity.h>
#include <melee/gr/groldpupupu.h>
#include <melee/gr/grpushon.h>
#include <melee/gr/grzebes.h>
#include <melee/lb/forward.h>
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/wobj.h>
#include <sysdolphin/baselib/aobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/fobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/robj.h>
#include <sysdolphin/baselib/tobj.h>
#include <sysdolphin/baselib/sobjlib.h>
#include <sysdolphin/baselib/spline.h>

// Convert metadata and pointer slots before HSD relocates them.
void vita_prepare_archive(u32* words, size_t size)
{
    if (!words || size < 32 || (uintptr_t) words % 4)
        OSPanic(__FILE__, __LINE__, "invalid archive buffer");
    for (unsigned i = 0; i < 5; ++i) words[i] = __builtin_bswap32(words[i]);
    u32 bytes = words[1], reloc = words[2], roots = words[3];
    u32 externs = words[4];
    uint64_t end = 32ULL + bytes + 4ULL * reloc + 8ULL * roots + 8ULL * externs;
    if (words[0] != size || bytes < 4 || bytes % 4 || end >= size)
        OSPanic(__FILE__, __LINE__, "archive header");
    u32* data = words + 8;
    u32* table = data + bytes / 4;
    for (unsigned i = 0; i < reloc + 2 * (roots + externs); ++i)
        table[i] = __builtin_bswap32(table[i]);
    u32 sis_end_slot = UINT32_MAX;
    unsigned remaining = bytes / 4;
    for (unsigned i = 0; i < roots + externs; ++i) {
        u32* entry = table + reloc + 2 * i;
        if (entry[0] >= bytes || entry[1] >= size - end ||
            !memchr((u8*) words + end + entry[1], 0, size - end - entry[1]))
            OSPanic(__FILE__, __LINE__, "archive symbol");
        if (i >= roots) {
            // Leave binding to lbArchive_InitializeDAT after relocation.
            for (u32 offset = entry[0]; offset != UINT32_MAX; ) {
                if (offset % 4 || offset >= bytes || !remaining--)
                    OSPanic(__FILE__, __LINE__, "archive external chain");
                offset = data[offset / 4] = __builtin_bswap32(data[offset / 4]);
            }
            continue;
        }
        const char* symbol = (char*) words + end + entry[1];
        if (!strcmp(symbol, "SIS_MessageData") ||
            !strcmp(symbol, "SIS_ClearData") ||
            !strcmp(symbol, "SIS_IntroData") || !strcmp(symbol, "SIS_PrizeData"))
            sis_end_slot = entry[0];
    }
    for (unsigned i = 0; i < reloc; ++i) {
        if (table[i] % 4 || table[i] > bytes - 4)
            OSPanic(__FILE__, __LINE__, "relocation offset");
        u32* slot = data + table[i] / 4;
        *slot = __builtin_bswap32(*slot);
        // These SIS tables use their first slot as a one-past-end marker.
        if (*slot > bytes || (*slot == bytes && table[i] != sis_end_slot))
            OSPanic(__FILE__, __LINE__, "relocation target");
    }
}

#ifdef DIRECT_NOTICE
#include "notice.h"
#include "texture_decoder.h"
#include <melee/mn/mncharsel.h>
#include <melee/mn/mnstagesel.h>
#include <psp2/kernel/processmgr.h>
#include <melee/ef/types.h>
#include <melee/ft/types.h>
#include <melee/ft/kinds/ftCommon/forward.h>
#include <melee/ft/kinds/ftCommon/types.h>
#include <melee/ft/fighter.h>
#include <melee/ft/ftdata.h>
#include <melee/ft/ftparts.h>
#include <melee/gr/types.h>
#include <melee/gr/ground.h>
#include <melee/it/it_3F14.h>
#include <melee/mp/types.h>
#include <melee/lb/lbrefract.h>
#include <melee/lb/lbanim.h>
#include <melee/pl/player.h>
#include <melee/pl/types.h>
#include <sysdolphin/baselib/psstructs.h>
#endif
static void require_range_at(HSD_Archive* archive, const void* ptr, size_t size, int line)
{
    uintptr_t offset = (uintptr_t) ptr - (uintptr_t) archive->data;
    if (offset % 4 || size > archive->header.data_size || offset > archive->header.data_size - size)
        OSPanic(__FILE__, line, "scene descriptor outside archive: offset=%x size=%u data=%u",
                (unsigned)offset, (unsigned)size, (unsigned)archive->header.data_size);
}
#define require_range(a, p, n) require_range_at((a), (p), (n), __LINE__)

#ifdef DIRECT_NOTICE
static HSD_Archive* common_items;

static HSD_Joint* item_joint(HSD_Archive* a, Article* article)
{
    require_range(a, article, sizeof(*article));
    ItemModelDesc* model = article->x10_modelDesc;
    require_range(a, model, sizeof(*model));
    require_range(a, model->x0_joint, sizeof(*model->x0_joint));
    return model->x0_joint;
}

HSD_Joint* vita_item_model(int kind, HSD_Archive** archive)
{
    if (kind == It_Kind_Link_Bomb || kind == It_Kind_CLink_Bomb) {
        HSD_Archive* owner = *archive;
        ftData* ft = HSD_ArchiveGetPublicAddress(owner, kind == It_Kind_Link_Bomb ?
                                                 "ftDataLink" : "ftDataClink");
        require_range(owner, ft, sizeof(*ft));
        require_range(owner, ft->x48_items, sizeof(*ft->x48_items));
        return item_joint(owner, ft->x48_items[0].article);
    }
    HSD_Archive* a = common_items;
    bool pokemon = kind >= It_Kind_Section_Pokemon_Extended_Start &&
                   kind < It_Kind_Section_Pokemon_Extended_End;
    if (!a || (!pokemon && (unsigned)kind >= It_Kind_Section_Common_Extended_End))
        OSPanic(__FILE__, __LINE__, "common item archive or kind");
    it_804D6D20_t* items = HSD_ArchiveGetPublicAddress(a, "itPublicData");
    if (items != it_804D6D20 || items->x4 != it_804D6D24)
        OSPanic(__FILE__, __LINE__, "inactive common item archive");
    Article** table = pokemon ? items->xC : items->x4;
    unsigned index = pokemon ? kind - It_Kind_Section_Pokemon_Extended_Start : kind;
    require_range(a, table, (index + 1) * sizeof(*table));
    *archive = a;
    return item_joint(a, table[index]);
}
#endif

static void swap_words(void* data, unsigned count)
{
    u8* p = data;
    for (unsigned i = 0; i < count; ++i, p += 4) {
        u32 word;
        memcpy(&word, p, 4);
        word = __builtin_bswap32(word);
        memcpy(p, &word, 4);
    }
}

static void notice_texture(HSD_Archive* archive, HSD_TObjDesc* tex)
{
    require_range(archive, tex, sizeof(*tex));
    if (tex->class_name || tex->next || tex->tlutdesc || tex->lod)
        OSPanic(__FILE__, __LINE__, "unsupported card texture");
    swap_words(&tex->id, 13);
    swap_words(&tex->blend_flags, 3);
    if (tex->tev) {
        require_range(archive, tex->tev, sizeof(*tex->tev));
        swap_words(&tex->tev->active, 1);
    }
    HSD_ImageDesc* image = tex->imagedesc;
    require_range(archive, image, sizeof(*image));
    image->width = __builtin_bswap16(image->width);
    image->height = __builtin_bswap16(image->height);
    swap_words(&image->format, 4);
    if (image->format != GX_TF_I4 || image->mipmap || !image->width || !image->height ||
        image->width > 1024 || image->height > 1024)
        OSPanic(__FILE__, __LINE__, "invalid card image");
    require_range(archive, image->image_ptr, ((image->width + 7) / 8) * ((image->height + 7) / 8) * 32);
}

static void card_animation(HSD_Archive* archive, HSD_MatAnimJoint** animations)
{
    require_range(archive, animations, 2 * sizeof(*animations));
    HSD_MatAnimJoint* root = animations[0];
    require_range(archive, root, sizeof(*root));
    require_range(archive, root->child, sizeof(*root));
    if (animations[1] || root->next || root->matanim || root->child->next || root->child->child)
        OSPanic(__FILE__, __LINE__, "unsupported card animation hierarchy");
    HSD_MatAnim* mat = root->child->matanim;
    HSD_AObjDesc* anim = NULL;
    for (unsigned i = 0; mat; ++i, mat = mat->next) {
        require_range(archive, mat, sizeof(*mat));
        if (i >= 4 || mat->texanim || mat->renderanim || (i != 1 && mat->aobjdesc))
            OSPanic(__FILE__, __LINE__, "unsupported card material animation");
        if (i == 1) anim = mat->aobjdesc;
    }
    require_range(archive, anim, sizeof(*anim));
    swap_words(&anim->flags, 2);
    HSD_FObjDesc* track = anim->fobjdesc;
    for (unsigned i = 0; i < 3; ++i, track = track->next) {
        require_range(archive, track, sizeof(*track));
        swap_words(&track->length, 2);
        // The FObj interpreter already reads the packed key stream low byte first.
        if (track->type != 4 + i || !track->length)
            OSPanic(__FILE__, __LINE__, "unexpected card color track");
        require_range(archive, track->ad, track->length);
    }
    if (track) OSPanic(__FILE__, __LINE__, "extra card tracks");
}

static void notice_draw(HSD_Archive* archive, HSD_DObjDesc* draw)
{
    require_range(archive, draw, sizeof(*draw));
    HSD_MObjDesc* material = draw->mobjdesc;
    HSD_PObjDesc* poly = draw->pobjdesc;
    require_range(archive, material, sizeof(*material));
    require_range(archive, poly, sizeof(*poly));
    require_range(archive, material->mat, sizeof(*material->mat));
    swap_words(&material->rendermode, 1);
    swap_words(&material->mat->alpha, 2);
    if (material->texdesc) notice_texture(archive, material->texdesc);
    poly->flags = __builtin_bswap16(poly->flags);
    poly->n_display = __builtin_bswap16(poly->n_display);
    if (draw->class_name || material->class_name || material->renderdesc || material->pedesc ||
        poly->class_name || poly->next || !poly->n_display)
        OSPanic(__FILE__, __LINE__, "unsupported notice polygon");
    require_range(archive, poly->display, poly->n_display * 32);
}

static void card_model(HSD_Archive* archive, SceneDesc* scene)
{
    _Static_assert(sizeof(HSD_Joint) == 64 && sizeof(HSD_VtxDescList) == 24 &&
                   sizeof(HSD_TObjDesc) == 92 && sizeof(HSD_FObjDesc) == 20, "card model ABI");
    require_range(archive, scene->models, 2 * sizeof(*scene->models));
    DynamicModelDesc* model = scene->models[0];
    require_range(archive, model, sizeof(*model));
    if (scene->models[1] || model->anims || model->shapeanims)
        OSPanic(__FILE__, __LINE__, "unsupported card model");
    HSD_Joint* joint = model->joint;
    for (int i = 0; i < 2; ++i) {
        require_range(archive, joint, sizeof(*joint));
        swap_words(&joint->flags, 1);
        swap_words(&joint->rotation, 9);
        if (joint->class_name || joint->next || joint->mtx || joint->robjdesc ||
            (joint->flags & (JOBJ_PTCL | JOBJ_SPLINE)))
            OSPanic(__FILE__, __LINE__, "unsupported card joint");
        if (!i) {
            if (joint->u.dobjdesc) OSPanic(__FILE__, __LINE__, "unexpected card root geometry");
            joint = joint->child;
        }
    }
    if (joint->child) OSPanic(__FILE__, __LINE__, "extra card joint");
    HSD_DObjDesc* draw = joint->u.dobjdesc;
    HSD_VtxDescList* tables[2] = { NULL, NULL };
    for (int i = 0; i < 4; ++i, draw = draw->next) {
        notice_draw(archive, draw);
        HSD_PObjDesc* poly = draw->pobjdesc;
        if (poly->u.joint || poly->n_display != 1)
            OSPanic(__FILE__, __LINE__, "unsupported card polygon");
        // Both textured polygons share one table; both solid polygons share the other.
        int textured = draw->mobjdesc->texdesc != NULL;
        if (tables[textured] && tables[textured] == poly->verts) {
#ifdef DIRECT_NOTICE
            notice_mesh(archive, poly);
#endif
            continue;
        }
        if (tables[textured]) OSPanic(__FILE__, __LINE__, "unexpected card vertex table");
        tables[textured] = poly->verts;
        require_range(archive, poly->verts, (2 + textured) * sizeof(*poly->verts));
        for (int j = 0; j <= 1 + textured; ++j) {
            HSD_VtxDescList* v = &poly->verts[j];
            swap_words(&v->attr, 4);
            v->stride = __builtin_bswap16(v->stride);
            if (v->attr != (j == 0 ? GX_VA_POS : j <= textured ? GX_VA_TEX0 : GX_VA_NULL))
                OSPanic(__FILE__, __LINE__, "card vertex attribute");
            if (v->attr != GX_VA_NULL) require_range(archive, v->vertex, v->stride);
        }
#ifdef DIRECT_NOTICE
        notice_mesh(archive, poly);
#endif
    }
    if (draw || !tables[0] || !tables[1]) OSPanic(__FILE__, __LINE__, "card draw list");
    card_animation(archive, model->matanims);
}

// NtMsgWin shares both vertex descriptors and single-joint weight lists.
struct WindowData {
    void* tables[6];
    void* weights[9];
    unsigned joints, draws, animations, tracks;
};

#define first_reference(entries, count, value) \
    record_reference(entries, count, value, __LINE__)

static int record_reference(void** entries, unsigned count, void* value, int line)
{
    for (unsigned i = 0; i < count; ++i) {
        if (entries[i] == value) return 0;
        if (!entries[i]) {
            entries[i] = value;
            return 1;
        }
    }
    OSPanic(__FILE__, line, "archive reference table full count=%u", count);
}

static void window_polygon(HSD_Archive* a, struct WindowData* data, HSD_PObjDesc* p)
{
    if (!p->verts) OSPanic(__FILE__, __LINE__, "missing window vertices");
    if (first_reference(data->tables, 6, p->verts)) {
        for (int i = 0; ; ++i) {
            if (i > 3) OSPanic(__FILE__, __LINE__, "window vertex table");
            HSD_VtxDescList* v = &p->verts[i];
            require_range(a, v, sizeof(*v));
            swap_words(&v->attr, 4);
            v->stride = __builtin_bswap16(v->stride);
            if (v->attr == GX_VA_NULL) break;
            if (v->attr_type == GX_INDEX8) {
                if (v->stride != 4 && v->stride != 6)
                    OSPanic(__FILE__, __LINE__, "window vertex stride");
                require_range(a, v->vertex, v->stride);
            } else if (v->attr_type != GX_DIRECT) {
                OSPanic(__FILE__, __LINE__, "window vertex mode");
            }
        }
    }
    if ((p->flags & 0x3000) == POBJ_ENVELOPE) {
        for (int i = 0; ; ++i) {
            require_range(a, &p->u.envelope_p[i], sizeof(HSD_EnvelopeList));
            HSD_EnvelopeDesc* e = p->u.envelope_p[i];
            if (!e) break;
            if (i >= 4) OSPanic(__FILE__, __LINE__, "extra window envelope");
            if (!first_reference(data->weights, 9, e)) continue;
            require_range(a, e, sizeof(*e) * 2);
            require_range(a, e->joint, sizeof(*e->joint));
            swap_words(&e->weight, 1);
            if (e->weight != 1 || e[1].joint)
                OSPanic(__FILE__, __LINE__, "invalid window weight");
        }
    } else if ((p->flags & 0x3000) != POBJ_SKIN || p->u.joint) {
        OSPanic(__FILE__, __LINE__, "unexpected window skin");
    }
}

static void window_joints(HSD_Archive* a, struct WindowData* data, HSD_Joint* j)
{
    for (; j; j = j->next) {
        require_range(a, j, sizeof(*j));
        swap_words(&j->flags, 1);
        if (++data->joints > 21 || j->class_name || j->robjdesc ||
            (j->flags & (JOBJ_PTCL | JOBJ_SPLINE)))
            OSPanic(__FILE__, __LINE__, "invalid window joint");
        swap_words(&j->rotation, 9);
        if (j->mtx) {
            require_range(a, j->mtx, sizeof(Mtx));
            swap_words(j->mtx, 12);
        }
        for (HSD_DObjDesc* d = j->u.dobjdesc; d; d = d->next) {
            if (++data->draws > 9) OSPanic(__FILE__, __LINE__, "extra window draw");
            notice_draw(a, d);
            window_polygon(a, data, d->pobjdesc);
#ifdef DIRECT_NOTICE
            notice_mesh(a, d->pobjdesc);
#endif
        }
        window_joints(a, data, j->child);
    }
}

static void window_animation(HSD_Archive* a, struct WindowData* data, HSD_AnimJoint* j)
{
    for (; j; j = j->next) {
        require_range(a, j, sizeof(*j));
        if (++data->animations > 12 || j->robj_anim)
            OSPanic(__FILE__, __LINE__, "invalid window animation");
        swap_words(&j->flags, 1);
        HSD_AObjDesc* anim = j->aobjdesc;
        if (anim) {
            require_range(a, anim, sizeof(*anim));
            swap_words(&anim->flags, 2);
            HSD_FObjDesc* f = anim->fobjdesc;
            require_range(a, f, sizeof(*f));
            swap_words(&f->length, 2);
            if (anim->obj_id || anim->end_frame != 10 || f->next ||
                f->type != HSD_A_J_TRAX || !f->length)
                OSPanic(__FILE__, __LINE__, "invalid window track");
            require_range(a, f->ad, f->length);
            ++data->tracks;
        }
        window_animation(a, data, j->child);
    }
}

static void window_models(HSD_Archive* a, SceneDesc* scene)
{
    struct WindowData data = { 0 };
    require_range(a, scene->models, 3 * sizeof(*scene->models));
    if (scene->models[2]) OSPanic(__FILE__, __LINE__, "extra window model");
    for (int i = 0; i < 2; ++i) {
        DynamicModelDesc* model = scene->models[i];
        require_range(a, model, sizeof(*model));
        if (model->matanims || model->shapeanims || (!i && model->anims))
            OSPanic(__FILE__, __LINE__, "unexpected window model");
        window_joints(a, &data, model->joint);
        if (i) {
            require_range(a, model->anims, 2 * sizeof(*model->anims));
            if (model->anims[1]) OSPanic(__FILE__, __LINE__, "extra window animation");
            window_animation(a, &data, model->anims[0]);
        }
    }
    if (data.joints != 21 || data.draws != 9 || data.animations != 12 || data.tracks != 2)
        OSPanic(__FILE__, __LINE__, "window model layout");
}

static void perspective(HSD_Archive* archive, HSD_CameraDescPerspective* camera)
{
    require_range(archive, camera, sizeof(*camera));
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
    swap_words(&camera->roll, 1);
    swap_words(&camera->nnear, 4);
    HSD_WObjDesc* points[] = { camera->eyepos, camera->interest };
    for (unsigned i = 0; i < 2; ++i) {
        require_range(archive, points[i], sizeof(*points[i]));
        if (points[i]->class_name || points[i]->robjdesc)
            OSPanic(__FILE__, __LINE__, "unsupported notice camera point");
        swap_words(&points[i]->pos, 3);
    }
}

#ifdef DIRECT_NOTICE
struct ModelData {
    bool move;
    bool judge;
    bool copy_costume;
    bool shared_tracks;
    void* tables[34];
    void* palettes[34];
    void** stock_palettes;
    UnkStageDat* live_ground;
    u8* weights;
    void** materials;
    HSD_Joint* path;
    unsigned joints, draws, tracks, images;
    bool stage, material_only, effect, game_banner, interface, shadow_ball, costume, score_popup, training, clear, trophy, staff, approach;
};

static unsigned model_image_limit(const struct ModelData* data)
{
    // Mushroom Kingdom II model 2 has 113 static images and three 138-key clips.
    return data->live_ground ? 527 : data->stock_palettes ? 1024 : 502;
}

static void model_image(HSD_Archive* a, struct ModelData* data, HSD_ImageDesc* image)
{
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    require_range(a, image, sizeof(*image));
    image->width = __builtin_bswap16(image->width);
    image->height = __builtin_bswap16(image->height);
    swap_words(&image->format, 4);
    // Roy and Zelda use non-mipmapped CMPR costume textures up to 320 rows.
    unsigned max_height = data->live_ground ? 512 :
        data->staff && image->format == GX_TF_C8 ? 384 :
        data->staff && image->format == GX_TF_RGBA8 ? 325 :
        data->costume && image->format == GX_TF_CMPR ? 320 : 256;
    if (++data->images > model_image_limit(data) || (image->mipmap && (!data->live_ground || image->mipmap != 1)) ||
        !image->width || !image->height ||
        (data->game_banner ? (image->width != 528 || image->height != 144 || image->format != GX_TF_C8)
                           : (image->width > 512 || image->height > max_height) &&
                             !(data->clear && image->width == 536 &&
                               image->height == 58 && image->format == GX_TF_IA4) &&
                             !(data->interface && image->format == GX_TF_C8 &&
                               ((image->width == 528 && image->height == 164) ||
                                (image->width == 532 && image->height == 172) ||
                                (image->width == 536 && image->height == 184)))))
        OSPanic(__FILE__, __LINE__, "invalid model image %ux%u format=%u mip=%u",
                image->width, image->height, image->format, image->mipmap);
    unsigned columns = 8, rows = 8, block_bytes = 32;
    switch (image->format) {
    case GX_TF_I4: case GX_TF_CMPR: break;
    case GX_TF_I8: case GX_TF_IA4: rows = 4; break;
    case GX_TF_IA8: case GX_TF_RGB565: case GX_TF_RGB5A3: columns = rows = 4; break;
    case GX_TF_RGBA8:
        if (!data->move && !data->live_ground && !data->costume && !data->trophy)
            OSPanic(__FILE__, __LINE__, "unexpected RGBA8 texture");
        // Hand costumes, Mario's trophy and Yoshi's star store AR and GB planes per tile.
        columns = rows = 4;
        block_bytes = 64;
        break;
    case GX_TF_C4:
        if (!data->weights && !data->move && !data->effect && !data->score_popup && !data->live_ground && !data->clear && !data->stock_palettes && !data->trophy)
            OSPanic(__FILE__, __LINE__, "unexpected C4 texture");
        break;
    case GX_TF_C8:
        if (!data->stage && !data->move && !data->effect) OSPanic(__FILE__, __LINE__, "indexed title texture");
        rows = 4;
        break;
    default: OSPanic(__FILE__, __LINE__, "model texture format");
    }
    require_range(a, image->image_ptr, ((image->width + columns - 1) / columns) *
                  ((image->height + rows - 1) / rows) * block_bytes);
}

static void animation_path(HSD_Archive* a, HSD_Joint* joint, bool embedded)
{
    require_range(a, joint, sizeof(*joint));
    swap_words(&joint->flags, 1);
    if (!(joint->flags & JOBJ_SPLINE) || joint->class_name || joint->child ||
        (!embedded && joint->next) || joint->mtx || joint->robjdesc)
        OSPanic(__FILE__, __LINE__, "unsupported path joint");
    swap_words(&joint->rotation, 9);
    HSD_Spline* path = joint->u.spline;
    require_range(a, path, sizeof(*path));
    path->numcv = __builtin_bswap16(path->numcv);
    if (path->type > 3 || path->numcv < 2 || !!path->segPoly != !!path->type)
        OSPanic(__FILE__, __LINE__, "unsupported animation spline");
    swap_words(&path->tension, 1);
    swap_words(&path->totalLength, 1);
    // Cubic Bezier segments share endpoints; cardinal and B-splines use padding.
    unsigned points = path->type == 1 ? 3 * (path->numcv - 1) + 1 :
                      path->numcv + (path->type ? 2 : 0);
    require_range(a, path->cv, points * sizeof(*path->cv));
    require_range(a, path->segLength, path->numcv * sizeof(*path->segLength));
    swap_words(path->cv, points * 3);
    if (path->segPoly) {
        require_range(a, path->segPoly, (path->numcv - 1) * sizeof(*path->segPoly));
        swap_words(path->segPoly, (path->numcv - 1) * 5);
    }
    swap_words(path->segLength, path->numcv);
    // GrTMr repeats control points. HSD skips zero spans for interior samples.
    if (path->segLength[0] != 0 || path->segLength[path->numcv - 1] != 1)
        OSPanic(__FILE__, __LINE__, "animation path endpoints");
    for (int i = 1; i < path->numcv; ++i)
        if (!(path->segLength[i] >= path->segLength[i - 1]))
            OSPanic(__FILE__, __LINE__, "animation path segment");
}

static void animation_tracks(HSD_Archive* a, unsigned* tracks, HSD_AObjDesc* anim,
                             bool position, HSD_Joint* embedded)
{
    if (!anim) return;
    require_range(a, anim, sizeof(*anim));
    swap_words(&anim->flags, 2);
    if (anim->obj_id && (HSD_Joint*)anim->obj_id != embedded) {
        if (!position) OSPanic(__FILE__, __LINE__, "unexpected track binding");
        animation_path(a, (HSD_Joint*)anim->obj_id, false);
    }
    for (HSD_FObjDesc* f = anim->fobjdesc; f; f = f->next) {
        require_range(a, f, sizeof(*f));
        swap_words(&f->length, 2);
        if (++*tracks > 175 || !f->length) OSPanic(__FILE__, __LINE__, "animation keys");
        require_range(a, f->ad, f->length);
    }
}

static u8* envelope_map(HSD_Archive* archive)
{
    // Shared envelopes must be converted once per aligned archive offset.
    u8* map = calloc(1 + (archive->header.data_size - 1) / 32, 1);
    if (!map) OSPanic(__FILE__, __LINE__, "envelope map allocation");
    return map;
}

static bool converted_offset(HSD_Archive* a, u8* map, const void* ptr)
{
    unsigned offset = (const u8*)ptr - a->data;
    u8 mask = 1u << ((offset / 4) % 8);
    if (map[offset / 32] & mask) return true;
    map[offset / 32] |= mask;
    return false;
}

static void model_polygon(HSD_Archive* a, struct ModelData* data, HSD_PObjDesc* p)
{
    require_range(a, p, sizeof(*p));
    p->flags = __builtin_bswap16(p->flags);
    p->n_display = __builtin_bswap16(p->n_display);
    if (p->class_name || !p->n_display) OSPanic(__FILE__, __LINE__, "model polygon");
    require_range(a, p->display, p->n_display * 32);
    if (data->weights && (p->flags & 0x3000) == POBJ_ENVELOPE) {
        for (unsigned i = 0; ; ++i) {
            require_range(a, &p->u.envelope_p[i], sizeof(*p->u.envelope_p));
            HSD_EnvelopeDesc* e = p->u.envelope_p[i];
            if (!e) break;
            if (i >= 10) OSPanic(__FILE__, __LINE__, "fighter matrix palette");
            require_range(a, e, sizeof(*e));
            if (converted_offset(a, data->weights, e)) continue;
            for (;; ++e) {
                require_range(a, e, sizeof(*e));
                if (!e->joint) break;
                require_range(a, e->joint, sizeof(*e->joint));
                swap_words(&e->weight, 1);
                if (!(e->weight >= 0 && e->weight <= 1))
                    OSPanic(__FILE__, __LINE__, "fighter envelope weight");
            }
        }
    } else if ((data->clear || data->approach) && p->flags == 0x9000) {
        HSD_ShapeSetDesc* s = p->u.shape_set;
        require_range(a, s, sizeof(*s));
        s->flags = __builtin_bswap16(s->flags);
        s->nb_shape = __builtin_bswap16(s->nb_shape);
        swap_words(&s->nb_vertex_index, 1);
        swap_words(&s->nb_normal_index, 1);
        if (s->flags != 5 || s->vertex_desc != p->verts ||
            (data->approach ? (s->nb_shape != 3 || s->nb_vertex_index != 513 ||
                               s->nb_normal_index || s->normal_desc || s->normal_idx_list) :
                              (s->nb_shape != 11 || s->nb_vertex_index != 441 ||
                               s->nb_normal_index != 441 || s->normal_desc != p->verts + 1)))
            OSPanic(__FILE__, __LINE__, "interface shape layout");
        require_range(a, s->vertex_idx_list, s->nb_shape * sizeof(u8*));
        if (s->nb_normal_index) require_range(a, s->normal_idx_list, s->nb_shape * sizeof(u8*));
        for (unsigned i = 0; i < s->nb_shape; ++i) {
            require_range(a, s->vertex_idx_list[i], 2 * s->nb_vertex_index);
            if (s->nb_normal_index) require_range(a, s->normal_idx_list[i], 2 * s->nb_normal_index);
        }
    } else if (data->live_ground && (p->flags & 0x3000) == POBJ_ENVELOPE) {
        // envelope_palette() reads ground weights in the archive's byte order.
        for (unsigned i = 0; ; ++i) {
            require_range(a, &p->u.envelope_p[i], sizeof(*p->u.envelope_p));
            HSD_EnvelopeDesc* e = p->u.envelope_p[i];
            if (!e) break;
            if (i >= 10) OSPanic(__FILE__, __LINE__, "ground matrix palette");
            for (;; ++e) {
                require_range(a, e, sizeof(*e));
                if (!e->joint) break;
                require_range(a, e->joint, sizeof(*e->joint));
            }
        }
    } else if (data->live_ground) {
        if ((p->flags & 0x3000) != POBJ_SKIN)
            OSPanic(__FILE__, __LINE__, "unsupported ground polygon flags=%x", p->flags);
        if (p->u.joint) require_range(a, p->u.joint, sizeof(*p->u.joint));
    } else if (p->u.joint || (data->weights || data->effect ? (p->flags & 0x3000) != POBJ_SKIN :
                               (p->flags != 0x8000 && !(data->interface && !p->flags)) || p->next)) {
        OSPanic(__FILE__, __LINE__, "model skin");
    }
    if (first_reference(data->tables, ARRAY_SIZE(data->tables), p->verts)) {
        // Kongo Jungle 64 has two meshes with position and TEX0 through TEX4.
        unsigned limit = data->weights ? 16 : data->live_ground ? 6 : 4;
        for (unsigned i = 0; ; ++i) {
            if (i > limit) OSPanic(__FILE__, __LINE__, "model attribute count");
            HSD_VtxDescList* v = &p->verts[i];
            require_range(a, v, sizeof(*v));
            swap_words(&v->attr, 4);
            v->stride = __builtin_bswap16(v->stride);
            if (v->attr == GX_VA_NULL) break;
            if (v->attr_type != GX_DIRECT) require_range(a, v->vertex, v->stride);
        }
    }
}

static bool stage_converted(HSD_Archive* archive, const void* root);

static void model_palette(HSD_Archive* a, struct ModelData* data, HSD_TlutDesc* palette)
{
    require_range(a, palette, sizeof(*palette));
    if (data->stock_palettes ? !first_reference(data->stock_palettes, 146, palette) :
        data->live_ground ? stage_converted(a, palette) :
        !first_reference(data->palettes, ARRAY_SIZE(data->palettes), palette)) return;
    swap_words(&palette->fmt, 2);
    palette->n_entries = __builtin_bswap16(palette->n_entries);
    // Articuno's C8 table stores 376 entries, though indices are still bytes.
    if (!palette->n_entries || (palette->n_entries > 256 &&
        !(data->move && palette->n_entries == 376)) ||
        (palette->fmt != GX_TL_IA8 && palette->fmt != GX_TL_RGB565 && palette->fmt != GX_TL_RGB5A3))
        OSPanic(__FILE__, __LINE__, "model palette");
    require_range(a, palette->lut, palette->n_entries * sizeof(*palette->lut));
}

static void model_draw(HSD_Archive* a, struct ModelData* data, HSD_DObjDesc* d)
{
    require_range(a, d, sizeof(*d));
    HSD_MObjDesc* m = d->mobjdesc;
    HSD_PObjDesc* p = d->pobjdesc;
    require_range(a, m, sizeof(*m));
    require_range(a, p, sizeof(*p));
    // Fighter_Init allocates 0x1f0 bytes for 124 display object pointers.
    unsigned limit = data->live_ground ? 1152 : data->staff ? 317 : data->weights ? 124 : data->trophy ? 115 :
                     data->training ? 54 : data->judge ? 102 : data->move ? 36 : 34;
    if (++data->draws > limit || d->class_name || m->class_name || m->renderdesc)
        OSPanic(__FILE__, __LINE__, "model draw layout");
    for (HSD_PObjDesc* poly = p; poly; poly = poly->next) model_polygon(a, data, poly);
    if (data->staff && converted_offset(a, data->weights, m)) return;
    if (data->materials && !first_reference(data->materials, data->judge ? 102 : 32, m)) return;
    require_range(a, m->mat, sizeof(*m->mat));
    if (m->pedesc) require_range(a, m->pedesc, sizeof(*m->pedesc));
    // Stage receivers were converted before Ground added RENDER_SHADOW.
    UnkStageDat* map = data->live_ground;
    int receiver = 0;
    while (map && receiver < map->unk2C && map->unk28[receiver] != m) ++receiver;
    if (!map || receiver == map->unk2C) swap_words(&m->rendermode, 1);
    swap_words(&m->mat->alpha, 2);
    for (HSD_TObjDesc* t = m->texdesc; t; t = t->next) {
        require_range(a, t, sizeof(*t));
        if (data->staff && converted_offset(a, data->weights, t)) break;
        if (t->class_name || (t->lod && !data->move && !data->live_ground && !data->costume) ||
            (t->tlutdesc && !data->stage && !data->move && !data->effect))
            OSPanic(__FILE__, __LINE__, "model texture");
        if (t->lod && (!data->live_ground || !stage_converted(a, t->lod))) {
            require_range(a, t->lod, sizeof(*t->lod));
            swap_words(&t->lod->minFilt, 2);
            swap_words(&t->lod->max_anisotropy, 1);
            if (!data->live_ground && (t->lod->minFilt != (data->costume && !data->copy_costume ? GX_NEAR : GX_LINEAR) ||
                                       t->lod->LODBias || t->lod->max_anisotropy))
                OSPanic(__FILE__, __LINE__, "model texture LOD");
        }
        swap_words(&t->id, 13);
        swap_words(&t->blend_flags, 3);
        if (t->tev) {
            require_range(a, t->tev, sizeof(*t->tev));
            swap_words(&t->tev->active, 1);
        }
        require_range(a, t->imagedesc, sizeof(*t->imagedesc));
        if (!data->staff || !converted_offset(a, data->weights, t->imagedesc))
            model_image(a, data, t->imagedesc);
        HSD_TlutDesc* palette = t->tlutdesc;
        if (!!palette != (t->imagedesc->format == GX_TF_C8 || t->imagedesc->format == GX_TF_C4))
            OSPanic(__FILE__, __LINE__, "model palette mismatch");
        if (palette) model_palette(a, data, palette);
    }
    if (data->material_only) return;
    if (!data->weights && !(data->stage && stage_info.grkind == Gr_Kind_Castle))
        title_mesh(a, p, !data->stage && data->joints > 31);
    if (data->stage)
        for (HSD_TObjDesc* t = m->texdesc; t; t = t->next)
            demo_texture(t);
}

static void stage_joints(HSD_Archive* a, struct ModelData* data, HSD_Joint* j)
{
    for (; j; j = j->next) {
        require_range(a, j, sizeof(*j));
        if (data->effect && (__builtin_bswap32(j->flags) & JOBJ_SPLINE)) {
            if (data->path || ++data->joints > 64) OSPanic(__FILE__, __LINE__, "effect path");
            data->path = j;
            animation_path(a, j, true);
            continue;
        }
        if (data->live_ground && (__builtin_bswap32(j->flags) & JOBJ_SPLINE)) {
            // A path joint in the ground tree. An animation track may name the same joint.
            if (++data->joints > 256 || j->child) OSPanic(__FILE__, __LINE__, "ground path joint");
            if (!stage_converted(a, j)) animation_path(a, j, true);
            continue;
        }
        swap_words(&j->flags, 1);
        if (data->live_ground && (j->flags & (JOBJ_INSTANCE | JOBJ_PTCL)))
            OSPanic(__FILE__, __LINE__, "ground joint offset=%x flags=%x",
                    (unsigned)((u8*)j - a->data), j->flags);
        if (++data->joints > (data->live_ground ? 256 : 64) || j->class_name ||
            (j->mtx && !data->live_ground) || j->robjdesc || (j->flags & (JOBJ_SPLINE | JOBJ_PTCL)))
            OSPanic(__FILE__, __LINE__, "unsupported stage joint offset=%x flags=%x mtx=%d robj=%d",
                    (unsigned)((u8*)j - a->data), j->flags, j->mtx != NULL, j->robjdesc != NULL);
        // hierarchy() reads a ground joint's bind matrix in the archive's byte order.
        if (j->mtx) require_range(a, j->mtx, sizeof(Mtx));
        swap_words(&j->rotation, 9);
        for (HSD_DObjDesc* d = j->u.dobjdesc; d; d = d->next) model_draw(a, data, d);
        stage_joints(a, data, j->child);
    }
}

static void stage_joint_tracks(HSD_Archive* a, struct ModelData* data,
                               HSD_AnimJoint* node, unsigned* remaining)
{
    for (; node; node = node->next) {
        require_range(a, node, sizeof(*node));
        if (!*remaining)
            OSPanic(__FILE__, __LINE__, "stage animation hierarchy");
        if (node->robj_anim) {
            require_range(a, node->robj_anim, sizeof(*node->robj_anim));
            if (!data->move || node->robj_anim->next || node->robj_anim->aobjdesc)
                OSPanic(__FILE__, __LINE__, "item constraint animation");
        }
        --*remaining;
        swap_words(&node->flags, 1);
        unsigned joint_tracks = 0;
        HSD_Joint* bound = data->path;
        if (data->live_ground && node->aobjdesc) {
            require_range(a, node->aobjdesc, sizeof(*node->aobjdesc));
            HSD_Joint* path = (HSD_Joint*)node->aobjdesc->obj_id;
            if (path && stage_converted(a, path)) bound = path;
        }
        animation_tracks(a, data->move || data->staff ? &joint_tracks : &data->tracks, node->aobjdesc,
                         data->live_ground || data->staff ||
                         (data->stage && stage_info.grkind == Gr_Kind_Story), bound);
        stage_joint_tracks(a, data, node->child, remaining);
    }
}

static void stage_material_tracks(HSD_Archive* a, struct ModelData* data,
                                  HSD_MatAnimJoint* node, unsigned* remaining)
{
    for (; node; node = node->next) {
        require_range(a, node, sizeof(*node));
        if (!*remaining) OSPanic(__FILE__, __LINE__, "extra stage material joint");
        --*remaining;
        for (HSD_MatAnim* mat = node->matanim; mat; mat = mat->next) {
            require_range(a, mat, sizeof(*mat));
            if (!data->draws || mat->renderanim)
                OSPanic(__FILE__, __LINE__, "stage material track");
            --data->draws;
            // The credits backdrop has 429 tracks spread over 317 materials.
            unsigned material_tracks = 0;
            unsigned* tracks = data->staff ? &material_tracks : &data->tracks;
            animation_tracks(a, tracks, mat->aobjdesc, false, NULL);
            unsigned layers = 0;
            for (HSD_TexAnim* tex = mat->texanim; tex; tex = tex->next) {
                require_range(a, tex, sizeof(*tex));
                swap_words(&tex->id, 1);
                // Both five-coordinate GrOk materials animate all five layers.
                if (++layers > (data->live_ground ? 5 : 2))
                    OSPanic(__FILE__, __LINE__, "unsupported stage texture keys");
                if (tex->imagetbl || tex->tluttbl || tex->n_imagetbl || tex->n_tluttbl) {
                    tex->n_imagetbl = __builtin_bswap16(tex->n_imagetbl);
                    tex->n_tluttbl = __builtin_bswap16(tex->n_tluttbl);
                    if (data->shadow_ball || data->weights || data->move || data->effect || data->live_ground) {
                        if (!tex->n_imagetbl || tex->n_imagetbl > model_image_limit(data) - data->images ||
                            (!!tex->tluttbl != !!tex->n_tluttbl) ||
                            (tex->n_tluttbl && tex->n_tluttbl != tex->n_imagetbl))
                            OSPanic(__FILE__, __LINE__, "fighter texture keys");
                    } else if (data->score_popup) {
                        if ((tex->n_imagetbl != 2 && tex->n_imagetbl != 3) ||
                            tex->n_tluttbl != tex->n_imagetbl)
                            OSPanic(__FILE__, __LINE__, "score popup texture keys");
                    } else if (data->training) {
                        if (tex->n_tluttbl || tex->tluttbl || (tex->n_imagetbl != 14 &&
                            (tex->n_imagetbl < 3 || tex->n_imagetbl > 6)))
                            OSPanic(__FILE__, __LINE__, "training texture keys");
                    } else if (data->stock_palettes) {
                        if (!((tex->n_imagetbl == 130 && tex->n_tluttbl == 130 && tex->tluttbl) ||
                              (tex->n_imagetbl == 11 && !tex->n_tluttbl && !tex->tluttbl)))
                            OSPanic(__FILE__, __LINE__, "stock icon keys");
                    } else if (data->interface) {
                        bool record_digits = tex->n_imagetbl == 11 &&
                            (a->header.file_size == 35978 || a->header.file_size == 36746);
                        if (tex->n_tluttbl || tex->tluttbl || (!record_digits &&
                            tex->n_imagetbl != 16 && tex->n_imagetbl != 10 && tex->n_imagetbl != 7 && tex->n_imagetbl != 4 &&
                            tex->n_imagetbl != 3 && tex->n_imagetbl != 2))
                            OSPanic(__FILE__, __LINE__, "interface texture keys");
                    } else
                        OSPanic(__FILE__, __LINE__, "unexpected costume texture keys");
                    require_range(a, tex->imagetbl, tex->n_imagetbl * sizeof(*tex->imagetbl));
                    if (tex->n_tluttbl)
                        require_range(a, tex->tluttbl, tex->n_tluttbl * sizeof(*tex->tluttbl));
                    for (unsigned i = 0; i < tex->n_imagetbl; ++i) {
                        model_image(a, data, tex->imagetbl[i]);
                        if (tex->n_tluttbl) model_palette(a, data, tex->tluttbl[i]);
                    }
                }
                animation_tracks(a, tracks, tex->aobjdesc, false, NULL);
            }
        }
        stage_material_tracks(a, data, node->child, remaining);
    }
}

// Sudden Death and results can reuse preloaded archives after scene teardown.
static struct {
    HSD_Archive* archive;
    const void* root;
} stage_conversions[256];

static void forget_stage(HSD_Archive* archive)
{
    for (unsigned i = 0; i < ARRAY_SIZE(stage_conversions); ++i)
        if (stage_conversions[i].archive == archive)
            stage_conversions[i].archive = NULL;
}

static bool stage_converted(HSD_Archive* archive, const void* root)
{
    unsigned empty = ARRAY_SIZE(stage_conversions);
    for (unsigned i = 0; i < ARRAY_SIZE(stage_conversions); ++i) {
        if (stage_conversions[i].archive == archive && stage_conversions[i].root == root)
            return true;
        if (!stage_conversions[i].archive) empty = i;
    }
    if (empty == ARRAY_SIZE(stage_conversions))
        OSPanic(__FILE__, __LINE__, "archive conversion capacity");
    stage_conversions[empty].archive = archive;
    stage_conversions[empty].root = root;
    return false;
}

#ifdef STOCK_CALLBACKS
#include <melee/ft/kinds/ftKirby/ftkirby.h>
enum { KirbyGanon = 27, KirbyPikachu, KirbyLuigi, KirbyCaptain, KirbyDonkey,
       KirbyKoopa, KirbyIce, KirbyEmblem, KirbyStar,
#ifdef VITA_REGULAR_ENDING
       EndingTrophy, EndingStand, EndingDisplay, EndingBackdrop,
       EndingStaff, EndingNotice, AdventureIntro,
#endif
       LinkSegments, YoungLinkSegments, ChainSegments, GrappleSegments, BelaySegments, YoyoSegments,
       CopyArchiveBase };
static HSD_Archive* live_archives[CopyArchiveBase + Ft_Kind_Max];
#ifdef VITA_REGULAR_ENDING
bool vita_ending_model(HSD_Archive* archive)
{
    return archive && (archive == live_archives[EndingBackdrop] ||
                       archive == live_archives[EndingNotice] ||
                       archive == live_archives[EndingDisplay] ||
                       archive == live_archives[EndingTrophy] ||
                       archive == live_archives[EndingStand]);
}
#endif
static unsigned copy_nodes[Ft_Kind_Max];
static HSD_Joint* weighted_effects[3];

unsigned vita_effect_nodes(HSD_Joint* joint)
{
    for (unsigned i = 0; i < ARRAY_SIZE(weighted_effects); ++i)
        if (joint && joint == weighted_effects[i]) return i == 0 ? 9 : 4;
    return 0;
}

static struct {
    HSD_Archive* archive;
    HSD_Joint* root;
} rigid_articles[It_Kind_Section_Monster_Character_Misc_End];

// Preloaded fighter and effect archives can outlive the match that loaded them.
void release_vs_archive(HSD_Archive* archive)
{
    forget_stage(archive);
    if (live_archives[10] == archive) weighted_effects[0] = weighted_effects[1] = NULL;
    if (live_archives[25] == archive) weighted_effects[2] = NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(live_archives); ++i)
        if (live_archives[i] == archive) live_archives[i] = NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(rigid_articles); ++i)
        if (rigid_articles[i].archive == archive)
            memset(&rigid_articles[i], 0, sizeof(rigid_articles[i]));
}

HSD_Archive* vita_rigid_article(Item* item)
{
    unsigned kind = item->kind;
    if ((kind < It_Kind_Section_Common_Extended_End || kind == It_Kind_Kuriboh ||
         (kind >= It_PKind_Start && kind < It_PKind_Related_End)) &&
        common_items && item->xC8_joint) {
        require_range(common_items, item->xC8_joint, sizeof(HSD_Joint));
        return common_items;
    }
    if (kind >= ARRAY_SIZE(rigid_articles) || rigid_articles[kind].root != item->xC8_joint)
        return NULL;
    return rigid_articles[kind].archive;
}

HSD_Archive* vita_live_archive(HSD_Joint* joint)
{
    // Egg Lay attaches Yoshi's item model to the captured fighter.
    if (joint && joint == rigid_articles[It_Kind_Yoshi_EggLay].root)
        return rigid_articles[It_Kind_Yoshi_EggLay].archive;
    if (joint && joint == rigid_articles[It_Kind_Kirby_YoshiEggLay].root)
        return rigid_articles[It_Kind_Kirby_YoshiEggLay].archive;
    for (unsigned i = 0; i < ARRAY_SIZE(live_archives); ++i) {
        HSD_Archive* a = live_archives[i];
        if (a && (uintptr_t)joint - (uintptr_t)a->data < a->header.data_size) return a;
    }
    extern const char* vita_preload_symbol(void*);
    OSPanic(__FILE__, __LINE__, "unknown live model archive joint=%p owner=%s caller=%p",
            joint, vita_preload_symbol(joint), __builtin_return_address(0));
}

unsigned vita_copy_nodes(HSD_Archive* archive)
{
    for (unsigned i = 0; i < Ft_Kind_Max; ++i)
        if (live_archives[CopyArchiveBase + i] == archive) return copy_nodes[i];
    OSPanic(__FILE__, __LINE__, "missing Kirby hat hierarchy");
}

static void prepare_hud_tracks(HSD_Archive* a, const char* name, unsigned index,
                               unsigned clips, unsigned material_clips, void** stock_palettes)
{
    DynamicModelDesc** models = HSD_ArchiveGetPublicAddress(a, name);
    require_range(a, models, (index + 1) * sizeof(*models));
    DynamicModelDesc* model = models[index];
    require_range(a, model, sizeof(*model));
    struct ModelData data = { .stage = true, .material_only = true, .interface = true,
                              .stock_palettes = stock_palettes };
    stage_joints(a, &data, model->joint);
    if (clips) require_range(a, model->anims, clips * sizeof(*model->anims));
    for (unsigned i = 0; i < clips; ++i) {
        unsigned joints = data.joints;
        stage_joint_tracks(a, &data, model->anims[i], &joints);
        if (joints) OSPanic(__FILE__, __LINE__, "HUD hierarchy");
    }
    if (model->shapeanims || (!clips && (model->anims || !model->matanims)))
        OSPanic(__FILE__, __LINE__, "HUD animation tables");
    if (model->matanims) {
        unsigned joints = data.joints;
        require_range(a, model->matanims, material_clips * sizeof(*model->matanims));
        unsigned draws = data.draws;
        for (unsigned i = 0; i < material_clips; ++i) {
            joints = data.joints;
            data.draws = draws;
            stage_material_tracks(a, &data, model->matanims[i], &joints);
            if (joints || data.draws) OSPanic(__FILE__, __LINE__, "HUD material hierarchy");
        }
    }
}

static void prepare_hud_clips(HSD_Archive* a, const char* name, unsigned index, unsigned clips)
{
    prepare_hud_tracks(a, name, index, clips, 1, NULL);
}

static void prepare_score_popup(HSD_Archive* a)
{
    DynamicModelDesc** models = HSD_ArchiveGetPublicAddress(a, "ScInfStc_scene_models");
    require_range(a, models, sizeof(*models));
    DynamicModelDesc* model = models[0];
    require_range(a, model, sizeof(*model));
    require_range(a, model->anims, 4 * sizeof(*model->anims));
    require_range(a, model->matanims, 4 * sizeof(*model->matanims));
    struct ModelData data = { .stage = true, .material_only = true, .score_popup = true };
    stage_joints(a, &data, model->joint);
    if (data.joints != 2 || data.draws != 2 || model->shapeanims ||
        model->anims[3] || model->matanims[3])
        OSPanic(__FILE__, __LINE__, "score popup model");
    // The -2, -1 and +1 animations share palettes, but not image descriptors.
    unsigned draws = data.draws;
    for (unsigned i = 0; i < 3; ++i) {
        unsigned joints = data.joints, materials = data.joints;
        data.draws = draws;
        stage_joint_tracks(a, &data, model->anims[i], &joints);
        stage_material_tracks(a, &data, model->matanims[i], &materials);
        if (joints || materials || data.draws)
            OSPanic(__FILE__, __LINE__, "score popup hierarchy");
    }
    if (data.images != 17) OSPanic(__FILE__, __LINE__, "score popup images");
}

static void prepare_hud_model(HSD_Archive* a, const char* name, unsigned index)
{
    prepare_hud_clips(a, name, index, 1);
}

static void prepare_game_banner(HSD_Archive* archive)
{
    DynamicModelDesc** models = HSD_ArchiveGetPublicAddress(archive, "ScInfCnt_scene_models");
    require_range(archive, models, 8 * sizeof(*models));
    DynamicModelDesc* game = models[5];
    require_range(archive, game, sizeof(*game));
    require_range(archive, game->anims, 2 * sizeof(*game->anims));
    struct ModelData data = { .stage = true, .material_only = true, .game_banner = true };
    stage_joints(archive, &data, game->joint);
    unsigned remaining = data.joints;
    stage_joint_tracks(archive, &data, game->anims[0], &remaining);
    if (remaining || data.joints != 2 || game->anims[1] || game->matanims || game->shapeanims)
        OSPanic(__FILE__, __LINE__, "GAME banner hierarchy");
}

static void move_shapes(HSD_Archive* archive, HSD_Joint* joint, HSD_ShapeAnimJoint* node,
                        unsigned* tracks);

static void effect_tracks(HSD_Archive* archive, struct StaticModelDesc* model,
                          struct ModelData effect)
{
    unsigned joints = effect.joints, materials = joints;
    if (model->animjoint)
        stage_joint_tracks(archive, &effect, model->animjoint, &joints);
    if (model->matanim_joint)
        stage_material_tracks(archive, &effect, model->matanim_joint, &materials);
    if (model->shapeanim_joint)
        move_shapes(archive, model->joint, model->shapeanim_joint, NULL);
    if (!effect.joints || (model->animjoint && joints) || (model->matanim_joint && (materials || effect.draws)))
        OSPanic(__FILE__, __LINE__, "fighter effect hierarchy");
}

static void effect_model(HSD_Archive* archive, struct StaticModelDesc* model)
{
    struct ModelData effect = { .effect = true, .material_only = true };
    stage_joints(archive, &effect, model->joint);
    effect_tracks(archive, model, effect);
}
#endif

static void costume_joints(HSD_Archive* archive, HSD_Joint* joint, unsigned* remaining,
                           struct ModelData* model)
{
    for (; joint; joint = joint->next) {
        require_range(archive, joint, sizeof(*joint));
        if (!*remaining || joint->class_name)
            OSPanic(__FILE__, __LINE__, "fighter joint hierarchy");
        if (joint->robjdesc) {
            HSD_RObjDesc* ref = joint->robjdesc;
            require_range(archive, ref, sizeof(*ref));
            swap_words(&ref->flags, 1);
            if (!model || !model->move || ref->next || ref->flags != 0xB0000001)
                OSPanic(__FILE__, __LINE__, "item joint constraint");
            HSD_ByteCodeExpDesc* expr = ref->u.bcexp;
            require_range(archive, expr, sizeof(*expr));
            require_range(archive, expr->bytecode, 4);
            require_range(archive, expr->rvalue, 2 * sizeof(*expr->rvalue));
            if (!expr->rvalue[0].joint || expr->rvalue[1].joint)
                OSPanic(__FILE__, __LINE__, "item joint expression");
            require_range(archive, expr->rvalue[0].joint, sizeof(HSD_Joint));
            swap_words(&expr->rvalue[0].flags, 1);
        }
        --*remaining;
        swap_words(&joint->flags, 1);
        if (joint->flags & (JOBJ_INSTANCE | JOBJ_SPLINE | JOBJ_PTCL))
            OSPanic(__FILE__, __LINE__, "fighter joint type");
        swap_words(&joint->rotation, 9);
        if (joint->mtx) {
            require_range(archive, joint->mtx, sizeof(Mtx));
            swap_words(joint->mtx, sizeof(Mtx) / sizeof(float));
        }
        if (model)
            for (HSD_DObjDesc* d = joint->u.dobjdesc; d; d = d->next) model_draw(archive, model, d);
        costume_joints(archive, joint->child, remaining, model);
    }
}

void vita_costume_skeleton(UnkCostumeStruct* costume, int kind)
{
#ifdef STOCK_CALLBACKS
    if (stage_converted(costume->x14_archive, costume->joint)) return;
#endif
    unsigned remaining = ftPartsTable[kind]->parts_num;
    for (unsigned i = 0; i < ftPartsTable[kind]->parts_num; ++i)
        if (ftParts_8007506C(kind, i)) --remaining;
#ifdef STOCK_CALLBACKS
    // Fighter_Create loads the display hierarchy as well as the animation skeleton.
    struct ModelData model = { .stage = true, .weights = envelope_map(costume->x14_archive) };
    unsigned joints = remaining;
    model.costume = true;
    costume_joints(costume->x14_archive, costume->joint, &remaining, &model);
    if (costume->x4)
        stage_material_tracks(costume->x14_archive, &model, costume->x4, &joints);
    if (kind == Ft_Kind_Purin) {
        // ftPr_Init_8013C360 loads the hat separately from the body.
        static const char* const hats[] = {
            "PlyPurinReHat_TopN_joint", "PlyPurinBuHat_TopN_joint",
            "PlyPurinGrHat_TopN_joint", "PlyPurinYeHat_TopN_joint",
        };
        HSD_Archive* a = costume->x14_archive;
        unsigned found = 0;
        for (unsigned i = 0; i < ARRAY_SIZE(hats); ++i) {
            HSD_Joint* hat = HSD_ArchiveGetPublicAddress(a, hats[i]);
            if (!hat) continue;
            unsigned left = MAX_FT_PARTS;
            if (++found > 1 || hat == costume->joint)
                OSPanic(__FILE__, __LINE__, "Purin hat root");
            costume_joints(a, hat, &left, &model);
        }
        if (a->header.nb_public != 2 + found)
            OSPanic(__FILE__, __LINE__, "Purin costume symbols");
    }
    free(model.weights);
#else
    costume_joints(costume->x14_archive, costume->joint, &remaining, NULL);
#endif
    if (remaining) OSPanic(__FILE__, __LINE__, "fighter joint count");
}

void vita_motion_tree(HSD_Archive* archive, FigaTree* tree)
{
    require_range(archive, tree, sizeof(*tree));
    swap_words(tree, 3);
    if ((unsigned)tree->type > 1 || !(tree->frames > 0 && tree->frames <= 65535))
        OSPanic(__FILE__, __LINE__, "fighter motion tree");
    require_range(archive, tree->nodes, 1);
    unsigned remaining = archive->header.data_size - ((u8*)tree->nodes - archive->data);
    unsigned tracks = 0;
    for (unsigned i = 0; ; ++i) {
        if (i >= remaining || tree->nodes[i] < -1)
            OSPanic(__FILE__, __LINE__, "fighter motion nodes");
        if (tree->nodes[i] == -1) break;
        tracks += tree->nodes[i];
    }
    if (!tracks || tracks > archive->header.data_size / sizeof(FigaTrack))
        OSPanic(__FILE__, __LINE__, "fighter motion track count");
    require_range(archive, tree->tracks, tracks * sizeof(FigaTrack));
    for (unsigned i = 0; i < tracks; ++i) {
        FigaTrack* track = &tree->tracks[i];
        track->length = __builtin_bswap16(track->length);
        track->startframe = __builtin_bswap16(track->startframe);
        if (!track->length) OSPanic(__FILE__, __LINE__, "empty fighter track");
        require_range(archive, track->ad_head, track->length);
    }
}

static void cpu_tables(HSD_Archive* archive, struct Fighter_804D64FC_t* cpu)
{
    require_range(archive, cpu, sizeof(*cpu));
    require_range(archive, cpu->cmdscripts, 0x3e * sizeof(*cpu->cmdscripts));
    ftCo_AttackList* tables[] = {cpu->x4, cpu->x8, cpu->xC, cpu->x10, cpu->x14, cpu->x18, cpu->x1C};
    void* lists[ARRAY_SIZE(tables) * (Ft_Kind_Max - 1)] = {0};
    for (unsigned t = 0; t < ARRAY_SIZE(tables); ++t) {
        require_range(archive, tables[t], (Ft_Kind_Max - 1) * sizeof(ftCo_AttackList));
        for (unsigned i = 0; i < Ft_Kind_Max - 1; ++i) {
            ftCo_AttackEntry* entry = tables[t][i];
            if (!entry || !first_reference(lists, ARRAY_SIZE(lists), entry)) continue;
            for (unsigned j = 0; ; ++j) {
                require_range(archive, &entry[j], sizeof(entry[j]));
                if (!entry[j].cmd) break;
                if (j >= 32) OSPanic(__FILE__, __LINE__, "CPU attack list");
                swap_words(&entry[j], sizeof(entry[j]) / 4);
            }
        }
    }
    require_range(archive, cpu->x20, (Ft_Kind_Max - 1) * sizeof(float));
    require_range(archive, cpu->x24, 6 * sizeof(float));
    swap_words(cpu->x20, Ft_Kind_Max - 1);
    swap_words(cpu->x24, 6);
}

static void swap_halves(void* data, unsigned count);

#ifdef STOCK_CALLBACKS
static HSD_Joint* article_header(HSD_Archive* archive, Article* article, unsigned bones,
                                 int attach, unsigned states, bool modeled, bool hurt)
{
    require_range(archive, article, sizeof(*article));
    ItemModelDesc* model = article->x10_modelDesc;
    require_range(archive, model, sizeof(*model));
    if (modeled) require_range(archive, model->x0_joint, sizeof(HSD_Joint));
    else if (model->x0_joint) OSPanic(__FILE__, __LINE__, "unexpected article model");
    if (__builtin_bswap32(model->x4_bone_count) != bones ||
        __builtin_bswap32(model->x8_bone_attach_id) != attach ||
        !!article->x8_hurtbones != hurt || article->x14_dynamics)
        OSPanic(__FILE__, __LINE__, "fighter article layout");
    swap_words(&model->x4_bone_count, 2);
    if (states) require_range(archive, article->xC_itemStates, states * sizeof(struct ItemStateDesc));
    else if (article->xC_itemStates) OSPanic(__FILE__, __LINE__, "unexpected article states");
    return model->x0_joint;
}

static void article_attributes(HSD_Archive* archive, ItemAttr* attr)
{
    require_range(archive, attr, sizeof(*attr));
    u8* flags = (u8*) attr;
    u8 a = flags[0], b = flags[1];
    attr->x0_is_heavy = a >> 7;
    attr->x0_78 = a >> 3;
    attr->x0_hold_kind = a;
    attr->x1_1 = b >> 6;
    attr->x1_3 = b >> 5;
    attr->x1_4 = b >> 4;
    attr->x1_5 = b >> 3;
    attr->x1_67_cam_kind = b >> 1;
    attr->x1_8 = b;
    swap_words(&attr->x4_throw_speed_mul, sizeof(*attr) / 4 - 1);
}

static HSD_Joint* fighter_article(HSD_Archive* archive, Article* article, unsigned bones,
                                  int attach, unsigned states, bool modeled)
{
    HSD_Joint* root = article_header(archive, article, bones, attach, states, modeled, false);
    article_attributes(archive, article->x0_common_attr);
    return root;
}

static void move_geometry(HSD_Archive* archive, struct ModelData* data, HSD_Joint* root,
                          unsigned joints, bool weighted)
{
    require_range(archive, root, sizeof(*root));
    if (!(__builtin_bswap32(root->flags) & JOBJ_ROOT_MASK))
        OSPanic(__FILE__, __LINE__, "missing or converted item root");
    // Keep the vertex table and palette sets across roots in the same archive.
    data->draws = data->joints = 0;
    data->path = NULL;
    if (weighted) {
        unsigned remaining = joints;
        data->weights = envelope_map(archive);
        costume_joints(archive, root, &remaining, data);
        free(data->weights);
        data->weights = NULL;
        data->joints = joints - remaining;
    } else {
        stage_joints(archive, data, root);
    }
    if (data->joints != joints || !data->draws || data->path)
        OSPanic(__FILE__, __LINE__, "item mesh hierarchy");
}

// PK Thunder and Thunder Jolt have one empty shape record per display object,
// including multiple records on a single joint.
static void move_shapes(HSD_Archive* archive, HSD_Joint* joint, HSD_ShapeAnimJoint* node,
                        unsigned* tracks)
{
    for (; joint; joint = joint->next, node = node->next) {
        require_range(archive, node, sizeof(*node));
        HSD_ShapeAnimDObj* shape = node->shapeanimdobj;
        for (HSD_DObjDesc* draw = joint->u.dobjdesc; draw; draw = draw->next) {
            require_range(archive, shape, sizeof(*shape));
            if (shape->shapeanim) {
                HSD_ShapeAnim* anim = shape->shapeanim;
                require_range(archive, anim, sizeof(*anim));
                if (!tracks || anim->next) OSPanic(__FILE__, __LINE__, "move shape keys");
                animation_tracks(archive, tracks, anim->aobjdesc, false, NULL);
            }
            shape = shape->next;
        }
        if (shape) OSPanic(__FILE__, __LINE__, "extra move shape record");
        move_shapes(archive, joint->child, node->child, tracks);
    }
    if (node) OSPanic(__FILE__, __LINE__, "extra move shape joint");
}

static void item_tracks(HSD_Archive* archive, struct ModelData* data, Article* article,
                        unsigned count)
{
    struct ItemStateDesc* states = (void*)article->xC_itemStates;
    if (count) require_range(archive, states, count * sizeof(*states));
    unsigned draws = data->draws;
    for (unsigned i = 0; i < count; ++i) {
        struct ItemStateDesc* state = &states[i];
        if (state->xC_script) require_range(archive, state->xC_script, 4);
        bool anim = state->x0_anim_joint != NULL;
        bool mat = state->x4_matanim_joint != NULL;
        bool shape = state->x8_parameters != NULL;
        for (unsigned j = 0; j < i; ++j) {
            if (states[j].x0_anim_joint == state->x0_anim_joint) anim = false;
            if (states[j].x4_matanim_joint == state->x4_matanim_joint) mat = false;
            if (states[j].x8_parameters == state->x8_parameters) shape = false;
        }
        unsigned joints = data->joints, materials = joints;
        // The two shell articles reuse Koopa's tracks across state tables.
        if (data->shared_tracks) {
            if (anim && stage_converted(archive, state->x0_anim_joint)) anim = false;
            if (mat && stage_converted(archive, state->x4_matanim_joint)) mat = false;
        }
        data->draws = draws;
        if (anim) stage_joint_tracks(archive, data, state->x0_anim_joint, &joints);
        if (mat) stage_material_tracks(archive, data, state->x4_matanim_joint, &materials);
        if (shape) move_shapes(archive, article->x10_modelDesc->x0_joint, state->x8_parameters, NULL);
        if ((anim && joints) || (mat && (materials || data->draws)))
            OSPanic(__FILE__, __LINE__, "incomplete item tracks");
    }
}

static void item_dynamics(HSD_Archive* archive, ItemDynamics* dyn, unsigned bones)
{
    // itcoll.c reads a second list after the ItemDynamics chain header.
    struct ItemCollision {
        ItemDynamics chains;
        unsigned count;
        AbsorbDesc* descs;
    } *collision = (void*)dyn;
    require_range(archive, collision, sizeof(*collision));
    swap_words(&collision->count, 1);
    if (collision->count > ARRAY_SIZE(((Item*)0)->xB6C_vars))
        OSPanic(__FILE__, __LINE__, "item collision count");
    if (collision->count) {
        require_range(archive, collision->descs, collision->count * sizeof(AbsorbDesc));
        for (unsigned i = 0; i < collision->count; ++i) {
            AbsorbDesc* desc = &collision->descs[i];
            swap_words(desc, sizeof(*desc) / 4);
            if ((unsigned)desc->x0_bone_id >= bones)
                OSPanic(__FILE__, __LINE__, "item collision bone");
        }
    }
    swap_words(&dyn->count, 1);
    if ((unsigned)dyn->count > ARRAY_SIZE(((Item*)0)->xD4_dynamicBones))
        OSPanic(__FILE__, __LINE__, "item dynamics count");
    require_range(archive, dyn->dyn_descs, dyn->count * sizeof(*dyn->dyn_descs));
    for (int i = 0; i < dyn->count; ++i) {
        BoneDynamicsTemplate* chain = &dyn->dyn_descs[i];
        swap_words(&chain->bone_id, 1);
        swap_words(&chain->dyn_desc.count, 4);
        unsigned n = chain->dyn_desc.count;
        if ((unsigned)chain->bone_id >= bones || !n || n > bones - chain->bone_id)
            OSPanic(__FILE__, __LINE__, "item dynamics links");
        require_range(archive, chain->dyn_desc.params, n * sizeof(*chain->dyn_desc.params));
        int j = 0;
        while (j < i && dyn->dyn_descs[j].dyn_desc.params != chain->dyn_desc.params) ++j;
        if (j == i) swap_words(chain->dyn_desc.params, n * sizeof(*chain->dyn_desc.params) / 4);
        else if (dyn->dyn_descs[j].dyn_desc.count != n)
            OSPanic(__FILE__, __LINE__, "shared item dynamics");
    }
}

// Rev 2 has no state count in Article. The three counts describe the scalar
// prefix (words), animation states and model joints, not the logic table size.
static const struct ItemLayout {
    u8 words, states, joints, weighted;
} common_layout[] = {
    [It_Kind_Capsule] = {2,2,2}, [It_Kind_Box] = {8,3,2}, [It_Kind_Taru] = {14,4,4},
    [It_Kind_Egg] = {2,2,2}, [It_Kind_Kusudama] = {12,5,11,1}, [It_Kind_TaruCann] = {21,4,4},
    [It_Kind_BombHei] = {10,7,14,1}, [It_Kind_Dosei] = {6,4,12,1}, [It_Kind_Heart] = {7,2,2},
    [It_Kind_Tomato] = {6,2,2}, [It_Kind_Star] = {6,1,4}, [It_Kind_Bat] = {4,1,2},
    [It_Kind_Sword] = {9,2,8}, [It_Kind_Parasol] = {4,8,4}, [It_Kind_G_Shell] = {16,1,4},
    [It_Kind_R_Shell] = {22,1,4}, [It_Kind_L_Gun] = {4,2,2}, [It_Kind_Freeze] = {5,2,2},
    [It_Kind_Foods] = {1,0,0}, [It_Kind_MSBomb] = {6,3,4}, [It_Kind_Flipper] = {10,3,3},
    [It_Kind_S_Scope] = {16,1,4}, [It_Kind_StarRod] = {4,1,5}, [It_Kind_LipStick] = {4,2,26,1},
    [It_Kind_Harisen] = {1,5,7,1}, [It_Kind_F_Flower] = {6,5,35,1}, [It_Kind_Kinoko] = {2,1,3},
    [It_Kind_DKinoko] = {2,1,3}, [It_Kind_Hammer] = {3,2,4}, [It_Kind_WStar] = {10,3,6},
    [It_Kind_ScBall] = {1,1,5}, [It_Kind_RabbitC] = {1,1,12,1}, [It_Kind_MetalB] = {2,1,3},
    [It_Kind_Spycloak] = {1,1,3},
    // The ball's two timers share their record with the summon curve and weights.
    [It_Kind_M_Ball] = {offsetof(itPokemonSpawn_DatAttrs, _pad) / 4,2,6},
    [It_Kind_L_Gun_Ray] = {3,1,2},
    [It_Kind_StarRod_Star] = {8,1,3}, [It_Kind_LipStick_Spore] = {7,2,0},
    [It_Kind_S_Scope_Beam] = {32,10,4}, [It_Kind_L_Gun_Beam] = {5,1,0},
    [It_Kind_Hammer_Head] = {2,1,3}, [It_Kind_F_Flower_Flame] = {1,1,33,1},
    [It_Kind_EvYoshiEgg] = {2,1,3},
};

static const struct ItemLayout pokemon_layout[] = {
    [It_PKind_Tosakinto - It_PKind_Start] = {3,3,20,1}, {5,2,30,1}, {7,2,39,1},
    {8,3,24,1}, {4,2,31,1}, {12,4,70,1}, {4,3,70,1}, {4,3,46,1}, {4,3,39,1},
    {10,2,34,1}, {9,3,38}, {9,2,0}, {2,1,112,1}, {2,1,60,1}, {2,1,60,1},
    {4,5,68,1}, {4,7,17,1}, {17,6,65,1}, {8,6,66,1}, {1,2,20,1}, {7,6,51,1},
    {8,7,19,1}, {4,3,36,1}, {4,3,57,1}, {23,2,23,1}, {7,4,39,1}, {0,2,17,1},
    {3,2,38,1}, {6,1,23,1}, {3,2,57,1},
    [It_PKind_Related_Start - It_PKind_Start] = {1,1,11}, {1,1,5}, {3,1,0}, {3,1,0},
    {2,1,0}, {2,1,0}, {2,1,0}, {2,1,0}, {9,1,0}, {4,1,0}, {4,1,0}, {4,1,0},
    {1,1,9}, {1,1,4}, {2,0,2}, {6,1,0}, {1,1,0},
};

#ifdef STOCK_CALLBACKS
// Stage items (a stage archive's itemdata). Layouts read from the disc with
// stage_items3.py: scalar words after the optional itSpecialAttrsHead pointer,
// state rows, joints in the model, and whether the model has envelopes.
static const struct StageItemLayout { u16 kind; u8 words, head, states, joints, weighted; } stage_item_layout[] = {
    {It_Kind_Kuriboh, 4, 1, 5, 11, 1},
    {It_Kind_Nokonoko, 4, 1, 6, 26, 1},
    {It_Kind_Patapata, 15, 1, 5, 29, 1},
    {It_Kind_ZGShell, 17, 1, 4, 26, 1},
    {It_Kind_ZRShell, 17, 1, 5, 26, 1},
    {It_Kind_Mato, 4, 1, 2, 1, 0}, // Break the Targets
    {210, 6, 1, 3, 2, 0},     // Yoshi's Story
    {217, 5, 1, 8, 34, 1},    // Icicle Mountain
    {218, 0, 1, 4, 26, 1},    // Kongo Jungle
    {221, 21, 1, 7, 39, 1},   // Great Bay
    {225, 6, 1, 3, 3, 0},     // Green Greens
    {226, 6, 1, 3, 3, 0},
    {230, 39, 0, 10, 6, 0},   // Flat Zone
    {233, 18, 1, 4, 2, 0},    // Mushroom Kingdom II
    {234, 2, 1, 6, 5, 0},     // Corneria, Venom
    {235, 4, 0, 2, 4, 0},     // Corneria
    {236, 4, 1, 3, 2, 0},     // Mushroom Kingdom II
};

static void move_geometry(HSD_Archive* archive, struct ModelData* data, HSD_Joint* root,
                          unsigned joints, bool weighted);
static void item_tracks(HSD_Archive* archive, struct ModelData* data, Article* article,
                        unsigned count);
static void item_dynamics(HSD_Archive* archive, ItemDynamics* dyn, unsigned bones);

static void stage_article(HSD_Archive* archive, Article* article, unsigned kind)
{
    const struct StageItemLayout* layout = NULL;
    for (unsigned i = 0; i < ARRAY_SIZE(stage_item_layout); ++i)
        if (stage_item_layout[i].kind == kind) layout = &stage_item_layout[i];
    // A kind without a row stays as stored; it fails when the stage first spawns it.
    if (!layout || stage_converted(archive, article)) return;
    ItemModelDesc* model = article->x10_modelDesc;
    require_range(archive, model, sizeof(*model));
    // Green Greens' two apple articles share everything except the common attributes.
    if (!stage_converted(archive, article->x0_common_attr))
        article_attributes(archive, article->x0_common_attr);
    u32* attr = (u32*)article->x4_specialAttributes;
    require_range(archive, attr, (layout->words + layout->head) * 4);
    if (layout->head) {
        void* head = (void*)attr[0];
        require_range(archive, head, 20);
        if (!stage_converted(archive, head)) swap_words(head, 5);
    }
    if (layout->words && !stage_converted(archive, attr))
        swap_words(attr + layout->head, layout->words);
    struct ModelData data = { .effect = true, .material_only = true, .move = true };
    data.shared_tracks = kind == It_Kind_Nokonoko || kind == It_Kind_ZGShell || kind == It_Kind_ZRShell;
    if (!stage_converted(archive, model)) {
        swap_words(&model->x4_bone_count, 2);
        if (!data.shared_tracks || !stage_converted(archive, model->x0_joint))
            move_geometry(archive, &data, model->x0_joint, layout->joints, layout->weighted);
        else
            data.joints = layout->joints;
    }
    if (!stage_converted(archive, article->xC_itemStates))
        item_tracks(archive, &data, article, layout->states);
    if (article->x14_dynamics) item_dynamics(archive, article->x14_dynamics, layout->joints);
    if (article->x8_hurtbones) {
        ItHurtBoneList* list = article->x8_hurtbones;
        require_range(archive, list, sizeof(*list));
        swap_words(&list->count, 1);
        if (!list->count || list->count > 2) OSPanic(__FILE__, __LINE__, "stage item hurt count %u", kind);
        require_range(archive, list->descs, list->count * sizeof(*list->descs));
        swap_words(list->descs, list->count * sizeof(*list->descs) / 4);
    }
}
#endif

static void common_article(HSD_Archive* archive, Article* article, unsigned kind)
{
    require_range(archive, article, sizeof(*article));
    ItemModelDesc* model = article->x10_modelDesc;
    require_range(archive, model, sizeof(*model));
    const struct ItemLayout* layout = kind >= It_PKind_Start ?
        &pokemon_layout[kind - It_PKind_Start] : &common_layout[kind];
    unsigned joints = layout->joints;
    struct ModelData data = { .effect = true, .material_only = true, .move = true };
    // These effects share model and attribute descriptors, but not state scripts.
    if (kind == It_Kind_Matadogas_Gas2 || kind == It_Kind_Lugia_Aeroblast2) {
        item_tracks(archive, &data, article, layout->states);
        return;
    }
    if ((kind > It_Kind_Lizardon_Flame1 && kind <= It_Kind_Lizardon_Flame4) ||
        kind == It_Kind_Lugia_Aeroblast3) return;
    if (kind == It_Kind_MSBomb) {
        require_range(archive, article->xC_itemStates, sizeof(struct ItemStateDesc));
        if (!article->xC_itemStates->x0_itemStateDesc[0].x4_matanim_joint) joints = 3;
    }
    swap_words(&model->x4_bone_count, 2);
    if (model->x4_bone_count > joints || !!model->x0_joint != !!joints)
        OSPanic(__FILE__, __LINE__, "common item model %u", kind);
    article_attributes(archive, article->x0_common_attr);
    union ItemSpecialAttributes* attr = article->x4_specialAttributes;
    if (layout->words) {
        require_range(archive, attr, layout->words * 4);
        swap_words(attr, layout->words);
    }
    if (kind == It_Kind_M_Ball &&
        (unsigned)attr->pokemon_spawn.x38 > ARRAY_SIZE(attr->pokemon_spawn.x1C))
        OSPanic(__FILE__, __LINE__, "Pokemon summon curve count");
    // Chansey reuses the already converted common egg mesh.
    if (joints && kind != It_Kind_Lucky_Egg)
        move_geometry(archive, &data, model->x0_joint, joints, layout->weighted);
    item_tracks(archive, &data, article, layout->states);
    if (article->x14_dynamics) item_dynamics(archive, article->x14_dynamics, model->x4_bone_count);
    if (article->x8_hurtbones) {
        ItHurtBoneList* list = article->x8_hurtbones;
        require_range(archive, list, sizeof(*list));
        swap_words(&list->count, 1);
        if (list->count != 1) OSPanic(__FILE__, __LINE__, "common item hurt count");
        require_range(archive, list->descs, sizeof(*list->descs));
        swap_words(list->descs, sizeof(*list->descs) / 4);
        if ((unsigned)list->descs->bone_id >= joints)
            OSPanic(__FILE__, __LINE__, "common item hurt joint");
    }
    if (kind == It_PKind_Unknown) {
        require_range(archive, attr, sizeof(attr->unknown));
        for (unsigned i = 0; i < ARRAY_SIZE(attr->unknown.x24); ++i) {
            struct ModelData variant = { .effect = true, .material_only = true, .move = true };
            move_geometry(archive, &variant, attr->unknown.x24[i], 3, false);
        }
    } else if (kind == It_Kind_Foods) {
        if (attr->foods.count != 28) OSPanic(__FILE__, __LINE__, "food variants");
        require_range(archive, attr->foods.entries, attr->foods.count * sizeof(itFoodEntry));
        for (int i = 0; i < attr->foods.count; ++i) {
            itFoodEntry* food = &attr->foods.entries[i];
            swap_words(&food->heal_amount, 3);
            struct ModelData variant = { .effect = true, .material_only = true, .move = true };
            move_geometry(archive, &variant, food->joint, 3, false);
        }
    } else if (kind == It_Kind_Kinoko || kind == It_Kind_DKinoko) {
        require_range(archive, attr, sizeof(attr->kinoko));
        if (kind == It_Kind_Kinoko) {
            for (int i = 0; i < 2; ++i) {
                unsigned left = 1;
                stage_joint_tracks(archive, &data, attr->kinoko.x8[i], &left);
                if (left) OSPanic(__FILE__, __LINE__, "mushroom animation");
            }
        }
    } else if (kind == It_Kind_WStar) {
        if (attr->wstar.x24_count != 7) OSPanic(__FILE__, __LINE__, "warp star clips");
        require_range(archive, attr->wstar.x28_entries, 7 * sizeof(itWstarAttrEntry));
        for (int i = 0; i < 7; ++i) {
            itWstarAttrEntry* clip = &attr->wstar.x28_entries[i];
            swap_words(&clip->x4_sfx, 1);
            unsigned left = joints - 1;
            stage_joint_tracks(archive, &data, clip->x0_anim_joint, &left);
            if (left) OSPanic(__FILE__, __LINE__, "warp star animation");
        }
    }
}

static void move_tracks(HSD_Archive* archive, struct ModelData* data, Article* article,
                        unsigned count, int item)
{
    struct ItemStateDesc* states = (void*)article->xC_itemStates;
    unsigned draws = data->draws;
    bool pill = item == It_Kind_DrMario_Vitamin;
    bool thunder = item >= It_Kind_Ness_PKThunder && item <= It_Kind_Ness_PKThunder4;
    bool jolt = item == It_Kind_Pikachu_TJolt_Air || item == It_Kind_Pichu_TJolt_Air;
    bool bow = item == It_Kind_Link_Bow || item == It_Kind_CLink_Bow;
    bool hand_laser = item == It_Kind_MasterHand_Laser || item == It_Kind_CrazyHand_Laser;
    for (unsigned i = 0; i < count; ++i) {
        struct ItemStateDesc* state = &states[i];
        bool animated = thunder || jolt || bow || hand_laser || item == It_Kind_IceClimber_Ice ||
                        (pill && i >= 2 && i <= 4);
        if (!!state->x0_anim_joint != animated ||
            !!state->x4_matanim_joint != (thunder || jolt || (pill && i < 2)) ||
            !!state->x8_parameters != (thunder || item == It_Kind_Pikachu_TJolt_Air))
            OSPanic(__FILE__, __LINE__, "item animation layout");
        for (unsigned prev = 0; prev < i; ++prev)
            if (animated && state->x0_anim_joint == states[prev].x0_anim_joint)
                OSPanic(__FILE__, __LINE__, "repeated item joint tracks");
        unsigned joints = data->joints, materials = joints;
        data->draws = draws;
        if (!article->x10_modelDesc->x0_joint || state->xC_script)
            require_range(archive, state->xC_script, 4);
        if (state->x0_anim_joint)
            stage_joint_tracks(archive, data, state->x0_anim_joint, &joints);
        // Pill states 0 and 1 reference the same material tree.
        bool shared = pill && i == 1;
        if (shared && state->x4_matanim_joint != states->x4_matanim_joint)
            OSPanic(__FILE__, __LINE__, "pill material tracks");
        if (state->x4_matanim_joint && !shared)
            stage_material_tracks(archive, data, state->x4_matanim_joint, &materials);
        if (state->x8_parameters)
            move_shapes(archive, article->x10_modelDesc->x0_joint, state->x8_parameters, NULL);
        if ((state->x0_anim_joint && joints) ||
            (state->x4_matanim_joint && !shared && (materials || data->draws)))
            OSPanic(__FILE__, __LINE__, "item animation hierarchy");
    }
}

unsigned vita_article_pose_nodes(int kind)
{
    if (kind == It_Kind_Kuriboh) return 11;
    if (kind == It_Kind_Nokonoko || kind == It_Kind_ZGShell || kind == It_Kind_ZRShell) return 26;
    if (kind == It_Kind_Patapata) return 29;
    if (kind >= It_PKind_Start && kind < It_PKind_Related_End) {
        const struct ItemLayout* layout = &pokemon_layout[kind - It_PKind_Start];
        return layout->weighted ? layout->joints : 0;
    }
    if ((unsigned)kind < ARRAY_SIZE(common_layout))
        return common_layout[kind].weighted ? common_layout[kind].joints : 0;
    if (kind == It_Kind_Link_Bow || kind == It_Kind_CLink_Bow ||
        kind == It_Kind_Kirby_LinkBow || kind == It_Kind_Kirby_CLinkBow) return 13;
    if (kind == It_Kind_MasterHand_Laser || kind == It_Kind_CrazyHand_Laser) return 6;
    if (kind == It_Kind_Peach_Turnip) return 17;
    if (kind == It_Kind_Mario_Cape || kind == It_Kind_DrMario_Sheet) return 22;
    return 0;
}

static Article* copy_article(HSD_Archive* archive, KirbyHatStruct* hat, unsigned index)
{
    // Replacement costumes extend the variable-length tail past hat_dynamics[4].
    unsigned offset = offsetof(KirbyHatStruct, hat_dynamics) + index * sizeof(Article*);
    require_range(archive, hat, offset + sizeof(Article*));
    Article* article = *(Article**)((u8*)hat + offset);
    require_range(archive, article, sizeof(*article));
    return article;
}

static void grapple_segments(HSD_Archive* archive, struct ModelData* data,
                             itSamusGrappleAttributes* grapple)
{
    swap_words(grapple, offsetof(itSamusGrappleAttributes, x64) / 4);
    HSD_Joint* roots[] = { grapple->x64, grapple->x68, grapple->x6C, grapple->x70 };
    HSD_AnimJoint** clips[] = { grapple->x74, grapple->x80, grapple->x8C, grapple->x98, grapple->xA4 };
    HSD_MatAnimJoint** materials[] = { grapple->x78, grapple->x84, grapple->x90 };
    if (grapple->x7C || grapple->x88 || grapple->x94 || grapple->x9C ||
        grapple->xA0 || grapple->xA8 || grapple->xAC)
        OSPanic(__FILE__, __LINE__, "grapple animation layout");
    for (unsigned i = 0; i < ARRAY_SIZE(clips); ++i) {
        if (i < ARRAY_SIZE(roots)) move_geometry(archive, data, roots[i], 2, false);
        // Each clip is applied to the child, not the link's transform root.
        require_range(archive, clips[i], sizeof(*clips[i]));
        unsigned left = 1;
        stage_joint_tracks(archive, data, *clips[i], &left);
        if (left) OSPanic(__FILE__, __LINE__, "grapple joint tracks");
        if (i < ARRAY_SIZE(materials)) {
            require_range(archive, materials[i], sizeof(*materials[i]));
            left = 1;
            stage_material_tracks(archive, data, *materials[i], &left);
            if (left) OSPanic(__FILE__, __LINE__, "grapple material tracks");
        }
    }
    live_archives[GrappleSegments] = archive;
}

static void vita_move_articles(HSD_Archive* archive, ftData* fighter, int kind,
                               KirbyHatStruct* hat)
{
    static const struct { int original, copy; unsigned index; } copies[] = {
        { It_Kind_Luigi_Fire, It_Kind_Kirby_LuigiFire, 0 },
        { It_Kind_DrMario_Vitamin, It_Kind_Kirby_DrMarioVitamin, 0 },
        { It_Kind_IceClimber_Ice, It_Kind_Kirby_IceClimberIce, 0 },
        { It_Kind_Fox_Laser, It_Kind_Kirby_FoxLaser, 0 },
        { It_Kind_Fox_Blaster, It_Kind_Kirby_FoxBlaster, 1 },
        { It_Kind_Falco_Laser, It_Kind_Kirby_FalcoLaser, 3 },
        { It_Kind_Falco_Blaster, It_Kind_Kirby_FalcoBlaster, 4 },
        { It_Kind_Link_Arrow, It_Kind_Kirby_LinkArrow, 0 },
        { It_Kind_Link_Bow, It_Kind_Kirby_LinkBow, 1 },
        { It_Kind_CLink_Arrow, It_Kind_Kirby_CLinkArrow, 0 },
        { It_Kind_CLink_Bow, It_Kind_Kirby_CLinkBow, 1 },
        { It_Kind_Ness_PKFlush, It_Kind_Kirby_NessPKFlush, 0 },
        { It_Kind_Ness_PKFlush_Explode, It_Kind_Kirby_NessPKFlush_Explode, 1 },
        { It_Kind_Peach_Toad, It_Kind_Kirby_PeachToad, 0 },
        { It_Kind_Peach_ToadSpore, It_Kind_Kirby_PeachToadSpore, 1 },
        { It_Kind_Seak_NeedleThrow, It_Kind_Kirby_SeakNeedleThrow, 0 },
        { It_Kind_Seak_NeedleHeld, It_Kind_Kirby_SeakNeedleHeld, 1 },
        { It_Kind_Pikachu_TJolt_Ground, It_Kind_Kirby_PikachuTJolt_Ground, 0 },
        { It_Kind_Pikachu_TJolt_Air, It_Kind_Kirby_PikachuTJolt_Air, 1 },
        { It_Kind_Pichu_TJolt_Ground, It_Kind_Kirby_PichuTJolt_Ground, 0 },
        { It_Kind_Pichu_TJolt_Air, It_Kind_Kirby_PichuTJolt_Air, 1 },
        { It_Kind_GameWatch_Chef, It_Kind_Kirby_GameWatchChef, 5 },
    };
    static const struct {
        int fighter, item;
        unsigned slot, states, bones, attach, joints, bytes;
    } moves[] = {
        { Ft_Kind_Samus, It_Kind_Samus_Bomb, 0, 2, 0, 0, 2, sizeof(itSamusBombAttributes) },
        { Ft_Kind_Samus, It_Kind_Samus_GBeam, 3, 0, 0, 1, 2, sizeof(itSamusGrappleAttributes) },
        { Ft_Kind_Samus, It_Kind_Samus_Missile, 2, 4, 0, 0, 4, sizeof(itSamusMissileAttributes) },
        { Ft_Kind_Luigi, It_Kind_Luigi_Fire, 0, 1, 0, 0, 1, sizeof(itLuigiFireballAttributes) },
        { Ft_Kind_Fox, It_Kind_Fox_Illusion, 2, 3, 0, 0, 1, 8 },
        { Ft_Kind_Falco, It_Kind_Falco_Phantasm, 3, 3, 0, 0, 1, 8 },
        { Ft_Kind_Ness, It_Kind_Ness_PKFire, 0, 1, 0, 0, 3, 8 },
        { Ft_Kind_Ness, It_Kind_Ness_PKFire_Flame, 1, 1, 0, 0, 9, 12 },
        { Ft_Kind_Ness, It_Kind_Ness_PKFlush, 2, 3, 0, 0, 10, 44 },
        { Ft_Kind_Ness, It_Kind_Ness_PKFlush_Explode, 8, 1, 0, 0, 11, 20 },
        { Ft_Kind_Ness, It_Kind_Ness_Bat, 9, 1, 0, 0, 2, 4 },
        { Ft_Kind_Ness, It_Kind_Ness_Yoyo, 10, 0, 0, 0, 1, offsetof(itYoyoAttributes, x5C_UNK7) },
        { Ft_Kind_Peach, It_Kind_Peach_Turnip, 1, 3, 0, 1, 17, 72 },
        { Ft_Kind_Peach, It_Kind_Peach_Parasol, 2, 2, 0, 1, 3, 4 },
        { Ft_Kind_Peach, It_Kind_Peach_Toad, 3, 2, 0, 1, 10, 4 },
        { Ft_Kind_Peach, It_Kind_Peach_ToadSpore, 4, 1, 0, 0, 0, 16 },
        { Ft_Kind_Link, It_Kind_Link_Bomb, 0, 4, 6, 1, 6, 52 },
        { Ft_Kind_CLink, It_Kind_CLink_Bomb, 0, 4, 6, 1, 6, 52 },
        { Ft_Kind_Link, It_Kind_Link_Boomerang, 1, 3, 0, 2, 7, sizeof(itLinkBoomerangAttributes) },
        { Ft_Kind_CLink, It_Kind_CLink_Boomerang, 1, 3, 0, 2, 7, sizeof(itLinkBoomerangAttributes) },
        { Ft_Kind_Link, It_Kind_Link_HShot, 2, 0, 0, 1, 3, sizeof(itLinkHookshotAttributes) },
        { Ft_Kind_CLink, It_Kind_CLink_HShot, 2, 0, 0, 1, 3, sizeof(itLinkHookshotAttributes) },
        { Ft_Kind_CLink, It_Kind_CLink_Milk, 5, 2, 0, 1, 5, 4 },
        { Ft_Kind_MasterH, It_Kind_MasterHand_Laser, 0, 1, 6, 0, 6, 8 },
        { Ft_Kind_MasterH, It_Kind_MasterHand_Bullet, 1, 2, 1, 0, 1, 4 },
        { Ft_Kind_CrezyH, It_Kind_CrazyHand_Laser, 0, 1, 6, 0, 6, 8 },
        { Ft_Kind_CrezyH, It_Kind_CrazyHand_Bullet, 1, 2, 1, 0, 1, 4 },
        { Ft_Kind_CrezyH, It_Kind_CrazyHand_Bomb, 2, 2, 1, 0, 3, 12 },
        { Ft_Kind_DrMario, It_Kind_DrMario_Vitamin, 1, 6, 0, 0, 3, sizeof(itDrMarioPillAttributes) },
        { Ft_Kind_Kirby, It_Kind_Kirby_CBeam, 0, 1, 0, 0, 2, sizeof(itKirbyCutterBeamAttributes) },
        { Ft_Kind_Kirby, It_Kind_Kirby_Hammer, 1, 1, 0, 1, 2, 0 },
        { Ft_Kind_Fox, It_Kind_Fox_Laser, 0, 2, 0, 0, 1, sizeof(FoxLaserAttr) },
        { Ft_Kind_Fox, It_Kind_Fox_Blaster, 1, 9, 0, 1, 8, 40 },
        { Ft_Kind_Falco, It_Kind_Falco_Laser, 0, 2, 0, 0, 1, sizeof(FoxLaserAttr) },
        { Ft_Kind_Falco, It_Kind_Falco_Blaster, 1, 9, 0, 1, 8, 40 },
        { Ft_Kind_Link, It_Kind_Link_Arrow, 3, 1, 0, 1, 3, offsetof(itLinkArrowAttributes, x2C) },
        { Ft_Kind_Link, It_Kind_Link_Bow, 4, 6, 0, 1, 13, 8 },
        { Ft_Kind_CLink, It_Kind_CLink_Arrow, 3, 1, 0, 1, 3, offsetof(itLinkArrowAttributes, x2C) },
        { Ft_Kind_CLink, It_Kind_CLink_Bow, 4, 6, 0, 1, 13, 8 },
        { Ft_Kind_Ness, It_Kind_Ness_PKThunder, 3, 1, 0, 0, 7, sizeof(itPKThunderAttributes) },
        { Ft_Kind_Ness, It_Kind_Ness_PKThunder1, 4, 1, 0, 0, 2, 4 },
        { Ft_Kind_Ness, It_Kind_Ness_PKThunder2, 5, 1, 0, 0, 2, 4 },
        { Ft_Kind_Ness, It_Kind_Ness_PKThunder3, 6, 1, 0, 0, 2, 4 },
        { Ft_Kind_Ness, It_Kind_Ness_PKThunder4, 7, 1, 0, 0, 2, 4 },
        { Ft_Kind_Seak, It_Kind_Seak_NeedleThrow, 0, 5, 2, 0, 2, sizeof(itSeakNeedleThrownAttributes) },
        { Ft_Kind_Seak, It_Kind_Seak_NeedleHeld, 1, 1, 0, 1, 8, 4 },
        { Ft_Kind_Seak, It_Kind_Seak_Vanish, 2, 1, 0, 0, 0, 0 },
        { Ft_Kind_Seak, It_Kind_Seak_Chain, 3, 0, 0, 0, 1, sizeof(itSeakChain_Attrs) },
        { Ft_Kind_Yoshi, It_Kind_Yoshi_EggThrow, 0, 2, 0, 1, 3, sizeof(itYoshiEggThrowAttributes) },
        { Ft_Kind_Pikachu, It_Kind_Pikachu_Thunder, 0, 1, 0, 0, 1, sizeof(itPikachuthunderAttributes) },
        { Ft_Kind_Pichu, It_Kind_Pichu_Thunder, 0, 1, 0, 0, 1, sizeof(itPikachuthunderAttributes) },
        { Ft_Kind_Pikachu, It_Kind_Pikachu_TJolt_Ground, 1, 2, 0, 0, 0, sizeof(itPikachutJoltGroundAttributes) },
        { Ft_Kind_Pikachu, It_Kind_Pikachu_TJolt_Air, 2, 1, 8, 0, 8, 4 },
        { Ft_Kind_Pichu, It_Kind_Pichu_TJolt_Ground, 1, 2, 0, 0, 0, sizeof(itPikachutJoltGroundAttributes) },
        { Ft_Kind_Pichu, It_Kind_Pichu_TJolt_Air, 2, 1, 8, 0, 8, 4 },
        { Ft_Kind_Peach, It_Kind_Peach_Explode, 0, 2, 0, 0, 0, 0 },
        { Ft_Kind_Zelda, It_Kind_Zelda_DinFire, 0, 2, 0, 0, 0, sizeof(ItZeldaDinFire_ItemVars) },
        { Ft_Kind_Zelda, It_Kind_Zelda_DinFire_Explode, 1, 1, 0, 0, 0, sizeof(itZeldaDinFireExplodeAttributes) },
        { Ft_Kind_Popo, It_Kind_IceClimber_Ice, 0, 1, 0, 0, 2, sizeof(itClimbersIceAttributes) },
        { Ft_Kind_Popo, It_Kind_IceClimber_Blizzard, 1, 1, 0, 0, 0, sizeof(itClimbersBlizzardAttributes) },
        { Ft_Kind_Popo, It_Kind_IceClimber_GumStrings, 2, 0, 0, 0, 0, sizeof(itClimbersStringAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Greenhouse, 0, 4, 11, 1, 11, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Manhole, 1, 1, 6, 1, 6, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Fire, 2, 1, 16, 1, 16, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Parachute, 3, 2, 10, 1, 10, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Turtle, 4, 2, 18, 1, 18, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Breath, 5, 2, 5, 1, 5, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Judge, 6, 1, 38, 1, 38, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Panic, 7, 2, 11, 0, 11, sizeof(itGamewatchAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Chef, 8, 2, 8, 0, 8, sizeof(itGamewatchchefAttributes) },
        { Ft_Kind_GameWatch, It_Kind_GameWatch_Rescue, 9, 2, 8, 0, 8, sizeof(itGamewatchAttributes) },
    };
    struct ModelData data = { .effect = true, .material_only = true, .move = true };
    if (!hat) require_range(archive, fighter, sizeof(*fighter));
    for (unsigned i = 0; i < ARRAY_SIZE(moves); ++i) {
        if (moves[i].fighter != kind) continue;
        unsigned slot = moves[i].slot;
        int item = moves[i].item;
        int registered = item;
        Article* article;
        if (hat) {
            unsigned j = 0;
            while (j < ARRAY_SIZE(copies) && copies[j].original != item) ++j;
            if (j == ARRAY_SIZE(copies)) continue;
            article = copy_article(archive, hat, copies[j].index);
            registered = copies[j].copy;
        } else {
            require_range(archive, fighter->x48_items, (slot + 1) * sizeof(*fighter->x48_items));
            article = fighter->x48_items[slot].article;
        }
        // Judge's numbered signs share one hierarchy with 102 distinct materials.
        void* materials[102] = { 0 };
        data.judge = item == It_Kind_GameWatch_Judge;
        data.materials = materials;
        data.tracks = 0;
        bool arrow = item == It_Kind_Link_Arrow || item == It_Kind_CLink_Arrow;
        bool boomerang = item == It_Kind_Link_Boomerang || item == It_Kind_CLink_Boomerang;
        unsigned pose_nodes = vita_article_pose_nodes(item);
        bool hurt = arrow || (kind == Ft_Kind_Seak && slot < 2) || (kind == Ft_Kind_Ness && slot < 2) ||
                    item == It_Kind_Link_Bomb || item == It_Kind_CLink_Bomb;
        HSD_Joint* root = article_header(archive, article, moves[i].bones, moves[i].attach,
                                         moves[i].states, moves[i].joints != 0, hurt);
        if (!root) {
            // Script-only articles still use a live JObj for effects, never a draw root.
            // Their zero bone fields cannot distinguish an already converted archive.
            ItemAttr* common = article->x0_common_attr;
            require_range(archive, common, sizeof(*common));
            float x8 = common->x8;
            swap_words(&x8, 1);
            if (x8 != 1 || article->x10_modelDesc->xC_bit_field ||
                !!article->x4_specialAttributes != !!moves[i].bytes)
                OSPanic(__FILE__, __LINE__, "invalid or converted script-only article");
        } else {
            if (pose_nodes && pose_nodes != moves[i].joints)
                OSPanic(__FILE__, __LINE__, "article pose joint count");
            move_geometry(archive, &data, root, moves[i].joints, pose_nodes != 0);
            if ((unsigned)registered >= ARRAY_SIZE(rigid_articles))
                OSPanic(__FILE__, __LINE__, "move article registration");
            rigid_articles[registered].archive = archive;
            rigid_articles[registered].root = root;
        }
        // Kirby's capsule only has material keys in the first state; copied
        // Pichu has a shape tree like Pikachu, unlike Pichu's own jolt.
        if ((hat && (item == It_Kind_DrMario_Vitamin || item == It_Kind_Pichu_TJolt_Air)) ||
            kind == Ft_Kind_GameWatch || item == It_Kind_Pikachu_Thunder || item == It_Kind_Pichu_Thunder ||
            kind == Ft_Kind_Samus || kind == Ft_Kind_Luigi || kind == Ft_Kind_Peach || (kind == Ft_Kind_Ness && (slot < 3 || slot > 7)) ||
            boomerang || item == It_Kind_Link_Bomb || item == It_Kind_CLink_Bomb ||
            item == It_Kind_CLink_Milk || item == It_Kind_Kirby_Hammer)
            item_tracks(archive, &data, article, moves[i].states);
        else
            move_tracks(archive, &data, article, moves[i].states, item);
        if (hurt) {
            ItHurtBoneList* list = article->x8_hurtbones;
            require_range(archive, list, sizeof(*list));
            swap_words(&list->count, 1);
            if (list->count != 1) OSPanic(__FILE__, __LINE__, "item hurt count");
            require_range(archive, list->descs, sizeof(*list->descs));
            swap_words(list->descs, sizeof(*list->descs) / 4);
            if ((unsigned)list->descs->bone_id >= data.joints)
                OSPanic(__FILE__, __LINE__, "item hurt joint");
        }
        union ItemSpecialAttributes* attr = article->x4_specialAttributes;
        if (moves[i].bytes) require_range(archive, attr, moves[i].bytes);
        if (kind == Ft_Kind_Ness && slot > 4 && slot <= 7) {
            Article* first = fighter->x48_items[4].article;
            if (first->x0_common_attr != article->x0_common_attr || first->x4_specialAttributes != attr)
                OSPanic(__FILE__, __LINE__, "PK Thunder trail attributes");
            continue;
        }
        article_attributes(archive, article->x0_common_attr);
        if (!moves[i].bytes) continue;
        if (arrow) {
            // The first hurt bone starts at +0x2C, before the C type ends.
            swap_words(attr, offsetof(itLinkArrowAttributes, x24) / 4);
            move_geometry(archive, &data, attr->link_arrow.x24, 1, false);
            move_geometry(archive, &data, attr->link_arrow.x28, 1, false);
        } else if (boomerang) {
            itLinkBoomerangAttributes* b = &attr->link_boomerang;
            swap_words(b, offsetof(itLinkBoomerangAttributes, x44) / 4);
            for (int j = 0; j < 2; ++j) {
                AnimBundle* clip = j ? &b->x58_anim : &b->x4C_anim;
                move_geometry(archive, &data, j ? b->x48 : b->x44, 2, false);
                unsigned left = data.joints;
                stage_joint_tracks(archive, &data, clip->anim, &left);
                if (left || clip->matanim || clip->shapeanim)
                    OSPanic(__FILE__, __LINE__, "boomerang trail animation");
            }
        } else if (item == It_Kind_Link_HShot || item == It_Kind_CLink_HShot) {
            itLinkHookshotAttributes* hook = &attr->link_hookshot;
            swap_words(hook, offsetof(itLinkHookshotAttributes, x54) / 4);
            move_geometry(archive, &data, hook->x54, 1, false);
            move_geometry(archive, &data, hook->x58, 1, false);
            move_geometry(archive, &data, hook->x5C, 1, false);
            live_archives[kind == Ft_Kind_Link ? LinkSegments : YoungLinkSegments] = archive;
        } else if (item == It_Kind_Samus_GBeam) {
            grapple_segments(archive, &data, &attr->samus_grapple);
        } else if (item == It_Kind_Seak_Chain) {
            itSeakChain_Attrs* chain = &attr->seak_chain;
            if (chain->x64_joint != root || chain->x68_joint != root)
                OSPanic(__FILE__, __LINE__, "chain segment model");
            swap_words(chain, offsetof(itSeakChain_Attrs, x64_joint) / 4);
            live_archives[ChainSegments] = archive;
        } else if (item == It_Kind_IceClimber_GumStrings) {
            itClimbersStringAttributes* string = &attr->climbers_string;
            if (string->x24_joint != string->x28_joint)
                OSPanic(__FILE__, __LINE__, "Belay segment model");
            swap_words(string, offsetof(itClimbersStringAttributes, x24_joint) / 4);
            move_geometry(archive, &data, string->x24_joint, 1, false);
            live_archives[BelaySegments] = archive;
        } else if (item == It_Kind_Ness_Yoyo) {
            itYoyoAttributes* yoyo = &attr->yoyo;
            swap_words(yoyo, offsetof(itYoyoAttributes, x50_string_joint) / 4);
            if (yoyo->x50_string_joint != root) OSPanic(__FILE__, __LINE__, "yo-yo string");
            move_geometry(archive, &data, yoyo->x54_yoyo_joint, 2, false);
            unsigned left = data.joints;
            stage_material_tracks(archive, &data, yoyo->x58_yoyo_matanim, &left);
            if (left || data.draws) OSPanic(__FILE__, __LINE__, "yo-yo material animation");
            live_archives[YoyoSegments] = archive;
        } else if (item == It_Kind_GameWatch_Chef) {
            require_range(archive, attr->gamewatchchef.x0, 16);
            swap_words(&attr->gamewatchchef.x4, moves[i].bytes / 4 - 1);
        } else if (kind == Ft_Kind_GameWatch) {
            require_range(archive, attr->gamewatch.x0, 16);
        } else {
            swap_words(attr, moves[i].bytes / 4);
        }
    }
}

static void fighter_part_tracks(HSD_Archive* archive, ftData* fighter, int kind)
{
    // Part masks can cover fewer bones than the clip hierarchy.
    static const u8 layouts[][5] = {
        [Ft_Kind_Mario] = { 12, 13, 6 },
        [Ft_Kind_Captain] = { 12, 13, 3 },
        [Ft_Kind_Donkey] = { 11, 12, 5 },
        [Ft_Kind_Koopa] = { 10, 11, 10 },
        [Ft_Kind_Samus] = { 12 },
        [Ft_Kind_Mewtwo] = { 7, 8, 4 },
        [Ft_Kind_Boy] = { 13 },
        [Ft_Kind_Girl] = { 12 },
        [Ft_Kind_GKoops] = { 10, 11, 10 },
        [Ft_Kind_DrMario] = { 12, 13, 6 },
        [Ft_Kind_Yoshi] = { 9, 10, 16, 16, 16 },
        [Ft_Kind_Fox] = { 12, 13, 12, 12, 12 },
        [Ft_Kind_Falco] = { 11, 12, 8, 8, 8 },
        [Ft_Kind_Pichu] = { 16, 16 },
        [Ft_Kind_Pikachu] = { 16, 16 },
        [Ft_Kind_Link] = { 15, 13, 11 },
        [Ft_Kind_CLink] = { 15, 13, 11 },
        [Ft_Kind_Mars] = { 12, 14, 7 },
        [Ft_Kind_Emblem] = { 12, 14, 7 },
        [Ft_Kind_Ganon] = { 11, 12, 10, 10, 10 },
        [Ft_Kind_Luigi] = { 12, 13, 6 },
        [Ft_Kind_GameWatch] = { 5, 6, 4 },
        [Ft_Kind_Ness] = { 11, 12, 5 },
        [Ft_Kind_Kirby] = { 1, 1, 14 },
        [Ft_Kind_Purin] = { 1, 14 },
        [Ft_Kind_Popo] = { 7, 6, 3 },
        [Ft_Kind_Nana] = { 7, 6, 3 },
        [Ft_Kind_Peach] = { 12, 12, 8 },
        [Ft_Kind_Zelda] = { 12, 12, 7 },
        [Ft_Kind_Seak] = { 11, 12 },
    };
    if (kind == Ft_Kind_MasterH || kind == Ft_Kind_CrezyH || kind == Ft_Kind_Sandbag) {
        require_range(archive, fighter->x1C, sizeof(*fighter->x1C));
        if (fighter->x1C[0]) OSPanic(__FILE__, __LINE__, "unexpected fighter part tracks");
        return;
    }
    if ((unsigned)kind >= ARRAY_SIZE(layouts) || !layouts[kind][0])
        OSPanic(__FILE__, __LINE__, "unknown fighter part layout: %d", kind);
    const u8* nodes = layouts[kind];
    unsigned count = 0;
    while (count < ARRAY_SIZE(layouts[0]) && nodes[count]) ++count;
    require_range(archive, fighter->x1C, count * sizeof(*fighter->x1C));
    for (unsigned i = 0; i < count; ++i) {
        ftData_x1C* part = fighter->x1C[i];
        require_range(archive, part, sizeof(*part));
        swap_halves(part, 2);
        if (part->x0 >= ftPartsTable[kind]->parts_num || !part->x2 || part->x2 > nodes[i])
            OSPanic(__FILE__, __LINE__, "fighter part mask");
        require_range(archive, part->x4, part->x2);
        unsigned clips = i == (count == 2 ? 1 : 2) ? 3 : 4;
        if (kind == Ft_Kind_Purin && i == 0) clips = 2;
        if (kind == Ft_Kind_Kirby && i < 2) clips = 3;
        if (kind == Ft_Kind_Seak) clips = 4;
        if (kind == Ft_Kind_Ganon && i >= 3) clips = 6;
        require_range(archive, part->x8, clips * sizeof(*part->x8));
        // PlKb's two HandMiddle externs resolve to NULL in lbArchive_InitializeDAT.
        unsigned first = kind == Ft_Kind_Kirby && i < 2;
        if (first && part->x8[0]) OSPanic(__FILE__, __LINE__, "Kirby hand external");
        for (unsigned j = first; j < clips; ++j) {
            struct ModelData model = { 0 };
            unsigned remaining = nodes[i];
            stage_joint_tracks(archive, &model, part->x8[j], &remaining);
            if (remaining) OSPanic(__FILE__, __LINE__, "fighter part hierarchy");
        }
    }
}

static void mario_fireball(HSD_Archive* archive, Article* fire, int item)
{
    HSD_Joint* fire_root = fighter_article(archive, fire, 0, 0, 1, true);
    require_range(archive, fire->x4_specialAttributes, sizeof(itMarioFireballAttributes));
    swap_words(fire->x4_specialAttributes, sizeof(itMarioFireballAttributes) / 4);
    struct ItemStateDesc* state = fire->xC_itemStates->x0_itemStateDesc;
    struct ModelData ball = { .stage = true, .material_only = true };
    stage_joints(archive, &ball, fire_root);
    unsigned joints = ball.joints, material_nodes = joints;
    stage_joint_tracks(archive, &ball, state->x0_anim_joint, &joints);
    stage_material_tracks(archive, &ball, state->x4_matanim_joint, &material_nodes);
    if (joints || material_nodes || ball.draws || state->x8_parameters)
        OSPanic(__FILE__, __LINE__, "fireball animation hierarchy");
    rigid_articles[item].archive = archive;
    rigid_articles[item].root = fire_root;
}

static void mario_cape(HSD_Archive* archive, Article* cape, int kind)
{
    HSD_Joint* root = fighter_article(archive, cape, 22, 1, 2, true);
    ItemModelDesc* model = cape->x10_modelDesc;
    // The cape and fighter item table share the same weighted hierarchy.
    void* materials[32] = { 0 };
    struct ModelData data = { .weights = envelope_map(archive), .materials = materials };
    unsigned remaining = model->x4_bone_count;
    costume_joints(archive, root, &remaining, &data);
    free(data.weights);
    if (remaining) OSPanic(__FILE__, __LINE__, "cape joint count");
    for (int i = 0; i < 2; ++i) {
        struct ItemStateDesc* state = &cape->xC_itemStates->x0_itemStateDesc[i];
        remaining = model->x4_bone_count;
        stage_joint_tracks(archive, &data, state->x0_anim_joint, &remaining);
        if (remaining || state->x4_matanim_joint || state->x8_parameters)
            OSPanic(__FILE__, __LINE__, "cape animation hierarchy");
    }
    rigid_articles[kind].archive = archive;
    rigid_articles[kind].root = root;
}

static void samus_charge_shot(HSD_Archive* archive, Article* shot, int item)
{
    HSD_Joint* root = fighter_article(archive, shot, 0, 1, 9, true);
    require_range(archive, shot->x4_specialAttributes, sizeof(itSamusChargeShot_Attributes));
    swap_words(shot->x4_specialAttributes, sizeof(itSamusChargeShot_Attributes) / 4);
    struct ItemStateDesc* states = (void*)shot->xC_itemStates;
    // All nine strengths share the same trees but have separate scripts.
    for (unsigned i = 1; i < 9; ++i) {
        if (states[i].x0_anim_joint != states->x0_anim_joint ||
            states[i].x4_matanim_joint != states->x4_matanim_joint ||
            states[i].x8_parameters != states->x8_parameters)
            OSPanic(__FILE__, __LINE__, "Charge Shot tracks");
    }
    struct StaticModelDesc model = { root, states->x0_anim_joint, states->x4_matanim_joint,
                                     states->x8_parameters };
    effect_model(archive, &model);
    rigid_articles[item].archive = archive;
    rigid_articles[item].root = root;
}

static void egg_lay(HSD_Archive* archive, Article* egg, int item)
{
    HSD_Joint* shell = article_header(archive, egg, 0, 0, 0, true, true);
    if (egg->x4_specialAttributes)
        OSPanic(__FILE__, __LINE__, "Yoshi egg lay layout");
    article_attributes(archive, egg->x0_common_attr);
    struct ModelData model = { .effect = true, .material_only = true, .move = true };
    move_geometry(archive, &model, shell, 3, false);
    rigid_articles[item].archive = archive;
    rigid_articles[item].root = shell;
    ItHurtBoneList* list = egg->x8_hurtbones;
    require_range(archive, list, sizeof(*list));
    swap_words(&list->count, 1);
    if (list->count != 1) OSPanic(__FILE__, __LINE__, "Yoshi egg lay hurt count");
    require_range(archive, list->descs, sizeof(*list->descs));
    swap_words(list->descs, sizeof(*list->descs) / 4);
}

static void special_shot(HSD_Archive* archive, Article* shot, bool koopa)
{
    fighter_article(archive, shot, 0, 0, 1, false);
    unsigned bytes = koopa ? sizeof(itKoopaFlame_Attributes) : sizeof(itMDisableAttributes);
    require_range(archive, shot->x4_specialAttributes, bytes);
    swap_words(shot->x4_specialAttributes, bytes / 4);
}

static void shadow_ball(HSD_Archive* archive, Article* ball, int item)
{
    HSD_Joint* root = fighter_article(archive, ball, 11, 1, 10, true);
    // The first command script starts at +0x30 in PlMt, before the C type ends.
    unsigned bytes = offsetof(itMewtwoShadowball_DatAttrs, x30);
    require_range(archive, ball->x4_specialAttributes, bytes);
    swap_words(ball->x4_specialAttributes, bytes / 4);
    struct ModelData data = { .effect = true, .material_only = true, .shadow_ball = true };
    stage_joints(archive, &data, root);
    unsigned draws = data.draws;
    struct ItemStateDesc* states = (void*)ball->xC_itemStates;
    for (int i = 0; i < 10; ++i) {
        if (states[i].x8_parameters) OSPanic(__FILE__, __LINE__, "Shadow Ball shapes");
        // The nine release strengths share the same two animation trees.
        if (i > 1) {
            if (states[i].x0_anim_joint != states[1].x0_anim_joint ||
                states[i].x4_matanim_joint != states[1].x4_matanim_joint)
                OSPanic(__FILE__, __LINE__, "Shadow Ball release tracks");
            continue;
        }
        unsigned joints = data.joints, materials = joints;
        data.draws = draws;
        stage_joint_tracks(archive, &data, states[i].x0_anim_joint, &joints);
        stage_material_tracks(archive, &data, states[i].x4_matanim_joint, &materials);
        if (joints || materials) OSPanic(__FILE__, __LINE__, "Shadow Ball hierarchy");
    }
    rigid_articles[item].archive = archive;
    rigid_articles[item].root = root;
}
#endif

#ifdef STOCK_CALLBACKS
// it_8026B3F8 registers pointers only. Do not convert unspawned article meshes here.
static void fighter_onload(HSD_Archive* archive, ftData* fighter, int kind)
{
    static const u16 slots[] = {
        [Ft_Kind_Mario] = 5, [Ft_Kind_Fox] = 7, [Ft_Kind_Falco] = 0xB,
        [Ft_Kind_Kirby] = 0xF, [Ft_Kind_Koopa] = 1, [Ft_Kind_Link] = 0x1F,
        [Ft_Kind_CLink] = 0x3F, [Ft_Kind_Seak] = 0xF, [Ft_Kind_Ness] = 0x7FF,
        [Ft_Kind_Peach] = 0x1F, [Ft_Kind_Popo] = 7, [Ft_Kind_Pikachu] = 7,
        [Ft_Kind_Pichu] = 7, [Ft_Kind_Samus] = 0xF, [Ft_Kind_Mewtwo] = 3,
        [Ft_Kind_Luigi] = 1, [Ft_Kind_Zelda] = 3, [Ft_Kind_GameWatch] = 0x3FF,
        [Ft_Kind_MasterH] = 3, [Ft_Kind_CrezyH] = 7,
    };
    union ftData_Item* items = fighter->x48_items;
    unsigned mask = (unsigned)kind < ARRAY_SIZE(slots) ? slots[kind] : 0;
    for (unsigned i = 0; mask; ++i, mask >>= 1) {
        if (!(mask & 1)) continue;
        require_range(archive, items, (i + 1) * sizeof(*items));
        require_range(archive, items[i].article, sizeof(Article));
    }
    union ftData_ExtAttr* ext = fighter->ext_attr;
    static const u16 scalar_bytes[] = {
        [Ft_Kind_MasterH] = sizeof(ftMasterHand_SpecialAttrs),
        [Ft_Kind_CrezyH] = sizeof(ftCrazyHand_DatAttrs),
        [Ft_Kind_Boy] = sizeof(ftZakoboyAttributes),
        [Ft_Kind_Girl] = sizeof(s32),
        [Ft_Kind_Sandbag] = sizeof(ftSandbagAttributes),
        [Ft_Kind_Ganon] = sizeof(ftCaptain_DatAttrs),
        [Ft_Kind_Seak] = sizeof(ftSeakAttributes),
        [Ft_Kind_Ness] = offsetof(ftNessAttributes, xB8_BASEBALL_BAT.x20_behavior),
        [Ft_Kind_Peach] = sizeof(ftPe_DatAttrs),
        [Ft_Kind_Luigi] = sizeof(ftLuigiAttributes),
        [Ft_Kind_Zelda] = offsetof(ftZelda_DatAttrs, x84.x20_behavior),
    };
    if ((unsigned)kind < ARRAY_SIZE(scalar_bytes) && scalar_bytes[kind]) {
        require_range(archive, ext, scalar_bytes[kind]);
        swap_words(ext, scalar_bytes[kind] / 4);
        return;
    }
    switch (kind) {
    case Ft_Kind_Fox:
    case Ft_Kind_Falco: {
        ftFox_DatAttrs* fox = &ext->fox;
        require_range(archive, fox, sizeof(*fox));
        swap_words(fox, offsetof(ftFox_DatAttrs, xB0_FOX_REFLECTOR_REFLECTION.x20_behavior) / 4);
        bool falco = kind == Ft_Kind_Falco;
        if (fox->x1C_FOX_BLASTER_SHOT_ITKIND != (falco ? It_Kind_Falco_Laser : It_Kind_Fox_Laser) ||
            fox->x20_FOX_BLASTER_GUN_ITKIND != (falco ? It_Kind_Falco_Blaster : It_Kind_Fox_Blaster))
            OSPanic(__FILE__, __LINE__, "blaster article IDs");
        break;
    }
    case Ft_Kind_Pikachu:
    case Ft_Kind_Pichu: {
        ftPikachuAttributes* pk = &ext->pikachu;
        require_range(archive, pk, sizeof(*pk));
        swap_words(pk, sizeof(*pk) / 4);
        bool pichu = kind == Ft_Kind_Pichu;
        if (pk->xDC != (pichu ? It_Kind_Pichu_Thunder : It_Kind_Pikachu_Thunder) ||
            pk->specialn_itkind != (pichu ? It_Kind_Pichu_TJolt_Ground : It_Kind_Pikachu_TJolt_Ground) ||
            pk->specialairn_itkind != (pichu ? It_Kind_Pichu_TJolt_Air : It_Kind_Pikachu_TJolt_Air))
            OSPanic(__FILE__, __LINE__, "electric article IDs");
        break;
    }
    case Ft_Kind_Link:
    case Ft_Kind_CLink: {
        ftLk_DatAttrs* link = &ext->link;
        require_range(archive, link, sizeof(*link));
        swap_words(link, offsetof(ftLk_DatAttrs, x64.x8) / 4);
        swap_words(&link->x64.x14, (offsetof(ftLk_DatAttrs, xC0_filler) -
                                   offsetof(ftLk_DatAttrs, x64.x14)) / 4);
        swap_words(&link->xC4, (sizeof(*link) - offsetof(ftLk_DatAttrs, xC4)) / 4);
        bool young = kind == Ft_Kind_CLink;
        if (link->x48 != (young ? It_Kind_CLink_Bomb : It_Kind_Link_Bomb) ||
            link->x2C != (young ? It_Kind_CLink_Boomerang : It_Kind_Link_Boomerang) ||
            link->xBC != (young ? It_Kind_CLink_HShot : It_Kind_Link_HShot) ||
            link->xC != (young ? It_Kind_CLink_Arrow : It_Kind_Link_Arrow) ||
            link->x10 != (young ? It_Kind_CLink_Bow : It_Kind_Link_Bow))
            OSPanic(__FILE__, __LINE__, "Link article IDs");
        require_range(archive, items, 7 * sizeof(*items));
        HSD_Joint* joint = items[6].joint;
        require_range(archive, joint, sizeof(*joint));
        if (joint->child || joint->next || joint->u.dobjdesc || joint->mtx)
            OSPanic(__FILE__, __LINE__, "Link attachment joint");
        unsigned remaining = 1;
        costume_joints(archive, joint, &remaining, NULL);
        break;
    }
    case Ft_Kind_GameWatch:
        require_range(archive, ext, sizeof(ext->gamewatch));
        swap_words(&ext->gamewatch.x0_GAMEWATCH_WIDTH, 1);
        // Keep the four costume colors and outline in RGBA byte order.
        swap_words(&ext->gamewatch.x18_GAMEWATCH_CHEF_LOOPFRAME,
                   (sizeof(ext->gamewatch) - 0x18) / 4);
        break;
    case Ft_Kind_Kirby:
        // ThrownKirby attaches PlKb's star to the swallowed fighter.
        require_range(archive, items, 5 * sizeof(*items));
        move_geometry(archive, &(struct ModelData){ .effect = true, .material_only = true,
                                                   .move = true }, items[4].joint, 3, false);
        for (unsigned i = 2; i <= 3; ++i) {
            Article* star = items[i].article;
            HSD_Joint* root = fighter_article(archive, star, 0, 0, 1, true);
            if (root != items[4].joint || !!star->x4_specialAttributes != (i == 2))
                OSPanic(__FILE__, __LINE__, "Kirby star article");
            if (i == 2) {
                require_range(archive, star->x4_specialAttributes, 4);
                swap_words(star->x4_specialAttributes, 1);
            }
            int id = i == 2 ? It_Kind_Unk1 : It_Kind_Unk2;
            rigid_articles[id].archive = archive;
            rigid_articles[id].root = root;
        }
        live_archives[KirbyStar] = archive;
        require_range(archive, ext, sizeof(ext->kirby));
        swap_words(ext, offsetof(ftKb_DatAttrs, jumpaerial_unk) / 4);
        swap_halves(&ext->kirby.jumpaerial_unk, 1);
        swap_words(&ext->kirby.specialn_x_offset_inhaled,
                   (offsetof(ftKb_DatAttrs, specialn_zd_reflectdesc.x20_behavior) -
                    offsetof(ftKb_DatAttrs, specialn_x_offset_inhaled)) / 4);
        break;
    case Ft_Kind_Mars:
    case Ft_Kind_Emblem:
        require_range(archive, ext, sizeof(ext->mars));
        swap_words(ext, offsetof(MarsAttributes, x78.x8) / 4);
        swap_words(&ext->mars.x78.x14, 3);
        break;
    case Ft_Kind_Popo:
    case Ft_Kind_Nana:
        require_range(archive, ext, sizeof(ext->ice_climber));
        swap_words(ext, offsetof(ftIceClimberAttributes, _CC) / 4);
        swap_words(&ext->ice_climber.xD0, 1);
        swap_words(&ext->ice_climber.x12C, 9);
        break;
    case Ft_Kind_Purin:
        require_range(archive, ext, sizeof(ext->purin));
        swap_words(ext, offsetof(ftPurinAttributes, _48) / 4);
        swap_words(&ext->purin.x4C, 5);
        swap_words(&ext->purin.x68, 18);
        swap_words(&ext->purin.xB4, 17);
        break;
    default:
        return;
    }
}
#endif

static void motion_entries(Fighter_WaitAnimData* entries, int count)
{
    for (int i = 0; i < count; ++i) {
        swap_words(&entries[i].x4, 2);
        swap_words(&entries[i].x10_animCurrFlags, 1);
    }
}

#ifdef STOCK_CALLBACKS
static void visibility_row(HSD_Archive* archive, FtPartsVisLookup* table,
                           unsigned models, void* counts[256])
{
    if (!table) return;
    require_range(archive, table, models * sizeof(*table));
    for (unsigned i = 0; i < models; ++i) {
        if (!first_reference(counts, 256, &table[i].x0)) continue;
        swap_words(&table[i].x0, 1);
        unsigned variants = table[i].x0;
        if (!variants) continue;
        if (variants > 124) OSPanic(__FILE__, __LINE__, "fighter visibility variants");
        require_range(archive, table[i].x4, variants * sizeof(TempS));
        for (unsigned j = 0; j < variants; ++j) {
            TempS* group = &table[i].x4[j];
            if (!first_reference(counts, 256, &group->x0)) continue;
            swap_words(&group->x0, 1);
            if (group->x0) require_range(archive, group->x4, group->x0);
        }
    }
}
#endif

#ifdef STOCK_CALLBACKS
static void fighter_chains(HSD_Archive* archive, ftDynamics* dyn, unsigned bones)
{
    require_range(archive, dyn, sizeof(dyn->x0));
    swap_words(&dyn->x0.dynamicsNum, 1);
    if ((unsigned)dyn->x0.dynamicsNum >= Ft_Dynamics_NumMax)
        OSPanic(__FILE__, __LINE__, "fighter dynamics count");
    for (int i = 0; i < dyn->x0.dynamicsNum; ++i) {
        BoneDynamicsTemplate* chain = &dyn->x0.ftDynamicBones[i];
        require_range(archive, chain, sizeof(*chain));
        swap_words(&chain->bone_id, 1);
        swap_words(&chain->dyn_desc.count, 4);
        unsigned n = chain->dyn_desc.count;
        if ((unsigned)chain->bone_id >= bones || !n || n > bones - chain->bone_id)
            OSPanic(__FILE__, __LINE__, "fighter dynamics links");
        size_t bytes = n * sizeof(*chain->dyn_desc.params);
        require_range(archive, chain->dyn_desc.params, bytes);
        int j = 0;
        while (j < i && dyn->x0.ftDynamicBones[j].dyn_desc.params != chain->dyn_desc.params) ++j;
        if (j == i) swap_words(chain->dyn_desc.params, bytes / 4);
        else if (dyn->x0.ftDynamicBones[j].dyn_desc.count != n)
            OSPanic(__FILE__, __LINE__, "shared dynamics count");
    }
}

static void costume_keys(HSD_Archive* archive, ftData_x8_x8* keys, int costumes)
{
    swap_words(&keys->x8, 1);
    if (keys->x8 > ARRAY_SIZE(((CostumeTObjList*)0)->costume_tobjs))
        OSPanic(__FILE__, __LINE__, "costume texture count");
    if (!keys->x8) return;
    require_range(archive, keys->xC, costumes * sizeof(*keys->xC));
    require_range(archive, keys->xC[0], keys->x8 * sizeof(u16));
    for (int i = 0; i < costumes; ++i) {
        u16* indices = keys->xC[i];
        if (!indices) continue;
        int j = 0;
        while (j < i && keys->xC[j] != indices) ++j;
        if (j != i) continue;
        require_range(archive, indices, keys->x8 * sizeof(*indices));
        for (unsigned k = 0; k < keys->x8; ++k)
            indices[k] = __builtin_bswap16(indices[k]);
    }
}

static void fighter_sounds(HSD_Archive* archive, FtSFX* sfx)
{
    require_range(archive, sfx, sizeof(*sfx));
    // Archive relocation already converted the three list pointers.
    swap_words(&sfx->x4, 6);
    swap_words(&sfx->x24, 5);
    FtSFXArr* lists[] = { sfx->smash, sfx->x1C, sfx->x20 };
    for (unsigned i = 0; i < ARRAY_SIZE(lists); ++i) {
        FtSFXArr* list = lists[i];
        if (!list) continue;
        require_range(archive, list, sizeof(*list));
        swap_words(&list->num, 1);
        if (list->num <= 0 || (unsigned)list->num > archive->header.data_size / sizeof(*list->sfx_ids))
            OSPanic(__FILE__, __LINE__, "invalid fighter sound count");
        require_range(archive, list->sfx_ids, list->num * sizeof(*list->sfx_ids));
        swap_words(list->sfx_ids, list->num);
    }
}
#endif

void vita_fighter_data(HSD_Archive* archive, ftData* fighter, int count, int costumes, int kind)
{
    require_range(archive, fighter, sizeof(*fighter));
    // Classic intro motions follow the victory poses. Convert the whole demo
    // table once, even when the preceding scene already loaded the fighter.
    if (fighter->x14 && (menu_active == ResultsPanel || menu_active == ClassicPanel)) {
        unsigned motions = ftData_UnkIntPairs[kind].count;
        require_range(archive, fighter->x14, motions * sizeof(*fighter->x14));
#ifdef STOCK_CALLBACKS
        if (!stage_converted(archive, fighter->x14))
#endif
            motion_entries(fighter->x14, motions);
    }
#ifdef STOCK_CALLBACKS
    if (stage_converted(archive, fighter)) return;
    if (fighter->x4C_sfx) fighter_sounds(archive, fighter->x4C_sfx);
#endif
#ifndef STOCK_CALLBACKS
    if (kind == Ft_Kind_Koopa) {
        ftDynamics* dyn = fighter->x2C;
        require_range(archive, dyn, sizeof(*dyn));
        swap_words(&dyn->x0.dynamicsNum, 1);
        if (dyn->x0.dynamicsNum != 1 || dyn->x4)
            OSPanic(__FILE__, __LINE__, "Koopa dynamics layout");
        BoneDynamicsTemplate* chain = dyn->x0.ftDynamicBones;
        require_range(archive, chain, sizeof(*chain));
        swap_words(&chain->bone_id, 1);
        swap_words(&chain->dyn_desc.count, 4);
        if (chain->dyn_desc.count != 2)
            OSPanic(__FILE__, __LINE__, "Koopa dynamics links");
        size_t bytes = chain->dyn_desc.count * sizeof(*chain->dyn_desc.params);
        require_range(archive, chain->dyn_desc.params, bytes);
        swap_words(chain->dyn_desc.params, bytes / 4);
    }
#endif
    require_range(archive, fighter->x8, sizeof(*fighter->x8));
#ifdef STOCK_CALLBACKS
    // Guard copies this pose onto the fighter, including the shield collision bone.
    bool hand = kind == Ft_Kind_MasterH || kind == Ft_Kind_CrezyH;
    if (kind != Ft_Kind_Yoshi && fighter->x20) {
        require_range(archive, fighter->x20, sizeof(*fighter->x20));
        if ((!hand && kind != Ft_Kind_Sandbag) || fighter->x20->x0) {
            require_range(archive, fighter->x20->x0, sizeof(HSD_Joint));
            unsigned remaining = ftPartsTable[kind]->parts_num;
            costume_joints(archive, fighter->x20->x0, &remaining, NULL);
        }
    }
    if (fighter->x24) {
        for (WaitStruct* wait = fighter->x24; ; ++wait) {
            require_range(archive, wait, sizeof(wait->u.i.x));
            if (wait->u.i.x == -1) break;
            require_range(archive, wait, sizeof(*wait));
            swap_words(wait, 2);
            if ((unsigned)wait->u.i.x >= (unsigned)count)
                OSPanic(__FILE__, __LINE__, "idle animation index");
        }
    }
    ftDynamics* dyn = fighter->x2C;
    require_range(archive, dyn, sizeof(*dyn));
    fighter_chains(archive, dyn, ftPartsTable[kind]->parts_num);
    swap_words(&dyn->x4, 1);
    if ((unsigned)dyn->x4 > 11)
        OSPanic(__FILE__, __LINE__, "fighter dynamics count");
    if (dyn->x4) {
        require_range(archive, dyn->x8, dyn->x4 * sizeof(*dyn->x8));
        swap_words(dyn->x8, dyn->x4 * sizeof(*dyn->x8) / 4);
    }
    if (kind == Ft_Kind_Mars || kind == Ft_Kind_Emblem) {
        // The animation's blend byte selects a row of per-chain start indices.
        unsigned rows = kind == Ft_Kind_Mars ? 5 : 6;
        require_range(archive, dyn->x10, rows * sizeof(*dyn->x10));
        for (unsigned row = 0; row < rows; ++row) {
            s32* starts = dyn->x10[row];
            require_range(archive, starts, dyn->x0.dynamicsNum * sizeof(*starts));
            for (int i = 0; i < dyn->x0.dynamicsNum; ++i) {
                swap_words(&starts[i], 1);
                if ((unsigned)starts[i] >= dyn->x0.ftDynamicBones[i].dyn_desc.count)
                    OSPanic(__FILE__, __LINE__, "cape dynamics start");
            }
        }
    }
    if (fighter->x58) {
        ftData_x58_t* legs = fighter->x58;
        require_range(archive, legs, sizeof(*legs));
        swap_words(&legs->x4, 1);
        swap_words(&legs->xC, 1);
        swap_words(&legs->x18, 1);
    }
    if (fighter->x54) {
        require_range(archive, fighter->x54, 5 * sizeof(*fighter->x54));
        swap_words(fighter->x54, 5);
    }
    ftData_x44_t* ecb = fighter->x44;
    require_range(archive, ecb, sizeof(*ecb));
    swap_halves(ecb, 6);
    swap_words(&ecb->unkC, 4);
    require_range(archive, fighter->x34, sizeof(*fighter->x34));
    swap_words(fighter->x34, sizeof(*fighter->x34) / 4);
    require_range(archive, fighter->x38, 2 * sizeof(*fighter->x38));
    swap_words(fighter->x38, 2 * sizeof(*fighter->x38) / 4);
    require_range(archive, fighter->x3C, sizeof(*fighter->x3C));
    swap_words(fighter->x3C, sizeof(*fighter->x3C) / 4);
    const int bones[] = {
        ecb->unk0, ecb->unk2, ecb->unk4, ecb->unk6, ecb->unk8, ecb->unkA,
        fighter->x34->x0, fighter->x38[0].x0_bone_id, fighter->x38[1].x0_bone_id,
    };
    for (unsigned i = 0; i < ARRAY_SIZE(bones); ++i)
        if ((unsigned)bones[i] >= ftPartsTable[kind]->parts_num)
            OSPanic(__FILE__, __LINE__, "fighter collision joint");
    if (fighter->x5C) {
        // ft_800C85B8 attaches metal polygons that share material descriptors.
        void* materials[32] = { 0 };
        struct ModelData metal = { .weights = envelope_map(archive), .materials = materials };
        unsigned remaining = MAX_FT_PARTS;
        costume_joints(archive, fighter->x5C, &remaining, &metal);
        free(metal.weights);
    }
    fighter_onload(archive, fighter, kind);
    fighter_part_tracks(archive, fighter, kind);
    if (kind == Ft_Kind_Mario || kind == Ft_Kind_DrMario) {
        require_range(archive, fighter->ext_attr, sizeof(fighter->ext_attr->mario));
        swap_words(&fighter->ext_attr->mario, offsetof(ftMario_DatAttrs, cape_reflection.x20_behavior) / 4);
        unsigned slot = kind == Ft_Kind_Mario ? 2 : 3;
        require_range(archive, fighter->x48_items, (slot + 1) * sizeof(*fighter->x48_items));
        if (kind == Ft_Kind_Mario)
            mario_fireball(archive, fighter->x48_items[0].article, It_Kind_Mario_Fire);
        mario_cape(archive, fighter->x48_items[slot].article,
                   kind == Ft_Kind_Mario ? It_Kind_Mario_Cape : It_Kind_DrMario_Sheet);
    } else if (kind == Ft_Kind_Yoshi) {
        require_range(archive, fighter->ext_attr, sizeof(ftYoshiAttributes));
        swap_words(fighter->ext_attr, sizeof(ftYoshiAttributes) / 4);
        require_range(archive, fighter->x48_items, 4 * sizeof(*fighter->x48_items));
        Article* star = fighter->x48_items[1].article;
        HSD_Joint* root = fighter_article(archive, star, 0, 0, 1, true);
        require_range(archive, star->x4_specialAttributes, 8);
        swap_words(star->x4_specialAttributes, 2);
        struct ModelData model = { .effect = true, .material_only = true, .move = true };
        move_geometry(archive, &model, root, 3, false);
        unsigned joints = model.joints;
        stage_joint_tracks(archive, &model, star->xC_itemStates->x0_itemStateDesc[0].x0_anim_joint, &joints);
        if (joints) OSPanic(__FILE__, __LINE__, "Yoshi star animation");
        rigid_articles[It_Kind_Yoshi_Star].archive = archive;
        rigid_articles[It_Kind_Yoshi_Star].root = root;
        Article* egg = fighter->x48_items[2].article;
        egg_lay(archive, egg, It_Kind_Yoshi_EggLay);
        HSD_Joint* shell = fighter->x48_items[3].joint;
        if (shell != egg->x10_modelDesc->x0_joint)
            OSPanic(__FILE__, __LINE__, "Yoshi egg accessory root");
    } else if (kind == Ft_Kind_Captain) {
        ftCaptain_DatAttrs* captain = &fighter->ext_attr->captain;
        require_range(archive, captain, sizeof(*captain));
        swap_words(captain, sizeof(*captain) / 4);
    } else if (kind == Ft_Kind_Samus || kind == Ft_Kind_Donkey) {
        unsigned bytes = kind == Ft_Kind_Samus ? sizeof(ftSs_DatAttrs) : sizeof(ftDonkeyAttributes);
        require_range(archive, fighter->ext_attr, bytes);
        swap_words(fighter->ext_attr, bytes / 4);
        if (kind == Ft_Kind_Samus) {
            require_range(archive, fighter->x48_items, 4 * sizeof(*fighter->x48_items));
            samus_charge_shot(archive, fighter->x48_items[1].article, It_Kind_Samus_Charge);
        }
    } else if (kind == Ft_Kind_Koopa || kind == Ft_Kind_Mewtwo) {
        bool koopa = kind == Ft_Kind_Koopa;
        unsigned bytes = koopa ? sizeof(ftKoopaAttributes) : sizeof(ftMewtwoAttributes);
        require_range(archive, fighter->ext_attr, bytes);
        if (koopa) swap_words(fighter->ext_attr, bytes / 4);
        else {
            ftMewtwoAttributes* mt = &fighter->ext_attr->mewtwo;
            swap_words(mt, offsetof(ftMewtwoAttributes, x1C_MEWTWO_CONFUSION_REFLECTION.x20_behavior) / 4);
            swap_words(&mt->x40_MEWTWO_TELEPORT_VEL_DIV_X, (bytes - 0x40) / 4);
        }
        require_range(archive, fighter->x48_items, (koopa ? 1 : 2) * sizeof(*fighter->x48_items));
        special_shot(archive, fighter->x48_items[0].article, koopa);
        if (!koopa) shadow_ball(archive, fighter->x48_items[1].article, It_Kind_Mewtwo_ShadowBall);
    }
    vita_move_articles(archive, fighter, kind, NULL);
    costume_keys(archive, &fighter->x8->x8, costumes);
#endif
    FtPartsDesc* desc = &fighter->x8->x0;
    swap_words(&desc->model_num, 1);
    if (desc->model_num > 11) OSPanic(__FILE__, __LINE__, "fighter visibility groups");
#ifdef STOCK_CALLBACKS
    if ((kind == Ft_Kind_Purin && (desc->model_num != 1 || costumes != 5)) ||
        (kind == Ft_Kind_GameWatch && desc->model_num != 11))
        OSPanic(__FILE__, __LINE__, "extra visibility layout");
#endif
    if (desc->model_num) {
        require_range(archive, desc->vis_table, costumes * sizeof(*desc->vis_table));
#ifdef STOCK_CALLBACKS
        void* counts[256] = { 0 };
#endif
        int rows = costumes * 4;
#ifdef STOCK_CALLBACKS
        FtPartsDesc* hats = NULL;
        if (kind == Ft_Kind_Purin) {
            require_range(archive, fighter->x48_items, 2 * sizeof(*fighter->x48_items));
            struct ftData_x48_x4* parts = fighter->x48_items[1].parts;
            require_range(archive, parts, sizeof(*parts));
            hats = &parts->x4;
            swap_words(&hats->model_num, 1);
            if (hats->model_num != 1)
                OSPanic(__FILE__, __LINE__, "Purin hat visibility");
            require_range(archive, hats->vis_table, costumes * sizeof(*hats->vis_table));
            rows += costumes * 4;
        } else if (kind == Ft_Kind_GameWatch) {
            require_range(archive, fighter->x48_items, 11 * sizeof(*fighter->x48_items));
            require_range(archive, fighter->x48_items[10].visibility,
                          sizeof(*fighter->x48_items[10].visibility));
            ++rows;
        }
#endif
        for (int row = 0; row < rows; ++row) {
            FtPartsVisLookup* table;
#ifndef STOCK_CALLBACKS
            if (row % 4 == 2) continue;
#else
            if (row >= costumes * 4) {
                table = hats ? hats->vis_table[row / 4 - costumes][row % 4]
                             : *fighter->x48_items[10].visibility;
            } else
#endif
                table = desc->vis_table[row / 4][row % 4];
#ifdef STOCK_CALLBACKS
            visibility_row(archive, table, desc->model_num, counts);
#else
            if (!table) continue;
            require_range(archive, table, desc->model_num * sizeof(*table));
            for (unsigned i = 0; i < desc->model_num; ++i) {
                unsigned variants = __builtin_bswap32(table[i].x0);
                if (!variants) continue;
                if (variants > 124) OSPanic(__FILE__, __LINE__, "fighter visibility variants");
                require_range(archive, table[i].x4, variants * sizeof(TempS));
                for (unsigned j = 0; j < variants; ++j) {
                    TempS* group = &table[i].x4[j];
                    unsigned size = __builtin_bswap32(group->x0);
                    if (size) require_range(archive, group->x4, size);
                }
            }
#endif
        }
    }
    require_range(archive, fighter->x0, sizeof(*fighter->x0));
#ifdef STOCK_CALLBACKS
    if ((unsigned)kind <= Ft_Kind_Girl || kind == Ft_Kind_Sandbag) {
#else
    if (kind == Ft_Kind_DrMario || kind == Ft_Kind_Yoshi ||
        kind == Ft_Kind_Mario || kind == Ft_Kind_Captain || kind == Ft_Kind_Link ||
        kind == Ft_Kind_Koopa || kind == Ft_Kind_Mewtwo || kind == Ft_Kind_Samus || kind == Ft_Kind_Donkey) {
#endif
        ftData_x30* hurt = fighter->x30;
        require_range(archive, hurt, sizeof(*hurt));
        swap_words(&hurt->count, 1);
        if (!hurt->count || hurt->count > 32) OSPanic(__FILE__, __LINE__, "hurtbox count");
        require_range(archive, hurt->inits, hurt->count * sizeof(*hurt->inits));
        swap_words(hurt->inits, hurt->count * sizeof(*hurt->inits) / 4);
    }
    require_range(archive, fighter->xC, count * sizeof(*fighter->xC));
    require_range(archive, fighter->x40, sizeof(*fighter->x40));
    require_range(archive, fighter->x50, sizeof(*fighter->x50));
    swap_words(fighter->x40, sizeof(*fighter->x40) / sizeof(float));
    swap_words(fighter->x50, sizeof(*fighter->x50) / sizeof(float));
    // The final throw mask is a byte. HSD already relocated the pointer slots.
    swap_words(fighter->x0, offsetof(ftCo_DatAttrs, weight_independent_throws_mask) / 4);
    motion_entries(fighter->xC, count);
}

HSD_AnimJoint* vita_demo_tracks(UnkArchiveStruct* slot, int id, unsigned joints, unsigned clip)
{
    struct UnkStageDat_x8_t* obj = &slot->unk4->unk8[id];
    if (!obj->anims) return NULL;
    require_range(slot->unk0, obj->anims, (clip+1) * sizeof(*obj->anims));
    if (!obj->anims[clip]) return NULL;
    if (stage_converted(slot->unk0, obj->anims[clip])) return obj->anims[clip];
    struct ModelData data = { .stage = true };
    stage_joint_tracks(slot->unk0, &data, obj->anims[clip], &joints);
    if (joints) OSPanic(__FILE__, __LINE__, "incomplete demo animation tree");
    if (obj->anim_loops) require_range(slot->unk0, obj->anim_loops, clip+1);
    return obj->anims[clip];
}

HSD_TexAnim* vita_stock_tracks(HSD_Archive* a, SceneDesc* scene, DynamicModelDesc** stock)
{
    require_range(a, scene, sizeof(*scene));
    require_range(a, scene->cameras, sizeof(*scene->cameras));
    perspective(a, (HSD_CameraDescPerspective*)scene->cameras[0].desc);
    require_range(a, scene->models, sizeof(*scene->models));
    require_range(a, scene->models[0], sizeof(*scene->models[0]));
    require_range(a, scene->models[0]->joint, sizeof(HSD_Joint));
    require_range(a, stock, sizeof(*stock));
    require_range(a, *stock, sizeof(**stock));
    require_range(a, (*stock)->joint, sizeof(HSD_Joint));
    require_range(a, (*stock)->anims, sizeof(HSD_AnimJoint*));
    struct ModelData data = { 0 };
    unsigned remaining = 17;
    stage_joint_tracks(a, &data, (*stock)->anims[0], &remaining);
    if (remaining) OSPanic(__FILE__, __LINE__, "stock joint animation");
    require_range(a, (*stock)->matanims, sizeof(HSD_MatAnimJoint*));
    HSD_MatAnimJoint* root = (*stock)->matanims[0];
    require_range(a, root, sizeof(*root));
    require_range(a, root->child, sizeof(*root));
    require_range(a, root->child->matanim, sizeof(HSD_MatAnim));
    HSD_TexAnim* keys = root->child->matanim->texanim;
    require_range(a, keys, sizeof(*keys));
    swap_words(&keys->id, 1);
    keys->n_imagetbl = __builtin_bswap16(keys->n_imagetbl);
    keys->n_tluttbl = __builtin_bswap16(keys->n_tluttbl);
    if (keys->next || keys->n_imagetbl != 130 || keys->n_tluttbl != 130)
        OSPanic(__FILE__, __LINE__, "stock texture tables");
    require_range(a, keys->imagetbl, keys->n_imagetbl * 4);
    require_range(a, keys->tluttbl, keys->n_tluttbl * 4);
    for (int i = 0; i < keys->n_tluttbl; ++i) {
        require_range(a, keys->tluttbl[i], sizeof(HSD_TlutDesc));
        require_range(a, keys->imagetbl[i], sizeof(HSD_ImageDesc));
    }
    unsigned tracks = 0;
    animation_tracks(a, &tracks, keys->aobjdesc, false, NULL);
    if (tracks != 2) OSPanic(__FILE__, __LINE__, "stock image and palette tracks");
    return keys;
}

HSD_MatAnimJoint* vita_stadium_tracks(UnkArchiveStruct* slot, int id, unsigned joints, unsigned draws)
{
    struct UnkStageDat_x8_t* obj = &slot->unk4->unk8[id];
    require_range(slot->unk0, obj->matanims, sizeof(*obj->matanims));
    require_range(slot->unk0, obj->anim_loops, 1);
    if (stage_converted(slot->unk0, obj->matanims[0])) return obj->matanims[0];
    struct ModelData data = { .stage = true, .draws = draws };
    stage_material_tracks(slot->unk0, &data, obj->matanims[0], &joints);
    if (joints || data.draws || !obj->anim_loops[0])
        OSPanic(__FILE__, __LINE__, "Stadium material tree");
    return obj->matanims[0];
}

HSD_TexAnim* vita_water_tracks(UnkArchiveStruct* slot, int id)
{
    struct UnkStageDat_x8_t* obj = &slot->unk4->unk8[id];
    require_range(slot->unk0, obj->matanims, sizeof(*obj->matanims));
    HSD_MatAnimJoint* root = obj->matanims[0];
    require_range(slot->unk0, root, sizeof(*root));
    struct ModelData data = { .stage = true, .draws = 1 };
    unsigned remaining = 1;
    if (stage_converted(slot->unk0, root->child)) return root->child->matanim->texanim;
    stage_material_tracks(slot->unk0, &data, root->child, &remaining);
    if (remaining || data.draws) OSPanic(__FILE__, __LINE__, "water material tree");
    return root->child->matanim->texanim;
}

void vita_stage_model(UnkArchiveStruct* slot, int id)
{
    if ((unsigned)id >= (unsigned)slot->unk4->unkC)
        OSPanic(__FILE__, __LINE__, "ground model id %d", id);
    struct ModelData data = { .stage = true };
    struct UnkStageDat_x8_t* obj = &slot->unk4->unk8[id];
    if (stage_converted(slot->unk0, obj->joint)) return;
#ifdef STOCK_CALLBACKS
    data.live_ground = slot->unk4;
    data.material_only = true;
#endif
    stage_joints(slot->unk0, &data, obj->joint);
#ifdef STOCK_CALLBACKS
    // Shape-animation polygons themselves are still refused by model_polygon;
    // a model may carry a shape track tree without having any.
    for (unsigned clip = 0; data.live_ground && obj->shapeanims; ++clip) {
        require_range(slot->unk0, &obj->shapeanims[clip], sizeof(*obj->shapeanims));
        if (!obj->shapeanims[clip]) break;
        if (!stage_converted(slot->unk0, obj->shapeanims[clip]))
            move_shapes(slot->unk0, obj->joint, obj->shapeanims[clip], NULL);
    }
#endif
    unsigned draws = data.draws;
    for (unsigned clip = 0; obj->anims; ++clip) {
        require_range(slot->unk0, &obj->anims[clip], sizeof(*obj->anims));
        if (!obj->anims[clip]) break;
        if (obj->anim_loops) require_range(slot->unk0, obj->anim_loops, clip + 1);
        data.tracks = 0;
        unsigned remaining = data.joints;
        stage_joint_tracks(slot->unk0, &data, obj->anims[clip], &remaining);
        if (!data.live_ground) break;
    }
    for (unsigned clip = 0; obj->matanims; ++clip) {
        require_range(slot->unk0, &obj->matanims[clip], sizeof(*obj->matanims));
        if (!obj->matanims[clip]) break;
        if (obj->anim_loops) require_range(slot->unk0, obj->anim_loops, clip + 1);
        data.tracks = 0;
        data.draws = draws;
        unsigned remaining = data.joints;
        stage_material_tracks(slot->unk0, &data, obj->matanims[clip], &remaining);
        if (!data.live_ground) break;
    }
}

struct TitleData {
    void** result_materials;
    void** result_anims;
    void* tables[163];
    void* weights[140];
    void* palettes[276];
    int menu;
    unsigned joints, draws, tracks, images;
};

static void title_image(HSD_Archive* a, struct TitleData* data, HSD_ImageDesc* image)
{
    require_range(a, image, sizeof(*image));
    image->width = __builtin_bswap16(image->width);
    image->height = __builtin_bswap16(image->height);
    swap_words(&image->format, 4);
    bool rules_strip = data->menu == SharedMenu && (menu_active == CharacterSelect || manual_vs) &&
                       image->format == GX_TF_I4 && image->width == 704 && image->height == 16;
    if (++data->images > (data->menu == CharacterSelect ? 1842 : data->menu == ResultsPanel ? 822 : 502) || image->mipmap || !image->width || !image->height ||
        (image->width > 512 && !rules_strip) || image->height > (data->menu ? 304 : 256))
        OSPanic(__FILE__, __LINE__, "invalid title image");
    if (image->format == GX_TF_RGB565 && data->menu != ResultsPanel)
        OSPanic(__FILE__, __LINE__, "unexpected capture texture");
    if (image->format == GX_TF_RGB5A3 || image->format == GX_TF_C14X2 ||
        (image->format == GX_TF_RGBA8 && data->menu != ClassicPanel))
        OSPanic(__FILE__, __LINE__, "unexpected title format %x", image->format);
    unsigned bytes;
    if (!melee_vita_texture_storage_size(image->width, image->height, image->format, &bytes))
        OSPanic(__FILE__, __LINE__, "title texture format %x menu=%d %ux%u",
                image->format, data->menu, image->width, image->height);
    require_range(a, image->image_ptr, bytes);
}

static void title_tracks(HSD_Archive* a, struct TitleData* data, HSD_AObjDesc* anim)
{
    if (!anim) return;
    require_range(a, anim, sizeof(*anim));
    // Four pairs of GmRst tracks reference the same AObj and FObj chain.
    if (data->result_anims && !first_reference(data->result_anims, 113, anim)) return;
    swap_words(&anim->flags, 2);
    if (anim->obj_id) OSPanic(__FILE__, __LINE__, "title track binding");
    for (HSD_FObjDesc* f = anim->fobjdesc; f; f = f->next) {
        require_range(a, f, sizeof(*f));
        swap_words(&f->length, 2);
        if (++data->tracks > (data->menu ? 2048 : 175) || !f->length) OSPanic(__FILE__, __LINE__, "scene keys");
        require_range(a, f->ad, f->length);
    }
}

static void scene_polygon(HSD_Archive* a, struct TitleData* data, HSD_PObjDesc* p);

static void scene_palette(HSD_Archive* a, struct TitleData* data, HSD_TlutDesc* lut)
{
    require_range(a, lut, sizeof(*lut));
    if (!first_reference(data->palettes, ARRAY_SIZE(data->palettes), lut)) return;
    swap_words(&lut->fmt, 2);
    lut->n_entries = __builtin_bswap16(lut->n_entries);
    require_range(a, lut->lut, lut->n_entries * 2);
}

static void title_draw(HSD_Archive* a, struct TitleData* data, HSD_DObjDesc* d)
{
    require_range(a, d, sizeof(*d));
    HSD_MObjDesc* m = d->mobjdesc;
    HSD_PObjDesc* p = d->pobjdesc;
    require_range(a, m, sizeof(*m));
    require_range(a, p, sizeof(*p));
    if (++data->draws > (data->menu == CharacterSelect ? 409 : data->menu ? 201 : 34) || d->class_name || m->class_name || m->renderdesc ||
        p->class_name || (!data->menu && (p->next || p->u.joint)))
        OSPanic(__FILE__, __LINE__, "title draw layout");
    // The four player panels share material descriptors with their secondary draws.
    if (data->result_materials && !first_reference(data->result_materials, 119, m)) {
        for (; p; p = p->next) scene_polygon(a, data, p);
        return;
    }
    require_range(a, m->mat, sizeof(*m->mat));
    if (m->pedesc) require_range(a, m->pedesc, sizeof(*m->pedesc));
    swap_words(&m->rendermode, 1);
    swap_words(&m->mat->alpha, 2);
    for (HSD_TObjDesc* t = m->texdesc; t; t = t->next) {
        require_range(a, t, sizeof(*t));
        if (t->class_name || (!data->menu && t->tlutdesc)) OSPanic(__FILE__, __LINE__, "scene texture");
        if (t->tlutdesc) scene_palette(a, data, t->tlutdesc);
        if (t->lod) {
            require_range(a, t->lod, sizeof(*t->lod));
            swap_words(&t->lod->minFilt, 2);
            if ((menu_active != CharacterSelect && !(manual_vs && data->menu == SharedMenu)) ||
                t->lod->minFilt != GX_LINEAR || t->lod->LODBias)
                OSPanic(__FILE__, __LINE__, "unexpected texture LOD");
        }
        swap_words(&t->id, 13);
        swap_words(&t->blend_flags, 3);
        if (t->tev) {
            require_range(a, t->tev, sizeof(*t->tev));
            swap_words(&t->tev->active, 1);
        }
        title_image(a, data, t->imagedesc);
    }
    for (; p; p = p->next) scene_polygon(a, data, p);
}

static void scene_polygon(HSD_Archive* a, struct TitleData* data, HSD_PObjDesc* p)
{
    require_range(a, p, sizeof(*p));
    p->flags = __builtin_bswap16(p->flags);
    p->n_display = __builtin_bswap16(p->n_display);
    if ((!data->menu && p->flags != 0x8000) || !p->n_display) OSPanic(__FILE__, __LINE__, "scene polygon");
    if ((p->flags & 0x3000) == POBJ_ENVELOPE) {
        for (int i = 0; ; ++i) {
            require_range(a, &p->u.envelope_p[i], sizeof(HSD_EnvelopeList));
            HSD_EnvelopeDesc* e = p->u.envelope_p[i];
            if (!e) break;
            if (i >= 10) OSPanic(__FILE__, __LINE__, "menu envelope count");
            if (!first_reference(data->weights, 140, e)) continue;
            for (;;) {
                require_range(a, e, sizeof(*e));
                if (!e->joint) break;
                require_range(a, e->joint, sizeof(*e->joint));
                swap_words(&e->weight, 1);
                ++e;
            }
        }
    } else if (data->menu == StageSelect && (p->flags & 0x3000) == POBJ_SHAPEANIM) {
        HSD_ShapeSetDesc* s = p->u.shape_set;
        require_range(a, s, sizeof(*s));
        s->flags = __builtin_bswap16(s->flags);
        s->nb_shape = __builtin_bswap16(s->nb_shape);
        swap_words(&s->nb_vertex_index, 1);
        swap_words(&s->nb_normal_index, 1);
        if (s->flags != 5 || s->nb_shape != 6 || s->nb_vertex_index != 62 ||
            (s->nb_normal_index != 22 && s->nb_normal_index != 25) ||
            s->vertex_desc != p->verts || s->normal_desc != p->verts + 1)
            OSPanic(__FILE__, __LINE__, "stage select shape layout");
    } else if (p->u.joint) OSPanic(__FILE__, __LINE__, "unexpected skin");
    require_range(a, p->display, p->n_display * 32);
    if (first_reference(data->tables, 163, p->verts)) {
        for (unsigned i = 0; ; ++i) {
            if (i > 5) OSPanic(__FILE__, __LINE__, "scene attribute count");
            HSD_VtxDescList* v = &p->verts[i];
            require_range(a, v, sizeof(*v));
            swap_words(&v->attr, 4);
            v->stride = __builtin_bswap16(v->stride);
            if (v->attr == GX_VA_NULL) break;
            if (v->attr_type != GX_DIRECT) require_range(a, v->vertex, v->stride);
        }
    }
    if (data->menu == StageSelect && (p->flags & 0x3000) == POBJ_SHAPEANIM) {
        HSD_ShapeSetDesc* s = p->u.shape_set;
        if (s->vertex_desc->comp_type != GX_F32 || s->vertex_desc->stride != 12 ||
            s->vertex_desc->attr_type != GX_INDEX16 || s->normal_desc->comp_type != GX_S8 ||
            s->normal_desc->stride != 3 || s->normal_desc->attr_type != GX_INDEX8)
            OSPanic(__FILE__, __LINE__, "stage select shape attributes");
        require_range(a, s->vertex_idx_list, s->nb_shape * sizeof(u8*));
        require_range(a, s->normal_idx_list, s->nb_shape * sizeof(u8*));
        unsigned max_pos = 0, max_normal = 0;
        for (int i = 0; i < s->nb_shape; ++i) {
            u8* pos = s->vertex_idx_list[i];
            u8* normal = s->normal_idx_list[i];
            require_range(a, pos, 2 * s->nb_vertex_index);
            require_range(a, normal, s->nb_normal_index);
            for (int j = 0; j < s->nb_vertex_index; ++j) {
                unsigned index = (pos[2*j] << 8) | pos[2*j+1];
                if (index > max_pos) max_pos = index;
            }
            for (int j = 0; j < s->nb_normal_index; ++j)
                if (normal[j] > max_normal) max_normal = normal[j];
        }
        require_range(a, s->vertex_desc->vertex, (max_pos + 1) * 12);
        require_range(a, s->normal_desc->vertex, (max_normal + 1) * 3);
    }
    title_mesh(a, p, data->menu == SharedMenu ? data->joints <= 102 : !data->menu && data->joints > 31);
}

static void title_joints(HSD_Archive* a, struct TitleData* data, HSD_Joint* j,
                         HSD_AnimJoint* anim, HSD_MatAnimJoint* mat, HSD_ShapeAnimJoint* shape)
{
    int css = data->menu == CharacterSelect || data->menu == StageSelect ||
              data->menu == ResultsPanel || data->menu == ClassicPanel;
    for (; j; j = j->next, anim = anim ? anim->next : NULL,
         mat = mat ? mat->next : NULL, shape = shape ? shape->next : NULL) {
        require_range(a, j, sizeof(*j));
        if (anim || !css) require_range(a, anim, sizeof(*anim));
        if (mat || !css) require_range(a, mat, sizeof(*mat));
        if (shape || !css) require_range(a, shape, sizeof(*shape));
        if (++data->joints > (css ? 305 : data->menu ? 359 : 37) || (!data->menu && j->mtx) || j->class_name || j->robjdesc || (anim && anim->robj_anim))
            OSPanic(__FILE__, __LINE__, "title hierarchy");
        if (!(data->joints % 16)) AUDIO_PUMP();
        if (j->mtx) {
            require_range(a, j->mtx, sizeof(Mtx));
            swap_words(j->mtx, 12);
        }
        swap_words(&j->flags, 1);
        swap_words(&j->rotation, 9);
        if (anim) {
            swap_words(&anim->flags, 1);
            title_tracks(a, data, anim->aobjdesc);
        }
        if (shape && data->menu == StageSelect) {
            for (HSD_ShapeAnimDObj* d = shape->shapeanimdobj; d; d = d->next) {
                require_range(a, d, sizeof(*d));
                for (HSD_ShapeAnim* track = d->shapeanim; track; track = track->next) {
                    require_range(a, track, sizeof(*track));
                    title_tracks(a, data, track->aobjdesc);
                }
            }
        }
        HSD_MatAnim* m = mat ? mat->matanim : NULL;
        for (HSD_DObjDesc* d = j->u.dobjdesc; d; d = d->next) {
            title_draw(a, data, d);
            if (css && !mat) continue;
            require_range(a, m, sizeof(*m));
            if (m->renderanim) OSPanic(__FILE__, __LINE__, "title render animation");
            title_tracks(a, data, m->aobjdesc);
            if (!data->menu) {
                for (HSD_TObjDesc* tex = d->mobjdesc->texdesc; tex; tex = tex->next)
                    title_texture(tex->imagedesc, tex);
            }
            for (HSD_TexAnim* t = m->texanim; t; t = t->next) {
                require_range(a, t, sizeof(*t));
                swap_words(&t->id, 1);
                t->n_imagetbl = __builtin_bswap16(t->n_imagetbl);
                t->n_tluttbl = __builtin_bswap16(t->n_tluttbl);
                if ((css || menu_active == CharacterSelect || (manual_vs && data->menu == SharedMenu)) &&
                    t->n_tluttbl && t->n_tluttbl == t->n_imagetbl) {
                    require_range(a, t->tluttbl, t->n_tluttbl * sizeof(*t->tluttbl));
                    for (unsigned i = 0; i < t->n_tluttbl; ++i) scene_palette(a, data, t->tluttbl[i]);
                } else if (t->tluttbl || t->n_tluttbl)
                    OSPanic(__FILE__, __LINE__, "unexpected palette animation");
                if (t->n_imagetbl > (css ? 129 : data->menu ? 58 : 30))
                    OSPanic(__FILE__, __LINE__, "title image table");
                title_tracks(a, data, t->aobjdesc);
                if (t->n_imagetbl) require_range(a, t->imagetbl, t->n_imagetbl * sizeof(*t->imagetbl));
                HSD_TObjDesc* tex = d->mobjdesc->texdesc;
                while (tex && tex->id != t->id) tex = tex->next;
                if (!tex) OSPanic(__FILE__, __LINE__, "title texture track");
                for (unsigned i = 0; i < t->n_imagetbl; ++i) {
                    title_image(a, data, t->imagetbl[i]);
                    if (css || t->n_tluttbl) continue;
                    if (data->menu) menu_queue_texture(t->imagetbl[i], tex);
                    else title_texture(t->imagetbl[i], tex);
                }
            }
            m = m->next;
        }
        if (m) OSPanic(__FILE__, __LINE__, "extra title material");
        title_joints(a, data, j->child, anim ? anim->child : NULL, mat ? mat->child : NULL,
                     shape ? shape->child : NULL);
    }
    if (anim || mat || shape) OSPanic(__FILE__, __LINE__, "extra title animation");
}

static void select_lights(HSD_Archive* a, HSD_LightDesc* directional, HSD_LightDesc* ambient)
{
    HSD_LightDesc* lights[] = {directional, ambient};
    for (unsigned i = 0; i < ARRAY_SIZE(lights); ++i) {
        HSD_LightDesc* light = lights[i];
        require_range(a, light, sizeof(*light));
        light->flags = __builtin_bswap16(light->flags);
        if (light->flags != (i ? 4 : 0xD) || light->next || light->interest || light->attnflags)
            OSPanic(__FILE__, __LINE__, "selection light");
    }
    require_range(a, lights[0]->position, sizeof(*lights[0]->position));
    require_range(a, lights[0]->u.shininess, sizeof(float));
    swap_words(&lights[0]->position->pos, 3);
    swap_words(lights[0]->u.shininess, 1);
}

static void select_environment(HSD_Archive* a, HSD_CObjDesc* cam, HSD_FogDesc* fog,
                               HSD_LightDesc* directional, HSD_LightDesc* ambient)
{
    perspective(a, (HSD_CameraDescPerspective*)cam);
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    if (fog->type != GX_FOG_LIN || fog->fogadjdesc)
        OSPanic(__FILE__, __LINE__, "selection fog");
    select_lights(a, directional, ambient);
}

static void training_panel(HSD_Archive* a, DynamicModelDesc** models)
{
    if (!((a->header.file_size == 81879 && a->header.data_size == 75816) ||
          (a->header.file_size == 79383 && a->header.data_size == 73320)))
        OSPanic(__FILE__, __LINE__, "unexpected GmTrain revision");
    require_range(a, models, 2 * sizeof(*models));
    DynamicModelDesc* model = models[0];
    require_range(a, model, sizeof(*model));
    require_range(a, model->anims, sizeof(*model->anims));
    require_range(a, model->matanims, sizeof(*model->matanims));
    struct ModelData data = { .material_only = true, .training = true };
    stage_joints(a, &data, model->joint);
    unsigned joints = data.joints, materials = data.joints;
    if (models[1] || model->shapeanims || data.joints != 39 || data.draws != 54)
        OSPanic(__FILE__, __LINE__, "training model hierarchy");
    stage_joint_tracks(a, &data, model->anims[0], &joints);
    stage_material_tracks(a, &data, model->matanims[0], &materials);
    if (joints || materials || data.images != 273)
        OSPanic(__FILE__, __LINE__, "incomplete training animation");
}

static void results_panel(HSD_Archive* a, SceneDesc* scene)
{
    if (!((a->header.file_size == 476318 && a->header.data_size == 456828) ||
          (a->header.file_size == 476574 && a->header.data_size == 457084)))
        OSPanic(__FILE__, __LINE__, "unexpected GmRst revision");
    require_range(a, scene, sizeof(*scene));
    require_range(a, scene->cameras, sizeof(*scene->cameras));
    perspective(a, (HSD_CameraDescPerspective*)scene->cameras->desc);
    require_range(a, scene->lights, 3 * sizeof(*scene->lights));
    for (int i = 0; i < 2; ++i) require_range(a, scene->lights[i], sizeof(*scene->lights[i]));
    select_lights(a, scene->lights[1]->desc, scene->lights[0]->desc);
    require_range(a, scene->models, sizeof(*scene->models));
    DynamicModelDesc* model = scene->models[0];
    require_range(a, model, sizeof(*model));
    require_range(a, model->anims, sizeof(*model->anims));
    require_range(a, model->matanims, sizeof(*model->matanims));
    menu_active = ResultsPanel;
    void* materials[119] = {0};
    void* anims[113] = {0};
    struct TitleData data = { .menu = ResultsPanel, .result_materials = materials,
                              .result_anims = anims };
    title_joints(a, &data, model->joint, model->anims[0], model->matanims[0], NULL);
    if (!anims[112] || model->shapeanims || data.joints != 115 || data.draws != 123 || data.images != 822)
        OSPanic(__FILE__, __LINE__, "incomplete GmRst panel");

    SceneDesc* frame = HSD_ArchiveGetPublicAddress(a, "flmsce");
    require_range(a, frame, sizeof(*frame));
    require_range(a, frame->models, 4 * sizeof(*frame->models));
    memset(&data, 0, sizeof(data));
    data.menu = ResultsPanel;
    for (unsigned i = 0; i < 4; ++i) {
        model = frame->models[i];
        require_range(a, model, sizeof(*model));
        if (model->shapeanims || (!!model->anims != (i == 0)))
            OSPanic(__FILE__, __LINE__, "GmRst frame animation");
        if (!i) require_range(a, model->anims, sizeof(*model->anims));
        require_range(a, model->matanims, sizeof(*model->matanims));
        title_joints(a, &data, model->joint, i ? NULL : model->anims[0], model->matanims[0], NULL);
    }
    if (data.joints != 26 || data.draws != 20 || data.images != 6)
        OSPanic(__FILE__, __LINE__, "incomplete GmRst frame");
}

static void stage_select_scene(HSD_Archive* a, struct MnSelectStageDataTable* table)
{
    if (a->header.file_size != 636811 || a->header.data_size != 624236)
        OSPanic(__FILE__, __LINE__, "unexpected stage select revision");
    require_range(a, table, sizeof(*table));
    select_environment(a, table->cam, table->fog, table->light1, table->light0);
    MnSelectStageModels* m = &table->models;
    StaticModelDesc* models[] = {&m->icon_large, &m->icon_random, &m->icon_special,
        &m->stage_name, &m->icon_stacked, &m->menu_border, &m->stage_preview,
        &m->icon_hover, &m->cursor, &m->layout, &m->background, &m->now_loading};
    menu_active = StageSelect;
    struct TitleData data = { .menu = StageSelect };
    for (unsigned i = 0; i < ARRAY_SIZE(models); ++i) {
        StaticModelDesc* model = models[i];
        title_joints(a, &data, model->joint, model->animjoint, model->matanim_joint,
                     model->shapeanim_joint);
    }
    if (data.joints != 153 || data.draws != 63 || data.images != 150)
        OSPanic(__FILE__, __LINE__, "incomplete stage select archive");
}

const void* css_ready_backdrop;

static void css_scene(HSD_Archive* a, struct MnSelectChrDataTable* table)
{
    if (a->header.file_size != 3811401 || a->header.data_size != 0x397c24)
        OSPanic(__FILE__, __LINE__, "unexpected character select revision");
    require_range(a, table, sizeof(*table));
    select_environment(a, table->cam, table->fog, table->light0, table->light1);
    MnSelectChrModels* m = &table->models;
    StaticModelDesc* models[] = {&m->background, &m->hand, &m->token, &m->menu,
        &m->press_start, &m->debug_camera, &m->regend_menu, &m->regend_options, &m->door};
    menu_active = CharacterSelect;
    struct TitleData data = { .menu = CharacterSelect };
    for (unsigned i = 0; i < ARRAY_SIZE(models); ++i) {
        StaticModelDesc* model = models[i];
        title_joints(a, &data, model->joint, model->animjoint, model->matanim_joint,
                     model->shapeanim_joint);
    }
    if (data.joints != 305 || data.draws != 409 || data.images != 1842 || data.tracks != 529)
        OSPanic(__FILE__, __LINE__, "incomplete character select archive");
    HSD_Joint* strip = m->press_start.joint->child;
    if (!strip || !strip->u.dobjdesc || strip->u.dobjdesc->mobjdesc->texdesc)
        OSPanic(__FILE__, __LINE__, "character select ready backdrop");
    css_ready_backdrop = strip->u.dobjdesc->pobjdesc->display;
}

static void menu_scene(HSD_Archive* a, HSD_CameraDescPerspective* camera)
{
    bool rules = menu_active == CharacterSelect && a->header.file_size == 1315321 &&
                 a->header.data_size == 1284152;
    if (!rules && (a->header.file_size != 2155311 || a->header.data_size != 2100440))
        OSPanic(__FILE__, __LINE__, "unexpected menu revision");
    perspective(a, camera);
    HSD_FogDesc* fog = HSD_ArchiveGetPublicAddress(a, "ScMenMain_fog");
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    LightList** lights = HSD_ArchiveGetPublicAddress(a, "ScMenMain_scene_lights");
    require_range(a, lights, 4 * sizeof(*lights));
    if (lights[3]) OSPanic(__FILE__, __LINE__, "menu light count");
    for (int i = 0; i < 3; ++i) {
        require_range(a, lights[i], sizeof(*lights[i]));
        HSD_LightDesc* light = lights[i]->desc;
        require_range(a, light, sizeof(*light));
        light->flags = __builtin_bswap16(light->flags);
        if (light->flags != (i ? 0xE : 0x24) || light->attnflags || light->next)
            OSPanic(__FILE__, __LINE__, "menu lights");
        if (i) {
            require_range(a, light->position, sizeof(*light->position));
            require_range(a, light->u.point, sizeof(*light->u.point));
            swap_words(&light->position->pos, 3);
            swap_words(light->u.point, 3);
        }
    }
    if (!rules) menu_active = SharedMenu;
    struct TitleData data = { .menu = SharedMenu };
#define MENU_TREE(name) title_joints(a, &data, \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_joint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_animjoint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_matanim_joint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_shapeanim_joint"))
    MENU_TREE("Back");
    MENU_TREE("Panel");
    if (rules || manual_vs) {
        MENU_TREE("ConRl");
        MENU_TREE("CursorRl");
        MENU_TREE("NmRl");
        MENU_TREE("CursorTr01");
        MENU_TREE("CursorTr02");
        MENU_TREE("CursorTr03");
        MENU_TREE("CursorTr04");
        MENU_TREE("CursorRl01");
        MENU_TREE("CursorRl02");
        MENU_TREE("CursorRl03");
        MENU_TREE("CursorRl04");
        MENU_TREE("CursorRl05");
        MENU_TREE("ConIs");
        MENU_TREE("CursorIs");
        MENU_TREE("ConSs");
        MENU_TREE("CursorSs");
    }
    if (!rules) {
        MENU_TREE("ConTop");
        MENU_TREE("Cursor");
        MENU_TREE("ConKm");
    }
#undef MENU_TREE
    if (rules ? data.joints != 295 || data.draws != 159 || data.images != 282 :
        manual_vs ? data.joints != 359 || data.draws != 201 || data.images != 429 :
        data.joints != 272 || data.draws != 172 || data.images != 329)
        OSPanic(__FILE__, __LINE__, "incomplete menu archive");
}
#endif

static void title_scene(HSD_Archive* archive, HSD_CameraDescPerspective* camera)
{
    if (archive->header.file_size != 276257 || archive->header.data_size != 0x41660)
        OSPanic(__FILE__, __LINE__, "unexpected title revision");
    perspective(archive, camera);
#ifdef DIRECT_NOTICE
    HSD_SObjDesc* mark = HSD_ArchiveGetPublicAddress(archive, "TitleMark_sobjdesc");
    require_range(archive, mark, sizeof(*mark));
    HSD_ImageDesc* image = mark->image;
    require_range(archive, image, sizeof(*image));
    image->width = __builtin_bswap16(image->width);
    image->height = __builtin_bswap16(image->height);
    swap_words(&image->format, 4);
    if (mark->tlut || image->format != GX_TF_I4 || image->mipmap ||
        image->width != 192 || image->height != 128)
        OSPanic(__FILE__, __LINE__, "unexpected opening mark");
    require_range(archive, image->image_ptr, image->width * image->height / 2);
    notice_mark_load(image);
    struct TitleData data = { 0 };
    title_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, "TtlMoji_Top_joint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlMoji_Top_animjoint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlMoji_Top_matanim_joint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlMoji_Top_shapeanim_joint"));
    title_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, "TtlBg_Top_joint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlBg_Top_animjoint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlBg_Top_matanim_joint"),
                 HSD_ArchiveGetPublicAddress(archive, "TtlBg_Top_shapeanim_joint"));
    if (data.joints != 37 || data.draws != 34 || data.tracks != 175 || data.images != 502)
        OSPanic(__FILE__, __LINE__, "incomplete title archive");
#endif
    HSD_FogDesc* fog = HSD_ArchiveGetPublicAddress(archive, "ScTitle_fog");
    require_range(archive, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    if (fog->type != GX_FOG_LIN || fog->fogadjdesc || fog->start != 80 || fog->end != 300)
        OSPanic(__FILE__, __LINE__, "unexpected title fog");
    LightList** lights = HSD_ArchiveGetPublicAddress(archive, "ScTitle_scene_lights");
    require_range(archive, lights, 3 * sizeof(*lights));
    if (lights[2]) OSPanic(__FILE__, __LINE__, "extra title light");
    for (int i = 0; i < 2; ++i) {
        require_range(archive, lights[i], sizeof(*lights[i]));
        HSD_LightDesc* light = lights[i]->desc;
        require_range(archive, light, sizeof(*light));
        light->flags = __builtin_bswap16(light->flags);
        if (light->class_name || light->next || light->attnflags || light->interest ||
            light->flags != (i ? 0xD : 4))
            OSPanic(__FILE__, __LINE__, "unexpected title light");
        if (i) {
            require_range(archive, light->position, sizeof(*light->position));
            require_range(archive, light->u.shininess, sizeof(float));
            swap_words(&light->position->pos, 3);
            swap_words(light->u.shininess, 1);
        }
    }
}

#ifdef DIRECT_NOTICE
#ifdef STOCK_CALLBACKS
static void effect_models(HSD_Archive* archive, EF_EffectDesc* descs, unsigned count, unsigned slot)
{
    struct ModelData effect = { .effect = true, .material_only = true };
    for (unsigned i = 0; i < count; ++i) {
        struct StaticModelDesc* model = &descs[i].model_desc;
        swap_words(&descs[i].lifetime, 1);
        require_range(archive, model->joint, sizeof(HSD_Joint));
        // Adjacent clips can share a skeleton, but have separate animation trees.
        if (!i || model->joint != descs[i - 1].model_desc.joint) {
            effect.joints = effect.draws = effect.images = 0;
            memset(effect.tables, 0, sizeof(effect.tables));
            effect.path = NULL;
            if ((slot == 10 && (i == 3 || i == 5)) || slot == 25) {
                unsigned index = slot == 25 ? 2 : i == 3 ? 0 : 1;
                weighted_effects[index] = model->joint;
                move_geometry(archive, &effect, model->joint, index ? 4 : 9, true);
            } else {
                stage_joints(archive, &effect, model->joint);
            }
        }
        effect_tracks(archive, model, effect);
    }
}
#endif

// GALE01 EfKbSs has a stale address instead of a C8 palette offset. The
// original Samus bank holds the identical tiled image followed by its TLUT.
static u32 copy_samus_palette(u32* tex, const u8* image)
{
    static u8 palette[512] __attribute__((aligned(32)));
    DVDFileInfo file;
    u8 source[4096] __attribute__((aligned(32)));
    int entry = DVDConvertPathToEntrynum("/EfSsData.dat");
    if (entry < 0 || !DVDFastOpen(entry, &file))
        OSPanic(__FILE__, __LINE__, "Samus particle archive");
    bool valid = DVDReadPrio(&file, source, sizeof(source), 2464 + 32, 2) == sizeof(source) &&
                 !memcmp(image, source, sizeof(source)) &&
                 DVDReadPrio(&file, palette, sizeof(palette), 6560 + 32, 2) == sizeof(palette);
    if (!DVDClose(&file) || !valid)
        OSPanic(__FILE__, __LINE__, "Samus particle palette");
    return (uintptr_t)palette - (uintptr_t)tex;
}

// Leave bank-relative offsets for psInitDataBankLocate and bytecode untouched.
static void effect_banks(HSD_Archive* archive, u32* cmd, u32* tex, unsigned bank)
{
    require_range(archive, cmd, 12);
    require_range(archive, tex, 4);
    u16* version = (u16*)cmd;
    version[0] = __builtin_bswap16(version[0]);
    version[1] = __builtin_bswap16(version[1]);
    swap_words(cmd + 1, 2);
    swap_words(tex, 1);
    if ((uintptr_t)tex <= (uintptr_t)cmd || version[0] != 0x42 || version[1] != bank ||
        cmd[1] != bank * 1000 ||
        !cmd[2] || !tex[0] || cmd[2] > archive->header.data_size / 4 ||
        tex[0] > 256 || bank >= 65 ||
        (bank == 0 && (cmd[2] != 592 || tex[0] != 36)) ||
        (bank == 31 && (cmd[2] != 5 || tex[0] != 1)) ||
        (bank == 32 && (cmd[2] != 7 || tex[0] != 3)) ||
        (bank == 4 && (cmd[2] != 17 || tex[0] != 7)) ||
        (bank == 1 && (cmd[2] != 14 || tex[0] != 6)))
        OSPanic(__FILE__, __LINE__, "unexpected demo effect bank");
    require_range(archive, cmd + 3, cmd[2] * 4);
    swap_words(cmd + 3, cmd[2]);
    unsigned end = (uintptr_t)tex - (uintptr_t)cmd;
    unsigned previous = (3 + cmd[2]) * 4;
    for (unsigned i = 0; i < cmd[2]; ++i) {
        u32 offset = cmd[3 + i];
        if (!offset) continue; // Ice Climbers leaves generator 14014 unassigned.
        if (offset < previous || offset >= end || end - offset < sizeof(HSD_PSCmdList))
            OSPanic(__FILE__, __LINE__, "particle command range");
        HSD_PSCmdList* list = (void*)((u8*)cmd + offset);
        require_range(archive, list, sizeof(*list));
        list->type = __builtin_bswap16(list->type);
        list->texGroup = __builtin_bswap16(list->texGroup);
        if (list->texGroup >= tex[0])
            OSPanic(__FILE__, __LINE__, "particle command texture group");
        list->genLife = __builtin_bswap16(list->genLife);
        list->life = __builtin_bswap16(list->life);
        swap_words(&list->kind, (offsetof(HSD_PSCmdList, cmdList) - offsetof(HSD_PSCmdList, kind)) / 4);
        previous = offset + sizeof(*list);
    }
    require_range(archive, tex + 1, tex[0] * 4);
    swap_words(tex + 1, tex[0]);
    end = archive->header.data_size - ((uintptr_t)tex - (uintptr_t)archive->data);
    previous = (1 + tex[0]) * 4;
    for (unsigned i = 0; i < tex[0]; ++i) {
        u32 offset = tex[i + 1];
        if (offset < previous || offset >= end || end - offset < sizeof(HSD_PSTexGroup))
            OSPanic(__FILE__, __LINE__, "particle texture range");
        HSD_PSTexGroup* group = (void*)((u8*)tex + offset);
        require_range(archive, group, sizeof(*group));
        swap_words(group, 5);
        group->palnum = __builtin_bswap16(group->palnum);
        group->palflag = __builtin_bswap16(group->palflag);
        unsigned bytes;
        bool indexed = group->fmt == 8 || group->fmt == 9;
        if (!group->width || group->width % 8 || group->width > 128 ||
            !group->height || group->height > 128 || !group->num || group->num > 256 ||
            group->fmt > 9 || group->palflag > 1 || group->palnum > 256 ||
            (indexed ? (u8)group->tlutfmt > 2 : group->palnum || group->palflag) ||
            !melee_vita_texture_storage_size(group->width, group->height, group->fmt, &bytes))
            OSPanic(__FILE__, __LINE__, "unexpected particle texture group");
        unsigned count = group->num;
        if (indexed) count += group->palflag ? 1 : group->palnum ? group->palnum : group->num;
        require_range(archive, group->texTable, count * 4);
        swap_words(group->texTable, count);
        u32* offsets = (u32*)((u8*)group + offsetof(HSD_PSTexGroup, texTable));
        for (unsigned j = 0; j < count; ++j) {
            unsigned size = j < group->num ? bytes : group->fmt == 8 ? 32 : 512;
            if (bank == 34 && i == 0 && j == 1 && count == 2 && group->num == 1 &&
                group->fmt == GX_TF_C8 && group->width == 64 && group->height == 64 &&
                group->tlutfmt == GX_TL_RGB5A3 && offsets[j] == 0x80A8812A) {
                offsets[j] = copy_samus_palette(tex, (u8*)tex + offsets[0]);
                continue;
            }
            if (!offsets[j] || offsets[j] >= end || size > end - offsets[j])
                OSPanic(__FILE__, __LINE__, "particle image offset bank=%u group=%u index=%u offset=%u bytes=%u end=%u",
                        bank, i, j, offsets[j], size, end);
        }
        previous = offset + 24 + count * 4;
    }
}

static void swap_halves(void* data, unsigned count)
{
    u8* p = data;
    for (unsigned i = 0; i < count; ++i, p += 2) {
        u16 half;
        memcpy(&half, p, 2);
        half = __builtin_bswap16(half);
        memcpy(p, &half, 2);
    }
}

static void stage_array(HSD_Archive* archive, void* ptr, void* field, size_t stride)
{
    u32 count;
    swap_words(field, 1);
    memcpy(&count, field, sizeof(count));
    if (count > archive->header.data_size / stride)
        OSPanic(__FILE__, __LINE__, "stage array count");
    if (count) require_range(archive, ptr, count * stride);
}

static void stage_lights(HSD_Archive* a, LightList** lights);

static void stage_hit(HSD_Archive* a, lbColl_80008D30_arg1* hit)
{
    require_range(a, hit, sizeof(*hit));
    swap_words(hit, sizeof(*hit) / 4);
}

void vita_stage_environment(UnkArchiveStruct* slot, StageCallbacks* callbacks)
{
    HSD_Archive* a = slot->unk0;
    if (stage_converted(a, slot->unk4)) return;
#ifdef STOCK_CALLBACKS
    if (stage_info.grkind == Gr_Kind_Izumi) {
        struct grIzumi_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        require_range(a, p, sizeof(*p));
        swap_words(p, sizeof(*p) / 4);
        HSD_Joint* star = HSD_ArchiveGetPublicAddress(a, "GrdIzumiStar_TopN_joint");
        struct ModelData data = { .stage = true, .material_only = true, .live_ground = slot->unk4 };
        require_range(a, star, sizeof(*star));
        stage_joints(a, &data, star);
    } else if (stage_info.grkind == Gr_Kind_KinokoRoute) {
        struct grKinokoRoute_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        // grZakoGenerator enumerates 80 map points starting at 0x20.
        require_range(a, p, sizeof(*p) + 80 * sizeof(*p->spawn_descs));
        swap_words(&p->x0, 1);
        for (unsigned i = 0; i < 80; ++i)
            swap_halves(&p->spawn_descs[i].kind, 1);
    } else if (stage_info.grkind == Gr_Kind_Pushon) {
        struct grPushon_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        require_range(a, p, sizeof(*p));
        stage_hit(a, p->x0);
        stage_hit(a, p->x4);
        stage_hit(a, p->x8);
        stage_hit(a, p->xC);
        stage_hit(a, p->x10);
        stage_hit(a, p->x14);
        swap_words(&p->x18, 1);
        for (unsigned i = 0; i < ARRAY_SIZE(p->x1c); ++i) {
            swap_words(&p->x1c[i].x0, 1);
            swap_halves(&p->x1c[i].x4, 2);
        }
        swap_words(p->x10c, sizeof(p->x10c) / 4);
    } else if (stage_info.grkind == Gr_Kind_PStadium) {
        struct grPStadium_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        require_range(a, p, sizeof(*p));
        swap_words(&p->x0, 7);
        swap_words(&p->x20, 10);
        swap_halves(&p->x48, 5);
    } else if (stage_info.grkind == Gr_Kind_OldPupupu) {
        struct grOldpupupu_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        require_range(a, p, sizeof(*p));
        swap_halves(&p->x0, 4);
        swap_words(&p->x8, 11);
    }
#endif
    if (stage_info.grkind == Gr_Kind_Castle) {
        struct grCastle_YakumonoParam* p = HSD_ArchiveGetPublicAddress(a, "yakumono_param");
        require_range(a, p, sizeof(*p));
        swap_halves(&p->x0, 8);
        swap_words(&p->x10, 3);
        swap_words(&p->x20, 8);
        swap_halves(&p->x40, 3);
        swap_words(&p->x48, 3);
        swap_halves(&p->x54, 1);
#ifdef STOCK_CALLBACKS
        // The rest of the parameters, which the full stage reads: nine 20-byte
        // entries (a half, then four words) and the tail.
        swap_halves(&p->x58, 1);
        for (int i = 0; i < 9; ++i) {
            u8* entry = (u8*)&p->entries[i];
            swap_halves(entry, 1);
            swap_words(entry + 4, 4);
        }
        swap_words(&p->x110, 1);
        swap_words(&p->x118, 4);
        swap_halves(p->x12C, 4);
        swap_words(&p->x134, 4);
#endif
    }
#ifdef STOCK_CALLBACKS
    if (stage_info.grkind == Gr_Kind_Castle || stage_info.grkind == Gr_Kind_RCruise) {
        static const char* const roof[] = {"dynamicsdata_flag3", "dynamicsdata_flag4", "dynamicsdata_flag6"};
        bool ship = stage_info.grkind == Gr_Kind_RCruise;
        DynamicsTemplate* seen[3] = {0};
        for (unsigned i = 0; i < (ship ? 1 : 3); ++i) {
            DynamicsTemplate* t = HSD_ArchiveGetPublicAddress(a, ship ? "dynamicsdata_shipflag" : roof[i]);
            if (!t) continue;
            require_range(a, t, sizeof(*t));
            swap_words(&t->count, 4);
            if (!t->count || t->count > 32) OSPanic(__FILE__, __LINE__, "stage flag links");
            require_range(a, t->params, t->count * sizeof(*t->params));
            bool shared = false;
            for (unsigned j = 0; j < i; ++j)
                if (seen[j] && seen[j]->params == t->params) shared = true;
            if (!shared) swap_words(t->params, t->count * sizeof(*t->params) / 4);
            seen[i] = t;
        }
    }
    {
        // Stage parameters for the stages without a hand-written case above.
        // Pointers inside them (colour scripts, spawn lists) are left as they are.
        const u16* runs = NULL;
    // Generated by yaku_gen.py from the decomp struct definitions: offset, unit size, count.
        static const u16 params_Kongo[] = {0xbc, 0x0, 4, 17, 0x44, 2, 8, 0x54, 4, 12, 0x88, 4, 13, 0xffff};
        static const u16 params_Zebes[] = {0x190, 0x0, 4, 5, 0x30, 4, 28, 0xa0, 2, 120, 0xffff};
        static const u16 params_Corneria[] = {0x8c, 0x0, 4, 20, 0x68, 4, 1, 0x70, 4, 5, 0x88, 4, 1, 0xffff};
        static const u16 params_Story[] = {0x24, 0x0, 4, 9, 0xffff};
        static const u16 params_Onett[] = {0x68, 0x0, 4, 26, 0xffff};
        static const u16 params_MuteCity[] = {0x50, 0x2c, 4, 9, 0xffff};
        static const u16 params_RCruise[] = {0x48, 0x0, 4, 18, 0xffff};
        static const u16 params_Garden[] = {0x20, 0x0, 4, 8, 0xffff};
        static const u16 params_GreatBay[] = {0xa4, 0x0, 2, 2, 0x4, 4, 16, 0x44, 2, 4, 0x4c, 4, 9, 0x70, 2, 4, 0x78, 4, 1, 0x7c, 2, 20, 0xffff};
        static const u16 params_Kraid[] = {0x34, 0x0, 4, 13, 0xffff};
        static const u16 params_Yorster[] = {0x20, 0x0, 4, 8, 0xffff};
        static const u16 params_Greens[] = {0x7c, 0x0, 4, 31, 0xffff};
        static const u16 params_Fourside[] = {0x4c, 0x0, 4, 17, 0x44, 2, 3, 0xffff};
        static const u16 params_Inishie1[] = {0x54, 0x0, 4, 5, 0x14, 2, 6, 0x20, 4, 13, 0xffff};
        static const u16 params_Inishie2[] = {0x4c, 0x0, 2, 10, 0x14, 4, 13, 0x48, 2, 2, 0xffff};
        static const u16 params_Venom[] = {0x3c, 0x0, 4, 5, 0x2c, 4, 1, 0x34, 4, 1, 0xffff};
        static const u16 params_BigBlue[] = {0x144, 0x0, 4, 25, 0x68, 4, 43, 0x11c, 4, 10, 0xffff};
        static const u16 params_Icemt[] = {0xd0, 0x0, 2, 2, 0x4, 4, 12, 0x34, 2, 4, 0x3c, 4, 23, 0x98, 2, 2, 0x9c, 4, 2, 0xa4, 2, 3, 0xb8, 2, 3, 0xc0, 4, 4, 0xffff};
        static const u16 params_Flatzone[] = {0x40, 0x0, 4, 16, 0xffff};
        static const u16 params_OldYoshi[] = {0x1c, 0x0, 2, 2, 0x4, 4, 3, 0x10, 2, 5, 0xffff};
        static const u16 params_OldKongo[] = {0x70, 0x0, 2, 2, 0x4, 4, 10, 0x2c, 2, 8, 0x3c, 4, 12, 0xffff};
        static const u16 params_Battle[] = {0x8, 0xffff};
        static const u16 params_Last[] = {0x10, 0xffff};
        static const u16 params_FigureGet[] = {0x18, 0, 4, 6, 0xffff};
        static const u16 params_Heal[] = {8, 0, 4, 2, 0xffff};
        switch (stage_info.grkind) {
        case Gr_Kind_Kongo: runs = params_Kongo; break;
        case Gr_Kind_Zebes: runs = params_Zebes; break;
        case Gr_Kind_Corneria: runs = params_Corneria; break;
        case Gr_Kind_Story: runs = params_Story; break;
        case Gr_Kind_Onett: runs = params_Onett; break;
        case Gr_Kind_MuteCity: runs = params_MuteCity; break;
        case Gr_Kind_RCruise: runs = params_RCruise; break;
        case Gr_Kind_Garden: runs = params_Garden; break;
        case Gr_Kind_GreatBay: runs = params_GreatBay; break;
        case Gr_Kind_Kraid: runs = params_Kraid; break;
        case Gr_Kind_Yorster: runs = params_Yorster; break;
        case Gr_Kind_Greens: runs = params_Greens; break;
        case Gr_Kind_Fourside: runs = params_Fourside; break;
        case Gr_Kind_Inishie1: runs = params_Inishie1; break;
        case Gr_Kind_Inishie2: runs = params_Inishie2; break;
        case Gr_Kind_Venom: runs = params_Venom; break;
        case Gr_Kind_BigBlue: runs = params_BigBlue; break;
        case Gr_Kind_Icemt: runs = params_Icemt; break;
        case Gr_Kind_Flatzone: runs = params_Flatzone; break;
        case Gr_Kind_OldYoshi: runs = params_OldYoshi; break;
        case Gr_Kind_OldKongo: runs = params_OldKongo; break;
        case Gr_Kind_Battle: runs = params_Battle; break;
        case Gr_Kind_Last: runs = params_Last; break;
        case Gr_Kind_FigureGet: runs = params_FigureGet; break;
        case Gr_Kind_Heal: runs = params_Heal; break;
        default: break;
        }
        u8* params = runs ? HSD_ArchiveGetPublicAddress(a, "yakumono_param") : NULL;
        if (params) {
            require_range(a, params, runs[0]);
            for (const u16* r = runs + 1; r[0] != 0xffff; r += 3) {
                if (r[1] == 2) swap_halves(params + r[0], r[2]);
                else swap_words(params + r[0], r[2]);
            }
            if (stage_info.grkind == Gr_Kind_Zebes) {
                stage_hit(a, ((grZe_YakumonoParam*)params)->x2C);
            } else if (stage_info.grkind == Gr_Kind_MuteCity) {
                struct grMc_YakumonoParam* p = (struct grMc_YakumonoParam*)params;
                stage_hit(a, p->x8);
                if (p->xC != p->x8) stage_hit(a, p->xC);
            }
        }
    }
#endif
    UnkStageDat* map = slot->unk4;
    LightList** lights = NULL;
    HSD_FogDesc* fog = NULL;
    for (int i = 0; i < map->unkC; ++i) {
        if (callbacks[i].x10.flags & 0x80000000u) lights = map->unk8[i].x18;
        if (callbacks[i].x10.flags & 0x40000000u) fog = map->unk8[i].x1C;
    }
    if (fog) {
        require_range(a, fog, sizeof(*fog));
        swap_words(&fog->type, 1);
        swap_words(&fog->start, 2);
        if (fog->fogadjdesc || fog->type != GX_FOG_LIN || !(fog->end >= fog->start))
            OSPanic(__FILE__, __LINE__, "stage fog");
    }
    if (map->unk1C < 0 || (unsigned)map->unk1C > a->header.data_size / sizeof(LightOverrideEntry))
        OSPanic(__FILE__, __LINE__, "stage light override count");
    if (map->unk1C) require_range(a, map->unk18, map->unk1C * sizeof(LightOverrideEntry));
    stage_lights(a, lights);
    if (stage_info.map_plit && stage_info.map_plit != lights)
        stage_lights(a, stage_info.map_plit);
}

static void stage_lights(HSD_Archive* a, LightList** lights)
{
    unsigned tracks = 0;
    for (unsigned i = 0; ; ++i) {
        require_range(a, lights, (i + 1) * sizeof(*lights));
        LightList* entry = lights[i];
        if (!entry) break;
        require_range(a, entry, sizeof(*entry));
        HSD_LightDesc* light = entry->desc;
        require_range(a, light, sizeof(*light));
        // GrTKp has two light slots pointing at the same archive descriptor.
        bool shared = false;
        for (unsigned j = 0; j < i; ++j)
            if (lights[j]->desc == light) shared = true;
        if (!shared) swap_halves(&light->flags, 2);
        bool spot = light->flags == 15;
        if (light->next || light->class_name || light->attnflags || !!light->interest != spot ||
            (light->flags != 4 && light->flags != 13 && light->flags != 14 && !spot))
            OSPanic(__FILE__, __LINE__, "stage light");
        if (!shared && spot) {
            require_range(a, light->interest, sizeof(*light->interest));
            swap_words(&light->interest->pos, 3);
        }
        if (!shared && light->position) {
            require_range(a, light->position, sizeof(*light->position));
            swap_words(&light->position->pos, 3);
            unsigned words = spot ? 5 : light->flags == 14 ? 3 : 1;
            require_range(a, light->u.p, words * 4);
            swap_words(light->u.p, words);
        }
        if (!entry->anims) continue;
        require_range(a, entry->anims, sizeof(*entry->anims));
        HSD_LightAnim* anim = entry->anims[0];
        if (!anim) continue;
        require_range(a, anim, sizeof(*anim));
        if (anim->next || (anim->interest_anim && !spot))
            OSPanic(__FILE__, __LINE__, "stage light animation");
        if (anim->interest_anim) {
            require_range(a, anim->interest_anim, sizeof(*anim->interest_anim));
            animation_tracks(a, &tracks, anim->interest_anim->aobjdesc, true, NULL);
        }
        animation_tracks(a, &tracks, anim->aobjdesc, false, NULL);
        if (anim->position_anim) {
            require_range(a, anim->position_anim, sizeof(*anim->position_anim));
            animation_tracks(a, &tracks, anim->position_anim->aobjdesc, true, NULL);
        }
    }
}

#ifdef STOCK_CALLBACKS
#ifdef VITA_REGULAR_ENDING
static void animated_camera(HSD_Archive* a, SceneCameraDesc* camera)
{
    require_range(a, camera, sizeof(*camera));
    perspective(a, (HSD_CameraDescPerspective*)camera->desc);
    require_range(a, camera->anims, sizeof(*camera->anims));
    HSD_CameraAnim* anim = camera->anims[0];
    require_range(a, anim, sizeof(*anim));
    unsigned tracks = 0;
    animation_tracks(a, &tracks, anim->aobjdesc, false, NULL);
    HSD_WObjAnim* points[] = {anim->eye_anim, anim->interest_anim};
    for (unsigned i = 0; i < 2; ++i) {
        require_range(a, points[i], sizeof(*points[i]));
        animation_tracks(a, &tracks, points[i]->aobjdesc, true, NULL);
    }
}

static void ending_view(HSD_Archive* a, SceneDesc* scene)
{
    require_range(a, scene, sizeof(*scene));
    animated_camera(a, scene->cameras);
    stage_lights(a, scene->lights);
}

static void ending_camera(HSD_Archive* a, SceneDesc* scene)
{
    ending_view(a, scene);
    require_range(a, scene->models, sizeof(*scene->models));
    DynamicModelDesc* model = scene->models[0];
    require_range(a, model, sizeof(*model));
    require_range(a, model->anims, sizeof(*model->anims));
    struct ModelData data = { .effect = true, .material_only = true };
    // These tracks animate the character trophy and stand from separate archives.
    unsigned remaining = 64;
    stage_joint_tracks(a, &data, model->anims[0], &remaining);
}

static void ending_fog(HSD_Archive* a, SceneDesc* cut)
{
    require_range(a, cut->fogs, sizeof(*cut->fogs));
    HSD_FogDesc* fog = cut->fogs->desc;
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    require_range(a, cut->fogs->anims, sizeof(*cut->fogs->anims));
    require_range(a, cut->fogs->anims[0], sizeof(*cut->fogs->anims[0]));
    unsigned tracks = 0;
    animation_tracks(a, &tracks, cut->fogs->anims[0]->aobjdesc, false, NULL);
}

static void ending_model(HSD_Archive* a, DynamicModelDesc* model, bool staff)
{
    require_range(a, model, sizeof(*model));
    struct ModelData data = { .effect = true, .material_only = true, .trophy = true };
    data.approach = HSD_ArchiveGetPublicAddress(a, "ScNtcApproach_scene_data") != NULL;
    if (staff) {
        unsigned remaining = 109;
        data.staff = true;
        data.weights = envelope_map(a);
        costume_joints(a, model->joint, &remaining, &data);
        free(data.weights);
        data.weights = NULL;
        data.joints = 109 - remaining;
    } else {
        stage_joints(a, &data, model->joint);
    }
    unsigned joints = data.joints, materials = data.joints;
    if (model->anims) {
        require_range(a, model->anims, sizeof(*model->anims));
        stage_joint_tracks(a, &data, model->anims[0], &joints);
    }
    if (model->matanims) {
        require_range(a, model->matanims, sizeof(*model->matanims));
        stage_material_tracks(a, &data, model->matanims[0], &materials);
    }
    if (data.approach) {
        require_range(a, model->shapeanims, 2 * sizeof(*model->shapeanims));
        if (model->shapeanims[1]) OSPanic(__FILE__, __LINE__, "challenger shape clips");
        move_shapes(a, model->joint, model->shapeanims[0], &data.tracks);
    }
}
#endif

static void regular_clear(HSD_Archive* a, SceneDesc* scene)
{
    if (a->header.file_size != 185685 || a->header.data_size != 183304)
        OSPanic(__FILE__, __LINE__, "unexpected GmRegClr revision");
    require_range(a, scene, sizeof(*scene));
    require_range(a, scene->cameras, sizeof(*scene->cameras));
    perspective(a, (HSD_CameraDescPerspective*)scene->cameras->desc);
    require_range(a, scene->lights, 3 * sizeof(*scene->lights));
    if (!scene->lights[0] || !scene->lights[1] || scene->lights[2])
        OSPanic(__FILE__, __LINE__, "clear lights");
    stage_lights(a, scene->lights);
    require_range(a, scene->fogs, sizeof(*scene->fogs));
    HSD_FogDesc* fog = scene->fogs->desc;
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    if (fog->type != GX_FOG_LIN || fog->fogadjdesc || scene->fogs->anims || scene->cameras->anims)
        OSPanic(__FILE__, __LINE__, "clear environment");
    require_range(a, scene->models, 2 * sizeof(*scene->models));
    DynamicModelDesc* model = scene->models[0];
    require_range(a, model, sizeof(*model));
    require_range(a, model->anims, sizeof(*model->anims));
    require_range(a, model->matanims, sizeof(*model->matanims));
    require_range(a, model->shapeanims, sizeof(*model->shapeanims));
    struct ModelData data = { .material_only = true, .interface = true, .stage = true, .clear = true };
    stage_joints(a, &data, model->joint);
    if (scene->models[1] || data.joints != 27 || data.draws != 32)
        OSPanic(__FILE__, __LINE__, "clear panel");
    unsigned joints = data.joints, materials = data.joints;
    stage_joint_tracks(a, &data, model->anims[0], &joints);
    stage_material_tracks(a, &data, model->matanims[0], &materials);
    move_shapes(a, model->joint, model->shapeanims[0], &data.tracks);
    if (joints || materials || data.draws)
        OSPanic(__FILE__, __LINE__, "clear animation");
}

static void kumite_tables(HSD_Archive* a, RegClearSpawnEntry* entries)
{
    // Six consecutive spawn tables, each including a 999 terminator.
    static const unsigned lengths[] = { 11, 101, 21, 27, 21, 21 };
    _Static_assert(sizeof(*entries) == 16, "Kumite spawn ABI");
    if (a->header.file_size != 3471 || a->header.data_size != 3232)
        OSPanic(__FILE__, __LINE__, "unexpected GmKumite revision");
    require_range(a, entries, a->header.data_size);
    for (unsigned i = 0; i < ARRAY_SIZE(lengths); ++i) {
        for (unsigned j = 0; j < lengths[i]; ++j, ++entries) {
            swap_words(&entries->x0, 1);
            swap_words(&entries->x8, 2);
            if ((entries->x0 == 999) != (j + 1 == lengths[i]))
                OSPanic(__FILE__, __LINE__, "Kumite spawn table");
        }
    }
}

#endif

static void stage_archive(HSD_Archive* archive, UnkStageDat* map)
{
    forget_stage(archive);
    GroundParam* ground = HSD_ArchiveGetPublicAddress(archive, "grGroundParam");
    MapCollData* coll = HSD_ArchiveGetPublicAddress(archive, "coll_data");
    require_range(archive, map, sizeof(*map));
    require_range(archive, ground, sizeof(*ground));
    require_range(archive, coll, sizeof(*coll));
    stage_array(archive, map->unk0, &map->count, sizeof(*map->unk0));
    stage_array(archive, map->unk8, &map->unkC, sizeof(*map->unk8));
    stage_array(archive, map->unk10, &map->unk14, sizeof(*map->unk10));
    swap_words(&map->unk1C, 1); // Retail light counts exceed the table extent.
    stage_array(archive, map->unk20, &map->unk24, sizeof(*map->unk20));
    stage_array(archive, map->unk28, &map->unk2C, sizeof(*map->unk28));
    for (int i = 0; i < map->count; ++i) {
        struct Ground_801C34AC_entry* entry = &map->unk0[i];
        stage_array(archive, entry->pairs, &entry->pair_count, sizeof(*entry->pairs));
        swap_halves(entry->pairs, 2 * entry->pair_count);
        for (int j = 0; j < entry->pair_count; ++j)
            if ((unsigned)entry->pairs[j].stage_joint_index >= ARRAY_SIZE(stage_info.x280))
                OSPanic(__FILE__, __LINE__, "stage joint index");
    }
    for (int i = 0; i < map->unkC; ++i) {
        struct UnkStageDat_x8_t* obj = &map->unk8[i];
        stage_array(archive, obj->unk20, &obj->unk24, sizeof(*obj->unk20));
        stage_array(archive, obj->x2C, &obj->x30, sizeof(*obj->x2C));
        swap_halves(obj->unk20, 3 * obj->unk24);
        swap_halves(obj->x2C, obj->x30);
    }
    for (int i = 0; i < map->unk2C; ++i) {
        HSD_MObjDesc* mat = map->unk28[i];
        if (!mat) continue;
        require_range(archive, mat, sizeof(*mat));
        int j = 0;
        while (j < i && map->unk28[j] != mat) ++j;
        if (j == i) swap_words(&mat->rendermode, 1);
    }
    swap_words(&ground->y, 1);
    swap_halves(&ground->x4, 1);
    swap_halves(&ground->x8, 2);
    swap_words(&ground->xC, 8);
    swap_halves(&ground->x2E, 1);
    swap_words(&ground->x30, 14);
    swap_halves(&ground->x68, 36);
    stage_array(archive, ground->stage_params, &ground->stage_param_count, sizeof(StageParam));
    for (int i = 0; i < ground->stage_param_count; ++i) {
        StageParam* row = &ground->stage_params[i];
        swap_words(row, 5);
        swap_halves(&row->x14, 40);
    }
    stage_array(archive, coll->verts, &coll->vert_count, sizeof(*coll->verts));
    stage_array(archive, coll->lines, &coll->line_count, sizeof(*coll->lines));
    stage_array(archive, coll->joints, &coll->joint_count, sizeof(*coll->joints));
    if (coll->vert_count <= 0 || coll->vert_count > 2048 ||
        coll->line_count <= 0 || coll->line_count > 1536 ||
        coll->joint_count <= 0 || coll->joint_count > 256)
        OSPanic(__FILE__, __LINE__, "mpLibLoad capacity");
    swap_words(coll->verts, 2 * coll->vert_count);
    swap_halves(coll->ranges, 2 * MapLineGroup_Count);
    for (int i = 0; i < MapLineGroup_Count; ++i) {
        struct MapLineRange range = coll->ranges[i];
        if (range.count < 0 || (range.count && (range.start < 0 ||
            range.start + range.count > coll->line_count)))
            OSPanic(__FILE__, __LINE__, "stage line group");
    }
    for (int i = 0; i < coll->line_count; ++i) {
        MapLine* line = &coll->lines[i];
        swap_halves(line, 8);
        if (line->v0_idx >= coll->vert_count || line->v1_idx >= coll->vert_count)
            OSPanic(__FILE__, __LINE__, "stage line vertex");
        if (line->prev_id0 < -1 || line->prev_id0 >= coll->line_count ||
            line->prev_id1 < -1 || line->prev_id1 >= coll->line_count ||
            line->next_id0 < -1 || line->next_id0 >= coll->line_count ||
            line->next_id1 < -1 || line->next_id1 >= coll->line_count)
            OSPanic(__FILE__, __LINE__, "stage line link");
    }
    for (int i = 0; i < coll->joint_count; ++i) {
        MapJoint* joint = &coll->joints[i];
        swap_halves(joint->ranges, 2 * MapLineGroup_Count);
        swap_words(&joint->left_bound, 4);
        swap_halves(&joint->vtx_start, 2);
    }
    struct GroundItemData** items = HSD_ArchiveGetPublicAddress(archive, "itemdata");
    if (items) {
        for (;; ++items) {
            require_range(archive, items, sizeof(*items));
            if (!*items) break;
            require_range(archive, *items, sizeof(**items));
            swap_words(&(*items)->gr_itkind, 1);
            if ((*items)->gr_itkind < It_Kind_Section_Stage_Extended_Start ||
                (*items)->gr_itkind >= It_Kind_Section_Stage_Extended_End)
                OSPanic(__FILE__, __LINE__, "stage item index");
            require_range(archive, (*items)->article_data, sizeof(Article));
            stage_article(archive, (*items)->article_data, (*items)->gr_itkind);
        }
    }
    GroundItemScript* scripts = HSD_ArchiveGetPublicAddress(archive, "ALDYakuAll");
    if (scripts) {
        for (unsigned i = 1; ; ++i) {
            require_range(archive, &scripts[i], sizeof(*scripts));
            if (!scripts[i].script) break;
            if (i >= ARRAY_SIZE(((ItemStateArray*)0)->x0_itemStateDesc))
                OSPanic(__FILE__, __LINE__, "stage item script index");
        }
    }
    u32* cmd = HSD_ArchiveGetPublicAddress(archive, "map_ptcl");
    u32* tex = HSD_ArchiveGetPublicAddress(archive, "map_texg");
    if (cmd || tex) effect_banks(archive, cmd, tex, 30);
}
#endif

#ifdef VITA_CLASSIC_FIRST_MATCH
#include "trophy_metadata.h"
#endif

#ifdef VITA_ONE_PLAYER
static void adventure_intro(HSD_Archive* a, SceneDesc* scene)
{
    require_range(a, scene, sizeof(*scene));
    require_range(a, scene->cameras, sizeof(*scene->cameras));
    perspective(a, (HSD_CameraDescPerspective*)scene->cameras->desc);
    stage_lights(a, scene->lights);
    require_range(a, scene->models, 13 * sizeof(*scene->models));
    for (unsigned i = 0; i < 13; ++i) {
        if (i < 12) {
            char name[] = "mc00";
            name[2] += (i + 1) / 10;
            name[3] += (i + 1) % 10;
            animated_camera(a, HSD_ArchiveGetPublicAddress(a, name));
        }
        DynamicModelDesc* model = scene->models[i];
        require_range(a, model, sizeof(*model));
        unsigned clips = i == 12 ? 4 : 3;
        require_range(a, model->anims, clips * sizeof(*model->anims));
        require_range(a, model->matanims, clips * sizeof(*model->matanims));
        struct ModelData data = { .effect = true, .material_only = true };
        stage_joints(a, &data, model->joint);
        unsigned draws = data.draws;
        for (unsigned j = 0; j < clips; ++j) {
            unsigned joints = data.joints, materials = data.joints;
            data.draws = draws;
            stage_joint_tracks(a, &data, model->anims[j], &joints);
            stage_material_tracks(a, &data, model->matanims[j], &materials);
        }
    }
    live_archives[AdventureIntro] = a;
}

static void event_player(HSD_Archive* a, gm_801BAB40_src* p)
{
    if (!p) return;
    require_range(a, p, sizeof(*p));
    p->x12 = __builtin_bswap16(p->x12);
    p->hp = __builtin_bswap16(p->hp);
    swap_words(&p->x18, 3);
}

static void event_levels(HSD_Archive* a, struct gm_804D6900_t** levels)
{
    require_range(a, levels, 51 * sizeof(*levels));
    for (unsigned i = 0; i < 51; ++i) {
        struct gm_804D6900_t* level = levels[i];
        require_range(a, level, sizeof(*level));
        struct gm_evinit* rules = level->evinit;
        require_range(a, rules, sizeof(*rules));
        // The two packed rule bytes are MSB-first in GmEvent.dat.
        u8 first = ((u8*)rules)[0], second = ((u8*)rules)[1];
        rules->x0_0 = first >> 5;
        rules->x0_3 = (first >> 2) & 7;
        rules->x0_6 = (first >> 1) & 1;
        rules->x0_7 = first & 1;
        rules->x1_0 = second >> 7;
        rules->x1_1 = (second >> 6) & 1;
        rules->x1_2 = (second >> 5) & 1;
        rules->x1_3 = (second >> 4) & 1;
        rules->x1_4 = (second >> 3) & 1;
        rules->x1_5 = second & 7;
        rules->stkind = __builtin_bswap16(rules->stkind);
        swap_words(&rules->time_limit, 1);
        rules->x10 = __builtin_bswap64(rules->x10);
        swap_words(&rules->x18, 4);
        if (level->evbonus) {
            require_range(a, level->evbonus, sizeof(*level->evbonus));
            swap_words(&level->evbonus->x8, 3);
        }
        for (unsigned slot = 0; slot < GM_MAX_PLAYERS; ++slot)
            event_player(a, level->player_init[slot]);
        struct gm_evstage_table* rounds = level->evstage_table;
        if (rounds) {
            require_range(a, rounds, sizeof(*rounds));
            for (unsigned j = 0; j < 7; ++j)
                rounds->stage[j] = __builtin_bswap16(rounds->stage[j]);
            for (unsigned j = 0; j < GM_MAX_PLAYERS; ++j)
                event_player(a, rounds->entries[j]);
        }
        // x4 is a byte roster in some events and a typed parameter block in others.
        if (i == 0 || i == 4 || i == 12 || i == 36 || i == 43) {
            require_range(a, level->x4, sizeof(*level->x4));
            swap_words(level->x4, i == 43 ? 1 : 2);
            if (i == 43) event_player(a, (gm_801BAB40_src*)level->x4->x4);
        }
    }
}
#endif

void vita_notice_camera(HSD_Archive* archive)
{
#ifdef VITA_ONE_PLAYER
    SceneDesc* adventure = HSD_ArchiveGetPublicAddress(archive, "ScItrNormal_scene_data");
    if (adventure) {
        adventure_intro(archive, adventure);
        return;
    }
    struct gm_804D6900_t** events = HSD_ArchiveGetPublicAddress(archive, "sqEventInitDataLevelTbl");
    if (events) {
        event_levels(archive, events);
        return;
    }
#endif
#ifdef DIRECT_NOTICE
#ifdef STOCK_CALLBACKS
#ifdef VITA_CLASSIC_FIRST_MATCH
    ToyModelFile* files = HSD_ArchiveGetPublicAddress(archive, "tyModelFileTbl");
    if (files) {
        trophy_files(archive, files);
        return;
    }
    TrophyData* models = HSD_ArchiveGetPublicAddress(archive, "tyInitModelTbl");
    if (models) {
        trophy_metadata(archive, models);
        return;
    }
    if (archive->header.nb_public == 1 || archive->header.nb_public == 2) {
        const char* name = archive->symbols + archive->public_info[0].symbol;
        if (archive->header.nb_public == 2 && !strncmp(name, "PlyKirby", 8)) {
            for (unsigned kind = 0; kind < Ft_Kind_Max; ++kind) {
                Fighter_CostumeStrings* costumes = ftKb_Init_803CB3E8[kind];
                if (!costumes) continue;
                for (unsigned i = 0; i < 6; ++i) {
                    if (strcmp(name, costumes[i].joint_name)) continue;
                    HSD_Joint* root = HSD_ArchiveGetPublicAddress(archive, name);
                    HSD_MatAnimJoint* anim = HSD_ArchiveGetPublicAddress(
                        archive, costumes[i].matanim_joint_name);
                    require_range(archive, root, sizeof(*root));
                    require_range(archive, anim, sizeof(*anim));
                    struct ModelData model = { .stage = true, .costume = true, .copy_costume = true,
                                               .weights = envelope_map(archive) };
                    unsigned remaining = MAX_FT_PARTS;
                    costume_joints(archive, root, &remaining, &model);
                    unsigned joints = MAX_FT_PARTS - remaining;
                    stage_material_tracks(archive, &model, anim, &joints);
                    free(model.weights);
                    if (joints) OSPanic(__FILE__, __LINE__, "Kirby copy material hierarchy");
                    return;
                }
            }
        }
        if (!strncmp(name, "ftDataKirbyCopy", 15)) {
            unsigned kind = 0;
            while (kind < Ft_Kind_Max && (!ftKb_Init_803CA9D0[kind].name ||
                   strcmp(ftKb_Init_803CA9D0[kind].name, name))) ++kind;
            if (kind == Ft_Kind_Max) OSPanic(__FILE__, __LINE__, "unknown Kirby copy archive");
            KirbyHatStruct* hat = HSD_ArchiveGetPublicAddress(archive, name);
            require_range(archive, hat, offsetof(KirbyHatStruct, hat_dynamics));
            vita_move_articles(archive, NULL, kind, hat);
            switch (kind) {
            case Ft_Kind_Mario:
                mario_fireball(archive, copy_article(archive, hat, 0), It_Kind_Kirby_MarioFire);
                break;
            case Ft_Kind_Samus:
                samus_charge_shot(archive, copy_article(archive, hat, 0), It_Kind_Kirby_SamusCharge);
                break;
            case Ft_Kind_Koopa:
                special_shot(archive, copy_article(archive, hat, 0), true);
                break;
            case Ft_Kind_Mewtwo:
                shadow_ball(archive, copy_article(archive, hat, 3), It_Kind_Kirby_MewtwoShadowBall);
                break;
            case Ft_Kind_Yoshi:
                egg_lay(archive, copy_article(archive, hat, 5), It_Kind_Kirby_YoshiEggLay);
                break;
            case Ft_Kind_GameWatch: {
                Article* pan = copy_article(archive, hat, 6);
                HSD_Joint* root = fighter_article(archive, pan, 4, 1, 0, true);
                require_range(archive, pan->x4_specialAttributes, sizeof(itGamewatchAttributes));
                require_range(archive, pan->x4_specialAttributes->gamewatch.x0, 16);
                struct ModelData model = { .effect = true, .material_only = true, .move = true };
                move_geometry(archive, &model, root, 4, false);
                rigid_articles[It_Kind_Kirby_GameWatchChefPan].archive = archive;
                rigid_articles[It_Kind_Kirby_GameWatchChefPan].root = root;
                break;
            }
            }
            FtPartsDesc* desc = &hat->desc;
            HSD_Joint* root = hat->hat_joint;
            void* counts[256] = { 0 };
            if (kind == Ft_Kind_Donkey || kind == Ft_Kind_Falco || kind == Ft_Kind_GameWatch ||
                kind == Ft_Kind_Mewtwo || kind == Ft_Kind_Purin) {
                ftKbCopyParts* parts = (ftKbCopyParts*)hat;
                require_range(archive, parts, sizeof(*parts));
                desc = &parts->parts;
                costume_keys(archive, &parts->x8, 1);
                swap_words(&parts->part_mask, 1);
                root = parts->model;
                if (kind == Ft_Kind_GameWatch) {
                    ftKbCopyParts_GameWatch* gw = (ftKbCopyParts_GameWatch*)hat;
                    require_range(archive, gw, sizeof(*gw));
                    visibility_row(archive, gw->vis, 1, counts);
                    // The two RGBA colors are copied byte-for-byte into materials.
                    require_range(archive, gw->dynamics, 12);
                    swap_words(gw->dynamics, 1);
                }
            }
            swap_words(&desc->model_num, 1);
            if (desc->model_num != 1) OSPanic(__FILE__, __LINE__, "Kirby hat visibility");
            require_range(archive, desc->vis_table, sizeof(*desc->vis_table));
            for (unsigned i = 0; i < 4; ++i)
                visibility_row(archive, desc->vis_table[0][i], desc->model_num, counts);
            void* materials[32] = { 0 };
            struct ModelData data = { .effect = true, .material_only = true, .materials = materials,
                                      .weights = envelope_map(archive) };
            unsigned remaining = MAX_FT_PARTS;
            if (kind != Ft_Kind_GameWatch) require_range(archive, root, sizeof(*root));
            costume_joints(archive, root, &remaining, &data);
            copy_nodes[kind] = MAX_FT_PARTS - remaining;
            int dynamics = -1, accessory = -1;
            switch (kind) {
            case Ft_Kind_Link: case Ft_Kind_CLink: case Ft_Kind_Seak:
            case Ft_Kind_Pikachu: case Ft_Kind_Pichu: dynamics = 2; break;
            case Ft_Kind_Mars: case Ft_Kind_Emblem: accessory = 0; dynamics = 1; break;
            case Ft_Kind_Koopa: dynamics = 1; break;
            case Ft_Kind_Zelda: dynamics = 0; break;
            case Ft_Kind_Purin: dynamics = 3; break;
            case Ft_Kind_Mewtwo: dynamics = 4; break;
            case Ft_Kind_Popo: accessory = 1; break;
            case Ft_Kind_Yoshi:
                // Egg Lay and the victim accessory share the same converted shell.
                if ((HSD_Joint*)hat->hat_dynamics[0] != rigid_articles[It_Kind_Kirby_YoshiEggLay].root)
                    OSPanic(__FILE__, __LINE__, "Kirby egg accessory");
                for (unsigned i = 1; i <= 4; ++i) {
                    unsigned left = copy_nodes[kind];
                    stage_joint_tracks(archive, &data, (HSD_AnimJoint*)hat->hat_dynamics[i], &left);
                }
                break;
            }
            if (dynamics >= 0) {
                require_range(archive, hat, offsetof(KirbyHatStruct, hat_dynamics) + 4 * (dynamics + 1));
                fighter_chains(archive, hat->hat_dynamics[dynamics], copy_nodes[kind]);
            }
            if (accessory >= 0) {
                require_range(archive, hat, offsetof(KirbyHatStruct, hat_dynamics) + 4 * (accessory + 1));
                HSD_Joint* extra = (HSD_Joint*)hat->hat_dynamics[accessory];
                unsigned left = 3;
                costume_joints(archive, extra, &left, &data);
                if (left) OSPanic(__FILE__, __LINE__, "Kirby accessory joints");
            }
            free(data.weights);
            live_archives[CopyArchiveBase + kind] = archive;
            return;
        }
#ifdef VITA_REGULAR_ENDING
        if (menu_active == ClassicPanel && !strncmp(name, "Toy", 3) &&
            strstr(name, "Model_TopN_joint")) {
            struct ModelData data = { .effect = true, .material_only = true, .trophy = true };
            stage_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, name));
            live_archives[EndingTrophy] = archive;
            return;
        }
#endif
        if (!strncmp(name, "ToyDsp", 6) && strstr(name, "_Top_joint")) {
            struct ModelData data = { .effect = true, .material_only = true };
            stage_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, name));
            if (archive->header.nb_public == 2) {
                name = archive->symbols + archive->public_info[1].symbol;
                if (!strstr(name, "_Top_matanim_joint"))
                    OSPanic(__FILE__, __LINE__, "unexpected trophy animation");
                unsigned joints = data.joints;
                stage_material_tracks(archive, &data, HSD_ArchiveGetPublicAddress(archive, name), &joints);
            }
            return;
        }
    }
#ifdef VITA_REGULAR_ENDING
    if (HSD_ArchiveGetPublicAddress(archive, "ToyDspMycharaCmA_Top_joint")) {
        if (archive->header.nb_public != 12)
            OSPanic(__FILE__, __LINE__, "Classic trophy display layout");
        for (unsigned i = 0; i < 12; i += 2) {
            const char* name = archive->symbols + archive->public_info[i].symbol;
            const char* anim = archive->symbols + archive->public_info[i + 1].symbol;
            if (!strstr(name, "_Top_joint") || !strstr(anim, "_Top_matanim_joint"))
                OSPanic(__FILE__, __LINE__, "Classic trophy display pair");
            struct ModelData data = { .effect = true, .material_only = true };
            stage_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, name));
            unsigned joints = data.joints;
            stage_material_tracks(archive, &data, HSD_ArchiveGetPublicAddress(archive, anim), &joints);
            AUDIO_PUMP();
        }
        live_archives[EndingDisplay] = archive;
        return;
    }
#endif
    u32* layout = HSD_ArchiveGetPublicAddress(archive, "gmIntroEasyTable");
    if (layout) {
        if (archive->header.data_size != 2488) OSPanic(__FILE__, __LINE__, "Classic layout");
        require_range(archive, layout, 2488);
        swap_words(layout, 2488 / 4);
        return;
    }
    SceneDesc* intro = HSD_ArchiveGetPublicAddress(archive, "ScItrAllstar_scene_data");
#ifdef VITA_REGULAR_ENDING
    if (!intro) intro = HSD_ArchiveGetPublicAddress(archive, "ScInfPrize_scene_data");
#endif
    if (intro) {
        require_range(archive, intro, sizeof(*intro));
        require_range(archive, intro->cameras, sizeof(*intro->cameras));
        perspective(archive, (HSD_CameraDescPerspective*)intro->cameras->desc);
        stage_lights(archive, intro->lights);
        require_range(archive, intro->fogs, sizeof(*intro->fogs));
        HSD_FogDesc* fog = intro->fogs->desc;
        require_range(archive, fog, sizeof(*fog));
        swap_words(&fog->type, 1);
        swap_words(&fog->start, 2);
        require_range(archive, intro->models, 2 * sizeof(*intro->models));
        DynamicModelDesc* model = intro->models[0];
        require_range(archive, model, sizeof(*model));
        require_range(archive, model->anims, sizeof(*model->anims));
        if (model->matanims)
            require_range(archive, model->matanims, sizeof(*model->matanims));
        if (intro->models[1] || model->shapeanims) OSPanic(__FILE__, __LINE__, "Classic panel");
        void* materials[119] = {0};
        void* anims[113] = {0};
        struct TitleData data = { .menu = ClassicPanel, .result_materials = materials,
                                  .result_anims = anims };
        title_joints(archive, &data, model->joint, model->anims[0],
                     model->matanims ? model->matanims[0] : NULL, NULL);
        return;
    }
#endif
#ifdef VITA_REGULAR_ENDING
    SceneDesc* notice = HSD_ArchiveGetPublicAddress(archive, "ScNtcApproach_scene_data");
    if (notice) {
        require_range(archive, notice, sizeof(*notice));
        require_range(archive, notice->cameras, sizeof(*notice->cameras));
        perspective(archive, (HSD_CameraDescPerspective*)notice->cameras->desc);
        stage_lights(archive, notice->lights);
        require_range(archive, notice->models, sizeof(*notice->models));
        ending_model(archive, notice->models[0], false);
        live_archives[EndingNotice] = archive;
        return;
    }
    SceneDesc* ending = HSD_ArchiveGetPublicAddress(archive, "cut1CanimScene");
    if (ending) {
        ending_camera(archive, ending);
        ending_camera(archive, HSD_ArchiveGetPublicAddress(archive, "cut2CanimScene"));
        SceneDesc* cut = HSD_ArchiveGetPublicAddress(archive, "cut3CanimScene");
        ending_camera(archive, cut);
        ending_fog(archive, cut);
        SceneDesc* bg = HSD_ArchiveGetPublicAddress(archive, "cut3BgScene");
        require_range(archive, bg, sizeof(*bg));
        require_range(archive, bg->models, sizeof(*bg->models));
        ending_model(archive, bg->models[0], false);
        live_archives[EndingBackdrop] = archive;
        return;
    }
    SceneDesc* staff = HSD_ArchiveGetPublicAddress(archive, "ScGamRegStaffroll_scene_data");
    if (staff) {
        ending_view(archive, staff);
        ending_fog(archive, staff);
        require_range(archive, staff->models, 2 * sizeof(*staff->models));
        for (unsigned i = 0; i < 2; ++i) ending_model(archive, staff->models[i], true);
        DynamicModelDesc** names = HSD_ArchiveGetPublicAddress(archive, "ScGamRegStaffrollNames_scene_modelset");
        require_range(archive, names, 10 * sizeof(*names));
        for (unsigned i = 0; i < 10; ++i) ending_model(archive, names[i], true);
        live_archives[EndingStaff] = archive;
        return;
    }
    SceneDesc* stand = HSD_ArchiveGetPublicAddress(archive, "standScene");
    if (stand) {
        require_range(archive, stand, sizeof(*stand));
        require_range(archive, stand->models, sizeof(*stand->models));
        require_range(archive, stand->models[0], sizeof(*stand->models[0]));
        struct ModelData data = { .effect = true, .material_only = true };
        stage_joints(archive, &data, stand->models[0]->joint);
        live_archives[EndingStand] = archive;
        return;
    }
#endif
    SceneDesc* clear = HSD_ArchiveGetPublicAddress(archive, "ScGamRegClear_scene_data");
    if (clear) {
        regular_clear(archive, clear);
        return;
    }
    RegClearSpawnEntry* spawns = HSD_ArchiveGetPublicAddress(archive, "gmKumiteSystemTable10man");
    if (spawns) {
        kumite_tables(archive, spawns);
        return;
    }
    DynamicModelDesc** training = HSD_ArchiveGetPublicAddress(archive, "ScGamTraining_scene_models");
    if (training) {
        training_panel(archive, training);
        return;
    }
    SceneDesc* panel = HSD_ArchiveGetPublicAddress(archive, "pnlsce");
    if (panel) {
        results_panel(archive, panel);
        return;
    }
    SceneDesc* reward = HSD_ArchiveGetPublicAddress(archive, "ScInfCgt_scene_data");
    if (reward) {
        if (archive->header.file_size != 11716 || archive->header.data_size != 10364)
            OSPanic(__FILE__, __LINE__, "unexpected IfCoGet revision");
        require_range(archive, reward, sizeof(*reward));
        require_range(archive, reward->cameras, sizeof(*reward->cameras));
        perspective(archive, (HSD_CameraDescPerspective*)reward->cameras->desc);
        stage_lights(archive, reward->lights);
        require_range(archive, reward->models, sizeof(*reward->models));
        DynamicModelDesc* model = reward->models[0];
        require_range(archive, model, sizeof(*model));
        require_range(archive, model->anims, sizeof(*model->anims));
        if (model->matanims || model->shapeanims)
            OSPanic(__FILE__, __LINE__, "incomplete IfCoGet award");
        if (menu_active == ResultsPanel) {
            struct TitleData badge = { .menu = ResultsPanel };
            title_joints(archive, &badge, model->joint, model->anims[0], NULL, NULL);
            if (badge.joints != 22 || badge.draws != 21 || badge.images != 20)
                OSPanic(__FILE__, __LINE__, "IfCoGet panel hierarchy");
        } else {
            struct ModelData badge = { .stage = true, .material_only = true, .interface = true };
            stage_joints(archive, &badge, model->joint);
            unsigned remaining = badge.joints;
            stage_joint_tracks(archive, &badge, model->anims[0], &remaining);
            if (remaining || badge.joints != 22 || badge.draws != 21 || badge.images != 20)
                OSPanic(__FILE__, __LINE__, "IfCoGet HUD hierarchy");
        }
        return;
    }
    SceneDesc* pause = HSD_ArchiveGetPublicAddress(archive, "ScGamPause_scene_data");
    if (pause) {
        require_range(archive, pause, sizeof(*pause));
        require_range(archive, pause->cameras, sizeof(*pause->cameras));
        perspective(archive, (HSD_CameraDescPerspective*)pause->cameras[0].desc);
        require_range(archive, pause->models, sizeof(*pause->models));
        DynamicModelDesc* model = pause->models[0];
        require_range(archive, model, sizeof(*model));
        require_range(archive, model->matanims, sizeof(*model->matanims));
        struct ModelData data = { .stage = true, .material_only = true, .interface = true };
        stage_joints(archive, &data, model->joint);
        unsigned remaining = data.joints;
        stage_material_tracks(archive, &data, model->matanims[0], &remaining);
        if (remaining || data.joints != 12 || model->anims || model->shapeanims)
            OSPanic(__FILE__, __LINE__, "pause scene hierarchy");
        return;
    }
    // IfAll can stay preloaded across matches. Swap its descriptors once per parse.
    SceneDesc* damage = HSD_ArchiveGetPublicAddress(archive, "ScInfDmg_scene_data");
    if (damage) {
        prepare_game_banner(archive);
        prepare_hud_clips(archive, "ScInfTim_scene_models", 0, 0);
        prepare_hud_clips(archive, "tdsce", 0, 5);
        require_range(archive, damage, sizeof(*damage));
        stage_lights(archive, damage->lights);
        require_range(archive, damage->cameras, sizeof(*damage->cameras));
        perspective(archive, (HSD_CameraDescPerspective*)damage->cameras[0].desc);
        require_range(archive, damage->models, sizeof(*damage->models));
        require_range(archive, damage->models[0], sizeof(*damage->models[0]));
        struct ModelData layout = { .stage = true, .material_only = true };
        stage_joints(archive, &layout, damage->models[0]->joint);
        if (layout.joints != 14 || layout.draws) OSPanic(__FILE__, __LINE__, "HUD anchors");
        // Seven portrait tracks share 130 costume palettes and separate image descriptors.
        void* palettes[146] = {0};
        prepare_hud_tracks(archive, "Stc_scemdls", 0, 1, 1, palettes);
        prepare_hud_tracks(archive, "Stc_scemdls", 1, 0, 1, palettes);
        prepare_hud_tracks(archive, "DmgNum_scene_models", 0, 3, 3, NULL);
        prepare_hud_clips(archive, "DmgMrk_scene_models", 0, 0);
        prepare_hud_clips(archive, "Stc_rarwmdls", 0, 0);
        prepare_hud_clips(archive, "ScInfPnm_scene_models", 0, 0);
        DynamicModelDesc** lupe = HSD_ArchiveGetPublicAddress(archive, "lupe");
        require_range(archive, lupe, sizeof(*lupe));
        require_range(archive, *lupe, sizeof(**lupe));
        struct ModelData magnifier = { .stage = true, .material_only = true, .interface = true };
        stage_joints(archive, &magnifier, (*lupe)->joint);
        prepare_score_popup(archive);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 0);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 1);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 2);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 3);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 4);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 6);
        prepare_hud_model(archive, "ScInfCnt_scene_models", 7);
        return;
    }
    // IfHrNoCn and IfHrReco share IfAll's countdown symbol, but not its layout.
    if (HSD_ArchiveGetPublicAddress(archive, "ScInfCnt_scene_models")) {
        unsigned size = archive->header.file_size;
        if (size != 12078 && size != 8950 && size != 35978 && size != 36746)
            OSPanic(__FILE__, __LINE__, "unexpected home run counter");
        prepare_hud_clips(archive, "ScInfCnt_scene_models", 0, size == 35978 || size == 36746);
        return;
    }
#endif
    struct ftLoadCommonData* fighters = HSD_ArchiveGetPublicAddress(archive, "ftLoadCommonData");
    if (fighters) {
        require_range(archive, fighters, sizeof(*fighters));
        require_range(archive, fighters->common, sizeof(*fighters->common));
#ifdef STOCK_CALLBACKS
        // PlCo's 0x818-byte block is 32-bit scalars except for the packed colors.
        ftCommonData* common = fighters->common;
        _Static_assert(sizeof(ftCommonData) == 0x818, "Rev 2 fighter constants");
        swap_words(common, offsetof(ftCommonData, sub_colors) / 4);
        swap_words(&common->metal_armor,
                   (offsetof(ftCommonData, x7D8) - offsetof(ftCommonData, metal_armor)) / 4);
        swap_words(&common->x7DC, (sizeof(*common) - offsetof(ftCommonData, x7DC)) / 4);
        // ftCo_80095D5C indexes throw triples by motion; ftswing uses six rows.
        size_t throws = (ftCo_MS_HeavyThrowLw4 - ftCo_MS_LightThrowF + 1) *
                        sizeof(*fighters->item_throw);
        size_t swings = 6 * sizeof(*fighters->x8);
        require_range(archive, fighters->item_throw, throws);
        require_range(archive, fighters->x8, swings);
        swap_words(fighters->item_throw, throws / 4);
        swap_words(fighters->x8, swings / 4);
        require_range(archive, fighters->crowd_config, sizeof(*fighters->crowd_config));
        swap_words(fighters->crowd_config, sizeof(*fighters->crowd_config) / 4);
        // ft_80089118 subtracts one penalty per matching stale-move slot.
        require_range(archive, fighters->xC, 9 * sizeof(*fighters->xC));
        swap_words(fighters->xC, 9);
#else
        swap_words(fighters->common, offsetof(ftCommonData, x90) / 4);
        swap_words(&fighters->common->attackhi3_stick_threshold_y, 1);
        swap_words(&fighters->common->xF4, 12);
        swap_words(&fighters->common->x144_radians, 5);
        swap_words(&fighters->common->x4F0, 1);
        swap_words(&fighters->common->rebirth_countdown, 2);
        swap_words(&fighters->common->x814, 1);
        swap_words(&fighters->common->x204_knockbackFrameDecay, 1);
        swap_words(&fighters->common->x310, 1);
        swap_words(&fighters->common->x438, 1);
        swap_words(&fighters->common->x440, 1);
        swap_words(&fighters->common->x260_startShieldHealth, 1);
#endif
        cpu_tables(archive, fighters->x58);
        // Size changes scale all fighter attributes, not just gravity.
        _Static_assert(sizeof(*fighters->x30) == 0x9C, "Rev 2 fighter scale modifiers");
        require_range(archive, fighters->x30, sizeof(*fighters->x30));
        swap_words(fighters->x30, sizeof(*fighters->x30) / 4);
        // ftCo_800D105C multiplies a fighter's attributes by these float tables for the
        // Bunny Hood (x34) and the Metal Box (x38). Unswapped, gravity and fall speed
        // became zero and a metal fighter hung in the air.
        require_range(archive, fighters->x34, sizeof(*fighters->x34));
        swap_words(fighters->x34, sizeof(*fighters->x34) / 4);
        require_range(archive, fighters->x38, sizeof(*fighters->x38));
        swap_words(fighters->x38, sizeof(*fighters->x38) / 4);
        require_range(archive, fighters->parts_table, Ft_Kind_Max * sizeof(*fighters->parts_table));
        require_range(archive, fighters->x14, Ft_Kind_Max * sizeof(*fighters->x14));
        for (int i = 0; i < Ft_Kind_Max; ++i) {
            FighterPartsTable* parts = fighters->parts_table[i];
            require_range(archive, parts, sizeof(*parts));
            swap_words(&parts->parts_num, 1);
            if (!parts->parts_num || parts->parts_num > MAX_FT_PARTS)
                OSPanic(__FILE__, __LINE__, "fighter part count");
            require_range(archive, parts->part_to_joint, 0x36);
            require_range(archive, parts->joint_to_part, parts->parts_num);
            Fighter_804D6540_t* extra = fighters->x14[i];
            if (extra) {
                require_range(archive, extra, sizeof(*extra));
                swap_words(&extra->x4, 1);
                if ((unsigned) extra->x4 > 31)
                    OSPanic(__FILE__, __LINE__, "fighter optional parts");
                require_range(archive, extra->x0, extra->x4 * sizeof(*extra->x0));
            }
        }
        struct ModelData model = { .material_only = true };
        stage_joints(archive, &model, fighters->x50);
        if (model.joints != 1 || model.draws != 1)
            OSPanic(__FILE__, __LINE__, "fighter common material");
#ifdef STOCK_CALLBACKS
        struct ModelData trophy = { .stage = true, .material_only = true };
        live_archives[0] = archive;
        stage_joints(archive, &trophy, fighters->x40);
        if (trophy.joints != 1 || trophy.draws != 1)
            OSPanic(__FILE__, __LINE__, "fighter entry accessory");
        void** platform = fighters->x20;
        require_range(archive, platform, 2 * sizeof(*platform));
        struct ModelData rebirth = { .stage = true, .material_only = true };
        stage_joints(archive, &rebirth, platform[0]);
        unsigned remaining = rebirth.joints;
        stage_joint_tracks(archive, &rebirth, platform[1], &remaining);
        if (remaining || rebirth.joints != 9 || rebirth.draws != 11)
            OSPanic(__FILE__, __LINE__, "fighter rebirth accessory");
#endif
        return;
    }
    it_804D6D20_t* items = HSD_ArchiveGetPublicAddress(archive, "itPublicData");
    if (items) {
        require_range(archive, items, sizeof(*items));
        require_range(archive, items->x0, sizeof(*items->x0));
        unsigned random = It_PKind_Random - It_Kind_Section_Monster_Character_Misc_Start;
        require_range(archive, items->x8, (random + 1) * sizeof(*items->x8));
        require_range(archive, items->x8[random], sizeof(Article));
        require_range(archive, items->x8[random]->xC_itemStates, sizeof(ItemStateArray));
        swap_words(items->x0, offsetof(ItemCommonData, x48_byte) / 4);
        swap_words(&items->x0->x4C_float,
                   (sizeof(ItemCommonData) - offsetof(ItemCommonData, x4C_float)) / 4);
#ifdef STOCK_CALLBACKS
#ifdef VITA_CLASSIC_FIRST_MATCH
#ifdef VITA_ONE_PLAYER
        stage_article(archive, items->x8[It_Kind_Kuriboh - It_Kind_Section_Monster_Character_Misc_Start],
                      It_Kind_Kuriboh);
#endif
        // Snag replaces the coin's model at spawn, but uses its root hurt capsule.
        Article* coin = items->x8[It_Kind_Coin - It_Kind_Section_Monster_Character_Misc_Start];
        require_range(archive, coin, sizeof(*coin));
        article_attributes(archive, coin->x0_common_attr);
        require_range(archive, coin->x4_specialAttributes, sizeof(itCoinAttributes));
        swap_words(coin->x4_specialAttributes, sizeof(itCoinAttributes) / 4);
        ItemModelDesc* coin_model = coin->x10_modelDesc;
        require_range(archive, coin_model, sizeof(*coin_model));
        ItHurtBoneList* capsule = coin->x8_hurtbones;
        require_range(archive, capsule, sizeof(*capsule));
        swap_words(&capsule->count, 1);
        if (coin_model->x0_joint || coin_model->x4_bone_count || coin->xC_itemStates ||
            coin->x14_dynamics || capsule->count != 1)
            OSPanic(__FILE__, __LINE__, "trophy coin layout");
        require_range(archive, capsule->descs, sizeof(*capsule->descs));
        swap_words(capsule->descs, sizeof(*capsule->descs) / 4);
        if (capsule->descs->bone_id) OSPanic(__FILE__, __LINE__, "trophy coin bone");
#endif
        {
            // The stage hit item (it_802E6AEC, used by switches, Arwings and other
            // stage objects that can be struck): one hurt capsule, one bone, no mesh.
            Article* hit = items->x8[random];
            ItemModelDesc* model = hit->x10_modelDesc;
            ItHurtBoneList* list = hit->x8_hurtbones;
            require_range(archive, model, sizeof(*model));
            require_range(archive, list, sizeof(*list));
            swap_words(&model->x4_bone_count, 2);
            swap_words(&list->count, 1);
            if (model->x0_joint || model->x4_bone_count != 1 || list->count != 1 || hit->x14_dynamics)
                OSPanic(__FILE__, __LINE__, "stage hit item layout");
            require_range(archive, list->descs, sizeof(*list->descs));
            swap_words(list->descs, sizeof(*list->descs) / 4);
        }
        require_range(archive, items->x4, ARRAY_SIZE(common_layout) * sizeof(*items->x4));
        for (unsigned i = 0; i < ARRAY_SIZE(common_layout); ++i)
            common_article(archive, items->x4[i], i);
        require_range(archive, items->xC, ARRAY_SIZE(pokemon_layout) * sizeof(*items->xC));
        for (unsigned i = 0; i < ARRAY_SIZE(pokemon_layout); ++i)
            common_article(archive, items->xC[i], It_PKind_Start + i);
#endif
        common_items = archive;
        return;
    }
    UnkStageDat* map = HSD_ArchiveGetPublicAddress(archive, "map_head");
    if (map) {
        stage_archive(archive, map);
        return;
    }
    struct plLoadCommonData* player = HSD_ArchiveGetPublicAddress(archive, "plLoadCommonData");
    if (player) {
        require_range(archive, player, sizeof(*player));
        require_range(archive, player->x0, sizeof(*player->x0));
        swap_words(player->x0, offsetof(pl_804D6470_t, xC0) / 4);
        swap_words(&player->x0->xC4, (sizeof(*player->x0) - offsetof(pl_804D6470_t, xC4)) / 4);
        return;
    }
    EffectDataTable* common = HSD_ArchiveGetPublicAddress(archive, "effCommonDataTable");
    EffectDataTable* menu = HSD_ArchiveGetPublicAddress(archive, "effMenuDataTable");
    if (common || menu) {
        EffectDataTable* table = common ? common : menu;
        require_range(archive, table, sizeof(*table));
        effect_banks(archive, (u32*)table->cmd_bank, (u32*)table->tex_bank, common ? 0 : 31);
#ifdef STOCK_CALLBACKS
        if (common) {
            live_archives[1] = archive;
            EF_EffectDesc* descs = common->descs;
            require_range(archive, descs, 47 * sizeof(*descs));
            if (!descs[0x24].model_desc.matanim_joint)
                OSPanic(__FILE__, __LINE__, "fighter entry material animation");
            effect_models(archive, descs, 47, 1);
        }
#endif
        return;
    }
#ifdef STOCK_CALLBACKS
    static const struct {
        const char* symbol;
        unsigned slot, count, bank;
    } effects[] = {
        { "effMarioDataTable", 2, 2, 1 }, { "effCaptainDataTable", 3, 6, 4 },
        { "effLinkDataTable", 4, 4, 0 }, { "effKoopaDataTable", 5, 3, 12 },
        { "effMewtwoDataTable", 6, 4, 13 }, { "effSamusDataTable", 7, 3, 2 },
        { "effDonkeyDataTable", 8, 7, 0 }, { "effYoshiDataTable", 9, 1, 9 },
        { "effFoxDataTable", 10, 6, 3 }, { "effPikachuDataTable", 11, 5, 7 },
        { "effMarsDataTable", 12, 2, 16 },
        { "effEmblemDataTable", 13, 2, 49 },
        { "effGanonDataTable", 14, 6, 19 }, { "effLuigiDataTable", 15, 2, 18 },
        { "effNessDataTable", 16, 3, 0 },
        { "effKirbyDataTable", 17, 9, 5 }, { "effPurinDataTable", 18, 1, 11 },
        { "effIceclimberDataTable", 19, 1, 14 }, { "effPeachDataTable", 20, 1, 0 },
        { "effZeldaDataTable", 21, 7, 17 },
        { "effKirbyMarioDataTable", 22, 1, 32 },
        { "effKirbyMarsDataTable", 23, 2, 0 },
        { "effKirbyZeldaDataTable", 24, 2, 0 },
        { "effKirbyFoxDataTable", 25, 1, 0 },
        { "effKirbySamusDataTable", 26, 1, 34 },
        { "effKirbyPikachuDataTable", KirbyPikachu, 0, 36 },
        { "effKirbyLuigiDataTable", KirbyLuigi, 1, 37 },
        { "effKirbyCaptainDataTable", KirbyCaptain, 2, 38 },
        { "effKirbyDonkeyDataTable", KirbyDonkey, 2, 0 },
        { "effKirbyKoopaDataTable", KirbyKoopa, 0, 41 },
        { "effKirbyIceDataTable", KirbyIce, 0, 46 },
        { "effKirbyGanonDataTable", KirbyGanon, 2, 47 },
        { "effKirbyEmblemDataTable", KirbyEmblem, 2, 0 },
    };
    for (unsigned k = 0; k < ARRAY_SIZE(effects); ++k) {
        EffectDataTable* table = HSD_ArchiveGetPublicAddress(archive, effects[k].symbol);
        if (!table) continue;
        unsigned count = effects[k].count;
        require_range(archive, table, offsetof(EffectDataTable, descs) + count * sizeof(EF_EffectDesc));
        EF_EffectDesc* descs = table->descs;
        bool captain = effects[k].slot == 3;
        bool donkey = effects[k].slot == 8;
        if (captain || donkey) {
            unsigned first = captain ? 0 : 2;
            struct StaticModelDesc* a = &descs[first].model_desc;
            struct StaticModelDesc* b = &descs[first + 1].model_desc;
            if ((a->joint == b->joint) != donkey || !a->animjoint || !b->animjoint ||
                a->animjoint == b->animjoint || !a->matanim_joint ||
                !!b->matanim_joint != donkey || a->matanim_joint == b->matanim_joint ||
                a->shapeanim_joint || b->shapeanim_joint)
                OSPanic(__FILE__, __LINE__, "punch effect layout");
            // Check before any in-place conversion. efLib adds one tick to a u16
            // and uses the fractional digit of 4001 as a joint flag.
            for (unsigned i = first; i < first + 2; ++i) {
                float lifetime = descs[i].lifetime;
                swap_words(&lifetime, 1);
                if (!(lifetime >= 1 && lifetime <= 65534))
                    OSPanic(__FILE__, __LINE__, "punch effect lifetime");
            }
        }
        if (effects[k].bank)
            effect_banks(archive, (u32*)table->cmd_bank, (u32*)table->tex_bank, effects[k].bank);
        else if (table->cmd_bank || table->tex_bank)
            OSPanic(__FILE__, __LINE__, "unexpected fighter particle banks");
        if (donkey || effects[k].bank == 16 || effects[k].bank == 49 ||
            effects[k].slot == 23 || effects[k].slot == 24) {
            // The ground/air clips share geometry but have distinct animation trees.
            EF_EffectDesc* clips = descs + (donkey ? 2 : 0);
            if (clips[0].model_desc.joint != clips[1].model_desc.joint ||
                clips[0].model_desc.animjoint == clips[1].model_desc.animjoint ||
                clips[0].model_desc.matanim_joint == clips[1].model_desc.matanim_joint)
                OSPanic(__FILE__, __LINE__, "shared effect clips");
        }
        effect_models(archive, descs, count, effects[k].slot);
        live_archives[effects[k].slot] = archive;
        return;
    }
#endif
    struct refract_data_t* refract = HSD_ArchiveGetPublicAddress(archive, "lbRefData");
    if (refract) {
        require_range(archive, refract, sizeof(*refract));
        if (refract->x0 != 3) OSPanic(__FILE__, __LINE__, "unexpected refraction count");
        require_range(archive, refract->x4, 2 * refract->x0 * sizeof(float));
        swap_words(refract->x4, 2 * refract->x0);
        return;
    }
#endif
#ifdef DIRECT_NOTICE
    struct MnSelectStageDataTable* sss = HSD_ArchiveGetPublicAddress(archive, "MnSelectStageDataTable");
    if (sss) {
        stage_select_scene(archive, sss);
        return;
    }
    struct MnSelectChrDataTable* css = HSD_ArchiveGetPublicAddress(archive, "MnSelectChrDataTable");
    if (css) {
#ifdef VITA_MENU_HANDOFF
        uint64_t start = sceKernelGetProcessTimeWide();
#endif
        css_scene(archive, css);
#ifdef VITA_MENU_HANDOFF
        menu_archive_total += sceKernelGetProcessTimeWide() - start;
#endif
        return;
    }
    HSD_CameraDescPerspective* menu_camera = HSD_ArchiveGetPublicAddress(archive, "ScMenMain_cam_int1_camera");
    if (menu_camera) {
        menu_archive_start = sceKernelGetProcessTimeWide();
        menu_scene(archive, menu_camera);
        menu_archive_us = sceKernelGetProcessTimeWide() - menu_archive_start;
#ifdef VITA_MENU_HANDOFF
        menu_archive_total += menu_archive_us;
#endif
        return;
    }
#endif
    HSD_CameraDescPerspective* title = HSD_ArchiveGetPublicAddress(archive, "ScTitle_cam_int1_camera");
    if (title) {
#ifdef VITA_MENU_HANDOFF
        uint64_t start = sceKernelGetProcessTimeWide();
#endif
        title_scene(archive, title);
#ifdef VITA_MENU_HANDOFF
        menu_archive_total += sceKernelGetProcessTimeWide() - start;
#endif
        return;
    }
    SceneDesc* scene = HSD_ArchiveGetPublicAddress(archive, "ScNtcCommon_scene_data");
    if (!scene) return;
    require_range(archive, scene, sizeof(*scene));
    require_range(archive, scene->cameras, sizeof(*scene->cameras));
    perspective(archive, (HSD_CameraDescPerspective*)scene->cameras[0].desc);
    if (archive->header.file_size == 4159 && archive->header.data_size == 3820)
        card_model(archive, scene);
    else if (archive->header.file_size == 11887)
        window_models(archive, scene);
}
