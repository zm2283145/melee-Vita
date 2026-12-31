#include "notice.h"
#include "audio_startup.h"
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/cobj.h>
#include <sysdolphin/baselib/displayfunc.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/sislib_font.h>
#include <sysdolphin/baselib/sobjlib.h>
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/os.h>
#include <dolphin/dvd.h>
#include <turbojpeg.h>
#ifdef VITA_REGULAR_ENDING
#include <melee/lb/lbfile.h>
#include <stdlib.h>
#endif
#include "jpeg_hw.h"
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
#include <dolphin/vi.h>
#include <psp2/display.h>
#include <vita2d.h>
#include <string.h>
#include "display_copy.h"
#include "texture_swizzle.h"

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
int draw_overlay(uint64_t now);
static HSD_Fog* world_fog;
static HSD_LObj* world_lights;
uint64_t menu_archive_start, menu_first_draw, menu_title_end;

// The stock notice has 13 polygons. Convert the indexed DAT streams once,
// before HSD loads the objects; the renderer never walks a command stream.
typedef struct {
    Vec3 pos;
    float u, v;
    GXColor color;
    unsigned joint;
} Point;

typedef struct {
    const void* key;
    Point points[160];
    struct { unsigned first, count; SceGxmPrimitiveType type; } parts[24];
    unsigned count, parts_used;
} Mesh;

static Mesh meshes[13];
static unsigned loaded, materials, objects, glyphs, frames;
static struct { HSD_ImageDesc* source; unsigned mode; vita2d_texture* image; } textures[16];
static float scale_x, scale_y;
static vita2d_texture* atlas;
// Stadium's Japanese SIS table alone references glyph 0x12d.
enum {
    ExtraGlyphs = 320,
    AtlasHeight = 36 * ((COUNT(HSD_SisLib_FontAtlas) + ExtraGlyphs + 15) / 16)
};
static struct {
    const u8* images;
    unsigned count;
    unsigned slots[ExtraGlyphs];
} fonts[5];
static unsigned extra_used;
static vita2d_texture_vertex* batch;
static unsigned used, tint;
static uint64_t started, panel_time;

static unsigned word(const u8* p) { return p[0] * 256 + p[1]; }

void notice_mesh(HSD_Archive* a, HSD_PObjDesc* poly)
{
    CHECK(loaded < COUNT(meshes));
    Mesh* mesh = &meshes[loaded++];
    const u8* p = mesh->key = poly->display;
    const u8* end = p + poly->n_display * 32;
    while (p < end) {
        unsigned primitive = *p++;
        if (!primitive) continue;
        CHECK((primitive == 0x98 || primitive == 0x90) && end - p >= 2);
        unsigned n = word(p);
        p += 2;
        CHECK(n >= 3 && n <= COUNT(mesh->points) - mesh->count && mesh->parts_used < COUNT(mesh->parts));
        unsigned part = mesh->parts_used++;
        mesh->parts[part].first = mesh->count;
        mesh->parts[part].count = n;
        mesh->parts[part].type = primitive == 0x98 ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP : SCE_GXM_PRIMITIVE_TRIANGLES;
        while (n--) {
            Point* v = &mesh->points[mesh->count++];
            for (HSD_VtxDescList* attr = poly->verts; attr->attr != GX_VA_NULL; ++attr) {
                CHECK(p < end);
                if (attr->attr_type == GX_DIRECT) {
                    if (attr->attr == GX_VA_PNMTXIDX) {
                        CHECK(*p % 3 == 0 && *p < 12);
                        v->joint = *p++ / 3;
                    } else {
                        CHECK(attr->attr == GX_VA_CLR0 && attr->comp_type == GX_RGBA4 && end - p >= 2);
                        v->color = (GXColor){(p[0] >> 4)*17, (p[0]&15)*17, (p[1] >> 4)*17, (p[1]&15)*17};
                        p += 2;
                    }
                    continue;
                }
                CHECK(attr->attr_type == GX_INDEX8 && attr->frac < 24);
                size_t off = (uintptr_t)attr->vertex - (uintptr_t)a->data;
                CHECK(off < a->header.data_size && (*p + 1u) * attr->stride <= a->header.data_size - off);
                const u8* src = (const u8*)attr->vertex + *p++ * attr->stride;
                float unit = 1.0f / (1u << attr->frac);
                if (attr->attr == GX_VA_POS) {
                    CHECK(attr->stride == 6 && attr->comp_type == GX_S16);
                    v->pos = (Vec3){(s16)word(src)*unit, (s16)word(src+2)*unit, (s16)word(src+4)*unit};
                } else if (attr->attr == GX_VA_TEX0) {
                    CHECK(attr->stride == 4 && attr->comp_type == GX_U16);
                    v->u = word(src)*unit;
                    v->v = word(src+2)*unit;
                } else {
                    CHECK(attr->attr == GX_VA_CLR0 && attr->stride == 4 && attr->comp_type == GX_RGBA8);
                    memcpy(&v->color, src, 4);
                }
            }
        }
    }
    CHECK(mesh->count);
}

static unsigned intensity(const u8* data, unsigned w, unsigned x, unsigned y)
{
    unsigned tile = (y / 8 * ((w + 7) / 8) + x / 8) * 32;
    u8 pair = data[tile + (y & 7) * 4 + (x & 7) / 2];
    return (x & 1 ? pair & 15 : pair >> 4) * 17;
}

static unsigned texture_mode(HSD_TObj* t)
{
    return (t->wrap_s == GX_MIRROR) | (!!tobj_alphamap(t) << 1) |
           (!!t->tev << 2) | ((t->tev && (t->tev->active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV)) << 3);
}

static unsigned texture_index(HSD_TObj* t)
{
    unsigned mode = texture_mode(t);
    for (unsigned i = 0; i < materials; ++i)
        if (textures[i].source == t->imagedesc && textures[i].mode == mode) return i;
    return materials;
}

static vita2d_texture* mark_texture;

static void card_material(HSD_MObj* m)
{
    HSD_TObj* t = m->tobj;
    if (!t) return;
    CHECK(!t->next && tobj_colormap(t) == TEX_COLORMAP_MODULATE);
    CHECK(tobj_alphamap(t) == TEX_ALPHAMAP_MODULATE || !tobj_alphamap(t));
    HSD_ImageDesc* im = t->imagedesc;
    int mirror = t->wrap_s == GX_MIRROR && t->wrap_t == GX_MIRROR;
    CHECK(mirror || (t->wrap_s == GX_CLAMP && t->wrap_t == GX_CLAMP));
    HSD_TOBJ_METHOD(t)->make_mtx(t);
    if (texture_index(t) < materials) return;
    CHECK(materials < COUNT(textures));
    unsigned w = im->width, h = im->height;
    vita2d_texture* image = vita2d_create_empty_texture(w, h);
    CHECK(image && vita2d_texture_get_stride(image) == w * 4);
    unsigned* pixels = vita2d_texture_get_datap(image);
    if (mirror) {
        CHECK(melee_vita_swizzle_supported(w, h));
        CHECK(!sceGxmTextureInitSwizzled(&image->gxm_tex, pixels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, w, h, 0));
        CHECK(!sceGxmTextureSetUAddrMode(&image->gxm_tex, SCE_GXM_TEXTURE_ADDR_MIRROR));
        CHECK(!sceGxmTextureSetVAddrMode(&image->gxm_tex, SCE_GXM_TEXTURE_ADDR_MIRROR));
    }
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            unsigned i = intensity(im->image_ptr, w, x, y);
            unsigned rgb = t->tev ? 255 : i;
            unsigned alpha = tobj_alphamap(t) ? i : 255;
            if (t->tev && (t->tev->active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV)) alpha = 255 - i;
            pixels[mirror ? melee_vita_swizzle_index(x,y,w,h) : y*w+x] = RGBA8(rgb,rgb,rgb,alpha);
        }
    }
    vita2d_texture_set_filters(image, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    textures[materials].source = im;
    textures[materials].mode = texture_mode(t);
    textures[materials++].image = image;
}

void notice_material(HSD_MObj* m)
{
    // HSD also compiles fighter materials when an animated texture changes.
    // Only the notice and window archives register meshes with this renderer.
    if (loaded && !mark_texture && !menu_active) card_material(m);
}

static bool stadium_pending;

bool stadium_frame_pending(void)
{
    return stadium_pending;
}

void defer_stadium_frame(void)
{
    CHECK(!stadium_pending);
    stadium_pending = true;
}

// The piped match path has already waited for the frame it reuses.
void release_stadium_frame(void)
{
    stadium_pending = false;
}

void retire_stadium_frame(void)
{
    if (!stadium_pending) return;
    PASS_START(wait);
    vita2d_wait_rendering_done();
    PASS_END(wait, slot_wait);
#ifdef MANUAL_VS_HARDWARE
    ++manual_times.slot_reuses;
#endif
    stadium_pending = false;
}

static void upload_glyph(unsigned i, const u8* image)
{
    retire_stadium_frame();
    unsigned* pixels = vita2d_texture_get_datap(atlas);
    for (int y = 0; y < 36; ++y) {
        for (int x = 0; x < 36; ++x) {
            unsigned a = intensity(image, 32, x < 2 ? 0 : x > 33 ? 31 : x - 2,
                                   y < 2 ? 0 : y > 33 ? 31 : y - 2);
            pixels[(i/16*36+y)*576+i%16*36+x] = RGBA8(255,255,255,a);
        }
    }
}

void notice_font(unsigned font, HSD_Archive* archive, const u8* images)
{
    CHECK(font < COUNT(fonts));
    size_t offset = (uintptr_t)images - (uintptr_t)archive->data;
    CHECK(offset <= archive->header.data_size);
    fonts[font] = (typeof(fonts[0])){images, (archive->header.data_size - offset) / sizeof(TextGlyphTexture)};
}

unsigned notice_external_glyph(unsigned font, unsigned index)
{
    CHECK(font < COUNT(fonts) && index < fonts[font].count && index < ExtraGlyphs);
    unsigned* slot = &fonts[font].slots[index];
    if (!*slot) {
        CHECK(extra_used < ExtraGlyphs);
        *slot = COUNT(HSD_SisLib_FontAtlas) + extra_used++;
        upload_glyph(*slot, fonts[font].images + index * sizeof(TextGlyphTexture));
    }
    return *slot;
}

void notice_init(void)
{
#ifdef STOCK_CALLBACKS
    CHECK(vita2d_init_advanced(12 * 1024 * 1024));
#else
    CHECK(vita2d_init_advanced(4 * 1024 * 1024));
#endif
    vita2d_set_clear_color(RGBA8(0,0,0,255));
    atlas = vita2d_create_empty_texture(576, AtlasHeight);
    CHECK(atlas && vita2d_texture_get_stride(atlas) == 576 * 4);
    for (unsigned i = 0; i < COUNT(HSD_SisLib_FontAtlas); ++i)
        upload_glyph(i, HSD_SisLib_FontAtlas[i].data);
    vita2d_texture_set_filters(atlas, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void notice_camera(Mtx44 p)
{
    CHECK((p[3][2] == -1 && p[3][3] == 0) || p[3][3] == 1);
    // The results scene activates separate portrait and winner cameras in one frame.
    if (menu_active == ResultsPanel || menu_active == ClassicPanel) notice_begin_hud_camera();
    scale_x = PanelHalfWidth * p[0][0];
    scale_y = -272 * p[1][1];
}

static void project(Mtx m, Vec3 point, float* x, float* y)
{
    Vec3 v;
    C_MTXMultVec(m, &point, &v);
#ifdef STOCK_CALLBACKS
    extern bool stock_text_pass;
    extern bool stock_hud_text(Vec3, float*, float*);
    if (stock_hud_text(v, x, y)) return;
    if (stock_text_pass || (menu_active == ClassicPanel &&
                            HSD_CObjGetCurrent()->projection_type == PROJ_ORTHO)) {
        // vita2d keeps its screen projection when drawing into the Stadium target.
        HSD_CObj* camera = HSD_CObjGetCurrent();
        CHECK(camera && camera->projection_type == PROJ_ORTHO);
        const struct HSD_CObj_projection_param_ortho* bounds = &camera->projection_param.ortho;
        CHECK(bounds->right > bounds->left && bounds->top > bounds->bottom);
        float width = stock_text_pass ? 960 : 2 * PanelHalfWidth;
        *x = 480 - width / 2 + (v.x - bounds->left) * width / (bounds->right - bounds->left);
        *y = (bounds->top - v.y) * 544 / (bounds->top - bounds->bottom);
        return;
    }
#endif
    CHECK(v.z < 0);
    *x = 480 + scale_x * v.x / -v.z;
    *y = 272 + scale_y * v.y / -v.z;
}

static void* vertices(unsigned size)
{
    void* p = vita2d_pool_memalign(size, 16);
    CHECK(p);
    return p;
}

static unsigned ink(GXColor c) { return RGBA8(c.r,c.g,c.b,c.a); }

void notice_draw_object(HSD_DObj* d, Mtx view, Mtx model)
{
    if (mark_texture) {
        title_draw_object(d, model, scale_x, scale_y);
        return;
    }
    HSD_PObj* p = d->pobj;
    HSD_MObj* m = d->mobj;
    HSD_TObj* t = m->tobj;
    unsigned i = 0;
    while (i < loaded && meshes[i].key != p->display) ++i;
    if (menu_active && i == loaded) {
        menu_draw_object(d, view, model, scale_x, scale_y, world_lights, world_fog);
        return;
    }
    CHECK(i < loaded && !p->next && m->mat);
    Mesh* mesh = &meshes[i];
    Mtx joints[4], node;
    unsigned count = 0;
    if ((p->flags & 0x3000) == POBJ_ENVELOPE) {
        MtxPtr right = _HSD_mkEnvelopeModelNodeMtx(HSD_JObjGetCurrent(), node);
        for (HSD_SList* l = p->u.envelope_list; l; l = l->next) {
            HSD_Envelope* e = l->data;
            CHECK(count < 4 && e && !e->next && e->weight == 1 && e->jobj);
            HSD_JObjSetupMatrix(e->jobj);
            Mtx tmp;
            MtxPtr world = e->jobj->mtx;
            if (right) {
                CHECK(e->jobj->envelopemtx);
                C_MTXConcat(world, e->jobj->envelopemtx, tmp);
                C_MTXConcat(tmp, right, tmp);
                world = tmp;
            }
            C_MTXConcat(view, world, joints[count++]);
        }
    } else {
        C_MTXCopy(model, joints[count++]);
    }
    GXColor c = m->mat->diffuse;
    c.a = m->mat->alpha * 255 + 0.5f;
    if (t) {
        if (menu_active && texture_index(t) == materials) card_material(m);
        i = texture_index(t);
        CHECK(i < materials);
        vita2d_texture_vertex* v = vertices(mesh->count * sizeof(*v));
        for (unsigned j = 0; j < mesh->count; ++j) {
            Point* pt = &mesh->points[j];
            CHECK(pt->joint < count);
            project(joints[pt->joint], pt->pos, &v[j].x, &v[j].y);
            v[j].z = 0;
            v[j].u = t->mtx[0][0]*pt->u + t->mtx[0][1]*pt->v + t->mtx[0][3];
            v[j].v = t->mtx[1][0]*pt->u + t->mtx[1][1]*pt->v + t->mtx[1][3];
        }
        for (unsigned j = 0; j < mesh->parts_used; ++j)
            vita2d_draw_array_textured(textures[i].image, mesh->parts[j].type,
                                       v + mesh->parts[j].first, mesh->parts[j].count, ink(c));
    } else {
        vita2d_color_vertex* v = vertices(mesh->count * sizeof(*v));
        for (unsigned j = 0; j < mesh->count; ++j) {
            Point* pt = &mesh->points[j];
            CHECK(pt->joint < count);
            project(joints[pt->joint], pt->pos, &v[j].x, &v[j].y);
            v[j].z = 0;
            v[j].color = ink(m->rendermode & RENDER_VERTEX ? pt->color : c);
        }
        for (unsigned j = 0; j < mesh->parts_used; ++j)
            vita2d_draw_array(mesh->parts[j].type, v + mesh->parts[j].first, mesh->parts[j].count);
    }
    ++objects;
}

void notice_background(Mtx view, GXColor color, float l, float t, float r, float b, float z)
{
    float x, y, x1, y1;
    project(view, (Vec3){l,t,z}, &x, &y);
    project(view, (Vec3){r,b,z}, &x1, &y1);
    vita2d_draw_rectangle(x, y, x1-x, y1-y, ink(color));
}

static bool text_clipped;

static void results_clip(int top, int bottom)
{
    vita2d_set_clip_rectangle(480 - PanelHalfWidth, top, 480 + PanelHalfWidth, bottom);
}

void results_fade(GXColor color)
{
    vita2d_draw_rectangle(480 - PanelHalfWidth, 0, 2 * PanelHalfWidth, 544, ink(color));
}

void notice_text_clip(HSD_CObj* camera, Vec3 top, Vec3 bottom)
{
    float x, y0, y1;
    Mtx view;
    HSD_CObjGetViewingMtx(camera, view);
    project(view, top, &x, &y0);
    project(view, bottom, &x, &y1);
    // fn_801749B8 masks the two edges differently in the 640x480 viewport.
    int first = (int)(y0 * (480.f / 544.f)) & 0xFFFC;
    int last = (int)(y1 * (480.f / 544.f)) & 0xFFDC;
    int left = 480 - PanelHalfWidth;
    int width = (0x27F * 2 * PanelHalfWidth + 320) / 640;
    vita2d_set_clip_rectangle(left, (first * 544 + 240) / 480,
                              left + width, (last * 544 + 240) / 480);
    text_clipped = true;
}

#ifdef VITA_REGULAR_ENDING
static bool staff_text;
static float staff_projection[16];

void classic_staff_clear(GXColor color)
{
    // The credits camera erases color only. A z=0 rectangle hides the tunnel.
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    notice_clear(color);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
}

void classic_staff_text(HSD_CObj* camera)
{
    CHECK(!used);
    staff_text = camera != NULL;
    if (!camera) return;
    float near_z = HSD_CObjGetNear(camera), far_z = HSD_CObjGetFar(camera);
    staff_projection[0] = scale_x / 480.f;
    staff_projection[5] = -scale_y / 272.f;
    staff_projection[10] = -far_z / (far_z - near_z);
    staff_projection[11] = -1;
    staff_projection[14] = near_z * staff_projection[10];
}
#endif

static void submit_text_batch(void)
{
#ifdef VITA_REGULAR_ENDING
    if (used && staff_text) {
        extern void demo_submit(const float*, const void*, unsigned, vita2d_texture*, GXColor, bool, bool);
        GXColor color;
        memcpy(&color, &tint, sizeof(color));
        demo_submit(staff_projection, batch, used, atlas, color, false, false);
    } else
#endif
    if (used) vita2d_draw_array_textured(atlas, SCE_GXM_PRIMITIVE_TRIANGLES, batch, used, tint);
    used = 0;
}

void notice_flush_text(void)
{
    submit_text_batch();
    if (text_clipped) {
        results_clip(0, 544);
        text_clipped = false;
    }
}

void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1)
{
    CHECK(glyph < COUNT(HSD_SisLib_FontAtlas) + extra_used);
    if (used && (ink(color) != tint || used == 6*128)) submit_text_batch();
    if (!used) {
        batch = vertices(6 * 128 * sizeof(*batch));
        tint = ink(color);
    }
    unsigned x = (glyph % 16)*36 + 2, y = (glyph / 16)*36 + 2;
    vita2d_texture_vertex* v = batch + used;
    for (unsigned i = 0; i < 4; ++i) {
        Vec3 point = {i & 1 ? r : l, i & 2 ? b : t, z};
#ifdef VITA_REGULAR_ENDING
        // Names fly through the near plane. Let GXM clip the triangles before division.
        if (staff_text) {
            Vec3 pos;
            C_MTXMultVec(view, &point, &pos);
            v[i].x = pos.x;
            v[i].y = pos.y;
            v[i].z = pos.z;
        } else
#endif
        {
            project(view, point, &v[i].x, &v[i].y);
            v[i].z = 0;
        }
        v[i].u = (x + 32*(i & 1 ? u1 : u0)) / 576;
        v[i].v = (y + 32*(i & 2 ? v1 : v0)) / AtlasHeight;
    }
    v[4] = v[2];
    v[5] = v[1];
    used += 6;
    ++glyphs;
}

// Lighting and fog apply to the world pass, not the movie quad.
static HSD_CObj* world_camera;

void notice_fog(HSD_CObj* camera, HSD_Fog* fog)
{
    CHECK(camera && (!fog || (fog->type == GX_FOG_LIN && fog->end > fog->start && !fog->fog_adj)));
    CHECK(!world_camera || world_camera == camera);
    world_camera = camera;
    world_fog = fog;
}

void notice_begin_hud_camera(void)
{
    world_camera = NULL;
    world_lights = NULL;
    world_fog = NULL;
}

void notice_lights(HSD_CObj* camera, HSD_LObj* lights)
{
    CHECK(camera && lights && (!world_camera || world_camera == camera));
    world_camera = camera;
    world_lights = lights;
}

static bool queued;
static unsigned bank, bank_frames, bank_floor;
static uint64_t bank_start;
static vita2d_texture* movie_frame;
static struct {
    unsigned wait, read, prepare, decode, upload, cpu, packets, skipped, superseded, repeated, unique;
} opening_times;

static void retire_frame(void)
{
    if (!queued) return;
    CHECK(!sceGxmDisplayQueueFinish());
    queued = false;
}

#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
static bool movie_playing;

bool manual_movie_active(void)
{
    return movie_playing;
}

static void finish_movie_audio(void)
{
    if (!movie_playing) return;
    movie_playing = false;
    manual_movie_finished();
}
#endif

#include "movie.inc"

#ifdef VITA_REGULAR_ENDING
static vita2d_texture* classic_still;

struct StillDecode {
    tjhandle handle;
    u8 *jpeg, *pixels;
    unsigned size;
    int stride, done;
};

static int decode_still(SceSize size, void* args)
{
    struct StillDecode* job = *(struct StillDecode**)args;
    int result = tjDecompress2(job->handle, job->jpeg, job->size, job->pixels,
                               560, job->stride, 416, TJPF_RGBA, TJFLAG_STOPONWARNING);
    __atomic_store_n(&job->done, 1, __ATOMIC_RELEASE);
    return result;
}

void classic_still_load(const char* path)
{
    void* source = NULL;
    size_t size = 0;
    lbFile_80016760(path, &source, &size);
    CHECK(!classic_still && source && size && size <= 1024 * 1024);
    u8* jpeg = malloc(2 * size);
    CHECK(jpeg);
    unsigned n = restore_jpeg(source, size, jpeg, 2 * size);
    AUDIO_PUMP();
    tjhandle handle = tjInitDecompress();
    int w, h, sampling, color;
    CHECK(handle && !tjDecompressHeader3(handle, jpeg, n, &w, &h, &sampling, &color));
    CHECK(w == 560 && h == 416);
    classic_still = vita2d_create_empty_texture(w, h);
    AUDIO_PUMP();
    CHECK(classic_still);
    struct StillDecode job = { handle, jpeg, vita2d_texture_get_datap(classic_still),
                               n, vita2d_texture_get_stride(classic_still), 0 };
    struct StillDecode* args = &job;
    SceUID thread = sceKernelCreateThread("Classic JPEG", decode_still, 0x10000100,
                                          0x10000, 0, 0, NULL);
    CHECK(thread >= 0 && !sceKernelStartThread(thread, sizeof(args), &args));
    while (!__atomic_load_n(&job.done, __ATOMIC_ACQUIRE)) {
        AUDIO_PUMP();
        CHECK(!sceKernelDelayThread(500));
    }
    int status;
    CHECK(!sceKernelWaitThreadEnd(thread, &status, NULL) && !sceKernelDeleteThread(thread) && !status);
    CHECK(!tjDestroy(handle));
    free(jpeg);
}

void classic_still_draw(HSD_GObj* gobj, intptr_t pass)
{
    CHECK(classic_still);
    const float scale = 544.f / 480;
    vita2d_draw_texture_scale(classic_still, 480 - 280 * scale, 272 - 208 * scale, scale, scale);
}

#endif

#ifdef VITA_MENU_HANDOFF
unsigned menu_retire_us;
bool menu_title_active(void)
{
    return mark_texture && !movie_frame && !menu_active;
}
#endif

static bool banked_scene(void)
{
    return manual_vs && !movie_frame &&
           (mark_texture || menu_active == SharedMenu || menu_active == CharacterSelect ||
            menu_active == StageSelect);
}

static void begin_display(bool after_world)
{
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
    // The last image can remain allocated throughout the held title.
    if (movie_playing && movie_packets == movie.count) finish_movie_audio();
#endif
    retire_stadium_frame();
    if (!banked_scene() && !(manual_vs && (menu_active == ResultsPanel || menu_active == ClassicPanel)))
        retire_frame();
    if (manual_vs && movie_frame) live_movie_update();
    if (banked_scene())
        css_read_frame();
    notice_begin_hud_camera();
    started = sceKernelGetProcessTimeWide();
    if (menu_active && !menu_first_draw) menu_first_draw = started;
    objects = glyphs = 0;
    if (after_world) {
        CHECK(!banked_scene() && !movie_frame);
        // The world vertices start beyond the display's reserved pool prefix.
#ifdef VITA_STADIUM_FAST
        stadium_pool_begin();
#else
        vita2d_pool_reset();
#endif
        vita2d_start_drawing_advanced(NULL, SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    } else if (banked_scene()) {
        // Two swaps can remain pending. Keep the entire HUD in the same bank.
        bank = queued ? (bank + 1) % MenuBanks : 0;
        if (!bank_frames++) bank_start = started;
        vita2d_pool_reset();
        unsigned capacity = vita2d_pool_free_space();
        unsigned bytes = (capacity / MenuBanks) & ~15u;
        bank_floor = capacity - (bank + 1) * bytes;
        if (bank) CHECK(vita2d_pool_malloc(bank * bytes));
        PASS_START(begin);
        title_begin(menu_active != CharacterSelect && menu_active != StageSelect, bank);
#ifdef MANUAL_VS_HARDWARE
        if (!menu_active) {
            ++manual_times.title_frames;
            PASS_END(begin, title_begin_us);
        }
#endif
    } else {
        // A piped match on a stage without a world target draws straight to the display.
        int flags = stadium_pipe_display();
        if (flags >= 0) {
            stadium_pool_begin();
            vita2d_start_drawing_advanced(NULL, flags);
        } else vita2d_start_drawing();
    }
    vita2d_clear_screen();
    if (menu_active == ClassicPanel) {
        // The backdrop is a separate camera pass, not fighter occlusion geometry.
        sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
    }
    if (menu_active == ResultsPanel) {
        CHECK(vita2d_pool_free_space() >= ResultPanelBytes);
        bank_floor = vita2d_pool_free_space() - ResultPanelBytes;
        results_clip(0, 544);
        vita2d_enable_clipping();
    }
}

void notice_begin(void)
{
    begin_display(false);
}

void notice_begin_after_world(void)
{
    begin_display(true);
}

void notice_clear(GXColor color)
{
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA8(color.r, color.g, color.b, 255));
}

void notice_black(void)
{
    notice_begin();
    title_resolve();
    if (menu_active == ResultsPanel) vita2d_disable_clipping();
    vita2d_end_drawing();
    vita2d_wait_rendering_done();
    vita2d_swap_buffers();
    CHECK(!sceGxmDisplayQueueFinish());
    queued = false;
}

void notice_present(void)
{
    CHECK(!used);
    if (menu_active == ClassicPanel) {
        sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetBackDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
    }
    title_resolve();
    if (menu_active == ResultsPanel) vita2d_disable_clipping();
    if (movie_frame && mark_texture) {
        CHECK(world_camera && world_fog);
        CHECK(world_lights);
    }
    if (!card_route && frames >= 31) CHECK(objects && glyphs && loaded == COUNT(meshes));
    MARK(panel);
    CHARGE(draw, started);
    if (card_route || frames < 272) panel_time = started;
    // vita2d texture quads otherwise occlude the z=0 HUD despite submission order.
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
    CHECK(!draw_overlay(panel_time));
    CHARGE(overlay, panel);
    MARK(fence);
    vita2d_end_drawing();
    bool overlap = banked_scene() || (manual_vs && movie_frame);
    bool results = manual_vs && menu_active == ResultsPanel;
    bool defer_swap = results || (manual_vs && menu_active == ClassicPanel);
    PASS_START(gpu_start);
    if (manual_vs && menu_active == ClassicPanel) defer_stadium_frame();
    else if (!overlap) vita2d_wait_rendering_done();
    PASS_END(gpu_start, finish);
    if (banked_scene() || results) CHECK(vita2d_pool_free_space() >= bank_floor);
    CHARGE(finish, fence);
    if (menu_active && !(manual_vs && menu_active == SharedMenu) && started != menu_first_draw)
        menu_warm_texture();
    MARK(swap);
    PASS_START(submit_start);
    // Results reuse the pool after the GPU fence, but need not wait for
    // scanout until the next swap or scene teardown.
    if (defer_swap) retire_frame();
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    vita2d_swap_buffers();
    if (overlap || defer_swap) queued = true;
    else CHECK(!sceGxmDisplayQueueFinish());
    PASS_END(submit_start, swap);
    CHARGE(submit, swap);
    ++frames;
    if (card_route || frames <= 272) {
        test_presented(sceKernelGetProcessTimeWide());
    }
#ifdef VITA_DEBUG_FRAME_DUMP
    else {
        // Prime emulator readback only after the timed frames.
        SceDisplayFrameBuf fb = { .size = sizeof(fb) };
        CHECK(!sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) && fb.base);
        (void)*(volatile unsigned*)fb.base;
    }
#endif
}

void notice_finish(void)
{
#ifdef MANUAL_VS_HARDWARE
    int scene = menu_active;
    uint64_t exit_start = sceKernelGetProcessTimeWide();
#endif
    if (manual_vs && menu_active == CharacterSelect) css_drain_reads();
#ifdef MANUAL_VS_HARDWARE
    uint64_t drained = sceKernelGetProcessTimeWide();
#endif
    if (menu_active == ClassicPanel) retire_stadium_frame();
    retire_frame();
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
#ifdef VITA_MENU_HANDOFF
    menu_retire_us = sceKernelGetProcessTimeWide() - drained;
#endif
    if (bank_frames) {
        notice_stats(menu_active, bank_frames, sceKernelGetProcessTimeWide() - bank_start);
        bank_frames = 0;
    }
    memset(fonts, 0, sizeof(fonts));
    extra_used = 0;
#ifdef VITA_REGULAR_ENDING
    // The exit tick still submits the final Congratulations frame.
    if (classic_still) {
        vita2d_wait_rendering_done();
        vita2d_free_texture(classic_still);
        classic_still = NULL;
    }
#endif
    if (!movie_frame && mark_texture) close_title();
    if (menu_active) {
#ifdef STOCK_CALLBACKS
        if (menu_active == ResultsPanel || menu_active == ClassicPanel) results_release();
#endif
        title_release();
        menu_active = 0;
    }
    if (!card_route) CHECK(frames == NOTICE_END_FRAME && objects && glyphs && loaded == 13);
    // GM_MENU reloads the card icon after the previous scene heap is gone.
    while (materials) vita2d_free_texture(textures[--materials].image);
    while (loaded) meshes[--loaded] = (Mesh){0};
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    if (card_route >= 10 && !menu_first_draw) menu_title_end = sceKernelGetProcessTimeWide();
#ifdef MANUAL_VS_HARDWARE
    manual_timing_reset(scene, exit_start, drained);
#endif
}
