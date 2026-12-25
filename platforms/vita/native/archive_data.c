#include <dolphin.h>
#include <stdint.h>
#include <string.h>
#include <melee/sc/types.h>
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
    u32 message_table = UINT32_MAX;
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

#ifdef DIRECT_NOTICE
#include "notice.h"
#include "display_copy.h"
#include <melee/mn/mncharsel.h>
#include <melee/ty/types.h>
#include <psp2/kernel/processmgr.h>
#include <melee/ef/types.h>
#include <melee/gr/types.h>
#include <melee/gr/ground.h>
#include <melee/it/it_3F14.h>
#include <melee/mp/types.h>
#include <melee/lb/lbrefract.h>
#include <melee/pl/player.h>
#include <melee/pl/types.h>
#include <sysdolphin/baselib/psstructs.h>
#endif
#define require_range(a, p, n) require_range_at(a, p, n, __LINE__)
static void require_range_at(HSD_Archive* archive, const void* ptr, size_t size, int line)
{
    uintptr_t offset = (uintptr_t) ptr - (uintptr_t) archive->data;
    if (offset % 4 || size > archive->header.data_size || offset > archive->header.data_size - size)
        OSPanic(__FILE__, line, "scene descriptor offset=%x size=%u archive=%u",
                (unsigned)offset, (unsigned)size, (unsigned)archive->header.data_size);
}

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

static int first_reference(void** entries, unsigned count, void* value)
{
    for (unsigned i = 0; i < count; ++i) {
        if (entries[i] == value) return 0;
        if (!entries[i]) {
            entries[i] = value;
            return 1;
        }
    }
    OSPanic(__FILE__, __LINE__, "unexpected window data sharing");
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
    void* tables[163];
    void* weights[140];
    void* palettes[276];
    void** prize_materials;
    int menu;
    unsigned joints, draws, tracks, images;
    bool stage;
};

static void model_image(HSD_Archive* a, struct ModelData* data, HSD_ImageDesc* image)
{
    require_range(a, image, sizeof(*image));
    image->width = __builtin_bswap16(image->width);
    image->height = __builtin_bswap16(image->height);
    swap_words(&image->format, 4);
    if (++data->images > (data->menu == CharacterSelect ? 1842 : 502) || image->mipmap || !image->width || !image->height ||
        (data->prize_materials ?
            (image->width > 1024 || image->height > 634 || (unsigned)image->width * image->height > 512 * 512) :
            (image->width > 512 || image->height > (data->menu == TrophyLottery ? 308 : data->menu ? 304 : 256))))
        OSPanic(__FILE__, __LINE__, "invalid title image");
    unsigned rows = 8;
    unsigned cols = 8;
    switch (image->format) {
    case GX_TF_C4:
        if (!data->menu) OSPanic(__FILE__, __LINE__, "indexed model texture");
        break;
    case GX_TF_I4: case GX_TF_CMPR: break;
    case GX_TF_I8: case GX_TF_IA4: rows = 4; break;
    case GX_TF_RGB565: case GX_TF_RGB5A3: case GX_TF_RGBA8: case GX_TF_IA8: rows = cols = 4; break;
    case GX_TF_C8:
        if (!data->stage && !data->menu) OSPanic(__FILE__, __LINE__, "indexed title texture");
        rows = 4;
        break;
    default: OSPanic(__FILE__, __LINE__, "model texture format");
    }
    require_range(a, image->image_ptr, ((image->width + cols - 1) / cols) *
                  ((image->height + rows - 1) / rows) * (image->format == GX_TF_RGBA8 ? 64 : 32));
}

static void light_path(HSD_Archive* a, HSD_Joint* joint)
{
    require_range(a, joint, sizeof(*joint));
    swap_words(&joint->flags, 1);
    if (!(joint->flags & JOBJ_SPLINE) || joint->class_name || joint->child ||
        joint->next || joint->mtx || joint->robjdesc)
        OSPanic(__FILE__, __LINE__, "unsupported light joint");
    swap_words(&joint->rotation, 9);
    HSD_Spline* path = joint->u.spline;
    require_range(a, path, sizeof(*path));
    path->numcv = __builtin_bswap16(path->numcv);
    if (path->type || path->numcv < 2 || path->segPoly)
        OSPanic(__FILE__, __LINE__, "unsupported light spline");
    swap_words(&path->tension, 1);
    swap_words(&path->totalLength, 1);
    require_range(a, path->cv, path->numcv * sizeof(*path->cv));
    require_range(a, path->segLength, path->numcv * sizeof(*path->segLength));
    swap_words(path->cv, path->numcv * 3);
    swap_words(path->segLength, path->numcv);
    for (int i = 1; i < path->numcv; ++i)
        if (!(path->segLength[i] > path->segLength[i - 1]))
            OSPanic(__FILE__, __LINE__, "light path segment");
}

static void animation_tracks(HSD_Archive* a, unsigned* tracks, HSD_AObjDesc* anim, bool position, unsigned limit)
{
    if (!anim) return;
    require_range(a, anim, sizeof(*anim));
    swap_words(&anim->flags, 2);
    if (anim->obj_id) {
        if (!position) OSPanic(__FILE__, __LINE__, "unexpected track binding");
        light_path(a, (HSD_Joint*)anim->obj_id);
    }
    for (HSD_FObjDesc* f = anim->fobjdesc; f; f = f->next) {
        require_range(a, f, sizeof(*f));
        swap_words(&f->length, 2);
        if (++*tracks > limit || !f->length) OSPanic(__FILE__, __LINE__, "animation keys");
        require_range(a, f->ad, f->length);
    }
}

static void scene_polygon(HSD_Archive* a, struct ModelData* data, HSD_PObjDesc* p);

static void scene_palette(HSD_Archive* a, struct ModelData* data, HSD_TlutDesc* lut)
{
    require_range(a, lut, sizeof(*lut));
    if (!first_reference(data->palettes, ARRAY_SIZE(data->palettes), lut)) return;
    swap_words(&lut->fmt, 2);
    lut->n_entries = __builtin_bswap16(lut->n_entries);
    require_range(a, lut->lut, lut->n_entries * 2);
}

static void scene_material(HSD_Archive* a, struct ModelData* data, HSD_MObjDesc* m)
{
    require_range(a, m->mat, sizeof(*m->mat));
    if (m->pedesc) require_range(a, m->pedesc, sizeof(*m->pedesc));
    swap_words(&m->rendermode, 1);
    swap_words(&m->mat->alpha, 2);
    for (HSD_TObjDesc* t = m->texdesc; t; t = t->next) {
        require_range(a, t, sizeof(*t));
        if (t->class_name) OSPanic(__FILE__, __LINE__, "scene texture");
        if (t->lod) {
            require_range(a, t->lod, sizeof(*t->lod));
            swap_words(&t->lod->minFilt, 2);
            if ((data->menu != CharacterSelect && data->menu != TrophyLottery) ||
                (t->lod->minFilt != GX_LINEAR && !(data->prize_materials && t->lod->minFilt == GX_NEAR)) ||
                t->lod->LODBias)
                OSPanic(__FILE__, __LINE__, "unexpected texture LOD");
        }
        swap_words(&t->id, 13);
        swap_words(&t->blend_flags, 3);
        if (t->tev) {
            require_range(a, t->tev, sizeof(*t->tev));
            swap_words(&t->tev->active, 1);
        }
        model_image(a, data, t->imagedesc);
        HSD_TlutDesc* palette = t->tlutdesc;
        if (!!palette != (t->imagedesc->format == GX_TF_C8 || t->imagedesc->format == GX_TF_C4))
            OSPanic(__FILE__, __LINE__, "model palette mismatch");
        if (palette) {
            scene_palette(a, data, palette);
            if (data->stage && (palette->n_entries != 256 || palette->fmt != GX_TL_RGB565))
                OSPanic(__FILE__, __LINE__, "stage palette");
        }
    }
}

enum { MaxPrizeDraws = 293 }; // TyBayone.dat

static void model_draw(HSD_Archive* a, struct ModelData* data, HSD_DObjDesc* d)
{
    require_range(a, d, sizeof(*d));
    HSD_MObjDesc* m = d->mobjdesc;
    HSD_PObjDesc* p = d->pobjdesc;
    require_range(a, m, sizeof(*m));
    require_range(a, p, sizeof(*p));
    unsigned limit = data->prize_materials ? MaxPrizeDraws :
                     data->menu == CharacterSelect ? 409 : data->menu ? 183 : 34;
    if (++data->draws > limit || d->class_name || m->class_name || m->renderdesc ||
        p->class_name || (!data->menu && (p->next || p->u.joint)))
        OSPanic(__FILE__, __LINE__, "title draw layout");
    if (!data->prize_materials || first_reference(data->prize_materials, MaxPrizeDraws, m))
        scene_material(a, data, m);
    for (; p; p = p->next) scene_polygon(a, data, p);
    if (data->stage)
        for (HSD_TObjDesc* t = m->texdesc; t; t = t->next)
            model_texture(t->imagedesc, t, true);
}

static void scene_polygon(HSD_Archive* a, struct ModelData* data, HSD_PObjDesc* p)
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
    title_mesh(a, p, data->menu == SharedMenu ? data->joints <= 102 :
               !data->menu && !data->stage && data->joints > 31);
}

static void stage_joints(HSD_Archive* a, struct ModelData* data, HSD_Joint* j)
{
    for (; j; j = j->next) {
        require_range(a, j, sizeof(*j));
        swap_words(&j->flags, 1);
        if (++data->joints > 64 || j->class_name || j->mtx || j->robjdesc ||
            (j->flags & (JOBJ_SPLINE | JOBJ_PTCL)))
            OSPanic(__FILE__, __LINE__, "unsupported stage joint");
        swap_words(&j->rotation, 9);
        for (HSD_DObjDesc* d = j->u.dobjdesc; d; d = d->next) model_draw(a, data, d);
        stage_joints(a, data, j->child);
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
            animation_tracks(a, &data->tracks, mat->aobjdesc, false, 175);
            for (HSD_TexAnim* tex = mat->texanim; tex; tex = tex->next) {
                require_range(a, tex, sizeof(*tex));
                swap_words(&tex->id, 1);
                if (tex->imagetbl || tex->tluttbl || tex->n_imagetbl || tex->n_tluttbl || tex->next)
                    OSPanic(__FILE__, __LINE__, "unsupported stage texture keys");
                animation_tracks(a, &data->tracks, tex->aobjdesc, false, 175);
            }
        }
        stage_material_tracks(a, data, node->child, remaining);
    }
}

void vita_stage_model(UnkArchiveStruct* slot, int id)
{
    struct ModelData data = { .stage = true };
    struct UnkStageDat_x8_t* obj = &slot->unk4->unk8[id];
    stage_joints(slot->unk0, &data, obj->joint);
    if (obj->matanims) {
        require_range(slot->unk0, obj->matanims, sizeof(*obj->matanims));
        unsigned remaining = data.joints;
        stage_material_tracks(slot->unk0, &data, obj->matanims[0], &remaining);
    }
}

static void title_joints(HSD_Archive* a, struct ModelData* data, HSD_Joint* j,
                         HSD_AnimJoint* anim, HSD_MatAnimJoint* mat, HSD_ShapeAnimJoint* shape)
{
    int css = data->menu == CharacterSelect;
    for (; j; j = j->next, anim = anim ? anim->next : NULL,
         mat = mat ? mat->next : NULL, shape = shape ? shape->next : NULL) {
        require_range(a, j, sizeof(*j));
        int optional = css || data->menu == TrophyLottery;
        if (anim || !optional) require_range(a, anim, sizeof(*anim));
        if (mat || !optional) require_range(a, mat, sizeof(*mat));
        if (shape || !optional) require_range(a, shape, sizeof(*shape));
        if (++data->joints > (css ? 305 : data->menu ? 292 : 37) || (!data->menu && j->mtx) || j->class_name || j->robjdesc || (anim && anim->robj_anim))
            OSPanic(__FILE__, __LINE__, "title hierarchy");
        if (j->mtx) {
            require_range(a, j->mtx, sizeof(Mtx));
            swap_words(j->mtx, 12);
        }
        swap_words(&j->flags, 1);
        swap_words(&j->rotation, 9);
        unsigned limit = data->menu ? 2048 : 175;
        if (anim) {
            swap_words(&anim->flags, 1);
            animation_tracks(a, &data->tracks, anim->aobjdesc, false, limit);
        }
        HSD_MatAnim* m = mat ? mat->matanim : NULL;
        for (HSD_DObjDesc* d = j->u.dobjdesc; d; d = d->next) {
            model_draw(a, data, d);
            if (optional && !mat) continue;
            require_range(a, m, sizeof(*m));
            if (m->renderanim) OSPanic(__FILE__, __LINE__, "title render animation");
            animation_tracks(a, &data->tracks, m->aobjdesc, false, limit);
            if (!data->menu) {
                for (HSD_TObjDesc* tex = d->mobjdesc->texdesc; tex; tex = tex->next)
                    model_texture(tex->imagedesc, tex, false);
            }
            for (HSD_TexAnim* t = m->texanim; t; t = t->next) {
                require_range(a, t, sizeof(*t));
                swap_words(&t->id, 1);
                t->n_imagetbl = __builtin_bswap16(t->n_imagetbl);
                t->n_tluttbl = __builtin_bswap16(t->n_tluttbl);
                if (css && t->n_tluttbl && t->n_tluttbl == t->n_imagetbl) {
                    require_range(a, t->tluttbl, t->n_tluttbl * sizeof(*t->tluttbl));
                    for (unsigned i = 0; i < t->n_tluttbl; ++i) scene_palette(a, data, t->tluttbl[i]);
                } else if (t->tluttbl || t->n_tluttbl)
                    OSPanic(__FILE__, __LINE__, "unexpected palette animation");
                if (t->n_imagetbl > (css ? 129 : data->menu ? 58 : 30))
                    OSPanic(__FILE__, __LINE__, "title image table");
                animation_tracks(a, &data->tracks, t->aobjdesc, false, limit);
                if (t->n_imagetbl) require_range(a, t->imagetbl, t->n_imagetbl * sizeof(*t->imagetbl));
                HSD_TObjDesc* tex = d->mobjdesc->texdesc;
                while (tex && tex->id != t->id) tex = tex->next;
                if (!tex) OSPanic(__FILE__, __LINE__, "title texture track");
                for (unsigned i = 0; i < t->n_imagetbl; ++i) {
                    model_image(a, data, t->imagetbl[i]);
                    if (css) continue;
                    if (data->menu) menu_queue_texture(t->imagetbl[i], tex);
                    else model_texture(t->imagetbl[i], tex, false);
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

const void* css_ready_backdrop;

static void css_scene(HSD_Archive* a, struct MnSelectChrDataTable* table)
{
    if (a->header.file_size != 3811401 || a->header.data_size != 0x397c24)
        OSPanic(__FILE__, __LINE__, "unexpected character select revision");
    require_range(a, table, sizeof(*table));
    perspective(a, (HSD_CameraDescPerspective*)table->cam);
    HSD_FogDesc* fog = table->fog;
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    if (fog->type != GX_FOG_LIN || fog->fogadjdesc)
        OSPanic(__FILE__, __LINE__, "character select fog");
    HSD_LightDesc* lights[] = {table->light0, table->light1};
    for (unsigned i = 0; i < ARRAY_SIZE(lights); ++i) {
        HSD_LightDesc* light = lights[i];
        require_range(a, light, sizeof(*light));
        light->flags = __builtin_bswap16(light->flags);
        if (light->flags != (i ? 4 : 0xD) || light->next || light->interest || light->attnflags)
            OSPanic(__FILE__, __LINE__, "character select light");
    }
    require_range(a, lights[0]->position, sizeof(*lights[0]->position));
    require_range(a, lights[0]->u.shininess, sizeof(float));
    swap_words(&lights[0]->position->pos, 3);
    swap_words(lights[0]->u.shininess, 1);
    MnSelectChrModels* m = &table->models;
    StaticModelDesc* models[] = {&m->background, &m->hand, &m->token, &m->menu,
        &m->press_start, &m->debug_camera, &m->regend_menu, &m->regend_options, &m->door};
    menu_active = CharacterSelect;
    struct ModelData data = { .menu = CharacterSelect };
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

static void menu_lights(HSD_Archive* a, const char* symbol, unsigned ambient, unsigned count, unsigned type)
{
    LightList** lights = HSD_ArchiveGetPublicAddress(a, symbol);
    require_range(a, lights, (count + 1) * sizeof(*lights));
    if (lights[count]) OSPanic(__FILE__, __LINE__, "menu light count");
    for (unsigned i = 0; i < count; ++i) {
        require_range(a, lights[i], sizeof(*lights[i]));
        HSD_LightDesc* light = lights[i]->desc;
        require_range(a, light, sizeof(*light));
        light->flags = __builtin_bswap16(light->flags);
        if (light->flags != (i ? type : ambient) || light->attnflags || light->next)
            OSPanic(__FILE__, __LINE__, "menu lights");
        if (i) {
            require_range(a, light->position, sizeof(*light->position));
            swap_words(&light->position->pos, 3);
            if ((type & LOBJ_TYPE_MASK) == LOBJ_INFINITE) {
                require_range(a, light->u.shininess, sizeof(float));
                swap_words(light->u.shininess, 1);
            } else {
                require_range(a, light->u.point, sizeof(*light->u.point));
                swap_words(light->u.point, 3);
            }
        }
    }
}

static void lottery_scene(HSD_Archive* a, HSD_CameraDescPerspective* camera)
{
    if (a->header.file_size != 222593 || a->header.data_size != 217188)
        OSPanic(__FILE__, __LINE__, "unexpected Lottery archive");
    perspective(a, camera);
    menu_lights(a, "ScMenFigure_scene_lights", 4, 3, 0xE);
    menu_active = TrophyLottery;
    struct ModelData data = { .menu = TrophyLottery };
#define PON_TREE(name) title_joints(a, &data, \
    HSD_ArchiveGetPublicAddress(a, "ToyFigurePon" name "_Top_joint"), \
    HSD_ArchiveGetPublicAddress(a, "ToyFigurePon" name "_Top_animjoint"), \
    HSD_ArchiveGetPublicAddress(a, "ToyFigurePon" name "_Top_matanim_joint"), NULL)
    PON_TREE("Bet");
    PON_TREE("Bg");
    PON_TREE("Coin");
    PON_TREE("Lever");
    PON_TREE("Nget");
    PON_TREE("Nm");
    PON_TREE("Panel");
    PON_TREE("Par");
#undef PON_TREE
    if (data.joints != 48 || data.draws != 62 || data.images != 53)
        OSPanic(__FILE__, __LINE__, "incomplete Lottery archive");
}

static void menu_scene(HSD_Archive* a, HSD_CameraDescPerspective* camera)
{
    if (a->header.file_size != 2155311 || a->header.data_size != 2100440)
        OSPanic(__FILE__, __LINE__, "unexpected menu revision");
    perspective(a, camera);
    HSD_FogDesc* fog = HSD_ArchiveGetPublicAddress(a, "ScMenMain_fog");
    require_range(a, fog, sizeof(*fog));
    swap_words(&fog->type, 1);
    swap_words(&fog->start, 2);
    menu_lights(a, "ScMenMain_scene_lights", 0x24, 3, 0xE);
    menu_active = SharedMenu;
    struct ModelData data = { .menu = SharedMenu };
#define MENU_TREE(name) title_joints(a, &data, \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_joint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_animjoint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_matanim_joint"), \
    HSD_ArchiveGetPublicAddress(a, "MenMain" name "_Top_shapeanim_joint"))
    MENU_TREE("Back");
    MENU_TREE("Panel");
    MENU_TREE("ConTop");
    MENU_TREE("Cursor");
    MENU_TREE("ConKm");
    MENU_TREE("ConEv");
    MENU_TREE("MarkEv");
    if (data.joints != 287 || data.draws != 181 || data.images != 361)
        OSPanic(__FILE__, __LINE__, "incomplete menu archive");
    MENU_TREE("ConGa");
    MENU_TREE("CursorGa");
#undef MENU_TREE
    if (data.joints != 292 || data.draws != 183 || data.images != 365)
        OSPanic(__FILE__, __LINE__, "incomplete Archives models %u", data.images);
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
    unsigned retained = title_bind_images(archive);
    if (title_return.start) title_return.cached_images = retained;
    struct ModelData data = { 0 };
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
// The nested offsets are relative to the particle banks, not HSD relocations.
// Leave them relative for psInitDataBankLocate, and leave bytecode untouched.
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
        tex[0] > archive->header.data_size / 4 ||
        (bank != 30 && (cmd[2] != (bank ? 5 : 592) || tex[0] != (bank ? 1 : 36))))
        OSPanic(__FILE__, __LINE__, "unexpected demo effect bank");
    require_range(archive, cmd + 3, cmd[2] * 4);
    swap_words(cmd + 3, cmd[2]);
    unsigned end = (uintptr_t)tex - (uintptr_t)cmd;
    unsigned previous = (3 + cmd[2]) * 4;
    for (unsigned i = 0; i < cmd[2]; ++i) {
        u32 offset = cmd[3 + i];
        if (offset < previous || offset >= end || end - offset < sizeof(HSD_PSCmdList))
            OSPanic(__FILE__, __LINE__, "particle command range");
        HSD_PSCmdList* list = (void*)((u8*)cmd + offset);
        require_range(archive, list, sizeof(*list));
        list->type = __builtin_bswap16(list->type);
        list->texGroup = __builtin_bswap16(list->texGroup);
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
        if (group->palnum || group->palflag || group->fmt > 9 || !group->num ||
            group->num > (end - offset - 24) / 4)
            OSPanic(__FILE__, __LINE__, "unexpected particle texture group");
        unsigned count = group->num * (group->fmt >= 8 ? 2 : 1);
        require_range(archive, group->texTable, count * 4);
        swap_words(group->texTable, count);
        u32* offsets = (u32*)((u8*)group + offsetof(HSD_PSTexGroup, texTable));
        for (unsigned j = 0; j < count; ++j)
            if (offsets[j] >= end)
                OSPanic(__FILE__, __LINE__, "particle image offset");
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

void vita_stage_environment(UnkArchiveStruct* slot, StageCallbacks* callbacks)
{
    HSD_Archive* a = slot->unk0;
    UnkStageDat* map = slot->unk4;
    unsigned tracks = 0;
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
        if (fog->fogadjdesc || fog->type != GX_FOG_LIN || !(fog->end > fog->start))
            OSPanic(__FILE__, __LINE__, "stage fog");
    }
    if (map->unk1C < 0 || (unsigned)map->unk1C > a->header.data_size / sizeof(LightOverrideEntry))
        OSPanic(__FILE__, __LINE__, "stage light override count");
    if (map->unk1C) require_range(a, map->unk18, map->unk1C * sizeof(LightOverrideEntry));
    for (unsigned i = 0; ; ++i) {
        require_range(a, lights, (i + 1) * sizeof(*lights));
        LightList* entry = lights[i];
        if (!entry) break;
        require_range(a, entry, sizeof(*entry));
        HSD_LightDesc* light = entry->desc;
        require_range(a, light, sizeof(*light));
        swap_halves(&light->flags, 2);
        if (light->next || light->class_name || light->attnflags || light->interest ||
            (light->flags != 4 && light->flags != 13 && light->flags != 14))
            OSPanic(__FILE__, __LINE__, "stage light");
        if (light->position) {
            require_range(a, light->position, sizeof(*light->position));
            swap_words(&light->position->pos, 3);
            unsigned words = light->flags == 14 ? 3 : 1;
            require_range(a, light->u.p, words * 4);
            swap_words(light->u.p, words);
        }
        if (!entry->anims) continue;
        require_range(a, entry->anims, sizeof(*entry->anims));
        HSD_LightAnim* anim = entry->anims[0];
        if (!anim) continue;
        require_range(a, anim, sizeof(*anim));
        if (anim->next || anim->interest_anim)
            OSPanic(__FILE__, __LINE__, "stage light animation");
        animation_tracks(a, &tracks, anim->aobjdesc, false, 175);
        if (anim->position_anim) {
            require_range(a, anim->position_anim, sizeof(*anim->position_anim));
            animation_tracks(a, &tracks, anim->position_anim->aobjdesc, true, 175);
        }
    }
}

static void stage_archive(HSD_Archive* archive, UnkStageDat* map)
{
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
#endif

void vita_notice_camera(HSD_Archive* archive)
{
#ifdef DIRECT_NOTICE
    if (HSD_ArchiveGetPublicAddress(archive, "ScToyLightMaster0_scene_lights")) {
        if (archive->header.file_size != 37745 || archive->header.data_size != 36244)
            OSPanic(__FILE__, __LINE__, "unexpected trophy lights revision");
        menu_lights(archive, "ScToyLightMaster0_scene_lights", 4, 4, 0xD);
        return;
    }
    HSD_Joint* stand = HSD_ArchiveGetPublicAddress(archive, "ToyStandModel_TopN_joint");
    if (stand) {
        if (archive->header.file_size != 84069 || archive->header.data_size != 83520)
            OSPanic(__FILE__, __LINE__, "unexpected trophy stand revision");
        struct ModelData data = { .menu = TrophyLottery };
        title_joints(archive, &data, stand, NULL, NULL, NULL);
        const char* actions[] = {"ToyStandModel_TopN_ACTION_action1_matanim_joint",
                                 "ToyStandModel_TopN_ACTION_action2_matanim_joint"};
        for (unsigned i = 0; i < ARRAY_SIZE(actions); ++i) {
            HSD_MatAnimJoint* mat = HSD_ArchiveGetPublicAddress(archive, actions[i]);
            for (unsigned j = 0; j < data.joints; ++j) {
                require_range(archive, mat, sizeof(*mat));
                if (mat->matanim) {
                    require_range(archive, mat->matanim, sizeof(*mat->matanim));
                    animation_tracks(archive, &data.tracks, mat->matanim->aobjdesc, false, 2048);
                }
                // Both stand actions end in two sibling joints, not a chain.
                mat = mat->child ? mat->child : mat->next;
            }
            if (mat) OSPanic(__FILE__, __LINE__, "extra trophy stand animation");
        }
        if (data.joints != 5 || data.draws != 1 || data.tracks != 2)
            OSPanic(__FILE__, __LINE__, "incomplete trophy stand");
        return;
    }
    if (menu_active == TrophyLottery && archive->header.nb_public == 1) {
        const char* name = archive->symbols + archive->public_info[0].symbol;
        if (!strncmp(name, "Toy", 3) && strstr(name, "_joint")) {
            void* materials[MaxPrizeDraws] = {0};
            struct ModelData data = { .menu = TrophyLottery, .prize_materials = materials };
            title_joints(archive, &data, HSD_ArchiveGetPublicAddress(archive, name), NULL, NULL, NULL);
            if (!data.joints || !data.draws) OSPanic(__FILE__, __LINE__, "empty trophy model");
            return;
        }
    }
    TrophyData* models = HSD_ArchiveGetPublicAddress(archive, "tyInitModelTbl");
    HSD_CameraDescPerspective* figure = HSD_ArchiveGetPublicAddress(archive, "ScMenFigure_cam_int1_camera");
    if (figure && HSD_ArchiveGetPublicAddress(archive, "ToyFigurePonPanel_Top_joint")) {
        lottery_scene(archive, figure);
        return;
    }
    if (models) {
        trophy_metadata(archive, models);
        return;
    }
    ToyModelFile* files = HSD_ArchiveGetPublicAddress(archive, "tyModelFileTbl");
    if (files) {
        trophy_files(archive, files);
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
        return;
    }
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
    struct MnSelectChrDataTable* css = HSD_ArchiveGetPublicAddress(archive, "MnSelectChrDataTable");
    if (css) {
        css_scene(archive, css);
        return;
    }
    HSD_CameraDescPerspective* menu_camera = HSD_ArchiveGetPublicAddress(archive, "ScMenMain_cam_int1_camera");
    if (menu_camera) {
        // MnExtAll shares this camera symbol but only Rules and Name Entry use it.
        if (menu_active == CharacterSelect && archive->header.file_size == 1315321 &&
            archive->header.data_size == 1284152) return;
        menu_archive_start = sceKernelGetProcessTimeWide();
        menu_scene(archive, menu_camera);
        menu_archive_us = sceKernelGetProcessTimeWide() - menu_archive_start;
        return;
    }
#endif
    HSD_CameraDescPerspective* title = HSD_ArchiveGetPublicAddress(archive, "ScTitle_cam_int1_camera");
    if (title) {
#ifdef DIRECT_NOTICE
        uint64_t before = sceKernelGetProcessTimeWide();
        if (title_return.start) title_return.archive_at = before - title_return.start;
#endif
        title_scene(archive, title);
#ifdef DIRECT_NOTICE
        if (title_return.start) title_return.archive += sceKernelGetProcessTimeWide() - before;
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
