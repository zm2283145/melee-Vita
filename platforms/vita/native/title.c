#include "notice.h"
#include "texture_decoder.h"
#include "texture_swizzle.h"
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/displayfunc.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/lobj.h>
#include <sysdolphin/baselib/wobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/os.h>
#include <math.h>
#include <psp2/kernel/processmgr.h>
#include <string.h>
#include <stdio.h>
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    Vec3 pos;
    Vec3 normal;
    Vec3 binormal, tangent;
    GXColor color;
    float uv[4][2];
    unsigned joint;
} Point;

typedef struct {
    const void* key;
    unsigned first, count;
    int background;
} Model;

// Machine, stand and the largest prize (vertex and batch maxima differ).
static Point points[5732 + 953 + 38276];
static struct { unsigned first, count; SceGxmPrimitiveType type; } parts[264 + 86 + 3857];
static Model models[409];
int menu_active;
unsigned menu_draws;
unsigned menu_archive_us, menu_upload_us;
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
    model->count = 0;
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
            *v = (Point){ .color = {255,255,255,255} };
            for (HSD_VtxDescList* attr = poly->verts; attr->attr != GX_VA_NULL; ++attr) {
                if (attr->attr == GX_VA_PNMTXIDX) {
                    CHECK(menu_active && p < end && *p < 30 && *p % 3 == 0);
                    v->joint = *p++ / 3;
                    continue;
                }
                if (attr->attr == GX_VA_CLR0 && attr->attr_type == GX_DIRECT) {
                    if (menu_active == TrophyLottery && attr->comp_type == GX_RGB565) {
                        CHECK(end - p >= 2);
                        unsigned c = word(p);
                        v->color = (GXColor){(c >> 11)*255/31, ((c >> 5)&63)*255/63, (c&31)*255/31, 255};
                        p += 2;
                        continue;
                    }
                    if (attr->comp_type == GX_RGBA4) {
                        CHECK(end - p >= 2);
                        v->color = (GXColor){(p[0] >> 4)*17, (p[0]&15)*17, (p[1] >> 4)*17, (p[1]&15)*17};
                        p += 2;
                        continue;
                    }
                    if (menu_active && attr->comp_type == GX_RGBA6) {
                        CHECK(end - p >= 3);
                        unsigned rgba = word(p)*256 + p[2];
                        for (int k = 0; k < 4; ++k)
                            ((u8*)&v->color)[k] = ((rgba >> (18 - 6*k)) & 63) * 255 / 63;
                        p += 3;
                        continue;
                    }
                    CHECK(attr->comp_type == GX_RGBA8 && end - p >= 4);
                    memcpy(&v->color, p, 4);
                    p += 4;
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
                if (attr->attr == GX_VA_CLR0) {
                    CHECK(menu_active == TrophyLottery && attr->comp_type == GX_RGBA8 && attr->stride == 4);
                    memcpy(&v->color, src, 4);
                    continue;
                }
                if (menu_active && (attr->attr == GX_VA_NRM || attr->attr == GX_VA_NBT)) {
                    Vec3* vectors[] = {&v->normal, &v->binormal, &v->tangent};
                    unsigned count = attr->attr == GX_VA_NBT ? 3 : 1;
                    unsigned bytes = attr->comp_type == GX_F32 ? 12 : attr->comp_type == GX_S16 ? 6 : 3;
                    CHECK(attr->stride == count * bytes && (bytes != 3 || attr->comp_type == GX_S8));
                    for (unsigned k = 0; k < count; ++k, src += bytes) {
                        if (bytes == 12)
                            *vectors[k] = (Vec3){scalar(src), scalar(src+4), scalar(src+8)};
                        else if (bytes == 6)
                            *vectors[k] = (Vec3){(s16)word(src)/16384.f, (s16)word(src+2)/16384.f,
                                                (s16)word(src+4)/16384.f};
                        else
                            *vectors[k] = (Vec3){(s8)src[0]/64.f, (s8)src[1]/64.f, (s8)src[2]/64.f};
                    }
                    continue;
                }
                CHECK(attr->frac < 24);
                float unit = 1.0f / (1u << attr->frac);
                if (attr->attr == GX_VA_POS) {
                    if (menu_active && attr->comp_type == GX_S16 && attr->stride == 6) {
                        v->pos = (Vec3){(s16)word(src)*unit, (s16)word(src+2)*unit, (s16)word(src+4)*unit};
                        continue;
                    }
                    CHECK(attr->stride == 12 && attr->comp_type == GX_F32);
                    v->pos = (Vec3){scalar(src), scalar(src + 4), scalar(src + 8)};
                } else {
                    CHECK(attr->attr >= GX_VA_TEX0 && attr->attr <= GX_VA_TEX3);
                    float* uv = v->uv[attr->attr - GX_VA_TEX0];
                    if (menu_active && attr->stride == 8 && attr->comp_type == GX_F32) {
                        uv[0] = scalar(src);
                        uv[1] = scalar(src + 4);
                        continue;
                    }
                    if (menu_active && attr->stride == 2 && (attr->comp_type == GX_U8 || attr->comp_type == GX_S8)) {
                        for (int k = 0; k < 2; ++k)
                            uv[k] = (attr->comp_type == GX_S8 ? (s8)src[k] : src[k]) * unit;
                        continue;
                    }
                    CHECK(attr->stride == 4 && (attr->comp_type == GX_U16 || attr->comp_type == GX_S16));
                    for (int k = 0; k < 2; ++k) {
                        int val = word(src + 2*k);
                        uv[k] = (attr->comp_type == GX_S16 ? (s16)val : val) * unit;
                    }
                }
            }
        }
    }
    CHECK(model->count);
}

static struct Image {
    uintptr_t data;
    unsigned w, h, format, wrap, palette;
    vita2d_texture* texture;
    const void* lut;
} scene_images[1842];
// The pinned title's immutable textures outlive the relocated archive.
static struct Image title_images[502];
static struct Image* images = scene_images;
static unsigned title_count;
static uintptr_t title_base;
static struct {
    HSD_ImageDesc* image;
    HSD_TObjDesc* texture;
} pending[365];
static unsigned pending_count;
static unsigned image_count;
static vita2d_texture *backdrop, *alternate;
static bool drawing_backdrop;
static bool second_bank;

unsigned title_bind_images(HSD_Archive* archive)
{
    if (card_route != 3) return 0;
    CHECK(!image_count && !title_base);
    title_base = (uintptr_t)archive->data;
    images = title_images;
    image_count = title_count;
    return title_count;
}

static int in_archive(const HSD_Archive* a, const void* data)
{
    return (uintptr_t)data - (uintptr_t)a->data < a->header.data_size;
}

void menu_release_prize(HSD_Archive* archive)
{
    // The stand can be loaded after the first prize and outlive it.
    vita2d_wait_rendering_done();
    for (unsigned i = image_count; i-- > 0;) {
        if (!in_archive(archive, (const void*)images[i].data)) continue;
        vita2d_free_texture(images[i].texture);
        images[i] = images[--image_count];
    }
    unsigned first = 0;
    while (first < model_count && !in_archive(archive, models[first].key)) ++first;
    CHECK(first < model_count);
    unsigned end = first + 1;
    while (end < model_count && in_archive(archive, models[end].key)) ++end;
    unsigned part = models[first].first, point = parts[part].first;
    unsigned next_part = end == model_count ? part_count : models[end].first;
    unsigned next_point = end == model_count ? point_count : parts[next_part].first;
    unsigned removed_parts = next_part - part, removed_points = next_point - point;
    memmove(points + point, points + next_point, (point_count - next_point) * sizeof(*points));
    for (unsigned i = next_part; i < part_count; ++i) {
        parts[i].first -= removed_points;
        parts[i - removed_parts] = parts[i];
    }
    for (unsigned i = end; i < model_count; ++i) models[i].first -= removed_parts;
    memmove(models + first, models + end, (model_count - end) * sizeof(*models));
    model_count -= end - first;
    part_count -= removed_parts;
    point_count -= removed_points;
    lottery_prize_active = false;
}

void title_release(void)
{
    CHECK(!drawing_backdrop);
    title_probe = false;
    if (card_route != 3) {
        if (backdrop) vita2d_free_texture(backdrop);
        if (alternate) vita2d_free_texture(alternate);
        backdrop = alternate = NULL;
    }
    pending_count = menu_upload_us = 0;
    if (title_base) {
        title_count = image_count;
        images = scene_images;
        image_count = 0;
        title_base = 0;
    }
    while (image_count) vita2d_free_texture(images[--image_count].texture);
    model_count = part_count = point_count = 0;
    lottery_prize_active = false;
    memset(models, 0, sizeof(models));
}

enum { Raw, Opaque, WhiteMask, SkyMask, SkyBlue, SkyRed, RayMask, Inverse, InverseOpaque, Squared, InverseAlpha,
       DoubleAlpha, DoubleInverseAlpha, InverseWhiteMask };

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

static unsigned menu_palette(const void* lut, unsigned format, unsigned active)
{
    if (lut) return (uintptr_t)lut;
    if ((active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) && (format == GX_TF_I4 || format == GX_TF_I8))
        return WhiteMask;
    return Raw;
}

enum { PointMin = 16, PointMag = 32 };

static unsigned sampler_key(unsigned s, unsigned t, GXTexFilter mag, const HSD_TexLODDesc* lod)
{
    if (!menu_active) return s;
    unsigned key = s | (t << 2);
    if (menu_active == TrophyLottery) {
        if (lod && lod->minFilt == GX_NEAR) key |= PointMin;
        if (mag == GX_NEAR) key |= PointMag;
    }
    return key;
}

static vita2d_texture* lookup_image(HSD_ImageDesc* im, unsigned wrap, unsigned palette, const void* lut)
{
    for (unsigned i = 0; i < image_count; ++i)
        if (images[i].data == (uintptr_t)im->image_ptr - title_base && images[i].w == im->width &&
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

static void load_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex, unsigned palette)
{
    static const SceGxmTextureAddrMode modes[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    unsigned w = im->width, h = im->height, wrap = tex->wrap_s;
    CHECK((menu_active || wrap == tex->wrap_t) && wrap < COUNT(modes) && tex->wrap_t < COUNT(modes));
    wrap = sampler_key(wrap, tex->wrap_t, tex->magFilt, tex->lod);
    HSD_TlutDesc* lut = tex->tlutdesc;
    const void* key = lut && !menu_active ? lut->lut : NULL;
    if (lookup_image(im, wrap, palette, key)) return;
    CHECK(image_count < (title_base ? COUNT(title_images) : COUNT(scene_images)));
    static uint32_t pixels[512 * 512];
    CHECK(!melee_vita_decode_texture_raw(im->image_ptr, w, h, im->format,
                                         lut ? (const u8*)lut->lut : NULL, lut ? lut->fmt : 0, lut ? lut->n_entries : 0,
                                         pixels, COUNT(pixels)));
    for (unsigned i = 0; i < w*h; ++i) {
        unsigned x = pixels[i] & 255;
        if (palette == Opaque || palette == InverseOpaque) pixels[i] |= 0xff000000u;
        if (palette == WhiteMask || palette == InverseWhiteMask) pixels[i] |= 0xffffff;
        if (palette == InverseAlpha || palette == InverseWhiteMask) pixels[i] ^= 0xff000000u;
        if (palette == DoubleAlpha || palette == DoubleInverseAlpha) {
            unsigned a = pixels[i] >> 24;
            if (palette == DoubleInverseAlpha) a = 255 - a;
            pixels[i] = (pixels[i] & 0xffffffu) | ((a > 127 ? 255u : 2 * a) << 24);
        }
        if (palette == Inverse || palette == InverseOpaque) pixels[i] ^= 0xffffff;
        if (palette == Squared) {
            unsigned y = (x*x + 127)/255;
            pixels[i] = RGBA8(y,y,y,x);
        }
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
    if ((tex->wrap_s || tex->wrap_t) && melee_vita_swizzle_supported(w, h)) {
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
        CHECK(!sceGxmTextureSetUAddrMode(&image->gxm_tex, modes[tex->wrap_s]));
        CHECK(!sceGxmTextureSetVAddrMode(&image->gxm_tex, modes[tex->wrap_t]));
    } else {
        CHECK(!wrap || menu_active);
        unsigned pitch = vita2d_texture_get_stride(image) / 4;
        CHECK(pitch >= w);
        for (unsigned y = 0; y < h; ++y) memcpy(dst + pitch*y, pixels + w*y, w*4);
    }
    vita2d_texture_set_filters(image, wrap & PointMin ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR,
                               wrap & PointMag ? SCE_GXM_TEXTURE_FILTER_POINT : SCE_GXM_TEXTURE_FILTER_LINEAR);
    CHECK(!title_base || !key);
    images[image_count++] = (struct Image){(uintptr_t)im->image_ptr - title_base, w, h,
                                           im->format, wrap, palette, image, key};
}

void model_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex, bool stage)
{
    load_texture(im, tex, stage ? Raw : palette_for(model_count - 1, tex->id));
}

void menu_queue_texture(HSD_ImageDesc* image, HSD_TObjDesc* texture)
{
    CHECK(pending_count < COUNT(pending));
    pending[pending_count++] = (typeof(pending[0])){image, texture};
}

// Cursor tracks are registered last. Warm one key per frame so entering a
// submenu doesn't upload all of its word labels in the first draw.
void menu_warm_texture(void)
{
    if (!pending_count) return;
    uint64_t start = sceKernelGetProcessTimeWide();
    --pending_count;
    HSD_ImageDesc* im = pending[pending_count].image;
    HSD_TObjDesc* tex = pending[pending_count].texture;
    unsigned palette = menu_palette(tex->tlutdesc ? tex->tlutdesc->lut : NULL, im->format,
                                    tex->tev ? tex->tev->active : 0);
    load_texture(im, tex, palette);
    if (im->format == GX_TF_IA4 && im->width == 176 && im->height == 30)
        load_texture(im, tex, Inverse);
    menu_upload_us += sceKernelGetProcessTimeWide() - start;
}

static HSD_Tlut* current_lut(HSD_TObj* t)
{
    return t->tlut_no == (u8)-1 ? t->tlut : t->tluttbl[t->tlut_no];
}

static vita2d_texture* menu_texture(HSD_TObj* t, unsigned palette)
{
    unsigned wrap = sampler_key(t->wrap_s, t->wrap_t, t->magFilt, t->lod);
    vita2d_texture* image = lookup(t->imagedesc, wrap, palette);
    if (image) return image;
    uint64_t start = sceKernelGetProcessTimeWide();
    HSD_TObjDesc desc = {.wrap_s = t->wrap_s, .wrap_t = t->wrap_t, .magFilt = t->magFilt, .lod = t->lod};
    HSD_TlutDesc lut;
    HSD_Tlut* selected = current_lut(t);
    if (selected) {
        lut = (HSD_TlutDesc){.lut = selected->lut, .fmt = selected->fmt, .n_entries = selected->n_entries};
        desc.tlutdesc = &lut;
    }
    load_texture(t->imagedesc, &desc, palette);
    menu_upload_us += sceKernelGetProcessTimeWide() - start;
    return lookup(t->imagedesc, wrap, palette);
}

// Title letters and background layers have independent mask and color UVs.
// Keep coverage in destination alpha between the two native GXM draws.
enum { Mask, MultiplyMask, AddMask, BlendMask, Masked, Translucent, Additive, MaskedAdditive, EmbossSubtract,
       Modulate, BlendRGB, AddRed, AddGreen, AddBlue, SubtractMask, MaskedSubtract,
       Resolve, VertexColor, VertexMask, VertexMultiplyMask, VertexMasked, VertexMaskedAdditive, PassCount };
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
        int channel = i >= AddRed && i <= AddBlue;
        int subtract = i == EmbossSubtract || i == MaskedSubtract;
        int masked = channel || i == Masked || i == MaskedAdditive || i == MaskedSubtract ||
                     i == VertexMasked || i == VertexMaskedAdditive;
        int additive = channel || i == Additive || i == MaskedAdditive || subtract || i == VertexMaskedAdditive;
        int mask = i <= BlendMask || i == SubtractMask || i == VertexMask || i == VertexMultiplyMask;
        SceGxmBlendInfo blend = {
            .colorMask = mask ? SCE_GXM_COLOR_MASK_A : SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = i == SubtractMask ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = i == MultiplyMask || i == VertexMultiplyMask ? SCE_GXM_BLEND_FACTOR_DST_ALPHA :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = i == AddMask || i == SubtractMask ? SCE_GXM_BLEND_FACTOR_ONE :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = subtract ? SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = i == BlendRGB ? SCE_GXM_BLEND_FACTOR_SRC_COLOR :
                        i == Modulate ? SCE_GXM_BLEND_FACTOR_DST_COLOR :
                        masked ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = i == BlendRGB ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR :
                        i == Modulate ? SCE_GXM_BLEND_FACTOR_ZERO : additive ? SCE_GXM_BLEND_FACTOR_ONE :
                        masked ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        };
        if (channel) {
            const unsigned masks[] = {SCE_GXM_COLOR_MASK_R, SCE_GXM_COLOR_MASK_G, SCE_GXM_COLOR_MASK_B};
            blend.colorMask = masks[i - AddRed];
        }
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

static void prepare_backdrop(void)
{
    if (backdrop) return;
    backdrop = vita2d_create_empty_texture_rendertarget(480, 272, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    CHECK(backdrop);
    vita2d_texture_set_filters(backdrop, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void title_begin(bool overlap, bool standalone)
{
    if (menu_active == CharacterSelect || menu_active == TrophyLottery) {
        // Neither scene has reduced meshes. Large prizes can use the entire
        // pool, so retire GPU reads (not scanout) before reusing it.
        static unsigned bank;
        static bool full_pool;
        if (overlap && menu_active == TrophyLottery && lottery_prize_active) {
            uint64_t before = sceKernelGetProcessTimeWide();
            vita2d_wait_rendering_done();
            opening_times.gpu_wait = sceKernelGetProcessTimeWide() - before;
            opening_times.finish += opening_times.gpu_wait;
            bank = 0;
        } else if (overlap && full_pool) {
            // menu_release_prize already fenced the last full-pool frame.
            bank = 0;
        } else if (overlap) {
            // Vita2D queues at most two pending swaps. The third swap retires
            // the oldest frame before its vertex bank is reused.
            CHECK((live_css || live_lottery()) && vita2d_pool_free_space() >= (CssFrameBanks - bank - 1) * NoticeFrameBytes);
            bank = (bank + 1) % CssFrameBanks;
            ++opening_times.pipelined;
        } else {
            bank = 0;
        }
        full_pool = menu_active == TrophyLottery && lottery_prize_active;
        vita2d_pool_reset();
        if (bank) CHECK(vita2d_pool_malloc(bank * NoticeFrameBytes));
        begin_target(NULL);
        return;
    }
    if (menu_active || standalone) prepare_backdrop();
    if (overlap) {
        CHECK(backdrop);
        vita2d_texture* previous = backdrop;
        backdrop = alternate;
        alternate = previous;
        prepare_backdrop();
        ++opening_times.pipelined;
    }
    drawing_backdrop = backdrop != NULL;
    if (!drawing_backdrop) {
        vita2d_start_drawing();
        return;
    }
    // Alternate whole-frame banks. The backdrop fence retires the preceding
    // frame before its bank comes around again, including the HUD vertices.
    second_bank = overlap && !second_bank;
    if (second_bank) CHECK(vita2d_pool_free_space() >= (live_css ? CssFrameBanks - 1 : 1) * NoticeFrameBytes);
    vita2d_pool_reset();
    if (second_bank) CHECK(vita2d_pool_malloc(NoticeFrameBytes));
    begin_target(backdrop);
}

static unsigned resolve_to(vita2d_texture* target)
{
    vita2d_end_drawing();
    // Upload the next unused menu key while the GPU draws the backdrop.
    if (live_css && menu_active == SharedMenu && !target) menu_warm_texture();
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
    if (drawing_backdrop) ++opening_times.reduced_passes;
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
    CHECK(fprintf(log, "TITLE TARGET background=%u reduced=%u reduced_rays=%u\n",
                  opening_times.background_passes, opening_times.reduced_passes,
                  opening_times.reduced_rays) > 0);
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

static void vertex_texture(const float* projection, unsigned part, vita2d_color_vertex* vc,
                           vita2d_texture_vertex* uv, vita2d_texture* image, int translucent,
                           int texture_alpha, int additive)
{
    GXColor white = {255, 255, 255, 255};
    if (!translucent && !additive) {
        submit(VertexColor, projection, vc, part, NULL, white);
        submit(Modulate, projection, uv, part, image, white);
        return;
    }
    // Preserve the backdrop while multiplying two independently interpolated
    // sources. Destination alpha holds coverage, then coverage times R, G or B.
    if (!additive) {
        submit(VertexMask, projection, vc, part, NULL, white);
        if (texture_alpha) submit(MultiplyMask, projection, uv, part, image, white);
        submit(Masked, projection, uv, part, image, (GXColor){0, 0, 0, 255});
    }
    for (unsigned k = 0; k < 3; ++k) {
        unsigned n = parts[part].count;
        vita2d_color_vertex* channel = vita2d_pool_memalign(n * sizeof(*channel), 16);
        CHECK(channel);
        for (unsigned j = 0; j < n; ++j) {
            channel[j] = vc[j];
            channel[j].color = (vc[j].color >> (8*k)) << 24;
        }
        submit(VertexMask, projection, vc, part, NULL, white);
        if (texture_alpha) submit(MultiplyMask, projection, uv, part, image, white);
        submit(VertexMultiplyMask, projection, channel, part, NULL, white);
        submit(AddRed + k, projection, uv, part, image, white);
    }
}

static unsigned menu_matrices(HSD_PObj* p, Mtx view, Mtx model, Mtx out[10])
{
    if ((p->flags & 0x3000) != POBJ_ENVELOPE) {
        C_MTXCopy(model, out[0]);
        return 1;
    }
    unsigned count = 0;
    Mtx node;
    MtxPtr right = _HSD_mkEnvelopeModelNodeMtx(HSD_JObjGetCurrent(), node);
    for (HSD_SList* l = p->u.envelope_list; l; l = l->next) {
        CHECK(count < 10 && l->data);
        Mtx blend = {0};
        for (HSD_Envelope* e = l->data; e; e = e->next) {
            HSD_JObj* j = e->jobj;
            HSD_JObjSetupMatrix(j);
            Mtx tmp;
            if (right || e->weight < 1) {
                CHECK(j->envelopemtx);
                C_MTXConcat(j->mtx, j->envelopemtx, tmp);
            } else C_MTXCopy(j->mtx, tmp);
            for (int r = 0; r < 3; ++r)
                for (int c = 0; c < 4; ++c) blend[r][c] += tmp[r][c] * e->weight;
        }
        if (right) C_MTXConcat(blend, right, blend);
        C_MTXConcat(view, blend, out[count++]);
    }
    return count;
}

static float saturate(float x)
{
    return x < 0 ? 0 : x > 1 ? 1 : x;
}

// The native texture program takes one tint per primitive. Sample lighting
// at the strip center, using the same blended transforms as its vertices.
static GXColor menu_tint(HSD_MObj* mat, GXColor color, Mtx view, MtxPtr joint, Vec3 center,
                         Vec3 normal, HSD_LObj* lights, HSD_Fog* fog)
{
    float shade[3] = {0}, highlight[3] = {0};
    if (mat->rendermode & RENDER_DIFFUSE) {
        float length = sqrtf(normal.x*normal.x + normal.y*normal.y + normal.z*normal.z);
        for (HSD_LObj* l = lights; l; l = l->next) {
            if (l->flags & LOBJ_HIDDEN) continue;
            if ((l->flags & LOBJ_TYPE_MASK) == LOBJ_AMBIENT) {
                for (int k = 0; k < 3; ++k)
                    shade[k] += ((u8*)&mat->mat->ambient)[k] * ((u8*)&l->color)[k] / 65025.f;
                continue;
            }
            int infinite = (l->flags & LOBJ_TYPE_MASK) == LOBJ_INFINITE;
            CHECK(l->position && (infinite || l->u.point.dist_func == GX_DA_STEEP));
            Vec3 p;
            if (infinite) C_MTXMultVecSR(view, &l->position->pos, &p);
            else {
                C_MTXMultVec(view, &l->position->pos, &p);
                p.x -= center.x;
                p.y -= center.y;
                p.z -= center.z;
            }
            float x = p.x, y = p.y, z = p.z;
            float d2 = x*x + y*y + z*z;
            if (!length || !d2) continue;
            float dot = (x*normal.x + y*normal.y + z*normal.z)/(length*sqrtf(d2));
            float intensity = saturate(dot);
            if (!infinite) {
                float br = l->u.point.ref_br, dist = l->u.point.ref_dist;
                intensity /= 1 + d2*(1-br)/(br*dist*dist);
            }
            if (l->flags & LOBJ_DIFFUSE)
                for (int k = 0; k < 3; ++k) shade[k] += intensity*((u8*)&l->color)[k]/255.f;
            if (menu_active == TrophyLottery && (l->flags & LOBJ_SPECULAR) &&
                (mat->rendermode & RENDER_SPECULAR) && dot > 0) {
                // HSD evaluates the half vector at the joint, not at the camera axis.
                Vec3 eye = {-joint[0][3], -joint[1][3], -joint[2][3]};
                if (!infinite) {
                    x += center.x + eye.x;
                    y += center.y + eye.y;
                    z += center.z + eye.z;
                }
                float light_len = sqrtf(x*x + y*y + z*z);
                float eye_len = sqrtf(eye.x*eye.x + eye.y*eye.y + eye.z*eye.z);
                if (!light_len || !eye_len) continue;
                Vec3 h = {x/light_len + eye.x/eye_len, y/light_len + eye.y/eye_len,
                          z/light_len + eye.z/eye_len};
                float len = sqrtf(h.x*h.x + h.y*h.y + h.z*h.z);
                if (len > 0) {
                    float nh = saturate((normal.x*h.x + normal.y*h.y + normal.z*h.z)/(length*len));
                    // HSD_LObjSetup uses a quadratic numerator and attenuation.
                    float k0 = 0.5f * mat->mat->shininess;
                    float spec = nh > 0 ? nh*nh / (k0 + (1.f - k0)*nh*nh) : 0;
                    for (int k = 0; k < 3; ++k)
                        highlight[k] += spec * ((u8*)&l->color)[k] * ((u8*)&mat->mat->specular)[k] / 255.f;
                }
            }
        }
    }
    float fade = fog ? saturate((-center.z-fog->start)/(fog->end-fog->start)) : 0;
    for (int k = 0; k < 3; ++k) {
        float c = ((u8*)&color)[k];
        if (mat->rendermode & RENDER_DIFFUSE) c *= saturate(shade[k]);
        if (highlight[k]) c = fminf(255.f, c + highlight[k]);
        if (fade) c += (((u8*)&fog->color)[k]-c)*fade;
        ((u8*)&color)[k] = c + 0.5f;
    }
    return color;
}

static void emboss(const float* projection, unsigned part, Point* pt, Mtx* joints,
                   Mtx view, HSD_LObj* lights, vita2d_texture_vertex* uv,
                   vita2d_texture* height, GXColor ink, int intensity_mask)
{
    while (lights && (!(lights->flags & LOBJ_DIFFUSE) || (lights->flags & LOBJ_HIDDEN) ||
                      !lights->position)) lights = lights->next;
    CHECK(lights);
    Vec3 light;
    int infinite = (lights->flags & LOBJ_TYPE_MASK) == LOBJ_INFINITE;
    if (infinite) C_MTXMultVecSR(view, &lights->position->pos, &light);
    else C_MTXMultVec(view, &lights->position->pos, &light);
    unsigned n = parts[part].count;
    vita2d_texture_vertex* shifted = vita2d_pool_memalign(n * sizeof(*shifted), 16);
    CHECK(shifted);
    for (unsigned j = 0; j < n; ++j) {
        MtxPtr m = joints[pt[j].joint];
        Vec3 b, t, normal;
        C_MTXMultVecSR(m, &pt[j].binormal, &b);
        C_MTXMultVecSR(m, &pt[j].tangent, &t);
        C_MTXMultVecSR(m, &pt[j].normal, &normal);
        Vec3 d = {light.x - uv[j].x, light.y - uv[j].y, light.z - uv[j].z};
        if (infinite) d = light;
        float len = sqrtf((d.x*d.x + d.y*d.y + d.z*d.z) *
                          (normal.x*normal.x + normal.y*normal.y + normal.z*normal.z));
        shifted[j] = uv[j];
        if (len) {
            shifted[j].u += (d.x*b.x + d.y*b.y + d.z*b.z) / len;
            shifted[j].v += (d.x*t.x + d.y*t.y + d.z*t.z) / len;
        }
    }
    if (intensity_mask) {
        // RGB is unsigned. Compute each sign of the height difference in alpha
        // before touching the wood color, so equal samples cancel even on dark faces.
        GXColor white = {255, 255, 255, 255};
        submit(Mask, projection, uv, part, height, white);
        submit(SubtractMask, projection, shifted, part, height, white);
        submit(MaskedAdditive, projection, uv, part, height, ink);
        submit(Mask, projection, shifted, part, height, white);
        submit(SubtractMask, projection, uv, part, height, white);
        submit(MaskedSubtract, projection, uv, part, height, ink);
        return;
    }
    // Subtract first so the bright coin face doesn't saturate before the second sample.
    submit(EmbossSubtract, projection, shifted, part, height, ink);
    submit(Additive, projection, uv, part, height, ink);
}

void menu_draw_object(HSD_DObj* object, Mtx view, Mtx model, float sx, float sy,
                      HSD_LObj* lights, HSD_Fog* fog, float depth_scale, float depth_offset)
{
    HSD_MObj* mat = object->mobj;
    GXColor color = mat->mat->diffuse;
    color.a = mat->mat->alpha * 255 + 0.5f;
    if (!color.a) return;
    // The curved strip fades at its ends. Fill 960 pixels from its solid
    // inner 640, leaving both animated lettering meshes at their original size.
    if (menu_active == CharacterSelect && object->pobj && object->pobj->display == css_ready_backdrop)
        sx *= 1.5f;
    // ConTop retracts its glints to 1e-5. HSD clamps animated scales to
    // 1e-3, leaving subpixel strips that can still hit a GXM sample.
    if (mat->tobj && mat->tobj->imagedesc->width == 8 && mat->tobj->imagedesc->height == 32 &&
        mat->tobj->wrap_s == GX_MIRROR && fabsf(HSD_JObjGetScaleY(HSD_JObjGetCurrent())) <= 1e-3f)
        return;
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    SceGxmContext* ctx = vita2d_get_context();
    int lottery = menu_active == TrophyLottery;
    SceGxmDepthFunc test = lottery && !(mat->rendermode & RENDER_ZMODE_ALWAYS) ?
        SCE_GXM_DEPTH_FUNC_LESS_EQUAL : SCE_GXM_DEPTH_FUNC_ALWAYS;
    sceGxmSetFrontDepthFunc(ctx, test);
    if (lottery) {
        SceGxmDepthWriteMode write = mat->rendermode & RENDER_NO_ZUPDATE ?
            SCE_GXM_DEPTH_WRITE_DISABLED : SCE_GXM_DEPTH_WRITE_ENABLED;
        sceGxmSetBackDepthFunc(ctx, test);
        sceGxmSetFrontDepthWriteEnable(ctx, write);
        sceGxmSetBackDepthWriteEnable(ctx, write);
    }
    for (HSD_TObj* t = mat->tobj; t; t = t->next) HSD_TOBJ_METHOD(t)->make_mtx(t);
    // A trailing height map embosses the diffuse image; it is not an alpha mask.
    HSD_TObj* diffuse = mat->tobj;
    int embossed_diffuse = lottery && diffuse && diffuse->next && !diffuse->next->next &&
                           tobj_colormap(diffuse) == TEX_COLORMAP_BLEND && diffuse->blending == 1.f &&
                           tobj_alphamap(diffuse) == TEX_ALPHAMAP_NONE && tobj_bump(diffuse->next) &&
                           tobj_colormap(diffuse->next) == TEX_COLORMAP_NONE;
    int intensity_mask = embossed_diffuse && (diffuse->next->imagedesc->format == GX_TF_I4 ||
                                             diffuse->next->imagedesc->format == GX_TF_I8);
    for (HSD_PObj* p = object->pobj; p; p = p->next) {
        unsigned id = 0;
        while (id < model_count && models[id].key != p->display) ++id;
        CHECK(id < model_count);
        Model* mesh = &models[id];
        if (!mesh->background) title_resolve();
        unsigned before = opening_times.passes;
        Mtx joints[10];
        unsigned count = menu_matrices(p, view, model, joints);
        float projection[16] = {[0] = sx / (mesh->background ? 362 : 480), [5] = -sy / 272,
                                [10] = lottery ? depth_scale : -0.5f, [11] = -1,
                                [14] = lottery ? depth_offset : 0};
        sceGxmSetCullMode(vita2d_get_context(), p->flags & 0x8000 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE);
        for (unsigned part = mesh->first; part < mesh->first + mesh->count; ++part) {
            unsigned n = parts[part].count;
            Point* pt = points + parts[part].first;
            static Vec3 positions[COUNT(points)];
            Vec3 center = {0}, normal = {0};
            for (unsigned j = 0; j < n; ++j) {
                CHECK(pt[j].joint < count);
                MtxPtr m = joints[pt[j].joint];
                C_MTXMultVec(m, &pt[j].pos, &positions[j]);
                if (mat->rendermode & RENDER_DIFFUSE) {
                    Vec3 v = pt[j].normal;
                    center.x += positions[j].x;
                    center.y += positions[j].y;
                    normal.x += m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z;
                    normal.y += m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z;
                    normal.z += m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z;
                }
                center.z += positions[j].z;
            }
            center.x /= n; center.y /= n; center.z /= n;
            GXColor base = menu_tint(mat, color, view, joints[pt->joint], center, normal, lights, fog);
            int additive = mat->pe && mat->pe->dst_factor == GX_BL_ONE;
            vita2d_texture_vertex* first_uv = NULL;
            vita2d_texture_vertex* bump_uv = NULL;
            vita2d_texture* height = NULL;
            GXColor first_ink = base;
            for (HSD_TObj* t = mat->tobj; t; t = t->next) {
                vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v && t->src >= GX_TG_TEX0 && t->src <= GX_TG_TEX3);
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q = positions[j];
                    float* uv = pt[j].uv[t->src - GX_TG_TEX0];
                    float reflection[2];
                    if (lottery && tobj_coord(t) == TEX_COORD_REFLECTION) {
                        Vec3 normal;
                        C_MTXMultVecSR(joints[pt[j].joint], &pt[j].normal, &normal);
                        float len = sqrtf(normal.x*normal.x + normal.y*normal.y + normal.z*normal.z);
                        float factor = len ? 0.5f/len : 0;
                        reflection[0] = 0.5f + normal.x * factor;
                        reflection[1] = 0.5f - normal.y * factor;
                        uv = reflection;
                    }
                    v[j] = (vita2d_texture_vertex){q.x,q.y,q.z,
                        t->mtx[0][0]*uv[0] + t->mtx[0][1]*uv[1] + t->mtx[0][3],
                        t->mtx[1][0]*uv[0] + t->mtx[1][1]*uv[1] + t->mtx[1][3]};
                }
                unsigned active = t->tev ? t->tev->active : 0;
                HSD_Tlut* lut = current_lut(t);
                unsigned palette = menu_palette(lut ? lut->lut : NULL, t->imagedesc->format, active);
                int mix = !lut && (active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) && !t->next && t == mat->tobj &&
                          !(mat->rendermode & RENDER_VERTEX) &&
                          (t->tev->tev0.r != t->tev->konst.r || t->tev->tev0.g != t->tev->konst.g ||
                           t->tev->tev0.b != t->tev->konst.b);
                if (mix) palette = Raw;
                if (tobj_alphamap(t) == TEX_ALPHAMAP_NONE && !lut) palette = Opaque;
                if (intensity_mask && tobj_bump(t)) palette = WhiteMask;
                int gradient = lottery && (mat->rendermode & RENDER_VERTEX) &&
                               t->imagedesc->format == GX_TF_I4;
                int reel = gradient && !additive && tobj_alphamap(t) == TEX_ALPHAMAP_NONE &&
                           tobj_colormap(t) == TEX_COLORMAP_MODULATE;
                if (reel) palette = InverseAlpha;
                // On additive strips, intensity scales the contribution to the destination.
                if (gradient && additive && palette == Opaque) palette = Raw;
                // The bet fades from tev0.a to konst.a as intensity increases.
                int inverse = lottery && palette == WhiteMask &&
                              (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) &&
                              t->tev->alpha_a == TOBJ_TEV_CA_TEX0_A &&
                              t->tev->alpha_b == TOBJ_TEV_CA_KONST_A &&
                              t->tev->alpha_c == GX_CA_TEXA && t->tev->alpha_d == GX_CA_ZERO &&
                              t->tev->tev0.a == 255 && !t->tev->konst.a;
                if (inverse) palette = InverseWhiteMask;
                // Both CSS shutters share one IA8 image. Each half doubles
                // and clamps its own coverage, with opposite endpoints.
                int shutter = menu_active == CharacterSelect && (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) &&
                              t->tev->alpha_scale == GX_CS_SCALE_2;
                if (shutter) {
                    CHECK(t->imagedesc->format == GX_TF_IA8 && t->tev->alpha_op == GX_TEV_ADD &&
                          t->tev->alpha_bias == GX_TB_ZERO && t->tev->alpha_clamp &&
                          t->tev->alpha_a == TOBJ_TEV_CA_TEX0_A && t->tev->alpha_b == TOBJ_TEV_CA_KONST_A &&
                          t->tev->alpha_c == GX_CA_TEXA && t->tev->alpha_d == GX_CA_ZERO &&
                          (t->tev->konst.a == 0 || t->tev->konst.a == 255) &&
                          t->tev->tev0.a == 255 - t->tev->konst.a);
                    palette = t->tev->konst.a ? DoubleAlpha : DoubleInverseAlpha;
                }
                vita2d_texture* image = menu_texture(t, palette);
                GXColor ink = base;
                if (active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) {
                    ink.r = base.r * t->tev->konst.r / 255;
                    ink.g = base.g * t->tev->konst.g / 255;
                    ink.b = base.b * t->tev->konst.b / 255;
                }
                if (!shutter && !inverse && (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) && t->tev->alpha_c == GX_CA_TEXA)
                    ink.a = color.a * t->tev->konst.a / 255;
                if (lottery && tobj_bump(t)) {
                    bump_uv = v;
                    height = image;
                    if (t->next || embossed_diffuse) continue;
                }
                if (embossed_diffuse) {
                    submit(Translucent, projection, v, part, image, ink);
                    continue;
                }
                if (lottery && (tobj_bump(t) || (tobj_colormap(t) == TEX_COLORMAP_BLEND && !t->blending)) && !t->next) {
                    vita2d_color_vertex* vc = vita2d_pool_memalign(n * sizeof(*vc), 16);
                    CHECK(vc);
                    for (unsigned j = 0; j < n; ++j) {
                        Vec3 vnormal;
                        C_MTXMultVecSR(joints[pt[j].joint], &pt[j].normal, &vnormal);
                        GXColor c = menu_tint(mat, color, view, joints[pt[j].joint], positions[j], vnormal, lights, fog);
                        vc[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(c.r,c.g,c.b,c.a)};
                    }
                    submit(VertexColor, projection, vc, part, NULL, color);
                } else if (lottery && tobj_colormap(t) == TEX_COLORMAP_RGB_MASK &&
                           tobj_alphamap(t) == TEX_ALPHAMAP_NONE) {
                    // The opaque prize layer uses each RGB component as its own weight.
                    if (!first_uv) {
                        vita2d_color_vertex* vc = vita2d_pool_memalign(n * sizeof(*vc), 16);
                        CHECK(vc);
                        for (unsigned j = 0; j < n; ++j)
                            vc[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(base.r,base.g,base.b,255)};
                        submit(VertexColor, projection, vc, part, NULL, base);
                    }
                    submit(BlendRGB, projection, v, part, image, (GXColor){255,255,255,255});
                } else if (t->next) {
                    first_uv = v;
                    first_ink = ink;
                    if (lottery && tobj_colormap(t->next) == TEX_COLORMAP_RGB_MASK &&
                        tobj_alphamap(t->next) == TEX_ALPHAMAP_NONE)
                        submit(Translucent, projection, v, part, image, ink);
                    else if (tobj_colormap(t->next) != TEX_COLORMAP_PASS)
                        submit(Mask, projection, v, part, image, ink);
                } else if (tobj_colormap(t) == TEX_COLORMAP_RGB_MASK) {
                    // ConTop mixes the teal plate with its scrolling intensity
                    // map: both RGB and coverage use a*(1-x) + x*x.
                    CHECK(tobj_alphamap(t) == TEX_ALPHAMAP_ALPHA_MASK);
                    GXColor white = {255,255,255,255};
                    if (!first_uv) {
                        CHECK(menu_active == TrophyLottery && t->imagedesc->format == GX_TF_I4);
                        submit(Mask, projection, v, part, menu_texture(t, Opaque), base);
                    }
                    submit(BlendMask, projection, v, part, image, white);
                    submit(Masked, projection, v, part, menu_texture(t, Inverse), first_ink);
                    submit(MaskedAdditive, projection, v, part, menu_texture(t, Squared), white);
                } else if (tobj_colormap(t) == TEX_COLORMAP_PASS) {
                    CHECK(first_uv && tobj_alphamap(t) == TEX_ALPHAMAP_MODULATE &&
                          (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) &&
                          t->tev->alpha_a == TOBJ_TEV_CA_TEX0_A && t->tev->alpha_b == TOBJ_TEV_CA_KONST_A &&
                          t->tev->alpha_c == GX_CA_TEXA && t->tev->alpha_d == GX_CA_ZERO);
                    // ConTop animates both ends of the scan: (1-x)*tev0.a + x*konst.a.
                    // Apply the word mask only after combining the two endpoints.
                    vita2d_texture* words = menu_texture(mat->tobj, WhiteMask);
                    if (t->tev->tev0.a == t->tev->konst.a) {
                        first_ink.a = (first_ink.a * t->tev->konst.a + 127) / 255;
                        submit(additive ? Additive : Translucent, projection, first_uv, part, words, first_ink);
                    } else {
                        ink.a = t->tev->konst.a;
                        submit(Mask, projection, v, part, image, ink);
                        if (t->tev->tev0.a) {
                            ink.a = t->tev->tev0.a;
                            submit(AddMask, projection, v, part, menu_texture(t, InverseAlpha), ink);
                        }
                        submit(MultiplyMask, projection, first_uv, part, words, first_ink);
                        submit(additive ? MaskedAdditive : Masked, projection, first_uv, part, words, first_ink);
                    }
                } else if (mat->rendermode & RENDER_VERTEX) {
                    vita2d_color_vertex* vc = vita2d_pool_memalign(n * sizeof(*vc), 16);
                    CHECK(vc && !t->next);
                    GXColor rgb = pt[0].color;
                    for (unsigned j = 0; j < n; ++j) {
                        GXColor c = pt[j].color;
                        if (lottery && !gradient) {
                            if (!(mat->rendermode & RENDER_XLU)) c.a = 255;
                        } else if (gradient) {
                            c.r = c.r * ink.r / 255;
                            c.g = c.g * ink.g / 255;
                            c.b = c.b * ink.b / 255;
                        } else CHECK(c.r == rgb.r && c.g == rgb.g && c.b == rgb.b);
                        vc[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(c.r,c.g,c.b,c.a)};
                    }
                    if (lottery && tobj_colormap(t) == TEX_COLORMAP_BLEND && t->blending == 1.f)
                        ink = (GXColor){255,255,255,255};
                    else {
                        ink.r = rgb.r * ink.r / 255;
                        ink.g = rgb.g * ink.g / 255;
                        ink.b = rgb.b * ink.b / 255;
                    }
                    ink.a = 255;
                    if (lottery && !gradient && tobj_colormap(t) == TEX_COLORMAP_MODULATE) {
                        vertex_texture(projection, part, vc, v, image, mat->rendermode & RENDER_XLU,
                                       tobj_alphamap(t) == TEX_ALPHAMAP_MODULATE, additive);
                    } else if (reel) {
                        // Reels multiply the gradient by intensity, not texture alpha.
                        submit(VertexColor, projection, vc, part, NULL, ink);
                        submit(Translucent, projection, v, part, image, (GXColor){0, 0, 0, 255});
                    } else {
                        // The floor's second map modulates the animated first mask.
                        submit(gradient && first_uv ? VertexMultiplyMask : VertexMask,
                               projection, vc, part, NULL, ink);
                        submit(MultiplyMask, projection, v, part, image, ink);
                        if (gradient) submit(additive ? VertexMaskedAdditive : VertexMasked,
                                             projection, vc, part, NULL, ink);
                        else submit(Masked, projection, v, part, image, ink);
                    }
                } else if (mix) {
                    // Intensity interpolates two animated colors. Apply coverage
                    // once, then add the fill (including the IA4 word labels).
                    GXColor outline = t->tev->tev0;
                    outline.r = base.r * outline.r / 255;
                    outline.g = base.g * outline.g / 255;
                    outline.b = base.b * outline.b / 255;
                    outline.a = ink.a;
                    submit(additive ? Additive : Translucent, projection, v, part,
                           menu_texture(t, palette == Opaque ? InverseOpaque : Inverse), outline);
                    submit(Additive, projection, v, part, image, ink);
                } else {
                    int pass = first_uv ? Masked : Translucent;
                    if (additive) pass = first_uv ? MaskedAdditive : Additive;
                    submit(pass, projection, v, part, image, ink);
                }
            }
            if (bump_uv) emboss(projection, part, pt, joints, view, lights, bump_uv, height, base, intensity_mask);
            if (!mat->tobj) {
                vita2d_color_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v);
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q = positions[j];
                    GXColor c = mat->rendermode & RENDER_VERTEX ? pt[j].color : base;
                    if (lottery && (mat->rendermode & RENDER_DIFFUSE)) {
                        Vec3 vnormal;
                        C_MTXMultVecSR(joints[pt[j].joint], &pt[j].normal, &vnormal);
                        c = menu_tint(mat, color, view, joints[pt[j].joint], q, vnormal, lights, fog);
                    }
                    v[j] = (vita2d_color_vertex){q.x,q.y,q.z,RGBA8(c.r,c.g,c.b,c.a)};
                }
                submit(VertexColor, projection, v, part, NULL, color);
            }
        }
        if (mesh->background) opening_times.background_passes += opening_times.passes - before;
        ++menu_draws;
    }
    sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_NONE);
    if (lottery) {
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    }
}

void title_draw_object(HSD_DObj* object, Mtx m, float sx, float sy)
{
    unsigned id = 0;
    while (id < model_count && models[id].key != object->pobj->display) ++id;
    CHECK(id < model_count);
    Model* model = &models[id];
    // The gradient order changes with the animation. Only the first actual
    // foreground draw ends the reduced pass; never reorder a late gradient.
    if (!model->background) title_resolve();
    else prepare_backdrop();
    unsigned before = opening_times.passes;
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
    if (model->background) {
        opening_times.background_passes += opening_times.passes - before;
        if (drawing_backdrop && id >= FirstRay) opening_times.reduced_rays += opening_times.passes - before;
        ++background_draws;
    }
    else ++title_draws;
}
