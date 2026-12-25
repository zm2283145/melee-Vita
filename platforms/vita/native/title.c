#include "notice.h"
#include "texture_decoder.h"
#include "texture_swizzle.h"
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/os.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    Vec3 pos;
    GXColor color;
    float uv[2][2];
} Point;

typedef struct {
    const void* key;
    unsigned first, count;
    int background;
} Model;

static Point points[4096];
static struct { unsigned first, count; SceGxmPrimitiveType type; } parts[256];
static Model models[34];
static unsigned point_count, part_count, model_count;
unsigned title_draws, background_draws;

static unsigned word(const u8* p) { return p[0] * 256 + p[1]; }

static float scalar(const u8* p)
{
    u32 bits = word(p) << 16 | word(p + 2);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

void title_mesh(HSD_Archive* a, HSD_PObjDesc* poly, int background)
{
    CHECK(model_count < COUNT(models));
    Model* model = &models[model_count++];
    model->key = poly->display;
    model->first = part_count;
    model->background = background;
    const u8* p = poly->display;
    const u8* end = p + poly->n_display * 32;
    while (p < end) {
        unsigned op = *p++;
        if (!op) continue;
        CHECK(end - p >= 2 && (op == 0x80 || op == 0x90 || op == 0x98 || op == 0xa0));
        unsigned n = word(p);
        p += 2;
        CHECK(n >= 3 && (op != 0x80 || n % 4 == 0) && (op != 0x90 || n % 3 == 0));
        for (unsigned i = 0; i < n; ++i) {
            if (!i || (op == 0x80 && i % 4 == 0)) {
                CHECK(part_count < COUNT(parts));
                parts[part_count].first = point_count;
                parts[part_count].count = op == 0x80 ? 4 : n;
                parts[part_count++].type = op == 0x98 ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP :
                    op == 0x90 ? SCE_GXM_PRIMITIVE_TRIANGLES : SCE_GXM_PRIMITIVE_TRIANGLE_FAN;
                ++model->count;
            }
            CHECK(point_count < COUNT(points));
            Point* v = &points[point_count++];
            for (HSD_VtxDescList* attr = poly->verts; attr->attr != GX_VA_NULL; ++attr) {
                if (attr->attr == GX_VA_CLR0) {
                    CHECK(attr->attr_type == GX_DIRECT);
                    if (attr->comp_type == GX_RGBA4) {
                        CHECK(end - p >= 2);
                        v->color = (GXColor){(p[0] >> 4)*17, (p[0]&15)*17, (p[1] >> 4)*17, (p[1]&15)*17};
                        p += 2;
                    } else {
                        CHECK(attr->comp_type == GX_RGBA8 && end - p >= 4);
                        memcpy(&v->color, p, 4);
                        p += 4;
                    }
                    continue;
                }
                CHECK(attr->attr_type == GX_INDEX8 || attr->attr_type == GX_INDEX16);
                unsigned size = attr->attr_type == GX_INDEX8 ? 1 : 2;
                CHECK(end - p >= size);
                unsigned index = size == 1 ? *p : word(p);
                p += size;
                size_t off = (uintptr_t)attr->vertex - (uintptr_t)a->data;
                CHECK(off < a->header.data_size && (index + 1) * attr->stride <= a->header.data_size - off);
                const u8* src = (const u8*)attr->vertex + index * attr->stride;
                if (attr->attr == GX_VA_POS) {
                    CHECK(attr->stride == 12 && attr->comp_type == GX_F32);
                    v->pos = (Vec3){scalar(src), scalar(src + 4), scalar(src + 8)};
                } else {
                    CHECK((attr->attr == GX_VA_TEX0 || attr->attr == GX_VA_TEX1) &&
                          attr->stride == 4 && attr->comp_type == GX_U16 && attr->frac < 24);
                    float unit = 1.0f / (1u << attr->frac);
                    float* uv = v->uv[attr->attr - GX_VA_TEX0];
                    uv[0] = word(src) * unit;
                    uv[1] = word(src + 2) * unit;
                }
            }
        }
    }
    CHECK(model->count);
}

static struct {
    const void* data;
    unsigned w, h, format, wrap, palette;
    vita2d_texture* texture;
    const void* lut;
} images[96];
static unsigned image_count;
static vita2d_texture* backdrop;
static bool drawing_backdrop;

void title_release(void)
{
    CHECK(!drawing_backdrop);
    if (backdrop) vita2d_free_texture(backdrop);
    backdrop = NULL;
    while (image_count) vita2d_free_texture(images[--image_count].texture);
    model_count = part_count = point_count = 0;
    memset(models, 0, sizeof(models));
}

enum { Raw, Opaque, WhiteMask, SkyMask, SkyBlue, SkyRed, RayMask };

// Draw descriptor order in the pinned Rev 2 TtlMoji and TtlBg trees.
enum {
    PromptText = 2, Backplate, LowerBand, Credits, UnlockText, UpperBand,
    Emblem, Outline, Shadow, Trademark, BlueSky = 29, RedSky, FirstRay = 32, LastRay
};

static unsigned palette_for(unsigned model, unsigned layer)
{
    // The two sky gradients share image data with their coverage map.
    if (model == BlueSky || model == RedSky)
        return !layer ? SkyMask : model == BlueSky ? SkyBlue : SkyRed;
    if ((model == FirstRay || model == LastRay) && !layer) return RayMask;
    if (model == PromptText) return Opaque;
    if (model == Credits || model == UnlockText || model == Trademark) return WhiteMask;
    return Raw;
}

static vita2d_texture* lookup_image(HSD_ImageDesc* im, unsigned wrap, unsigned palette, const void* lut)
{
    for (unsigned i = 0; i < image_count; ++i)
        if (images[i].data == im->image_ptr && images[i].w == im->width &&
            images[i].h == im->height && images[i].format == im->format && images[i].wrap == wrap &&
            images[i].palette == palette && images[i].lut == lut)
            return images[i].texture;
    return NULL;
}

static vita2d_texture* lookup(HSD_ImageDesc* im, unsigned wrap, unsigned palette)
{
    return lookup_image(im, wrap, palette, NULL);
}

bool stage_texture_ready(HSD_TObj* tex)
{
    return lookup_image(tex->imagedesc, tex->wrap_s, Raw, tex->tlut ? tex->tlut->lut : NULL) != NULL;
}

void model_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex, bool stage)
{
    static const SceGxmTextureAddrMode modes[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    unsigned w = im->width, h = im->height, wrap = tex->wrap_s;
    CHECK(wrap == tex->wrap_t && wrap < COUNT(modes));
    unsigned palette = stage ? Raw : palette_for(model_count - 1, tex->id);
    HSD_TlutDesc* tlut = tex->tlutdesc;
    const void* lut = tlut ? tlut->lut : NULL;
    if (lookup_image(im, wrap, palette, lut)) return;
    CHECK(image_count < COUNT(images));
    static uint32_t pixels[512 * 256];
    CHECK(!melee_vita_decode_texture_raw(im->image_ptr, w, h, im->format, lut,
                                         tlut ? tlut->fmt : 0, tlut ? tlut->n_entries : 0,
                                         pixels, COUNT(pixels)));
    for (unsigned i = 0; i < w*h; ++i) {
        unsigned x = pixels[i] & 255;
        if (palette == Opaque) pixels[i] |= 0xff000000u;
        if (palette == WhiteMask) pixels[i] |= 0xffffff;
        if (palette == SkyMask) pixels[i] = RGBA8(x,x,x,127 + (128*x + 127)/255);
        if (palette == SkyBlue || palette == SkyRed) {
            CHECK(tex->tev);
            GXColor a = tex->tev->tev0, b = tex->tev->konst;
            pixels[i] = RGBA8((a.r*(255-x) + b.r*x)/255, (a.g*(255-x) + b.g*x)/255,
                              (a.b*(255-x) + b.b*x)/255, x);
        }
    }
    vita2d_texture* image = vita2d_create_empty_texture(w, h);
    CHECK(image);
    uint32_t* dst = vita2d_texture_get_datap(image);
    if (wrap) {
        CHECK(melee_vita_swizzle_supported(w, h));
        SceGxmTextureFormat format = SCE_GXM_TEXTURE_FORMAT_A8B8G8R8;
        if (palette == SkyMask || palette == RayMask) {
            // The coverage pass writes only alpha. Keep all eight bits and
            // the same bilinear filtering without fetching unused RGB.
            format = SCE_GXM_TEXTURE_FORMAT_U8_RRRR;
            for (unsigned y = 0; y < h; ++y)
                for (unsigned x = 0; x < w; ++x)
                    ((u8*)dst)[melee_vita_swizzle_index(x, y, w, h)] = pixels[y*w+x] >> 24;
        } else {
            melee_vita_swizzle_rgba8(dst, pixels, w, h);
        }
        CHECK(!sceGxmTextureInitSwizzled(&image->gxm_tex, dst, format, w, h, 0));
        CHECK(!sceGxmTextureSetUAddrMode(&image->gxm_tex, modes[wrap]));
        CHECK(!sceGxmTextureSetVAddrMode(&image->gxm_tex, modes[wrap]));
    } else {
        unsigned pitch = vita2d_texture_get_stride(image) / 4;
        CHECK(pitch >= w);
        for (unsigned y = 0; y < h; ++y) memcpy(dst + pitch*y, pixels + w*y, w*4);
    }
    vita2d_texture_set_filters(image, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    images[image_count++] = (typeof(images[0])){im->image_ptr, w, h, im->format, wrap, palette, image, lut};
}

// Title letters and background layers have independent mask and color UVs.
// Keep coverage in destination alpha between the two native GXM draws.
enum { Mask, MultiplyMask, Masked, Translucent, Additive, MaskedAdditive, Resolve, VertexColor, PassCount };
extern const SceGxmProgram texture_v_gxp_start, texture_tint_f_gxp_start;
extern const SceGxmProgram color_v_gxp_start, color_f_gxp_start;
static SceGxmVertexProgram* vertex[2];
static SceGxmFragmentProgram* fragment[PassCount];
static const SceGxmProgramParameter* matrix[2];
static const SceGxmProgramParameter* tint;

static void programs(int color)
{
    const SceGxmProgram* v = color ? &color_v_gxp_start : &texture_v_gxp_start;
    const SceGxmProgram* f = color ? &color_f_gxp_start : &texture_tint_f_gxp_start;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId vid, fid;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, v, &vid));
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, f, &fid));
    matrix[color] = sceGxmProgramFindParameterByName(v, "wvp");
    if (!color) tint = sceGxmProgramFindParameterByName(f, "uTintColor");
    const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(v, "aPosition");
    const SceGxmProgramParameter* arg = sceGxmProgramFindParameterByName(v, color ? "aColor" : "aTexcoord");
    CHECK(matrix[color] && pos && arg && (color || tint));
    SceGxmVertexAttribute attr[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos)},
        {0, 12, color ? SCE_GXM_ATTRIBUTE_FORMAT_U8N : SCE_GXM_ATTRIBUTE_FORMAT_F32,
         color ? 4 : 2, sceGxmProgramParameterGetResourceIndex(arg)}
    };
    SceGxmVertexStream stream = {color ? sizeof(vita2d_color_vertex) : sizeof(vita2d_texture_vertex),
                                 SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attr, 2, &stream, 1, &vertex[color]));
    for (int i = color ? VertexColor : Mask; i < (color ? PassCount : VertexColor); ++i) {
        int masked = i == Masked || i == MaskedAdditive;
        int additive = i == Additive || i == MaskedAdditive;
        SceGxmBlendInfo blend = {
            .colorMask = i <= MultiplyMask ? SCE_GXM_COLOR_MASK_A : SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = i == MultiplyMask ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = masked ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = additive ? SCE_GXM_BLEND_FACTOR_ONE :
                        masked ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, i == Resolve ? NULL : &blend, v, &fragment[i]));
    }
}

bool title_probe;
enum { Foreground = 1, Sky = 2, Rays = 4 };
static struct ProbeDraw {
    unsigned group, pass, part;
    bool reduced;
    float projection[16];
    const void* data;
    vita2d_texture* image;
    GXColor tint;
} probe_draws[256];
static unsigned probe_count, probe_group;

static void draw_pass(int pass, const float* projection, const void* data, unsigned part,
                      vita2d_texture* image, GXColor c)
{
    int color = pass >= VertexColor;
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, vertex[color]);
    sceGxmSetFragmentProgram(ctx, fragment[pass]);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, matrix[color], 0, 16, projection));
    if (!color) {
        CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
        float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, c.a/255.f};
        CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
        CHECK(!sceGxmSetUniformDataF(buffer, tint, 0, 4, rgba));
    }
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    CHECK(!sceGxmDraw(ctx, pass == Resolve ? SCE_GXM_PRIMITIVE_TRIANGLE_FAN : parts[part].type,
                      SCE_GXM_INDEX_FORMAT_U16, vita2d_get_linear_indices(),
                      pass == Resolve ? 4 : parts[part].count));
}

static void begin_target(vita2d_texture* target)
{
    vita2d_start_drawing_advanced(target, 0);
    float x = target == backdrop && target ? 240 : 480;
    float y = target == backdrop && target ? 136 : 272;
    sceGxmSetViewport(vita2d_get_context(), x, x, y, -y, 0, 1);
}

void title_begin(void)
{
    drawing_backdrop = backdrop != NULL;
    if (!drawing_backdrop) {
        vita2d_start_drawing();
        return;
    }
    vita2d_pool_reset();
    begin_target(backdrop);
}

static unsigned resolve_to(vita2d_texture* target)
{
    vita2d_end_drawing();
    // The offscreen surface has no display sync object. Finish before sampling
    // it, and keep both scenes' vertices alive until display retirement.
    uint64_t before = sceKernelGetProcessTimeWide();
    vita2d_wait_rendering_done();
    unsigned wait = sceKernelGetProcessTimeWide() - before;
    begin_target(target);
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    vita2d_texture_vertex* quad = vita2d_pool_memalign(4 * sizeof(*quad), 16);
    CHECK(quad);
    quad[0] = (vita2d_texture_vertex){-1,  1, 0, 0, 0};
    quad[1] = (vita2d_texture_vertex){ 1,  1, 0, 1, 0};
    quad[2] = (vita2d_texture_vertex){ 1, -1, 0, 1, 1};
    quad[3] = (vita2d_texture_vertex){-1, -1, 0, 0, 1};
    // Background alpha is mask scratch space, not composite opacity.
    draw_pass(Resolve, identity, quad, 0, backdrop, (GXColor){255,255,255,255});
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    return wait;
}

void title_resolve(void)
{
    if (!drawing_backdrop) return;
    opening_times.backdrop_wait = resolve_to(NULL);
    drawing_backdrop = false;
}

static void submit(int pass, const float* projection, const void* data, unsigned part,
                   vita2d_texture* image, GXColor c)
{
    if (title_probe) {
        CHECK(probe_count < COUNT(probe_draws));
        struct ProbeDraw* d = &probe_draws[probe_count++];
        *d = (struct ProbeDraw){probe_group, pass, part, drawing_backdrop, {0}, data, image, c};
        memcpy(d->projection, projection, sizeof(d->projection));
    }
    ++opening_times.passes;
    draw_pass(pass, projection, data, part, image, c);
}

// Replay one immutable set of title draws before Vita2D recycles its vertex pool.
// These scenes never go to the display. Finish measures outstanding work, not
// a GPU timestamp, so also log the full submit-to-completion interval.
void title_measure(void)
{
    title_probe = false;
    CHECK(probe_count && probe_count == opening_times.passes);
    vita2d_texture* target = vita2d_create_empty_texture_rendertarget(
        960, 544, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    CHECK(target);
    FILE* log = fopen("ux0:data/MLNAT0001.txt", "a");
    CHECK(log);
    const unsigned groups[] = {7, 0, Foreground, Sky, Rays, Sky | Rays, 7};
    for (unsigned k = 0; k < COUNT(groups); ++k) {
        unsigned passes = 0, wait = 0;
        uint64_t start = sceKernelGetProcessTimeWide();
        bool reduced = backdrop && (groups[k] & (Sky | Rays));
        begin_target(reduced ? backdrop : target);
        vita2d_clear_screen();
        SceGxmContext* ctx = vita2d_get_context();
        sceGxmSetCullMode(ctx, SCE_GXM_CULL_CCW);
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
        for (unsigned i = 0; i < probe_count; ++i) {
            struct ProbeDraw* d = &probe_draws[i];
            if (!(d->group & groups[k])) continue;
            if (reduced && !d->reduced) {
                wait = resolve_to(target);
                reduced = false;
                sceGxmSetCullMode(ctx, SCE_GXM_CULL_CCW);
                sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
            }
            draw_pass(d->pass, d->projection, d->data, d->part, d->image, d->tint);
            ++passes;
        }
        if (reduced) wait = resolve_to(target);
        sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        vita2d_end_drawing();
        uint64_t sent = sceKernelGetProcessTimeWide();
        vita2d_wait_rendering_done();
        uint64_t done = sceKernelGetProcessTimeWide();
        CHECK(fprintf(log, "TITLE PROBE groups=%u passes=%u submit_us=%u wait_us=%u total_us=%u\n",
                      groups[k], passes, (unsigned)(sent-start)-wait, (unsigned)(done-sent)+wait, (unsigned)(done-start)) > 0);
    }
    CHECK(!fclose(log));
    vita2d_free_texture(target);
    probe_count = 0;
    opening_times.layers |= 0x10;
}

// Reject a whole strip only if every vertex lies outside the same clip plane.
static bool outside(const Point* points, unsigned count, const float* m)
{
    unsigned planes = 15;
    for (unsigned i = 0; i < count && planes; ++i) {
        Vec3 v = points[i].pos;
        float w = m[3]*v.x + m[7]*v.y + m[11]*v.z + m[15];
        float x = m[0]*v.x + m[4]*v.y + m[8]*v.z + m[12];
        float y = m[1]*v.x + m[5]*v.y + m[9]*v.z + m[13];
        planes &= (x < -w) | ((x > w) << 1) | ((y < -w) << 2) | ((y > w) << 3);
    }
    return planes != 0;
}

void title_draw_object(HSD_DObj* object, Mtx m, float sx, float sy)
{
    unsigned id = 0;
    while (id < model_count && models[id].key != object->pobj->display) ++id;
    CHECK(id < model_count);
    Model* model = &models[id];
    // The blue gradient is drawn after the wordmark, not with the early sky.
    if (!model->background || id == BlueSky) title_resolve();
    if (id == RedSky && !backdrop) {
        backdrop = vita2d_create_empty_texture_rendertarget(480, 272, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
        CHECK(backdrop);
        vita2d_texture_set_filters(backdrop, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }
    uint64_t begin = card_route == 3 ? sceKernelGetProcessTimeWide() : 0;
    if (title_probe) probe_group = !model->background ? Foreground : id >= FirstRay ? Rays : Sky;
    HSD_MObj* mat = object->mobj;
    HSD_TObj* tex = mat->tobj;
    int colors = !!(mat->rendermode & RENDER_VERTEX);
    // The wordmark and its soft halo add light independently. Source-over
    // would dim the underlying lettering as the halo animates.
    int additive = mat->pe != NULL;
    if (additive) {
        CHECK(mat->pe->type == GX_BM_BLEND && mat->pe->src_factor == GX_BL_SRCALPHA &&
              mat->pe->dst_factor == GX_BL_ONE && tex && !colors);
    }
    CHECK(!tex || !tex->next || (!colors && !tex->next->next));
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    // Only the backplate and curved strips need widescreen overscan. The logo,
    // prompt, credits and their animated transforms retain the camera aspect.
    int band = id == LowerBand || id == UpperBand;
    if (card_route == 3)
        sceGxmPushUserMarker(vita2d_get_context(), model->background ? "Background" :
                             band ? "Bands" : additive ? "Glow" : "Lettering");
    if (band || id == Backplate) sx *= 960.0f / 724;
    float projection[16];
    for (int i = 0; i < 4; ++i) {
        projection[i*4] = m[0][i] * sx / 480;
        projection[i*4+1] = -m[1][i] * sy / 272;
        projection[i*4+2] = -0.5f * m[2][i];
        projection[i*4+3] = -m[2][i];
    }
    GXColor c = mat->mat->diffuse;
    c.a = mat->mat->alpha * 255 + 0.5f;
    if (colors && tex) {
        // The shared 8x4 image is solid white. Its coverage comes from
        // interpolated vertex alpha, not the rectangular texture boundary.
        CHECK(tex->tev && tex->imagedesc->width == 8 && tex->imagedesc->height == 4);
        if (band) c = tex->tev->konst;
        else c.a = tex->tev->konst.a;
    } else if (id == Outline || id == Shadow) {
        CHECK(tex && tex->tev);
        c.r = tex->tev->konst.r;
        c.g = tex->tev->konst.g;
        c.b = tex->tev->konst.b;
        c.a = c.a * tex->tev->konst.a / 255;
    }
    sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_CCW);
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_DISABLED);
    for (HSD_TObj* t = tex; t; t = t->next) HSD_TOBJ_METHOD(t)->make_mtx(t);
    for (unsigned part = model->first; part < model->first + model->count; ++part) {
        unsigned n = parts[part].count;
        Point* p = points + parts[part].first;
        if (model->background && outside(p, n, projection)) {
            ++opening_times.culled;
            continue;
        }
        for (HSD_TObj* t = colors ? NULL : tex; t; t = t->next) {
            vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
            CHECK(v && (t->src == GX_TG_TEX0 || t->src == GX_TG_TEX1));
            for (unsigned j = 0; j < n; ++j) {
                float* uv = p[j].uv[t->src - GX_TG_TEX0];
                v[j] = (vita2d_texture_vertex){p[j].pos.x, p[j].pos.y, p[j].pos.z,
                    t->mtx[0][0]*uv[0] + t->mtx[0][1]*uv[1] + t->mtx[0][3],
                    t->mtx[1][0]*uv[0] + t->mtx[1][1]*uv[1] + t->mtx[1][3]};
            }
            unsigned palette = palette_for(id, t->id);
            vita2d_texture* image = lookup(t->imagedesc, t->wrap_s, palette);
            int pass = t->next ? Mask : t == tex ? Translucent : Masked;
            CHECK((palette != SkyMask && palette != RayMask) || pass == Mask);
            if (pass == Masked && model->background && tobj_alphamap(t))
                submit(MultiplyMask, projection, v, part, image, (GXColor){255,255,255,255});
            if (additive && pass != Mask)
                pass = pass == Masked ? MaskedAdditive : Additive;
            GXColor tint_color = c;
            if (pass == Mask && !model->background) {
                CHECK(t->next->tev);
                tint_color.a = c.a * t->next->tev->konst.a / 255;
            }
            submit(pass, projection, v, part, image, tint_color);
        }
        if (!tex || colors) {
            vita2d_color_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
            CHECK(v);
            for (unsigned j = 0; j < n; ++j) {
                GXColor a = colors ? p[j].color : c;
                if (band) {
                    a.r = c.r;
                    a.g = c.g;
                    a.b = c.b;
                } else if (colors) {
                    a.a = a.a * c.a / 255;
                }
                v[j] = (vita2d_color_vertex){p[j].pos.x, p[j].pos.y, p[j].pos.z, RGBA8(a.r,a.g,a.b,a.a)};
            }
            submit(VertexColor, projection, v, part, NULL, c);
        }
    }
    sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthWriteEnable(vita2d_get_context(), SCE_GXM_DEPTH_WRITE_ENABLED);
    if (card_route == 3) {
        sceGxmPopUserMarker(vita2d_get_context());
        opening_times.layers |= model->background ? 1 : band ? 2 : additive ? 4 : 8;
        unsigned elapsed = sceKernelGetProcessTimeWide() - begin;
        if (model->background) opening_times.background += elapsed;
        else if (band) opening_times.bands += elapsed;
        else if (additive) opening_times.glow += elapsed;
        else opening_times.lettering += elapsed;
    }
    if (model->background) ++background_draws;
    else ++title_draws;
}
