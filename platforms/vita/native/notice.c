#include "notice.h"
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
    if (!mark_texture && !menu_active) card_material(m);
}

void notice_init(void)
{
    CHECK(vita2d_init_advanced(1024 * 1024));
    vita2d_set_clear_color(RGBA8(0,0,0,255));
    atlas = vita2d_create_empty_texture(576, 648);
    CHECK(atlas && vita2d_texture_get_stride(atlas) == 576 * 4);
    unsigned* pixels = vita2d_texture_get_datap(atlas);
    for (unsigned i = 0; i < COUNT(HSD_SisLib_FontAtlas); ++i) {
        for (int y = 0; y < 36; ++y) {
            for (int x = 0; x < 36; ++x) {
                unsigned a = intensity(HSD_SisLib_FontAtlas[i].data, 32,
                                       x < 2 ? 0 : x > 33 ? 31 : x - 2,
                                       y < 2 ? 0 : y > 33 ? 31 : y - 2);
                pixels[(i/16*36+y)*576+i%16*36+x] = RGBA8(255,255,255,a);
            }
        }
    }
    vita2d_texture_set_filters(atlas, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void notice_camera(Mtx44 p)
{
    CHECK((p[3][2] == -1 && p[3][3] == 0) || p[3][3] == 1);
    scale_x = 362 * p[0][0];
    scale_y = -272 * p[1][1];
}

static void project(Mtx m, Vec3 point, float* x, float* y)
{
    Vec3 v;
    C_MTXMultVec(m, &point, &v);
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

void notice_flush_text(void)
{
    if (used) vita2d_draw_array_textured(atlas, SCE_GXM_PRIMITIVE_TRIANGLES, batch, used, tint);
    used = 0;
}

void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1)
{
    CHECK(glyph < COUNT(HSD_SisLib_FontAtlas));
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
        v[i].v = (y + 32*(i & 2 ? v1 : v0)) / 648;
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
    CHECK(camera && fog && fog->type == GX_FOG_LIN && fog->end > fog->start && !fog->fog_adj);
    CHECK(!world_camera || world_camera == camera);
    world_camera = camera;
    world_fog = fog;
}

void notice_lights(HSD_CObj* camera, HSD_LObj* lights)
{
    CHECK(camera && lights && (!world_camera || world_camera == camera));
    world_camera = camera;
    world_lights = lights;
}

void notice_begin(void)
{
    world_camera = NULL;
    world_fog = NULL;
    world_lights = NULL;
    started = sceKernelGetProcessTimeWide();
    if (menu_active && !menu_first_draw) menu_first_draw = started;
    objects = glyphs = 0;
    vita2d_start_drawing();
    vita2d_clear_screen();
}

void notice_clear(GXColor color)
{
    vita2d_draw_rectangle(0, 0, 960, 544, RGBA8(color.r, color.g, color.b, 255));
}

static vita2d_texture* movie_frame;
// Rev 2 MvOpen has encoded matte outside source rows 19..462 inclusive.
enum { MovieTop = 19, MovieHeight = 444 };
static const float movie_scale = 544.0f / MovieHeight;
static const float movie_left = (960 - 640 * (544.0f / MovieHeight)) / 2;
unsigned mark_draws;
unsigned movie_draws;
static DVDFileInfo movie_file;
static unsigned packet_offset, packet_size;
static tjhandle decoder;
unsigned movie_packets;

void notice_mark_load(HSD_ImageDesc* image)
{
    unsigned w = image->width, h = image->height;
    mark_texture = vita2d_create_empty_texture(w, h);
    CHECK(mark_texture && vita2d_texture_get_stride(mark_texture) == w * 4);
    unsigned* pixels = vita2d_texture_get_datap(mark_texture);
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x)
            pixels[y*w+x] = RGBA8(255,255,255,intensity(image->image_ptr, w, x, y));
    vita2d_texture_set_filters(mark_texture, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void notice_mark(HSD_SObj* s)
{
    CHECK(mark_texture && s->x34 == 192 && s->x36 == 128 && !s->x18 && !s->x40);
    CHECK(ink(s->x38_u.x38_color) == 0xffffffff && ink(s->x3C_u.x3C_color) == 0xffffffff);
    // The secondary opening camera crops 28 source pixels from each side.
    const float x = movie_scale * 640 / 584;
    vita2d_draw_texture_scale(mark_texture, movie_left + (s->x10 - 28) * x, (s->x14 - MovieTop) * movie_scale,
                              s->x1C * x, s->x20 * movie_scale);
    ++mark_draws;
}

void notice_movie_load(int entry, void* header)
{
    u32 h[16];
    CHECK(entry >= 0 && DVDFastOpen(entry, &movie_file));
    CHECK(DVDReadPrio(&movie_file, h, sizeof(h), 0, 1) == sizeof(h));
    CHECK(!memcmp(h, "MTHP", 4));
    for (int i = 2; i < 16; ++i) h[i] = __builtin_bswap32(h[i]);
    CHECK(h[2] == 2 && h[4] == 640 && h[5] == 480 && h[6] == 30 && h[7] == 3036);
    memcpy(header, h, sizeof(h));
    CHECK(h[8] == sizeof(h) && !movie_frame);
    packet_offset = h[8];
    packet_size = h[10];
    decoder = tjInitDecompress();
    movie_frame = vita2d_create_empty_texture(h[4], h[5]);
    CHECK(decoder && movie_frame);
    vita2d_texture_set_filters(movie_frame, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    notice_movie_next(0);
}

void notice_movie_next(unsigned index)
{
    static u8 packet[65536], jpeg[2 * sizeof(packet)];
    unsigned size = packet_size;
    CHECK(index == movie_packets && packet_offset <= movie_file.length && size >= 12 &&
          size <= sizeof(packet) && size <= movie_file.length - packet_offset);
    CHECK(DVDReadPrio(&movie_file, packet, size, packet_offset, 1) == (long)size);
    packet_offset += size;
    packet_size = word(packet) << 16 | word(packet + 2);
    // MTH prefixes the JPEG with the next packet size and omits byte
    // stuffing in the entropy scan. Do not escape the marker segments.
    CHECK(packet[4] == 0xff && packet[5] == 0xd8);
    unsigned scan = 6;
    for (;;) {
        CHECK(scan + 4 <= size && packet[scan] == 0xff);
        unsigned marker = packet[scan + 1], length = word(packet + scan + 2);
        CHECK(marker != 0xdd && length >= 2 && length <= size - scan - 2);
        scan += 2 + length;
        if (marker == 0xda) break;
    }
    while (size >= scan + 2 && word(packet + size - 2) != 0xffd9) --size;
    CHECK(size > scan + 2);
    unsigned n = scan - 4;
    memcpy(jpeg, packet + 4, n);
    for (unsigned i = scan; i < size - 2; ++i) {
        jpeg[n++] = packet[i];
        if (packet[i] == 0xff) jpeg[n++] = 0;
    }
    jpeg[n++] = 0xff;
    jpeg[n++] = 0xd9;
    int w, height, sampling, color;
    CHECK(decoder && !tjDecompressHeader3(decoder, jpeg, n, &w, &height, &sampling, &color));
    CHECK(w == 640 && height == 480);
    CHECK(movie_frame && !tjDecompress2(decoder, jpeg, n, vita2d_texture_get_datap(movie_frame),
          w, vita2d_texture_get_stride(movie_frame), height, TJPF_RGBA, TJFLAG_STOPONWARNING));
    ++movie_packets;
}

static void close_title(void)
{
    vita2d_free_texture(mark_texture);
    title_release();
    mark_texture = NULL;
}

void notice_movie_close(void)
{
    vita2d_wait_rendering_done();
    CHECK(DVDClose(&movie_file) && !tjDestroy(decoder));
    vita2d_free_texture(movie_frame);
    close_title();
    movie_frame = NULL;
}

void notice_movie(HSD_SObj* s)
{
    CHECK(s && !s->next && (s->x40 & 0x10));
    if (s->x40 & 1) return;
    CHECK(movie_frame && s->x40 == 0x10 && !s->x18);
    // Only the dim backdrop crops active pixels.
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
    vita2d_draw_texture_tint_scale(movie_frame, 0, -88, 1.5f, 1.5f, RGBA8(80,80,80,255));
    vita2d_draw_texture_part_scale(movie_frame, movie_left + s->x10 * movie_scale, s->x14 * movie_scale,
                                   0, MovieTop, 640, MovieHeight, s->x1C * movie_scale, s->x20 * movie_scale);
    ++movie_draws;
}

void notice_black(void)
{
    notice_begin();
    vita2d_end_drawing();
    vita2d_wait_rendering_done();
    vita2d_swap_buffers();
    CHECK(!sceGxmDisplayQueueFinish());
}

void notice_present(void)
{
    CHECK(!used);
    if (movie_frame) {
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
    vita2d_wait_rendering_done();
    CHARGE(finish, fence);
    if (menu_active && started != menu_first_draw) menu_warm_texture();
    MARK(swap);
    vita2d_swap_buffers();
    CHECK(!sceGxmDisplayQueueFinish());
    CHARGE(submit, swap);
    ++frames;
    if (card_route || frames <= 272) {
        test_presented(sceKernelGetProcessTimeWide());
    } else {
        // Prime emulator readback only after the timed frames.
        SceDisplayFrameBuf fb = { .size = sizeof(fb) };
        CHECK(!sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) && fb.base);
        (void)*(volatile unsigned*)fb.base;
    }
}

void notice_finish(void)
{
    if (!movie_frame && mark_texture) close_title();
    if (menu_active) {
        title_release();
        menu_active = 0;
    }
    if (!card_route) CHECK(frames == 278 && objects && glyphs && loaded == 13);
    // GM_MENU reloads the card icon after the previous scene heap is gone.
    while (materials) vita2d_free_texture(textures[--materials].image);
    while (loaded) meshes[--loaded] = (Mesh){0};
    if (card_route >= 10 && !menu_first_draw) menu_title_end = sceKernelGetProcessTimeWide();
}
