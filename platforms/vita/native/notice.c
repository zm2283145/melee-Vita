#include "notice.h"
#include "audio_startup.h"
#include <sysdolphin/baselib/archive.h>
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
#include "jpeg_hw.h"
#include <dolphin/vi.h>
#include <psp2/display.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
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
static float depth_scale, depth_offset;
static vita2d_texture* atlas;
enum { AtlasHeight = 36 * 23, ExtraGlyphs = 80 };
static struct {
    const u8* images;
    unsigned count;
    unsigned slots[ExtraGlyphs];
} fonts[5];
static unsigned extra_used;
static vita2d_texture_vertex* batch;
static unsigned used, tint;
static uint64_t started, panel_time;
struct OpeningTimes opening_times;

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
    if (mark_texture) return; // Title textures are prepared with the archive, including keyframes.
    if ((card_route == 8 || card_route == 9) && stage_texture_ready(t)) return;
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
    if (!mark_texture && !menu_active) card_material(m);
}

static void upload_glyph(unsigned i, const u8* image)
{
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
    CHECK(vita2d_init_advanced(3 * 1024 * 1024));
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
    scale_x = 362 * p[0][0];
    scale_y = -272 * p[1][1];
    // Dolphin perspective depth is [-w, 0]; GXM expects [0, w].
    depth_scale = p[2][2] - 1.0f;
    depth_offset = p[2][3];
}

static void project(Mtx m, Vec3 point, float* x, float* y)
{
    Vec3 v;
    C_MTXMultVec(m, &point, &v);
    CHECK(v.z < 0);
    *x = 480 + scale_x * v.x / -v.z;
    *y = 272 + scale_y * v.y / -v.z;
}

static unsigned ink(GXColor c) { return RGBA8(c.r,c.g,c.b,c.a); }

void notice_axis(Mtx view, Vec3 center, Vec3 axis, GXColor color)
{
    float x[2], y[2];
    for (int i = 0; i < 2; ++i) {
        float s = i ? 3.25f : -3.25f;
        Vec3 point = {center.x + s * axis.x, center.y + s * axis.y, center.z + s * axis.z};
        project(view, point, &x[i], &y[i]);
    }
    vita2d_draw_line(x[0], y[0], x[1], y[1], ink(color));
}

static void* vertices(unsigned size)
{
    void* p = vita2d_pool_memalign(size, 16);
    CHECK(p);
    return p;
}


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
        menu_draw_object(d, view, model, scale_x, scale_y, world_lights, world_fog,
                         depth_scale, depth_offset);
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

void notice_flush_text(void)
{
    if (used) vita2d_draw_array_textured(atlas, SCE_GXM_PRIMITIVE_TRIANGLES, batch, used, tint);
    used = 0;
}

void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1)
{
    CHECK(glyph < COUNT(HSD_SisLib_FontAtlas) + extra_used);
    if (used && (ink(color) != tint || used == 6*128)) notice_flush_text();
    if (!used) {
        batch = vertices(6 * 128 * sizeof(*batch));
        tint = ink(color);
    }
    unsigned x = (glyph % 16)*36 + 2, y = (glyph / 16)*36 + 2;
    vita2d_texture_vertex* v = batch + used;
    for (unsigned i = 0; i < 4; ++i) {
        project(view, (Vec3){i & 1 ? r : l, i & 2 ? b : t, z}, &v[i].x, &v[i].y);
        v[i].z = 0;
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

static void world_pass(HSD_CObj* camera)
{
    CHECK(camera);
    if (world_camera && world_camera != camera) {
        CHECK(menu_active == TrophyLottery);
        world_fog = NULL;
        world_lights = NULL;
    }
    world_camera = camera;
}

void notice_fog(HSD_CObj* camera, HSD_Fog* fog)
{
    if (!fog) {
        world_fog = NULL;
        return;
    }
    CHECK(camera && fog && fog->type == GX_FOG_LIN && fog->end > fog->start && !fog->fog_adj);
    world_pass(camera);
    world_fog = fog;
}

void notice_lights(HSD_CObj* camera, HSD_LObj* lights)
{
    CHECK(lights);
    world_pass(camera);
    world_lights = lights;
}

static void live_movie_update(void);
static bool queued, queued_geometry;
static vita2d_texture* movie_frame;

static void retire_frame(void)
{
    if (!queued) return;
    uint64_t before = sceKernelGetProcessTimeWide();
    CHECK(!sceGxmDisplayQueueFinish());
    opening_times.finish += sceKernelGetProcessTimeWide() - before;
    queued = false;
}

void notice_begin(void)
{
    if (live_lottery()) vita_audio_refill();
    bool pipeline = queued && queued_geometry && !movie_frame && !title_probe;
    if (queued && queued_geometry && !pipeline) {
        uint64_t before = sceKernelGetProcessTimeWide();
        vita2d_wait_rendering_done();
        opening_times.gpu_wait = sceKernelGetProcessTimeWide() - before;
        opening_times.finish += opening_times.gpu_wait;
    } else if (!pipeline) {
        retire_frame();
    }
    if (card_route == 3) live_movie_update();
    world_camera = NULL;
    world_fog = NULL;
    world_lights = NULL;
    started = sceKernelGetProcessTimeWide();
    if (title_return.start && !menu_active && mark_texture)
        title_return.draw_at = started - title_return.start;
    if (menu_active && !menu_first_draw) menu_first_draw = started;
    objects = glyphs = 0;
    title_begin(pipeline, card_route == 3 && mark_texture && !movie_frame);
    vita2d_clear_screen();
}

void notice_clear(GXColor color)
{
    SceGxmContext* ctx = vita2d_get_context();
    if (menu_active == TrophyLottery) {
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetViewport(ctx, 480, 480, 272, -272, 1, 0);
    }
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA8(color.r, color.g, color.b, 255));
    if (menu_active == TrophyLottery) sceGxmSetViewport(ctx, 480, 480, 272, -272, 0, 1);
}

#include "movie.inc"

void notice_black(void)
{
    notice_begin();
    title_resolve();
    vita2d_end_drawing();
    vita2d_wait_rendering_done();
    vita2d_swap_buffers();
    CHECK(!sceGxmDisplayQueueFinish());
}

void notice_present(void)
{
    CHECK(!used);
    title_resolve();
    // HSD stops calling the sprite callback altogether when the movie hides.
    if (front_packet != displayed_packet) {
        ++opening_times.hidden;
        displayed_packet = front_packet;
    }
    if (movie_frame && !menu_active) {
        CHECK(world_camera && world_fog);
        CHECK(world_lights);
    }
    if (!card_route && frames >= 31) CHECK(objects && glyphs && loaded == COUNT(meshes));
    MARK(panel);
    CHARGE(draw, started);
    if (card_route || frames < 272) panel_time = started;
    // vita2d texture quads otherwise occlude the z=0 HUD despite submission order.
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
    if (card_route == 3) sceGxmPushUserMarker(vita2d_get_context(), "HUD");
    CHECK(!draw_overlay(panel_time));
    if (card_route == 3) sceGxmPopUserMarker(vita2d_get_context());
    CHARGE(overlay, panel);
    uint64_t end_draw = sceKernelGetProcessTimeWide();
    opening_times.hud = end_draw - panel;
    MARK(fence);
    vita2d_end_drawing();
    bool overlap = (card_route == 3 && (movie_frame || mark_texture || menu_active)) || live_lottery();
    if (live_lottery()) vita_audio_refill();
    if (!overlap) vita2d_wait_rendering_done();
    else if (title_probe && opening_times.layers) {
        uint64_t probe = sceKernelGetProcessTimeWide();
        vita2d_wait_rendering_done();
        opening_times.probe = sceKernelGetProcessTimeWide() - probe;
    }
    CHARGE(finish, fence);
    uint64_t end_finish = sceKernelGetProcessTimeWide();
    if (menu_active && !(live_css && menu_active == SharedMenu) && started != menu_first_draw)
        menu_warm_texture();
    MARK(swap);
    vita2d_swap_buffers();
    if (overlap) {
        queued = true;
        queued_geometry = menu_active == CharacterSelect || live_lottery() || opening_times.reduced_passes != 0;
    } else CHECK(!sceGxmDisplayQueueFinish());
    if (title_return.start && !menu_active && opening_times.layers) {
        uint64_t before = sceKernelGetProcessTimeWide();
        retire_frame();
        title_return.scanout = sceKernelGetProcessTimeWide() - before;
    }
    if (title_probe && opening_times.background) {
        retire_frame();
        title_measure();
    }
    CHARGE(submit, swap);
    ++frames;
    if (card_route || frames <= 272) {
        uint64_t now = sceKernelGetProcessTimeWide();
        opening_times.begin = started;
        opening_times.draw = end_draw - started - opening_times.backdrop_wait;
        opening_times.finish += end_finish - end_draw + opening_times.backdrop_wait;
        opening_times.submit = now - end_finish;
        test_presented(now);
        opening_times = (struct OpeningTimes){0};
        if (menu_active && card_route == 3)
            opening_times.post_end = sceKernelGetProcessTimeWide();
    } else {
        // Prime emulator readback only after the timed frames.
        SceDisplayFrameBuf fb = { .size = sizeof(fb) };
        CHECK(!sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) && fb.base);
        (void)*(volatile unsigned*)fb.base;
    }
}

unsigned css_drain_us;

void notice_finish(void)
{
    if (live_css && menu_active == CharacterSelect) {
        uint64_t start = sceKernelGetProcessTimeWide();
        css_drain_reads();
        css_drain_us = sceKernelGetProcessTimeWide() - start;
    }
    uint64_t before = sceKernelGetProcessTimeWide();
    retire_frame();
    uint64_t drained = sceKernelGetProcessTimeWide();
    memset(fonts, 0, sizeof(fonts));
    extra_used = 0;
    if (!movie_frame && mark_texture) close_title();
    if (menu_active) {
        title_release();
        menu_active = 0;
        if (title_return.start) {
            title_return.drain = drained - before;
            title_return.release = sceKernelGetProcessTimeWide() - drained;
        }
    }
    if (!card_route) CHECK(frames == 278 && objects && glyphs && loaded == 13);
    // GM_MENU reloads the card icon after the previous scene heap is gone.
    while (materials) vita2d_free_texture(textures[--materials].image);
    while (loaded) meshes[--loaded] = (Mesh){0};
    if ((card_route >= 10 || card_route == 3) && !menu_first_draw) menu_title_end = sceKernelGetProcessTimeWide();
}
