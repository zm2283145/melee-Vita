#include "notice.h"
#include "point_sprite.h"
#include "texture_decoder.h"
#include "texture_swizzle.h"
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/displayfunc.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/fog.h>
#include <sysdolphin/baselib/gobj.h>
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
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    Vec3 pos;
    Vec3 normal;
    GXColor color;
    float uv[2][2];
    u8 joint, shape_pos, shape_normal;
} Point;

typedef struct {
    const void* key;
    unsigned first, count;
    int background;
} Model;

// CSS keeps its models resident while the Rules overlay uses MnExtAll.
static Point points[16384];
static struct { unsigned first, count; SceGxmPrimitiveType type; } parts[2048];
static Model models[409 + 162];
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
                if (attr->attr == GX_VA_CLR0) {
                    if (menu_active == ResultsPanel && attr->comp_type == GX_RGBA4) {
                        CHECK(attr->attr_type == GX_DIRECT && end - p >= 2);
                        unsigned rgba = word(p);
                        for (int k = 0; k < 4; ++k)
                            ((u8*)&v->color)[k] = ((rgba >> (12 - 4*k)) & 15) * 17;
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
                    CHECK(attr->attr_type == GX_DIRECT && attr->comp_type == GX_RGBA8 && end - p >= 4);
                    memcpy(&v->color, p, 4);
                    p += 4;
                    continue;
                }
                CHECK(attr->attr_type == GX_INDEX8 || attr->attr_type == GX_INDEX16);
                unsigned size = attr->attr_type == GX_INDEX8 ? 1 : 2;
                CHECK(end - p >= size);
                unsigned index = size == 1 ? *p : word(p);
                p += size;
                if ((poly->flags & 0x3000) == POBJ_SHAPEANIM) {
                    HSD_ShapeSetDesc* shape = poly->u.shape_set;
                    if (attr->attr == GX_VA_POS) {
                        CHECK(index < shape->nb_vertex_index);
                        v->shape_pos = index;
                        continue;
                    }
                    if (attr->attr == GX_VA_NRM) {
                        CHECK(index < shape->nb_normal_index);
                        v->shape_normal = index;
                        continue;
                    }
                }
                size_t off = (uintptr_t)attr->vertex - (uintptr_t)a->data;
                CHECK(off < a->header.data_size && (index + 1) * attr->stride <= a->header.data_size - off);
                const u8* src = (const u8*)attr->vertex + index * attr->stride;
                if (menu_active && attr->attr == GX_VA_NRM) {
                    CHECK(attr->comp_type == GX_S8 && attr->stride == 3);
                    v->normal = (Vec3){(s8)src[0]/64.f, (s8)src[1]/64.f, (s8)src[2]/64.f};
                    continue;
                }
                CHECK(attr->frac < 24);
                float unit = 1.0f / (1u << attr->frac);
                if (attr->attr == GX_VA_POS) {
                    if (menu_active == ResultsPanel && attr->comp_type == GX_S8 && attr->stride == 3) {
                        v->pos = (Vec3){(s8)src[0]*unit, (s8)src[1]*unit, (s8)src[2]*unit};
                        continue;
                    }
                    if (menu_active && attr->comp_type == GX_S16 && attr->stride == 6) {
                        v->pos = (Vec3){(s16)word(src)*unit, (s16)word(src+2)*unit, (s16)word(src+4)*unit};
                        continue;
                    }
                    CHECK(attr->stride == 12 && attr->comp_type == GX_F32);
                    v->pos = (Vec3){scalar(src), scalar(src + 4), scalar(src + 8)};
                } else {
                    if (menu_active == ClassicPanel && attr->attr == GX_VA_TEX0 &&
                        attr->stride == 8 && attr->comp_type == GX_F32) {
                        v->uv[0][0] = scalar(src);
                        v->uv[0][1] = scalar(src + 4);
                        continue;
                    }
                    if (menu_active && (attr->attr == GX_VA_TEX0 || attr->attr == GX_VA_TEX1) &&
                        attr->stride == 2 && attr->comp_type == GX_U8) {
                        float* uv = v->uv[attr->attr - GX_VA_TEX0];
                        uv[0] = src[0] * unit;
                        uv[1] = src[1] * unit;
                        continue;
                    }
                    CHECK((attr->attr == GX_VA_TEX0 || attr->attr == GX_VA_TEX1) &&
                          attr->stride == 4 && (attr->comp_type == GX_U16 || attr->comp_type == GX_S16));
                    float* uv = v->uv[attr->attr - GX_VA_TEX0];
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

static struct {
    const void* data;
    unsigned w, h, format, wrap, palette;
    vita2d_texture* texture;
} images[1842];
static unsigned image_count;
#ifdef VITA_MENU_HANDOFF
unsigned menu_pages, menu_pooled, menu_images;
#endif
#if VITA_MENU_HANDOFF
// Views borrow a page until title_release, after the display queue drains.
enum { PageBytes = 256 * 1024 };
static struct {
    vita2d_texture* pages[32];
    vita2d_texture views[COUNT(images)];
    unsigned count, used, views_used;
    bool title;
} menu_pool;

static vita2d_texture* menu_view(unsigned w, unsigned h, SceGxmTextureFormat format)
{
    if (!menu_pool.title && menu_active != SharedMenu && menu_active != CharacterSelect)
        return NULL;
    unsigned bpp = format == SCE_GXM_TEXTURE_FORMAT_A8B8G8R8 ? 4 :
                   format == SCE_GXM_TEXTURE_FORMAT_U8U8_GRRR ? 2 : 1;
    unsigned bytes = OSRoundUp32B(((w + 7) & ~7u) * h * bpp);
    if (bytes > PageBytes / 4 || menu_pool.views_used == COUNT(menu_pool.views)) return NULL;
    if (!menu_pool.count || bytes > PageBytes - menu_pool.used) {
        if (menu_pool.count == COUNT(menu_pool.pages)) return NULL;
        vita2d_texture* page = vita2d_create_empty_texture_format(256, 256, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
        if (!page) return NULL;
        page->gxm_rtgt = NULL;
        page->depth_UID = 0;
        menu_pool.pages[menu_pool.count++] = page;
        menu_pool.used = 0;
    }
    u8* base = vita2d_texture_get_datap(menu_pool.pages[menu_pool.count - 1]);
    vita2d_texture* view = &menu_pool.views[menu_pool.views_used++];
    CHECK(!sceGxmTextureInitLinear(&view->gxm_tex, base + menu_pool.used, format, w, h, 0));
    CHECK(vita2d_texture_get_stride(view) * h <= bytes);
    menu_pool.used += bytes;
    return view;
}
#endif

static void release_image(vita2d_texture* image)
{
#if VITA_MENU_HANDOFF
    if ((uintptr_t)image - (uintptr_t)menu_pool.views < sizeof(menu_pool.views)) return;
#endif
    vita2d_free_texture(image);
}

static u16 image_heads[1024], image_next[COUNT(images)];

static unsigned image_bucket(const void* data, unsigned palette, unsigned wrap)
{
    return (((uintptr_t)data >> 5) ^ (palette * 31u) ^ wrap) % COUNT(image_heads);
}

static void index_image(unsigned i)
{
    unsigned bucket = image_bucket(images[i].data, images[i].palette, images[i].wrap);
    image_next[i] = image_heads[bucket];
    image_heads[bucket] = i + 1;
}

#ifdef STOCK_CALLBACKS
void title_release_archive_images(HSD_Archive* archive)
{
    retire_stadium_frame();
    for (unsigned i = image_count; i-- > 0;) {
        uintptr_t offset = (uintptr_t)images[i].data - (uintptr_t)archive->data;
        if (offset >= archive->header.data_size) continue;
        release_image(images[i].texture);
        images[i] = images[--image_count];
    }
    memset(image_heads, 0, sizeof(image_heads));
    for (unsigned i = 0; i < image_count; ++i) index_image(i);
}
#endif
static struct {
    HSD_ImageDesc* image;
    HSD_TObjDesc* texture;
} pending[329];
static unsigned pending_count;
static vita2d_texture* backdrops[MenuBanks];
static unsigned backdrop_index;
static bool drawing_backdrop;

void title_release(void)
{
    retire_stadium_frame();
    CHECK(!drawing_backdrop);
    for (unsigned i = 0; i < COUNT(backdrops); ++i) {
        if (backdrops[i]) vita2d_free_texture(backdrops[i]);
        backdrops[i] = NULL;
    }
    pending_count = menu_upload_us = 0;
#ifdef VITA_MENU_HANDOFF
    menu_images = image_count;
#endif
    while (image_count) {
#ifdef VITA_REGULAR_ENDING
        if (!(image_count % 16)) AUDIO_PUMP();
#endif
        release_image(images[--image_count].texture);
    }
#if VITA_MENU_HANDOFF
    menu_pages = menu_pool.count;
    menu_pooled = menu_pool.views_used;
    while (menu_pool.count) vita2d_free_texture(menu_pool.pages[--menu_pool.count]);
    menu_pool.views_used = menu_pool.used = 0;
#endif
    memset(image_heads, 0, sizeof(image_heads));
    model_count = part_count = point_count = 0;
    memset(models, 0, sizeof(models));
}

enum { Raw, Opaque, WhiteMask, SkyMask, SkyBlue, SkyRed, Inverse, InverseOpaque, Squared, InverseAlpha,
       DoubleAlpha, DoubleInverseAlpha, Premultiplied, PremultipliedInverse };

// Draw descriptor order in the pinned Rev 2 TtlMoji and TtlBg trees.
enum {
    PromptText = 2, Backplate, LowerBand, Credits, UnlockText, UpperBand,
    Emblem, Outline, Shadow, Trademark, BlueSky = 29, RedSky
};

static unsigned palette_for(unsigned model, unsigned layer)
{
    // The two sky gradients share image data with their coverage map.
    if (model == BlueSky || model == RedSky)
        return !layer ? SkyMask : model == BlueSky ? SkyBlue : SkyRed;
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

static vita2d_texture* lookup(HSD_ImageDesc* im, unsigned wrap, unsigned palette)
{
    unsigned bucket = image_bucket(im->image_ptr, palette, wrap);
    for (unsigned link = image_heads[bucket]; link; link = image_next[link - 1]) {
        unsigned i = link - 1;
        if (images[i].data == im->image_ptr && images[i].w == im->width &&
            images[i].h == im->height && images[i].format == im->format && images[i].wrap == wrap &&
            images[i].palette == palette)
            return images[i].texture;
    }
    return NULL;
}

static SceGxmTextureFormat upload_format(unsigned format, unsigned palette, unsigned wrap)
{
    // Keep CPU-readable stage images (including the cloud gradient) and tiled uploads RGBA.
    if (menu_active && !wrap) {
        if (palette == WhiteMask) return SCE_GXM_TEXTURE_FORMAT_U8_R111;
        if (palette == Raw && (format == GX_TF_I4 || format == GX_TF_I8))
            return SCE_GXM_TEXTURE_FORMAT_U8_RRRR;
        if (palette == Raw && (format == GX_TF_IA4 || format == GX_TF_IA8))
            return SCE_GXM_TEXTURE_FORMAT_U8U8_GRRR;
    }
    return SCE_GXM_TEXTURE_FORMAT_A8B8G8R8;
}

static void pack_intensity(u8* dst, unsigned pitch, const u32* src, unsigned w, unsigned h,
                           SceGxmTextureFormat format)
{
    bool pair = format == SCE_GXM_TEXTURE_FORMAT_U8U8_GRRR;
    CHECK(pitch >= w * (pair ? 2 : 1));
    for (unsigned y = 0; y < h; ++y, dst += pitch, src += w) {
        if (pair) {
            for (unsigned x = 0; x < w; ++x)
                ((u16*)dst)[x] = (src[x] & 255) | ((src[x] >> 16) & 0xff00);
        } else {
            unsigned shift = format == SCE_GXM_TEXTURE_FORMAT_U8_R111 ? 24 : 0;
            for (unsigned x = 0; x < w; ++x) dst[x] = src[x] >> shift;
        }
    }
}

static void load_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex, unsigned palette)
{
    static const SceGxmTextureAddrMode modes[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    unsigned w = im->width, h = im->height, wrap = tex->wrap_s;
    CHECK(wrap < COUNT(modes) && tex->wrap_t < COUNT(modes));
    wrap |= tex->wrap_t << 2;
    HSD_TlutDesc* lut = tex->tlutdesc;
    if (lookup(im, wrap, palette)) return;
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    CHECK(image_count < COUNT(images));
    static uint32_t pixels[512 * 512];
    CHECK(!melee_vita_decode_texture_raw(im->image_ptr, w, h, im->format,
                                         lut ? (const u8*)lut->lut : NULL, lut ? lut->fmt : 0, lut ? lut->n_entries : 0,
                                         pixels, COUNT(pixels)));
    // Raw and already decoded palette colors need no second pixel pass.
    SceGxmTextureFormat format = upload_format(im->format, palette, wrap);
    unsigned adjust = format == SCE_GXM_TEXTURE_FORMAT_A8B8G8R8 &&
                      palette > Raw && palette <= PremultipliedInverse ? w*h : 0;
    for (unsigned i = 0; i < adjust; ++i) {
        unsigned x = pixels[i] & 255;
        if (palette == Opaque || palette == InverseOpaque) pixels[i] |= 0xff000000u;
        if (palette == WhiteMask) pixels[i] |= 0xffffff;
        if (palette == InverseAlpha) pixels[i] ^= 0xff000000u;
        if (palette == Premultiplied || palette == PremultipliedInverse) {
            unsigned a = pixels[i] >> 24;
            unsigned y = ((palette == Premultiplied ? x : 255-x)*a + 127)/255;
            pixels[i] = RGBA8(y,y,y,a);
        }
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
    // Brinstar's two platform layers repeat horizontally. GXM linear
    // textures clamp, so pad the clamped axis and preserve all texels.
    if (!menu_active && w == 128 && h == 40 && im->format == GX_TF_RGB5A3 &&
        tex->wrap_s == GX_REPEAT && tex->wrap_t == GX_CLAMP) {
        for (unsigned y = h; y < 64; ++y)
            memcpy(pixels + y*w, pixels + (h-1)*w, w * sizeof(*pixels));
        h = 64;
    }
    vita2d_texture* image = NULL;
#if VITA_MENU_HANDOFF
    image = menu_view(w, h, format);
#endif
    if (!image) image = vita2d_create_empty_texture_format(w, h, format);
    CHECK(image);
    image->gxm_rtgt = NULL;
    image->depth_UID = 0;
    uint32_t* dst = vita2d_texture_get_datap(image);
    if (format != SCE_GXM_TEXTURE_FORMAT_A8B8G8R8) {
        pack_intensity((u8*)dst, vita2d_texture_get_stride(image), pixels, w, h, format);
    } else if (wrap && melee_vita_swizzle_supported(w, h)) {
        melee_vita_swizzle_rgba8(dst, pixels, w, h);
        CHECK(!sceGxmTextureInitSwizzled(&image->gxm_tex, dst, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, w, h, 0));
        CHECK(!sceGxmTextureSetUAddrMode(&image->gxm_tex, modes[tex->wrap_s]));
        CHECK(!sceGxmTextureSetVAddrMode(&image->gxm_tex, modes[tex->wrap_t]));
    } else {
        unsigned pitch = vita2d_texture_get_stride(image) / 4;
        CHECK(pitch >= w);
        for (unsigned y = 0; y < h; ++y) memcpy(dst + pitch*y, pixels + w*y, w*4);
    }
    vita2d_texture_set_filters(image, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    images[image_count++] = (typeof(images[0])){im->image_ptr, w, im->height, im->format, wrap, palette, image};
    index_image(image_count - 1);
}

void title_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex)
{
#ifdef VITA_MENU_HANDOFF
    uint64_t start = sceKernelGetProcessTimeWide();
#if VITA_MENU_HANDOFF
    menu_pool.title = true;
#endif
#endif
    load_texture(im, tex, palette_for(model_count - 1, tex->id));
#ifdef VITA_MENU_HANDOFF
#if VITA_MENU_HANDOFF
    menu_pool.title = false;
#endif
    menu_upload_us += sceKernelGetProcessTimeWide() - start;
#endif
}

bool stage_texture_ready(HSD_TObj* tex)
{
    unsigned palette = tex->tlut ? (uintptr_t)tex->tlut->lut : Raw;
    return lookup(tex->imagedesc, tex->wrap_s | (tex->wrap_t << 2), palette) != NULL;
}

vita2d_texture* demo_texture(HSD_TObjDesc* tex)
{
    unsigned palette = tex->tlutdesc ? (uintptr_t)tex->tlutdesc->lut : Raw;
    load_texture(tex->imagedesc, tex, palette);
    return lookup(tex->imagedesc, tex->wrap_s | (tex->wrap_t << 2), palette);
}

vita2d_texture* demo_fire_mask(HSD_TObjDesc* tex)
{
    CHECK(tex->imagedesc->format == GX_TF_C8 && tex->tlutdesc);
    load_texture(tex->imagedesc, tex, WhiteMask);
    return lookup(tex->imagedesc, tex->wrap_s | (tex->wrap_t << 2), WhiteMask);
}

vita2d_texture* demo_inverse_ia4(HSD_TObjDesc* tex)
{
    CHECK((tex->imagedesc->format == GX_TF_IA4 || tex->imagedesc->format == GX_TF_I4) && !tex->tlutdesc);
    load_texture(tex->imagedesc, tex, Inverse);
    return lookup(tex->imagedesc, tex->wrap_s | (tex->wrap_t << 2), Inverse);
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
    if (t->tlut_no == (u8)-1) return t->tlut;
    CHECK(t->tluttbl);
    // HSD_TObjAddAnim retains a NULL terminator rather than the descriptor count.
    for (unsigned i = 0; i <= t->tlut_no; ++i) CHECK(t->tluttbl[i]);
    return t->tluttbl[t->tlut_no];
}

static vita2d_texture* menu_texture(HSD_TObj* t, unsigned palette)
{
#ifdef STOCK_CALLBACKS
    if (menu_active == ResultsPanel && t->imagedesc->format == GX_TF_RGB5A3)
        return results_texture(t->imagedesc);
#endif
    unsigned wrap = t->wrap_s | t->wrap_t << 2;
    vita2d_texture* image = lookup(t->imagedesc, wrap, palette);
    if (image) return image;
    uint64_t start = sceKernelGetProcessTimeWide();
    HSD_TObjDesc desc = {.wrap_s = t->wrap_s, .wrap_t = t->wrap_t};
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

#ifdef VITA_STADIUM_FAST
const SceGxmProgram* skin_sprite_program;
#ifdef VITA_STADIUM_BENCHMARK
// Fighter skinning and lighting on the GPU. Step 1 (tune aux bit 32): compile
// this with the console's shader compiler and save the program for inspection.
#include <vitashark.h>
#include <melee/gr/forward.h>
#include <stdio.h>
#include <stdlib.h>
const char skin_vertex_source[] =
    "void main(\n"
    "    float3 aPosition,\n"
    "    float3 aNormal,\n"
    "    float2 aTexcoord,\n"
    "    float aSlot,\n"
    "    float4 aColor,\n"
    "    uniform float4x4 wvp,\n"
    "    uniform float4 uvm[2],\n"
    "    uniform float4 bones[30],\n"
    "    uniform float4 turns[30],\n"
    "    uniform float4 lightPos[2],\n"
    "    uniform float4 lightColor[2],\n"
    "    uniform float4 ambient,\n"
    "    uniform float4 base,\n"
    "    out float4 vPosition : POSITION,\n"
    "    out float2 vTexcoord : TEXCOORD0,\n"
    "    out float4 vColor : COLOR0)\n"
    "{\n"
    "    int s = (int)aSlot;\n"
    "    float4 p = float4(aPosition, 1.0f);\n"
    "    float3 w = float3(dot(bones[s], p), dot(bones[s + 1], p), dot(bones[s + 2], p));\n"
    "    float3 n = float3(dot(turns[s].xyz, aNormal), dot(turns[s + 1].xyz, aNormal),\n"
    "                      dot(turns[s + 2].xyz, aNormal));\n"
    "    float len = dot(n, n);\n"
    "    n = n * (len > 1e-16f ? rsqrt(len) : 0.0f);\n"
    "    float3 rgb = ambient.xyz;\n"
    "    for (int i = 0; i < 2; i++) {\n"
    "        // lightPos.w: 1 point light, 0 infinite. lightColor.w: falloff, or 1/distance.\n"
    "        float3 d = lightPos[i].xyz - w * lightPos[i].w;\n"
    "        float d2 = dot(d, d);\n"
    "        float fall = lightColor[i].w;\n"
    "        float attenuation = fall < 0.0f ? -fall * sqrt(d2) : fall * d2;\n"
    "        float k = lightPos[i].w > 0.5f ? rsqrt(d2) / (1.0f + attenuation) : fall;\n"
    "        rgb += max(dot(n, d), 0.0f) * k * lightColor[i].xyz;\n"
    "    }\n"
    "    rgb = min(rgb, float3(1.0f, 1.0f, 1.0f)) * base.xyz * aColor.xyz;\n"
    "    vPosition = mul(float4(w, 1.0f), wvp);\n"
    "    float4 st = float4(aTexcoord, 0.0f, 1.0f);\n"
    "    vTexcoord = float2(dot(uvm[0], st), dot(uvm[1], st));\n"
    "    vColor = float4(rgb, base.w * aColor.w);\n"
    "}\n";

// Texture, tint and vertex light in one pass, for fighter meshes drawn without blending.
const char skin_fragment_source[] =
    "float4 main(\n"
    "    float2 vTexcoord : TEXCOORD0,\n"
    "    float4 vColor : COLOR0,\n"
    "    uniform sampler2D tex,\n"
    "    uniform float4 uTintColor)\n"
    "{\n"
    "    float4 c = tex2D(tex, vTexcoord) * uTintColor;\n"
    "    return float4(c.rgb * vColor.rgb, c.a);\n"
    "}\n";

// A lit cutout: texture times light times the light's own alpha, covered by the texture's alpha.
const char skin_cut_source[] =
    "float4 main(\n"
    "    float2 vTexcoord : TEXCOORD0,\n"
    "    float4 vColor : COLOR0,\n"
    "    uniform sampler2D tex)\n"
    "{\n"
    "    float4 c = tex2D(tex, vTexcoord);\n"
    "    return float4(c.rgb * vColor.rgb * vColor.a, c.a);\n"
    "}\n";

// Texture times vertex color, so particles with different colors share one draw.
const char skin_sprite_source[] =
    "float4 main(\n"
    "    float2 vTexcoord : TEXCOORD0,\n"
    "    float4 vColor : COLOR0,\n"
    "    uniform sampler2D tex)\n"
    "{\n"
    "    return tex2D(tex, vTexcoord) * vColor;\n"
    "}\n";
// Until its bytes are embedded, this program only exists when tune aux bit 32 compiled it at start.

// Particles: the two-color ramp the CPU used to bake into a texture for every
// particle, done per pixel. primary and env travel with each vertex.
const char ramp_vertex_source[] =
    "void main(\n"
    "    float3 aPosition,\n"
    "    float2 aTexcoord,\n"
    "    float4 aColor,\n"
    "    float4 aEnv,\n"
    "    uniform float4x4 wvp,\n"
    "    out float4 vPosition : POSITION,\n"
    "    out float2 vTexcoord : TEXCOORD0,\n"
    "    out float4 vColor : COLOR0,\n"
    "    out float4 vEnv : COLOR1)\n"
    "{\n"
    "    vPosition = mul(float4(aPosition, 1.0f), wvp);\n"
    "    vTexcoord = aTexcoord;\n"
    "    vColor = aColor;\n"
    "    vEnv = aEnv;\n"
    "}\n";
const char ramp_fragment_source[] =
    "float4 main(\n"
    "    float2 vTexcoord : TEXCOORD0,\n"
    "    float4 vColor : COLOR0,\n"
    "    float4 vEnv : COLOR1,\n"
    "    uniform sampler2D tex)\n"
    "{\n"
    "    float4 t = tex2D(tex, vTexcoord);\n"
    "    return t * vColor + (1.0f - t) * vEnv;\n"
    "}\n";
// Compiled on the console from the two sources above (tune aux bit 32 compiles and saves new
// copies, and uses those for that run). Regenerate these arrays when the sources change.
#endif
static const unsigned char ramp_v_gxp_bytes[] __attribute__((aligned(16))) = {
    0x47, 0x58, 0x50, 0x00, 0x01, 0x05, 0x00, 0x03, 0x8c, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x19, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x10, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x0a, 0x00, 0x00, 0x00,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x74, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00, 0xa8, 0x00, 0x00, 0x00, 0x90, 0x3a, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x9c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x9c, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x8c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x7c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x37, 0xff, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x1c, 0x00, 0x0e,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44, 0xfa, 0x00, 0x01, 0x08, 0x83, 0x21, 0x35, 0x80, 0x38,
    0x80, 0x00, 0x18, 0x83, 0x21, 0x0d, 0x80, 0x38, 0x02, 0x80, 0x81, 0xaf, 0x9c, 0x0d, 0xc0, 0x40,
    0xbc, 0x00, 0x44, 0xcf, 0x84, 0x1f, 0xa4, 0x08, 0x00, 0x11, 0x41, 0xcf, 0x80, 0x8f, 0xb1, 0x18,
    0x04, 0x11, 0x09, 0xcf, 0x80, 0x8f, 0xb1, 0x18, 0x06, 0x01, 0x1d, 0xc0, 0x85, 0x81, 0xa1, 0x18,
    0xfc, 0x11, 0x44, 0xc0, 0x89, 0xb1, 0xc0, 0x08, 0x00, 0x00, 0x20, 0xa0, 0x00, 0x50, 0x27, 0xfb,
    0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x50, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4a, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x3b, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x61, 0x50, 0x6f, 0x73, 0x69, 0x74, 0x69, 0x6f,
    0x6e, 0x00, 0x61, 0x54, 0x65, 0x78, 0x63, 0x6f, 0x6f, 0x72, 0x64, 0x00, 0x61, 0x43, 0x6f, 0x6c,
    0x6f, 0x72, 0x00, 0x61, 0x45, 0x6e, 0x76, 0x00, 0x77, 0x76, 0x70, 0x00
};
static const unsigned char ramp_f_gxp_bytes[] __attribute__((aligned(16))) = {
    0x47, 0x58, 0x50, 0x00, 0x01, 0x05, 0x00, 0x03, 0x40, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x05, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0xe4, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x07, 0x00, 0x00, 0x00,
    0x94, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x88, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xa4, 0x00, 0x00, 0x00, 0x90, 0x3a, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x98, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x90, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x88, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x02, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x00, 0xa9, 0xd0, 0x0c, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00,
    0x0f, 0xb0, 0xd0, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44, 0xfa, 0x00, 0x00, 0x00, 0x00,
    0x40, 0x09, 0x00, 0xf8, 0x06, 0x82, 0x99, 0xaf, 0xbc, 0x0d, 0xc0, 0x40, 0x01, 0x1f, 0x44, 0x1f,
    0xa4, 0x1f, 0xa5, 0x08, 0x3c, 0x00, 0x04, 0x8f, 0x84, 0x4f, 0xa4, 0x08, 0x0a, 0x84, 0xd9, 0xaf,
    0xbc, 0x0d, 0x80, 0x40, 0xbc, 0xdf, 0x03, 0x00, 0x82, 0x92, 0xa0, 0x04, 0x30, 0x00, 0x00, 0x00,
    0x02, 0x04, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x74, 0x65, 0x78, 0x00
};
const SceGxmProgram* ramp_vertex_program = (const SceGxmProgram*)ramp_v_gxp_bytes;
const SceGxmProgram* ramp_fragment_program = (const SceGxmProgram*)ramp_f_gxp_bytes;

#ifdef VITA_STADIUM_BENCHMARK
static const SceGxmProgram* skin_compile(const char* name, const char* source, unsigned length, shark_type type)
{
    char line[96];
    uint32_t size = length;
    shark_clear_output();
    SceGxmProgram* program = shark_compile_shader(source, &size, type);
    snprintf(line, sizeof(line), "SKIN %s compiled=%d size=%u", name, program != NULL, (unsigned)size);
    bench_note(line);
    if (!program) return NULL;
    void* kept = malloc(size);
    if (kept) memcpy(kept, program, size);
    char path[64];
    snprintf(path, sizeof(path), "ux0:data/MLVSM0001-%s.gxp", name);
    FILE* file = fopen(path, "wb");
    bool saved = file && fwrite(program, 1, size, file) == size;
    if (file) saved = !fclose(file) && saved;
    if (!saved) bench_note("SKIN save failed");
    return kept;
}

static void skin_log(const char* msg, shark_log_level level, int line)
{
    char text[224];
    snprintf(text, sizeof(text), "SKIN shader level=%d line=%d: %.160s", (int)level, line, msg);
    bench_note(text);
}

static const SceGxmProgram *fog_v, *fog_f, *fog_layer_f, *cutout_f, *fog_cutout_f;
static const SceGxmProgram* star_v;

static const SceGxmProgram* stage_compile(const char* source, shark_type type)
{
    uint32_t size = strlen(source);
    shark_clear_output();
    SceGxmProgram* program = shark_compile_shader(source, &size, type);
    CHECK(program && size);
    void* kept = malloc(size);
    CHECK(kept);
    memcpy(kept, program, size);
    if (tune.aux & 32768) {
        char line[160];
        for (unsigned i = 0; i < size; i += 64) {
            int n = snprintf(line, sizeof(line), "STAGE_GXP %u %u ", size, i);
            for (unsigned k = i; k < size && k < i + 64; ++k)
                n += snprintf(line + n, sizeof(line) - n, "%02x", ((const u8*)kept)[k]);
            bench_note(line);
        }
    }
    return kept;
}

void skin_probe(void)
{
    if (tune.aux == 32768) {
        CHECK(shark_init(NULL) >= 0);
        shark_install_log_cb(skin_log);
        stage_compile(
            "void main(float3 pos,float slot,float2 st,float2 detail,float4 tone,"
            "uniform float4x4 wvp,uniform float4 bones[30],uniform float4 uv[4],"
            "out float4 clip:POSITION,out float4 texcoord:TEXCOORD0,out float4 col:COLOR0){"
            "int s=(int)slot;float4 p=float4(pos,1.0);"
            "clip=mul(float4(dot(bones[s],p),dot(bones[s+1],p),dot(bones[s+2],p),1.0),wvp);"
            "float4 a=float4(st,0.0,1.0),b=float4(detail,0.0,1.0);"
            "texcoord=float4(dot(uv[0],a),dot(uv[1],a),dot(uv[2],b),dot(uv[3],b));col=tone;}",
            SHARK_VERTEX_SHADER);
        stage_compile(
            "float4 main(float4 texcoord:TEXCOORD0,float4 col:COLOR0,"
            "uniform sampler2D primary:register(s0),uniform sampler2D layer:register(s1),"
            "uniform float4 mixData){float4 a=tex2D(primary,texcoord.xy),b=tex2D(layer,texcoord.zw);"
            "float3 c=lerp(col.rgb*a.rgb,lerp(col.rgb,a.rgb,mixData.x),step(0.0,mixData.x));"
            "c=lerp(c*b.rgb,lerp(c,b.rgb,mixData.y),step(0.0,mixData.y));"
            "return float4(c,a.a*mixData.z*lerp(1.0,b.a,mixData.w));}",
            SHARK_FRAGMENT_SHADER);
        shark_clear_output();
        shark_end();
        return;
    }
    if (tune.stage == St_Kind_Izumi) {
        CHECK(shark_init(NULL) >= 0);
        shark_install_log_cb(skin_log);
        star_v = stage_compile(
            "void main(float3 aCenter,float4 aColor,float2 aCorner,uniform float4x4 wvp,"
            "out float4 pos:POSITION,out float4 color:COLOR0){"
            "float4 c=mul(float4(aCenter,1.0),wvp);"
            "pos=(c.w<=0.0||c.z<0.0||c.z>c.w)?float4(2.0,2.0,0.0,1.0):"
            "float4(c.xy+aCorner*c.w,c.z,c.w);color=aColor;}",
            SHARK_VERTEX_SHADER);
        shark_clear_output();
        shark_end();
    }
    if (tune.aux & (512 | 8192 | 65536)) {
        CHECK(shark_init(NULL) >= 0);
        shark_install_log_cb(skin_log);
        fog_v = stage_compile(
            "void main(float3 aPosition, float2 aTexcoord, float4 aColor, uniform float4x4 wvp,"
            "uniform float4 model[3],uniform float2 range,out float4 pos:POSITION, out float3 uv:TEXCOORD0,out float4 color:COLOR0){"
            "float4 v=float4(aPosition,1.0);"
            "float4 w=float4(dot(model[0],v),dot(model[1],v),dot(model[2],v),1.0);"
            "float4 clip=mul(w,wvp);pos=clip;uv=float3(aTexcoord,floor(saturate((clip.w-range.x)*range.y)*255.0)/255.0);color=aColor;}",
            SHARK_VERTEX_SHADER);
        fog_f = stage_compile(
            "float4 main(float3 uv:TEXCOORD0,float4 color:COLOR0,uniform sampler2D tex,uniform float4 tint,"
            "uniform float4 mist){float3 c=tex2D(tex,uv.xy).rgb*tint.rgb*color.rgb;"
            "return float4(lerp(c,mist.rgb,uv.z),1.0);}",
            SHARK_FRAGMENT_SHADER);
        if (tune.aux & 8192)
            fog_layer_f = stage_compile(
                "float4 main(float3 uv:TEXCOORD0,uniform float4 mist){return float4(mist.rgb,uv.z);}",
                SHARK_FRAGMENT_SHADER);
        if (tune.aux & 65536) {
            cutout_f = stage_compile(
                "float4 main(float2 uv:TEXCOORD0,float4 color:COLOR0,uniform sampler2D tex,uniform float cutoff){"
                "float4 c=tex2D(tex,uv)*color;if(c.a<cutoff)discard;return c;}",
                SHARK_FRAGMENT_SHADER);
            fog_cutout_f = stage_compile(
                "float4 main(float2 uv:TEXCOORD0,float4 color:COLOR0,float4 mist:COLOR1,"
                "uniform sampler2D tex,uniform float cutoff){"
                "float4 c=tex2D(tex,uv)*color;if(c.a<cutoff)discard;"
                "return float4(lerp(c.rgb,mist.rgb,mist.a),c.a);}",
                SHARK_FRAGMENT_SHADER);
        }
        shark_clear_output();
        shark_end();
    }
    if (!(tune.aux & 32)) return;
    char line[96];
    int result = shark_init(NULL);
    snprintf(line, sizeof(line), "SKIN init=%d", result);
    bench_note(line);
    if (result < 0) return;
    shark_install_log_cb(skin_log);
    uint32_t size = sizeof(skin_vertex_source) - 1;
    SceGxmProgram* program = shark_compile_shader(skin_vertex_source, &size, SHARK_VERTEX_SHADER);
    snprintf(line, sizeof(line), "SKIN compiled=%d size=%u", program != NULL, (unsigned)size);
    bench_note(line);
    if (program) {
        FILE* file = fopen("ux0:data/MLVSM0001-skin_v.gxp", "wb");
        bool saved = file && fwrite(program, 1, size, file) == size;
        if (file) saved = !fclose(file) && saved;
        bench_note(saved ? "SKIN saved" : "SKIN save failed");
    }
    shark_clear_output();
    size = sizeof(skin_fragment_source) - 1;
    program = shark_compile_shader(skin_fragment_source, &size, SHARK_FRAGMENT_SHADER);
    snprintf(line, sizeof(line), "SKIN fragment compiled=%d size=%u", program != NULL, (unsigned)size);
    bench_note(line);
    if (program) {
        FILE* file = fopen("ux0:data/MLVSM0001-skin_f.gxp", "wb");
        bool saved = file && fwrite(program, 1, size, file) == size;
        if (file) saved = !fclose(file) && saved;
        bench_note(saved ? "SKIN fragment saved" : "SKIN fragment save failed");
    }
    shark_clear_output();
    size = sizeof(skin_cut_source) - 1;
    program = shark_compile_shader(skin_cut_source, &size, SHARK_FRAGMENT_SHADER);
    snprintf(line, sizeof(line), "SKIN cutout compiled=%d size=%u", program != NULL, (unsigned)size);
    bench_note(line);
    if (program) {
        FILE* file = fopen("ux0:data/MLVSM0001-skin_c.gxp", "wb");
        bool saved = file && fwrite(program, 1, size, file) == size;
        if (file) saved = !fclose(file) && saved;
        bench_note(saved ? "SKIN cutout saved" : "SKIN cutout save failed");
    }
    shark_clear_output();
    size = sizeof(skin_sprite_source) - 1;
    program = shark_compile_shader(skin_sprite_source, &size, SHARK_FRAGMENT_SHADER);
    snprintf(line, sizeof(line), "SKIN sprite compiled=%d size=%u", program != NULL, (unsigned)size);
    bench_note(line);
    if (program) {
        void* kept = malloc(size);
        if (kept) {
            memcpy(kept, program, size);
            skin_sprite_program = kept;
        }
        FILE* file = fopen("ux0:data/MLVSM0001-skin_s.gxp", "wb");
        bool saved = file && fwrite(program, 1, size, file) == size;
        if (file) saved = !fclose(file) && saved;
        bench_note(saved ? "SKIN sprite saved" : "SKIN sprite save failed");
    }
    const SceGxmProgram* fresh_v = skin_compile("ramp_v", ramp_vertex_source, sizeof(ramp_vertex_source) - 1,
                                                SHARK_VERTEX_SHADER);
    const SceGxmProgram* fresh_f = skin_compile("ramp_f", ramp_fragment_source, sizeof(ramp_fragment_source) - 1,
                                                SHARK_FRAGMENT_SHADER);
    if (fresh_v && fresh_f) {
        ramp_vertex_program = fresh_v;
        ramp_fragment_program = fresh_f;
    }
    shark_clear_output();
    shark_end();
}
#else
#include "stage_fog.inc"
#endif

#ifndef VITA_STADIUM_BENCHMARK
#include "vortex.inc"

void demo_vortex(const float* projection, const void* stream, unsigned count,
                 const float* bones, unsigned slots, vita2d_texture* first,
                 vita2d_texture* second, HSD_TObj* t, float alpha)
{
    static SceGxmVertexProgram* vertex_program;
    static SceGxmFragmentProgram* fragment_program;
    static const SceGxmProgramParameter *wvp, *palette, *uv, *blend;
    if (!vertex_program) {
        const SceGxmProgram* v = vortex_v;
        const SceGxmProgram* f = vortex_f;
        SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
        SceGxmShaderPatcherId vid, fid;
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, v, &vid));
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, f, &fid));
        wvp = sceGxmProgramFindParameterByName(v, "wvp");
        palette = sceGxmProgramFindParameterByName(v, "bones");
        uv = sceGxmProgramFindParameterByName(v, "uv");
        blend = sceGxmProgramFindParameterByName(f, "mixData");
        CHECK(wvp && palette && uv && blend);
        const char* names[] = {"pos","slot","st","detail","tone"};
        SceGxmVertexAttribute attrs[] = {
            {0,0,SCE_GXM_ATTRIBUTE_FORMAT_F32,3,0}, {0,32,SCE_GXM_ATTRIBUTE_FORMAT_F32,1,0},
            {0,24,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,0}, {0,12,SCE_GXM_ATTRIBUTE_FORMAT_F32,2,0},
            {0,36,SCE_GXM_ATTRIBUTE_FORMAT_U8N,4,0}
        };
        for (int i = 0; i < 5; ++i) {
            const SceGxmProgramParameter* a = sceGxmProgramFindParameterByName(v, names[i]);
            CHECK(a);
            attrs[i].regIndex = sceGxmProgramParameterGetResourceIndex(a);
        }
        SceGxmVertexStream layout = {40, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
        CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attrs, 5, &layout, 1, &vertex_program));
        SceGxmBlendInfo info = {
            .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE, .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &info, v, &fragment_program));
    }
    HSD_TObj* next = t->next;
    HSD_TOBJ_METHOD(next)->make_mtx(next);
    float matrices[16];
    memcpy(matrices, t->mtx, 8*sizeof(float));
    memcpy(matrices+8, next->mtx, 8*sizeof(float));
    if (t->tev && (t->tev->active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV))
        alpha *= t->tev->konst.a / 255.f;
    float mix[4] = {tobj_colormap(t) == TEX_COLORMAP_BLEND ? t->blending : -1,
                    tobj_colormap(next) == TEX_COLORMAP_BLEND ? next->blending : -1,
                    alpha, tobj_alphamap(next) == TEX_ALPHAMAP_MODULATE};
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, vertex_program);
    sceGxmSetFragmentProgram(ctx, fragment_program);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, wvp, 0, 16, projection));
    CHECK(!sceGxmSetUniformDataF(buffer, palette, 0, 12*slots, bones));
    CHECK(!sceGxmSetUniformDataF(buffer, uv, 0, 16, matrices));
    CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, blend, 0, 4, mix));
    CHECK(!sceGxmSetVertexStream(ctx, 0, stream));
    CHECK(!sceGxmSetFragmentTexture(ctx, 0, &first->gxm_tex));
    CHECK(!sceGxmSetFragmentTexture(ctx, 1, &second->gxm_tex));
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                      vita2d_get_linear_indices(), count));
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
}
#endif
#endif

// Title letters and background layers have independent mask and color UVs.
// Keep coverage in destination alpha between the two native GXM draws.
enum { Mask, MultiplyMask, AddMask, BlendMask, Masked, Translucent, Additive, MaskedAdditive,
       TextureMultiply, TextureCopy, TextureRGBMask, TextureSubtract, EmbossAdd, EmbossSubtract,
       VertexColor, VertexMask, VertexMaskedAdditive, Modulate, DoubleRGB, PassCount };
extern const SceGxmProgram texture_v_gxp_start, texture_tint_f_gxp_start;
extern const SceGxmProgram color_v_gxp_start, color_f_gxp_start;
static SceGxmVertexProgram* vertex[2];
static SceGxmFragmentProgram* fragment[PassCount];
#ifdef VITA_STADIUM_FAST
// TextureCopy without blending, so the GPU can discard hidden pixels before shading.
static SceGxmFragmentProgram* opaque_copy;
#endif
static struct Uniform {
    const SceGxmProgramParameter* param;
    int offset;
} matrix[2], tint;

static struct Uniform uniform_slot(const SceGxmProgram* program, const char* name, unsigned count)
{
    const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(program, name);
    CHECK(p);
    struct Uniform slot = {p, -1};
    unsigned index = sceGxmProgramParameterGetResourceIndex(p);
    unsigned bytes = sceGxmProgramGetDefaultUniformBufferSize(program);
    if (sceGxmProgramParameterGetCategory(p) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM ||
        sceGxmProgramParameterGetType(p) != SCE_GXM_PARAMETER_TYPE_F32 ||
        sceGxmProgramParameterGetComponentCount(p) != 4 ||
        sceGxmProgramParameterGetArraySize(p) != count / 4 ||
        index > 64 - count || (index + count) * sizeof(float) > bytes)
        return slot;
    // Confirm the SDK packs this shader's float4 rows contiguously before bypassing it.
    _Alignas(16) float probe[64] = {0}, values[16];
    for (unsigned i = 0; i < count; ++i) values[i] = i + 1;
    CHECK(!sceGxmSetUniformDataF(probe, p, 0, count, values));
    if (!memcmp(probe + index, values, count * sizeof(float))) slot.offset = index;
    return slot;
}

static inline void write_uniform(void* buffer, struct Uniform slot, unsigned count, const float* values)
{
    if (slot.offset >= 0) memcpy((float*)buffer + slot.offset, values, count * sizeof(float));
    else CHECK(!sceGxmSetUniformDataF(buffer, slot.param, 0, count, values));
}

static void programs(int color)
{
    const SceGxmProgram* v = color ? &color_v_gxp_start : &texture_v_gxp_start;
    const SceGxmProgram* f = color ? &color_f_gxp_start : &texture_tint_f_gxp_start;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId vid, fid;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, v, &vid));
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, f, &fid));
    matrix[color] = uniform_slot(v, "wvp", 16);
    if (!color) tint = uniform_slot(f, "uTintColor", 4);
    const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(v, "aPosition");
    const SceGxmProgramParameter* arg = sceGxmProgramFindParameterByName(v, color ? "aColor" : "aTexcoord");
    CHECK(pos && arg);
    SceGxmVertexAttribute attr[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos)},
        {0, 12, color ? SCE_GXM_ATTRIBUTE_FORMAT_U8N : SCE_GXM_ATTRIBUTE_FORMAT_F32,
         color ? 4 : 2, sceGxmProgramParameterGetResourceIndex(arg)}
    };
    SceGxmVertexStream stream = {color ? sizeof(vita2d_color_vertex) : sizeof(vita2d_texture_vertex),
                                 SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attr, 2, &stream, 1, &vertex[color]));
    for (int i = color ? VertexColor : Mask; i < (color ? PassCount : VertexColor); ++i) {
        int masked = i == Masked || i == MaskedAdditive || i == VertexMaskedAdditive;
        int additive = i == Additive || i == MaskedAdditive || i == VertexMaskedAdditive;
        int emboss = i == EmbossAdd || i == EmbossSubtract;
        SceGxmBlendInfo blend = {
            .colorMask = i <= BlendMask || i == VertexMask ? SCE_GXM_COLOR_MASK_A : SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = i == MultiplyMask ? SCE_GXM_BLEND_FACTOR_DST_ALPHA :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = i == AddMask ? SCE_GXM_BLEND_FACTOR_ONE :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = i == EmbossSubtract || i == TextureSubtract ?
                         SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT : SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = i == TextureRGBMask ? SCE_GXM_BLEND_FACTOR_SRC_COLOR :
                        i == TextureCopy || i == TextureSubtract || emboss ? SCE_GXM_BLEND_FACTOR_ONE :
                        i == Modulate || i == TextureMultiply || i == DoubleRGB ? SCE_GXM_BLEND_FACTOR_DST_COLOR :
                        masked ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = i == TextureRGBMask ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR :
                        i == Modulate || i == TextureMultiply || i == TextureCopy ? SCE_GXM_BLEND_FACTOR_ZERO :
                        additive || emboss || i == TextureSubtract || i == DoubleRGB ? SCE_GXM_BLEND_FACTOR_ONE :
                        masked ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &blend, v, &fragment[i]));
    }
#ifdef VITA_STADIUM_FAST
    if (!color)
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, NULL, v, &opaque_copy));
#endif
}

static void submit_indexed(int pass, const float* projection, const void* data,
                           SceGxmPrimitiveType type, unsigned count, vita2d_texture* image,
                           GXColor c, const u16* elements, struct IndexedRun* run)
{
    int color = pass >= VertexColor;
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
#ifdef VITA_STADIUM_FAST
    // A run only describes the bindings while nothing else has drawn in between.
    static struct IndexedRun* last_run;
    if (run && run != last_run) run->pass = -1;
    last_run = run;
#endif
    int previous = run ? run->pass : -1;
    bool same_vertex = previous >= 0 && (previous >= VertexColor) == color;
    bool keep_matrix = same_vertex && !memcmp(run->projection, projection, sizeof(run->projection));
    bool keep_tint = !color && previous == pass && !memcmp(&run->color, &c, sizeof(c));
#ifdef MANUAL_VS_HARDWARE
    if (run) {
        ++manual_times.indexed;
        if (keep_matrix) ++manual_times.matrix_saved;
        if (keep_tint) ++manual_times.tint_saved;
        if (previous == pass && keep_matrix && (color || keep_tint) && run->image == image)
            ++manual_times.adjacent;
    }
#endif
    if (!same_vertex)
        sceGxmSetVertexProgram(ctx, vertex[color]);
    if (previous != pass)
#ifdef VITA_STADIUM_FAST
        sceGxmSetFragmentProgram(ctx, pass == TextureCopy && (tune.cached & 2) ? opaque_copy : fragment[pass]);
#else
        sceGxmSetFragmentProgram(ctx, fragment[pass]);
#endif
    if (!keep_matrix) {
        CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
        write_uniform(buffer, matrix[color], 16, projection);
        if (run) memcpy(run->projection, projection, sizeof(run->projection));
    }
    if (!color) {
        CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
        if (!keep_tint) {
            float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, c.a/255.f};
            CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
            write_uniform(buffer, tint, 4, rgba);
            if (run) run->color = c;
        }
    }
    if (run) {
        run->pass = pass;
        run->image = image;
    }
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    CHECK(!sceGxmDraw(ctx, type, SCE_GXM_INDEX_FORMAT_U16, elements, count));
}

static void submit_mesh(int pass, const float* projection, const void* data,
                        SceGxmPrimitiveType type, unsigned count, vita2d_texture* image, GXColor c)
{
    AUDIO_PUMP();
    submit_indexed(pass, projection, data, type, count, image, c, vita2d_get_linear_indices(), NULL);
}

void demo_indexed(const float* projection, const void* data, unsigned count,
                  vita2d_texture* image, GXColor c, bool modulate, bool copy, const u16* elements,
                  struct IndexedRun* run)
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    int pass = image ? (copy ? TextureCopy : Translucent) : modulate ? Modulate : VertexColor;
    submit_indexed(pass, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, c, elements, run);
}

#ifdef VITA_STADIUM_FAST
void demo_fog(const float* p, const void* data, unsigned count, const u16* indices, vita2d_texture* image,
              GXColor c, const float* world, GXColor color, float start, float end)
{
    static SceGxmVertexProgram* vp;
    static SceGxmFragmentProgram *fp, *layer;
    static struct Uniform transform, model, diffuse, mist, range, layer_mist;
    if (!vp) {
        SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
        SceGxmShaderPatcherId vid, fid;
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, fog_v, &vid));
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, fog_f, &fid));
        transform = uniform_slot(fog_v, "wvp", 16);
        model = uniform_slot(fog_v, "model", 12);
        range = uniform_slot(fog_v, "range", 2);
        diffuse = uniform_slot(fog_f, "tint", 4);
        mist = uniform_slot(fog_f, "mist", 4);
        const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(fog_v, "aPosition");
        const SceGxmProgramParameter* uv = sceGxmProgramFindParameterByName(fog_v, "aTexcoord");
        const SceGxmProgramParameter* rgba = sceGxmProgramFindParameterByName(fog_v, "aColor");
        CHECK(pos && uv && rgba);
        SceGxmVertexAttribute attr[] = {
            {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos)},
            {0, 24, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, sceGxmProgramParameterGetResourceIndex(uv)},
            {0, 36, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sceGxmProgramParameterGetResourceIndex(rgba)}
        };
        SceGxmVertexStream stream = {40, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
        CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attr, 3, &stream, 1, &vp));
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, NULL, fog_v, &fp));
        if (fog_layer_f) {
            SceGxmBlendInfo blend = {
                .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
                .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
                .colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
                .colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
                .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE,
                .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO
            };
            CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, fog_layer_f, &fid));
            layer_mist = uniform_slot(fog_layer_f, "mist", 4);
            CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                  SCE_GXM_MULTISAMPLE_NONE, &blend, fog_v, &layer));
        }
    }
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetVertexProgram(ctx, vp);
    sceGxmSetFragmentProgram(ctx, image ? fp : layer);
    if (image) CHECK(!sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
    void* buffer;
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    write_uniform(buffer, transform, 16, p);
    write_uniform(buffer, model, 12, world);
    float limits[] = {start, 1.f / (end - start)};
    write_uniform(buffer, range, 2, limits);
    CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
    float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, 1};
    float fog[] = {color.r/255.f, color.g/255.f, color.b/255.f, 1};
    if (image) write_uniform(buffer, diffuse, 4, rgba);
    write_uniform(buffer, image ? mist : layer_mist, 4, fog);
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                      indices ? indices : vita2d_get_linear_indices(), count));
}

// Fighters skinned and lit by the GPU (tune cached bit 512). One vertex
// program feeds the existing texture and color fragment programs.
// Compiled on the console from skin_vertex_source in title.c (tune aux bit 32 saves a new copy).
// Regenerate this file when that source changes.
static const unsigned char skin_v_gxp_bytes[] __attribute__((aligned(16))) = {
    0x47, 0x58, 0x50, 0x00, 0x01, 0x05, 0x00, 0x03, 0xde, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x19, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00, 0x88, 0x03, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x14, 0x00, 0x39, 0x00, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x53, 0x00, 0x00, 0x00,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x74, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x20, 0x01, 0x00, 0x00, 0x30, 0x03, 0x00, 0x00, 0x90, 0x3a, 0x03, 0x00,
    0x08, 0x00, 0x00, 0x00, 0xe4, 0x02, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x2c, 0x03, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x14, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0c, 0x03, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x04, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x77, 0x13, 0x0f, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x00, 0x0a,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44, 0xfa, 0x00, 0x06, 0x60, 0xa0, 0xc6, 0x0c, 0x81, 0x40,
    0x30, 0xc8, 0xe0, 0xb0, 0x86, 0x08, 0x82, 0xa8, 0x80, 0xdb, 0x01, 0xe0, 0x04, 0x20, 0x81, 0xe8,
    0x00, 0xfe, 0xa1, 0xa1, 0x84, 0x20, 0x83, 0xe8, 0x00, 0xfc, 0x41, 0xa1, 0x84, 0x20, 0x83, 0xe8,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 0x20, 0xf9, 0x06, 0x82, 0x81, 0xaf, 0x9c, 0x0d, 0xc0, 0x40,
    0x05, 0xa2, 0x51, 0x8f, 0x80, 0x88, 0x81, 0x18, 0x46, 0x34, 0x52, 0x8f, 0x00, 0x89, 0x81, 0x18,
    0x00, 0x06, 0xf4, 0x10, 0x12, 0x11, 0x84, 0x20, 0x3d, 0xa2, 0x51, 0x10, 0x02, 0x81, 0x81, 0x18,
    0x40, 0x0f, 0x00, 0x01, 0x11, 0x05, 0x80, 0x38, 0x99, 0x80, 0x03, 0xb0, 0x91, 0xca, 0x88, 0x48,
    0x00, 0xc4, 0x01, 0xa0, 0x05, 0x30, 0x83, 0xe8, 0x00, 0xc2, 0x41, 0xa1, 0x85, 0x30, 0x83, 0xe8,
    0x00, 0xc0, 0x81, 0xa0, 0x85, 0x30, 0x83, 0xe8, 0x00, 0x00, 0x00, 0x00, 0x01, 0x08, 0x20, 0xf9,
    0x02, 0x80, 0x81, 0xaf, 0x9c, 0x0d, 0xc0, 0x40, 0x02, 0xa2, 0xbd, 0x80, 0x80, 0x88, 0x91, 0x18,
    0x05, 0xa2, 0xbd, 0x80, 0x00, 0x81, 0x91, 0x18, 0x00, 0xa2, 0xfd, 0x00, 0x80, 0x80, 0x91, 0x18,
    0x80, 0x19, 0x00, 0xe0, 0x02, 0x10, 0x81, 0x91, 0x80, 0x18, 0x00, 0xe0, 0x0a, 0x00, 0x81, 0x55,
    0x31, 0x00, 0x0a, 0xb0, 0x81, 0x02, 0x88, 0x48, 0x81, 0x00, 0x00, 0x80, 0x0a, 0x02, 0x80, 0x30,
    0x00, 0x00, 0x00, 0x41, 0x02, 0x05, 0x82, 0x3d, 0xc0, 0x01, 0x44, 0xa1, 0x86, 0x01, 0xa4, 0x08,
    0x00, 0x00, 0x84, 0x61, 0x8a, 0x00, 0xc0, 0x08, 0x00, 0x1a, 0x60, 0xe0, 0x0a, 0x00, 0x81, 0x50,
    0x28, 0x14, 0x83, 0xf0, 0x8d, 0x0d, 0x80, 0x40, 0x00, 0x15, 0xc0, 0xe0, 0x09, 0x00, 0x81, 0x50,
    0xb5, 0x81, 0x17, 0xb0, 0x92, 0x86, 0x80, 0x78, 0xf1, 0x0c, 0x00, 0xff, 0xa6, 0x42, 0x80, 0x38,
    0x31, 0x00, 0x0a, 0xb0, 0x81, 0x02, 0x88, 0x48, 0x20, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0xfd,
    0x81, 0x01, 0x00, 0xa0, 0x02, 0x00, 0x81, 0x60, 0x82, 0x00, 0x20, 0xa0, 0x46, 0x09, 0xcb, 0xa0,
    0x7e, 0xbe, 0x99, 0x0f, 0xbc, 0x0d, 0xc3, 0x40, 0x0c, 0xbe, 0x03, 0x10, 0xb1, 0xca, 0xc9, 0x48,
    0x02, 0x01, 0x0d, 0x0f, 0xc0, 0x8b, 0xb1, 0x18, 0x3c, 0xa2, 0x11, 0x00, 0x02, 0x89, 0x81, 0x18,
    0x00, 0x0f, 0x08, 0x03, 0x22, 0x05, 0x80, 0x38, 0x00, 0x0f, 0x0c, 0x01, 0x12, 0x05, 0x80, 0x38,
    0x80, 0x19, 0x00, 0xe0, 0x02, 0x10, 0x81, 0x91, 0x80, 0x18, 0x00, 0xe0, 0x0a, 0x00, 0x81, 0x55,
    0x31, 0x00, 0x0a, 0xb0, 0x81, 0x02, 0x88, 0x48, 0x04, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0xf9,
    0x81, 0x01, 0x20, 0xa0, 0x02, 0x00, 0x89, 0x60, 0x40, 0x0e, 0x04, 0x01, 0x0a, 0x05, 0x82, 0x38,
    0x06, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0xf8, 0x01, 0x00, 0x00, 0x80, 0x0a, 0x02, 0x80, 0x30,
    0x81, 0x01, 0x20, 0xa0, 0x02, 0x00, 0xc9, 0x60, 0x5b, 0x0e, 0x14, 0x3f, 0x84, 0x08, 0x82, 0x00,
    0x01, 0x3e, 0x80, 0x0f, 0x00, 0x00, 0x80, 0x30, 0x00, 0x80, 0x41, 0x80, 0x82, 0x80, 0xe1, 0x18,
    0x81, 0x01, 0x0e, 0xa0, 0x06, 0x80, 0xc1, 0xd0, 0x80, 0x01, 0xae, 0xaf, 0x04, 0x80, 0xd0, 0xd0,
    0x06, 0x82, 0x81, 0xaf, 0x9c, 0x0d, 0xc0, 0x40, 0x05, 0xa2, 0x11, 0x8f, 0x80, 0x88, 0x81, 0x18,
    0x00, 0x6f, 0x04, 0x1f, 0x84, 0x08, 0xa5, 0x08, 0x01, 0x80, 0x01, 0x8f, 0x80, 0x88, 0xe1, 0x18,
    0x81, 0x01, 0x20, 0xa0, 0x02, 0x00, 0xc9, 0x60, 0x02, 0xce, 0x83, 0x10, 0x81, 0x99, 0x82, 0x00,
    0x43, 0xce, 0xc3, 0x10, 0x81, 0x00, 0x82, 0x00, 0x80, 0x3e, 0x60, 0x20, 0x0a, 0x00, 0x81, 0x50,
    0xde, 0xff, 0x0f, 0x00, 0x40, 0x00, 0x00, 0xf8, 0xc9, 0x05, 0xc6, 0xe0, 0x09, 0x19, 0xc0, 0x08,
    0x06, 0x82, 0x81, 0x0f, 0x9c, 0x0d, 0xc0, 0x40, 0xbc, 0x00, 0x44, 0xcf, 0x84, 0x1f, 0xa4, 0x08,
    0x00, 0x11, 0x41, 0xcf, 0x80, 0x8f, 0xb1, 0x18, 0x04, 0x11, 0x09, 0xcf, 0x80, 0x8f, 0xb1, 0x18,
    0x06, 0x01, 0x1d, 0xc0, 0x85, 0x81, 0xa1, 0x18, 0xfc, 0x11, 0x44, 0xc0, 0x89, 0xb9, 0xc0, 0x08,
    0x1a, 0x8c, 0x99, 0xff, 0xbc, 0x0d, 0x80, 0x40, 0x04, 0xc2, 0x12, 0x81, 0x81, 0x88, 0x91, 0x18,
    0x1e, 0x8e, 0x99, 0xff, 0xbc, 0x0d, 0x80, 0x40, 0x04, 0xc2, 0x12, 0x81, 0x01, 0x89, 0x91, 0x18,
    0x81, 0x50, 0x04, 0x5f, 0x84, 0x1b, 0xa5, 0x08, 0x16, 0x81, 0x11, 0xcf, 0x80, 0x8b, 0xe1, 0x18,
    0x08, 0x81, 0x91, 0x80, 0x81, 0x81, 0xe1, 0x18, 0x09, 0x0f, 0xcd, 0x20, 0x81, 0x00, 0x80, 0x08,
    0x00, 0x00, 0x20, 0xa0, 0x00, 0x50, 0x27, 0xfb, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x00, 0x00, 0x00, 0x95, 0x95, 0xe6, 0x24, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x07, 0x00, 0x00, 0x00, 0x00, 0x02, 0x01, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x00,
    0x13, 0x00, 0x00, 0x00, 0x30, 0x00, 0x09, 0x00, 0x0e, 0x00, 0x00, 0x00, 0xbc, 0x00, 0x00, 0x00,
    0xd0, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0xca, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00,
    0xc2, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0xbc, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x0c, 0x00, 0x00, 0x00,
    0xb2, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0xa9, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x9d, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x18, 0x00, 0x00, 0x00,
    0x91, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00,
    0x87, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x1e, 0x00, 0x00, 0x00, 0xa8, 0x00, 0x00, 0x00,
    0x7d, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00,
    0x76, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
    0x71, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00,
    0x69, 0x00, 0x00, 0x00, 0x01, 0xe4, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00,
    0x61, 0x50, 0x6f, 0x73, 0x69, 0x74, 0x69, 0x6f, 0x6e, 0x00, 0x61, 0x4e, 0x6f, 0x72, 0x6d, 0x61,
    0x6c, 0x00, 0x61, 0x54, 0x65, 0x78, 0x63, 0x6f, 0x6f, 0x72, 0x64, 0x00, 0x61, 0x53, 0x6c, 0x6f,
    0x74, 0x00, 0x61, 0x43, 0x6f, 0x6c, 0x6f, 0x72, 0x00, 0x77, 0x76, 0x70, 0x00, 0x75, 0x76, 0x6d,
    0x00, 0x62, 0x6f, 0x6e, 0x65, 0x73, 0x00, 0x74, 0x75, 0x72, 0x6e, 0x73, 0x00, 0x6c, 0x69, 0x67,
    0x68, 0x74, 0x50, 0x6f, 0x73, 0x00, 0x6c, 0x69, 0x67, 0x68, 0x74, 0x43, 0x6f, 0x6c, 0x6f, 0x72,
    0x00, 0x61, 0x6d, 0x62, 0x69, 0x65, 0x6e, 0x74, 0x00, 0x62, 0x61, 0x73, 0x65, 0x00, 0x00, 0x00
};
// Compiled on the console from skin_cut_source.
static const unsigned char skin_c_gxp_bytes[] __attribute__((aligned(16))) = {
    0x47, 0x58, 0x50, 0x00, 0x01, 0x05, 0x00, 0x03, 0x28, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0xcc, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00, 0x00,
    0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x74, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x8c, 0x00, 0x00, 0x00, 0x90, 0x3a, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0x6c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x00, 0xa9, 0xd0, 0x0e, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44, 0xfa, 0x00, 0x00, 0x00, 0x00,
    0x40, 0x09, 0x00, 0xf8, 0x02, 0x80, 0x99, 0xaf, 0xbc, 0x0d, 0xc0, 0x40, 0x02, 0x81, 0x51, 0x8f,
    0x80, 0x83, 0xe1, 0x18, 0x7c, 0x0f, 0x04, 0x00, 0x86, 0x33, 0xa4, 0x10, 0x00, 0x03, 0x08, 0xa0,
    0x62, 0x0d, 0x81, 0x40, 0x30, 0x00, 0x00, 0x00, 0x02, 0x04, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x74, 0x65, 0x78, 0x00
};
// Compiled on the console from skin_fragment_source (tune aux bit 32 saves a new copy).
static const unsigned char skin_f_gxp_bytes[] __attribute__((aligned(16))) = {
    0x47, 0x58, 0x50, 0x00, 0x01, 0x05, 0x00, 0x03, 0x4b, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x05, 0x18, 0x18, 0x00, 0x00, 0x00, 0x00, 0x10, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0xd4, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x06, 0x00, 0x00, 0x00,
    0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x78, 0x00, 0x00, 0x00, 0x74, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x8c, 0x00, 0x00, 0x00, 0x90, 0x3a, 0x03, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x70, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x60, 0x00, 0x00, 0x00, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x04, 0x01, 0x00, 0x01, 0x00, 0x04, 0x00, 0x00, 0x00,
    0x00, 0xa9, 0xd0, 0x0e, 0x00, 0x00, 0x00, 0x00, 0xf0, 0x00, 0x00, 0x00, 0x30, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x44, 0xfa, 0x00, 0x00, 0x00, 0x00,
    0x40, 0x09, 0x00, 0xf8, 0x06, 0x82, 0x99, 0xaf, 0xbc, 0x0d, 0xc0, 0x40, 0x3c, 0x00, 0x04, 0xcf,
    0x84, 0x4f, 0xa4, 0x08, 0x02, 0x80, 0xa1, 0xaf, 0x9c, 0x0d, 0x80, 0x40, 0x3d, 0x0f, 0x04, 0x00,
    0x86, 0xf7, 0xa4, 0x10, 0x0e, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00, 0x40, 0x00, 0x00, 0x00,
    0x01, 0xe4, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3b, 0x00, 0x00, 0x00,
    0x02, 0x04, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x03, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x75, 0x54, 0x69, 0x6e,
    0x74, 0x43, 0x6f, 0x6c, 0x6f, 0x72, 0x00, 0x74, 0x65, 0x78, 0x00, 0x00
};
enum { SkinBlend, SkinCopy, SkinOpaque, SkinModulate, SkinColor, SkinAdd, SkinPasses };
// Texture, tint and light in one draw: [0] with TextureCopy's blend, [1] without blending,
// [2] blended by the texture's alpha (what demo_cutout builds from ten draws).
static SceGxmFragmentProgram* skin_lit[3];
// A lit cutout in one draw, with the light's own alpha (skin_cut_source).
static SceGxmFragmentProgram* skin_cut;
static SceGxmFragmentProgram* skin_stage_cut;
static struct Uniform cutout_threshold;

static void patch_cutout(SceGxmShaderPatcher* patcher, const SceGxmProgram* vertex_program,
                         const SceGxmBlendInfo* blend, SceGxmFragmentProgram** fragment)
{
    if (!cutout_f) return;
    static SceGxmShaderPatcherId id;
    if (!id) {
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, cutout_f, &id));
        cutout_threshold = uniform_slot(cutout_f, "cutoff", 1);
    }
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, blend, vertex_program, fragment));
}

static void set_cutoff(SceGxmContext* ctx, struct Uniform threshold, u8 alpha_min)
{
    void* buffer;
    float cutoff = (alpha_min - 0.5f) / 255.0f;
    CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
    write_uniform(buffer, threshold, 1, &cutoff);
}
// Batched particles: [0] blended, [1] additive.
static SceGxmFragmentProgram* skin_sprite[2];
static const SceGxmProgramParameter* skin_uvm;
static const SceGxmProgramParameter* skin_lit_tint;
static SceGxmVertexProgram* skin_vertex;
static SceGxmFragmentProgram* skin_fragment[SkinPasses];
static const SceGxmProgramParameter *skin_wvp, *skin_bones, *skin_turns, *skin_light_pos,
                                    *skin_light_color, *skin_ambient, *skin_base;

static int skin_offset[8];

// The float offset of a uniform in the default buffer, when the SDK packs it
// contiguously there. Otherwise -1 and sceGxmSetUniformDataF is used.
static int skin_slot(const SceGxmProgram* program, const SceGxmProgramParameter* p, unsigned count)
{
    static float probe[512], values[120];
    unsigned index = sceGxmProgramParameterGetResourceIndex(p);
    unsigned floats = sceGxmProgramGetDefaultUniformBufferSize(program) / sizeof(float);
    if (count > COUNT(values) || floats > COUNT(probe) || index + count > floats) return -1;
    memset(probe, 0, sizeof(probe));
    for (unsigned i = 0; i < count; ++i) values[i] = i + 1;
    if (sceGxmSetUniformDataF(probe, p, 0, count, values)) return -1;
    return memcmp(probe + index, values, count * sizeof(float)) ? -1 : (int)index;
}

static inline void skin_set(void* buffer, const SceGxmProgramParameter* p, int offset, unsigned count,
                            const float* values)
{
    if (offset >= 0) memcpy((float*)buffer + offset, values, count * sizeof(float));
    else CHECK(!sceGxmSetUniformDataF(buffer, p, 0, count, values));
}

static void skin_programs(void)
{
    const SceGxmProgram* v = (const SceGxmProgram*)skin_v_gxp_bytes;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId vid, texture_id, color_id;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, v, &vid));
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, &texture_tint_f_gxp_start, &texture_id));
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, &color_f_gxp_start, &color_id));
    skin_wvp = sceGxmProgramFindParameterByName(v, "wvp");
    skin_bones = sceGxmProgramFindParameterByName(v, "bones");
    skin_turns = sceGxmProgramFindParameterByName(v, "turns");
    skin_light_pos = sceGxmProgramFindParameterByName(v, "lightPos");
    skin_light_color = sceGxmProgramFindParameterByName(v, "lightColor");
    skin_ambient = sceGxmProgramFindParameterByName(v, "ambient");
    skin_base = sceGxmProgramFindParameterByName(v, "base");
    const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(v, "aPosition");
    const SceGxmProgramParameter* normal = sceGxmProgramFindParameterByName(v, "aNormal");
    const SceGxmProgramParameter* uv = sceGxmProgramFindParameterByName(v, "aTexcoord");
    const SceGxmProgramParameter* slot = sceGxmProgramFindParameterByName(v, "aSlot");
    const SceGxmProgramParameter* tone = sceGxmProgramFindParameterByName(v, "aColor");
    skin_uvm = sceGxmProgramFindParameterByName(v, "uvm");
    CHECK(skin_wvp && skin_bones && skin_turns && skin_light_pos && skin_light_color && skin_ambient &&
          skin_base && pos && normal && uv && slot && tone && skin_uvm);
    skin_offset[7] = skin_slot(v, skin_uvm, 8);
    skin_offset[0] = skin_slot(v, skin_wvp, 16);
    skin_offset[1] = skin_slot(v, skin_bones, 120);
    skin_offset[2] = skin_slot(v, skin_turns, 120);
    skin_offset[3] = skin_slot(v, skin_light_pos, 8);
    skin_offset[4] = skin_slot(v, skin_light_color, 8);
    skin_offset[5] = skin_slot(v, skin_ambient, 4);
    skin_offset[6] = skin_slot(v, skin_base, 4);
    char note[112];
    snprintf(note, sizeof(note), "SKIN uniforms bytes=%u offsets=%d,%d,%d,%d,%d,%d,%d",
             (unsigned)sceGxmProgramGetDefaultUniformBufferSize(v), skin_offset[0], skin_offset[1],
             skin_offset[2], skin_offset[3], skin_offset[4], skin_offset[5], skin_offset[6]);
    bench_note(note);
    SceGxmVertexAttribute attr[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos)},
        {0, 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(normal)},
        {0, 24, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, sceGxmProgramParameterGetResourceIndex(uv)},
        {0, 32, SCE_GXM_ATTRIBUTE_FORMAT_F32, 1, sceGxmProgramParameterGetResourceIndex(slot)},
        {0, 36, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sceGxmProgramParameterGetResourceIndex(tone)}
    };
    SceGxmVertexStream stream = {40, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attr, 5, &stream, 1, &skin_vertex));
    // The same blends as Translucent, TextureCopy, Modulate and VertexColor in programs().
    static const struct { int source, destination; bool texture, blend; } pass[SkinPasses] = {
        [SkinBlend] = {SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, true, true},
        [SkinCopy] = {SCE_GXM_BLEND_FACTOR_ONE, SCE_GXM_BLEND_FACTOR_ZERO, true, true},
        [SkinOpaque] = {0, 0, true, false},
        [SkinModulate] = {SCE_GXM_BLEND_FACTOR_DST_COLOR, SCE_GXM_BLEND_FACTOR_ZERO, false, true},
        [SkinColor] = {SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, false, true},
        [SkinAdd] = {SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE, true, true},
    };
    for (int i = 0; i < SkinPasses; ++i) {
        SceGxmBlendInfo blend = {
            .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = pass[i].source,
            .colorDst = pass[i].destination
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, pass[i].texture ? texture_id : color_id,
              SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE,
              pass[i].blend ? &blend : NULL, v, &skin_fragment[i]));
    }
    const SceGxmProgram* lit = (const SceGxmProgram*)skin_f_gxp_bytes;
    SceGxmShaderPatcherId lit_id;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, lit, &lit_id));
    skin_lit_tint = sceGxmProgramFindParameterByName(lit, "uTintColor");
    CHECK(skin_lit_tint);
    SceGxmBlendInfo copy = {
        .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
        .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
        .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE,
        .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO,
        .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
        .colorSrc = SCE_GXM_BLEND_FACTOR_ONE,
        .colorDst = SCE_GXM_BLEND_FACTOR_ZERO
    };
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, lit_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, &copy, v, &skin_lit[0]));
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, lit_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, NULL, v, &skin_lit[1]));
    copy.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    copy.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, lit_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, &copy, v, &skin_lit[2]));
    SceGxmShaderPatcherId cut_id;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, (const SceGxmProgram*)skin_c_gxp_bytes, &cut_id));
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, cut_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, &copy, v, &skin_cut));
    patch_cutout(patcher, v, &copy, &skin_stage_cut);
    if (skin_sprite_program) {
        SceGxmShaderPatcherId sprite_id;
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, skin_sprite_program, &sprite_id));
        copy.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        copy.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, sprite_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &copy, v, &skin_sprite[0]));
        copy.colorDst = SCE_GXM_BLEND_FACTOR_ONE;
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, sprite_id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &copy, v, &skin_sprite[1]));
    }
}

void demo_turns(const float (*bones)[3][4], unsigned bone_count, float (*turns)[3][4])
{
    CHECK(bone_count && bone_count <= 10);
    // The lit path normalizes afterwards, so the cofactor matrix with the
    // determinant's sign gives the same directions as the inverse transpose.
    for (unsigned s = 0; s < bone_count; ++s) {
        const float (*m)[4] = bones[s];
        float c0[3] = {m[0][0], m[1][0], m[2][0]}, c1[3] = {m[0][1], m[1][1], m[2][1]};
        float c2[3] = {m[0][2], m[1][2], m[2][2]}, n[3][3];
        const float* a[3] = {c1, c2, c0};
        const float* b[3] = {c2, c0, c1};
        for (unsigned k = 0; k < 3; ++k) {
            n[k][0] = a[k][1] * b[k][2] - a[k][2] * b[k][1];
            n[k][1] = a[k][2] * b[k][0] - a[k][0] * b[k][2];
            n[k][2] = a[k][0] * b[k][1] - a[k][1] * b[k][0];
        }
        float det = c0[0] * n[0][0] + c0[1] * n[0][1] + c0[2] * n[0][2];
        float sign = det > 0 ? 1.f : det < 0 ? -1.f : 0.f;
        for (unsigned r = 0; r < 3; ++r)
            for (unsigned k = 0; k < 3; ++k) turns[s][r][k] = n[k][r] * sign;
        for (unsigned r = 0; r < 3; ++r) turns[s][r][3] = 0;
    }
}

// data: position, normal, uv, palette row and color per vertex (40 bytes). uvm: two
// texture matrix rows, or NULL. bones: one
// 3x4 matrix per palette entry. lights: two positions then two colors, as
// the shader source describes. Draws the texture pass and the lit pass, or
// one lit color pass when there is no image. kind 1 draws the texture pass
// alone, kind 3 draws a lit cutout (texture times
// light, covered by the texture's alpha). elements may be NULL for a plain list.
void demo_skinned(const float* projection, const void* data, unsigned count, const u16* elements,
                  vita2d_texture* image, GXColor c, bool copy, const float (*bones)[3][4], unsigned bone_count,
                  const float* lights, const float* ambient_rgba, const float* base_rgba, const float* uvm,
                  int kind, u8 alpha_min, const float (*turns)[3][4])
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    if (!skin_vertex) skin_programs();
    float local[10][3][4];
    if (!turns) {
        demo_turns(bones, bone_count, local);
        turns = local;
    }
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, skin_vertex);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    skin_set(buffer, skin_wvp, skin_offset[0], 16, projection);
    skin_set(buffer, skin_bones, skin_offset[1], bone_count * 12, &bones[0][0][0]);
    skin_set(buffer, skin_turns, skin_offset[2], bone_count * 12, &turns[0][0][0]);
    skin_set(buffer, skin_light_pos, skin_offset[3], 8, lights);
    skin_set(buffer, skin_light_color, skin_offset[4], 8, lights + 8);
    skin_set(buffer, skin_ambient, skin_offset[5], 4, ambient_rgba);
    skin_set(buffer, skin_base, skin_offset[6], 4, base_rgba);
    static const float plain[8] = {1, 0, 0, 0, 0, 1, 0, 0};
    skin_set(buffer, skin_uvm, skin_offset[7], 8, uvm ? uvm : plain);
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    if (!elements) elements = vita2d_get_linear_indices();
    if (alpha_min || kind == 3) {
        // demo_cutout's result: the stage darkened by coverage, plus texture times light.
        CHECK(!alpha_min || skin_stage_cut);
        sceGxmSetFragmentProgram(ctx, alpha_min ? skin_stage_cut : skin_cut);
        if (alpha_min) set_cutoff(ctx, cutout_threshold, alpha_min);
        CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
        CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, elements, count));
        return;
    }
    if (image && (kind == 2 || (copy && kind == 0 && (tune.cached & 1024)))) {
        // Light the wrist before blending. A later multiply darkens the sky
        // even where the glove's RGBA8 texture has zero coverage.
        sceGxmSetFragmentProgram(ctx, skin_lit[kind == 2 ? 2 : (tune.cached & 2) != 0]);
        CHECK(!sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
        float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, c.a/255.f};
        CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
        CHECK(!sceGxmSetUniformDataF(buffer, skin_lit_tint, 0, 4, rgba));
        CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, elements, count));
        return;
    }
    if (image) {
        sceGxmSetFragmentProgram(ctx, skin_fragment[kind == 4 ? SkinAdd : !copy ? SkinBlend :
                                                    (tune.cached & 2) ? SkinOpaque : SkinCopy]);
        CHECK(!sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
        float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, c.a/255.f};
        CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
        write_uniform(buffer, tint, 4, rgba);
        CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, elements, count));
        if (kind == 1 || kind == 4) return;
        sceGxmSetFragmentProgram(ctx, skin_fragment[SkinModulate]);
    } else {
        sceGxmSetFragmentProgram(ctx, skin_fragment[SkinColor]);
    }
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, elements, count));
}

// demo_intensity_ramp's two passes for a stage batch in the 40-byte layout
// (kind 4 is texture only, added to the target).
void demo_skinned_ramp(const float* projection, const void* data, unsigned count, HSD_TObj* t, u8 alpha,
                       const float (*bones)[3][4], const float* uvm)
{
    HSD_TObjTev* tev = t->tev;
    CHECK(t->imagedesc->format == GX_TF_I8 && tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
          tev->color_b == TOBJ_TEV_CC_KONST_RGB && tev->color_c == GX_CC_TEXC &&
          tev->color_d == GX_CC_ZERO);
    GXColor low = tev->tev0, high = tev->konst;
    low.a = high.a = alpha;
    static const float dark[16];
    static const float full[4] = {1, 1, 1, 1};
    demo_skinned(projection, data, count, NULL, menu_texture(t, Inverse), low, false, bones, 1, dark, full, full,
                 uvm, 1, 0, NULL);
    demo_skinned(projection, data, count, NULL, menu_texture(t, Raw), high, false, bones, 1, dark, full, full,
                 uvm, 4, 0, NULL);
}

// A run of particle quads in the 40-byte layout, each vertex carrying its own
// color. The same result as demo_sprite's Translucent or Additive pass.
bool demo_sprite_ready(void)
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    if (!skin_vertex) skin_programs();
    return skin_sprite[0] != NULL;
}

void demo_sprite_run(const float* projection, const void* data, unsigned count, vita2d_texture* image,
                     bool additive)
{
    static const float still[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    static const float dark[8];
    static const float full[4] = {1, 1, 1, 1};
    static const float plain[8] = {1, 0, 0, 0, 0, 1, 0, 0};
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, skin_vertex);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    skin_set(buffer, skin_wvp, skin_offset[0], 16, projection);
    skin_set(buffer, skin_bones, skin_offset[1], 12, &still[0][0]);
    skin_set(buffer, skin_turns, skin_offset[2], 12, &still[0][0]);
    skin_set(buffer, skin_light_pos, skin_offset[3], 8, dark);
    skin_set(buffer, skin_light_color, skin_offset[4], 8, dark);
    skin_set(buffer, skin_ambient, skin_offset[5], 4, full);
    skin_set(buffer, skin_base, skin_offset[6], 4, full);
    skin_set(buffer, skin_uvm, skin_offset[7], 8, plain);
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    sceGxmSetFragmentProgram(ctx, skin_sprite[additive]);
    CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                      vita2d_get_linear_indices(), count));
}

// Particle quads with the ramp done by the GPU: 28-byte vertices (position,
// uv, primary color, env color). All particles that share a source texture,
// blend and depth test go in one draw.
static SceGxmVertexProgram* ramp_vertex;
static SceGxmFragmentProgram* ramp_fragment[2];
static const SceGxmProgramParameter* ramp_wvp;
static SceGxmFragmentProgram *cutout_fragment, *fog_cutout_fragment;
static struct Uniform fog_cutout_threshold;

bool demo_ramp_ready(void)
{
    if (ramp_vertex) return true;
    if (!ramp_vertex_program || !ramp_fragment_program) return false;
    const SceGxmProgram* v = ramp_vertex_program;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId vid, fid;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, v, &vid));
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, ramp_fragment_program, &fid));
    ramp_wvp = sceGxmProgramFindParameterByName(v, "wvp");
    const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(v, "aPosition");
    const SceGxmProgramParameter* uv = sceGxmProgramFindParameterByName(v, "aTexcoord");
    const SceGxmProgramParameter* primary = sceGxmProgramFindParameterByName(v, "aColor");
    const SceGxmProgramParameter* env = sceGxmProgramFindParameterByName(v, "aEnv");
    CHECK(ramp_wvp && pos && uv && primary && env);
    SceGxmVertexAttribute attr[] = {
        {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos)},
        {0, 12, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, sceGxmProgramParameterGetResourceIndex(uv)},
        {0, 20, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sceGxmProgramParameterGetResourceIndex(primary)},
        {0, 24, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sceGxmProgramParameterGetResourceIndex(env)}
    };
    SceGxmVertexStream stream = {28, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, vid, attr, 4, &stream, 1, &ramp_vertex));
    for (int additive = 0; additive < 2; ++additive) {
        SceGxmBlendInfo blend = {
            .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = additive ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &blend, v, &ramp_fragment[additive]));
        if (!additive) patch_cutout(patcher, v, &blend, &cutout_fragment);
        if (!additive && fog_cutout_f) {
            SceGxmShaderPatcherId id;
            CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, fog_cutout_f, &id));
            fog_cutout_threshold = uniform_slot(fog_cutout_f, "cutoff", 1);
            CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                  SCE_GXM_MULTISAMPLE_NONE, &blend, v, &fog_cutout_fragment));
        }
    }
    return true;
}

// A kept stage stream that already carries its light: the unblended texture
// pass and the lit multiply as one draw. Same 28-byte vertices as the particles.
static SceGxmFragmentProgram* prelit_fragment[2];
static const SceGxmProgramParameter* prelit_tint;

bool demo_prelit_ready(void)
{
    if (prelit_fragment[0]) return true;
    if (!demo_ramp_ready()) return false;
    const SceGxmProgram* lit = (const SceGxmProgram*)skin_f_gxp_bytes;
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId id;
    CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, lit, &id));
    prelit_tint = sceGxmProgramFindParameterByName(lit, "uTintColor");
    CHECK(prelit_tint);
    SceGxmBlendInfo copy = {
        .colorMask = SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
        .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
        .alphaSrc = SCE_GXM_BLEND_FACTOR_ONE,
        .alphaDst = SCE_GXM_BLEND_FACTOR_ZERO,
        .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
        .colorSrc = SCE_GXM_BLEND_FACTOR_ONE,
        .colorDst = SCE_GXM_BLEND_FACTOR_ZERO
    };
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, &copy, ramp_vertex_program, &prelit_fragment[0]));
    CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
          SCE_GXM_MULTISAMPLE_NONE, NULL, ramp_vertex_program, &prelit_fragment[1]));
    return true;
}

void demo_prelit_run(const float* projection, const void* data, unsigned count, vita2d_texture* image, GXColor c)
{
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, ramp_vertex);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, ramp_wvp, 0, 16, projection));
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    sceGxmSetFragmentProgram(ctx, prelit_fragment[(tune.cached & 2) != 0]);
    CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
    float rgba[] = {c.r/255.f, c.g/255.f, c.b/255.f, c.a/255.f};
    CHECK(!sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, prelit_tint, 0, 4, rgba));
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                      vita2d_get_linear_indices(), count));
}

static void draw_ramp(const float* projection, const void* data, unsigned count, vita2d_texture* image,
                      SceGxmFragmentProgram* fragment_program, u8 alpha_min)
{
    SceGxmContext* ctx = vita2d_get_context();
    void* buffer;
    sceGxmSetVertexProgram(ctx, ramp_vertex);
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    CHECK(!sceGxmSetUniformDataF(buffer, ramp_wvp, 0, 16, projection));
    CHECK(!sceGxmSetVertexStream(ctx, 0, data));
    sceGxmSetFragmentProgram(ctx, fragment_program);
    if (alpha_min)
        set_cutoff(ctx, fragment_program == fog_cutout_fragment ? fog_cutout_threshold : cutout_threshold,
                   alpha_min);
    CHECK(image && !sceGxmSetFragmentTexture(ctx, 0, &image->gxm_tex));
    CHECK(!sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                      vita2d_get_linear_indices(), count));
}

void demo_ramp_run(const float* projection, const void* data, unsigned count, vita2d_texture* image,
                   bool additive)
{
    draw_ramp(projection, data, count, image, ramp_fragment[additive], 0);
}

void demo_star_belt(const float* projection, const vita2d_texture_vertex* data, unsigned count,
                    vita2d_texture* image, const vita2d_color_vertex* shade, HSD_TObj* t)
{
    CHECK(demo_ramp_ready() && t->tev);
    struct BeltVertex { vita2d_texture_vertex vertex; GXColor high, low; };
    _Static_assert(sizeof(struct BeltVertex) == 28, "ramp layout");
    struct BeltVertex* out = vita2d_pool_memalign(count * sizeof(*out), 16);
    CHECK(out);
    for (unsigned i = 0; i < count; ++i) {
        GXColor high = t->tev->konst, low = t->tev->tev0;
        const u8* color = (const u8*)&shade[i].color;
        for (int k = 0; k < 4; ++k) {
            ((u8*)&high)[k] = (((u8*)&high)[k] * color[k] + 127) / 255;
            ((u8*)&low)[k] = (((u8*)&low)[k] * color[k] + 127) / 255;
        }
        low.a = 0;
        out[i] = (struct BeltVertex){data[i], high, low};
    }
    draw_ramp(projection, out, count, image, ramp_fragment[1], 0);
}

void demo_stage_tinted(const float* projection, const vita2d_texture_vertex* data, unsigned count,
                       vita2d_texture* image, GXColor tint_color, const vita2d_color_vertex* shade,
                       u8 alpha_min, const HSD_TObj* ramp, const vita2d_color_vertex* mist)
{
    CHECK(demo_ramp_ready() && (ramp ? !alpha_min : !!cutout_fragment));
    CHECK(!mist || (alpha_min && fog_cutout_fragment));
    struct CutoutVertex { vita2d_texture_vertex vertex; u32 color, env; };
    _Static_assert(sizeof(struct CutoutVertex) == 28, "ramp layout");
    struct CutoutVertex* out = vita2d_pool_memalign(count * sizeof(*out), 16);
    CHECK(out);
    if (ramp) {
        GXColor low = ramp->tev->tev0, high = ramp->tev->konst;
        float weight = ramp->blending;
        CHECK(weight >= 0 && weight <= 1);
        low.a = 0;
        high.a = 255;
        GXColor base = tint_color;
        u8* lo = (u8*)&low;
        u8* hi = (u8*)&high;
        for (unsigned j = 0; j < 4; ++j) {
            float rest = ((u8*)&base)[j] * (1 - weight);
            lo[j] = rest + weight * lo[j] + .5f;
            hi[j] = rest + weight * hi[j] + .5f;
        }
        for (unsigned i = 0; i < count; ++i)
            out[i] = (struct CutoutVertex){data[i], RGBA8(high.r,high.g,high.b,high.a),
                                           RGBA8(low.r,low.g,low.b,low.a)};
        draw_ramp(projection, out, count, image, ramp_fragment[0], 0);
        return;
    }
    for (unsigned i = 0; i < count; ++i) {
        GXColor c = tint_color;
        if (shade) {
            GXColor light;
            memcpy(&light, &shade[i].color, sizeof(light));
            c.r = (c.r * light.r + 127) / 255;
            c.g = (c.g * light.g + 127) / 255;
            c.b = (c.b * light.b + 127) / 255;
            c.a = (c.a * light.a + 127) / 255;
        }
        out[i] = (struct CutoutVertex){data[i], RGBA8(c.r,c.g,c.b,c.a), mist ? mist[i].color : 0};
    }
    draw_ramp(projection, out, count, image, mist ? fog_cutout_fragment : cutout_fragment, alpha_min);
}
#endif

static void begin_menu_pass(vita2d_texture* target, unsigned flags)
{
    vita2d_start_drawing_advanced(target, flags);
    float x = target ? 240 : 480, y = target ? 136 : 272;
    sceGxmSetViewport(vita2d_get_context(), x, x, y, -y, 0, 1);
}

void title_begin(bool reduced, unsigned bank)
{
    drawing_backdrop = reduced;
    vita2d_texture* target = NULL;
    if (reduced) {
        // The title and shared menu both keep their backdrop with the queued display bank.
        CHECK(bank < COUNT(backdrops));
        backdrop_index = bank;
        target = backdrops[backdrop_index];
        if (!target) {
            target = vita2d_create_empty_texture_rendertarget(480, 272, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
            CHECK(target);
            vita2d_texture_set_filters(target, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
            backdrops[backdrop_index] = target;
        }
    }
    begin_menu_pass(target, reduced ? SCE_GXM_SCENE_FRAGMENT_SET_DEPENDENCY : 0);
}

void title_resolve(void)
{
    if (!drawing_backdrop) return;
    PASS_START(resolve);
    vita2d_end_drawing();
    drawing_backdrop = false;
    if (menu_active == SharedMenu) menu_warm_texture();
    begin_menu_pass(NULL, SCE_GXM_SCENE_VERTEX_WAIT_FOR_DEPENDENCY);
    if (!menu_active) PASS_END(resolve, title_resolve_us);
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    static const vita2d_texture_vertex quad[] = {
        {-1,1,0,0,0}, {1,1,0,1,0}, {1,-1,0,1,1}, {-1,-1,0,0,1}
    };
    void* v = vita2d_pool_memalign(sizeof(quad), 16);
    CHECK(v);
    memcpy(v, quad, sizeof(quad));
    // Alpha holds intermediate masks, not the opacity of the background.
    submit_mesh(TextureCopy, identity, v, SCE_GXM_PRIMITIVE_TRIANGLE_FAN, 4,
                backdrops[backdrop_index], (GXColor){255,255,255,255});
    sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
}

static void submit(int pass, const float* projection, const void* data, unsigned part,
                   vita2d_texture* image, GXColor c)
{
    submit_mesh(pass, projection, data, parts[part].type, parts[part].count, image, c);
}

// demo_submit for consecutive batches that can share program and uniform bindings.
void demo_submit_run(const float* projection, const void* data, unsigned count,
                     vita2d_texture* image, GXColor color, bool modulate, bool copy,
                     struct IndexedRun* run)
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    int pass = image ? (copy ? TextureCopy : modulate ? TextureMultiply : Translucent) :
                       (modulate ? Modulate : VertexColor);
    AUDIO_PUMP();
    submit_indexed(pass, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, color,
                   vita2d_get_linear_indices(), run);
}

void demo_submit(const float* projection, const void* data, unsigned count,
                 vita2d_texture* image, GXColor color, bool modulate, bool copy)
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    int pass = image ? (copy ? TextureCopy : modulate ? TextureMultiply : Translucent) :
                       (modulate ? Modulate : VertexColor);
    submit_mesh(pass, projection, data,
                SCE_GXM_PRIMITIVE_TRIANGLES, count, image, color);
}

#ifdef VITA_CLASSIC_FIRST_MATCH
void classic_coverage(const float* projection, const void* data, unsigned count,
                      vita2d_texture* image, GXColor tint, const u16* elements)
{
    submit_indexed(image ? Mask : VertexMask, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES,
                   count, image, tint, elements ? elements : vita2d_get_linear_indices(), NULL);
}
#endif

void demo_additive_jet(const float* projection, const void* data, unsigned count,
                       vita2d_texture* image, const vita2d_color_vertex* shade)
{
    const GXColor white = {255,255,255,255};
    submit_mesh(VertexMask, projection, shade, SCE_GXM_PRIMITIVE_TRIANGLES, count, NULL, white);
    submit_mesh(MultiplyMask, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, white);
    submit_mesh(MaskedAdditive, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, white);
}

// Apply the vertex tint to the cutout, not the wall behind it. The native
// texture shader takes a uniform tint, so accumulate A * tint per channel
// in destination alpha before adding the corresponding texture channel.
static void tinted_cutout(const float* projection, const void* data, unsigned count,
                          vita2d_texture* image, const vita2d_color_vertex* shade,
                          SceGxmPrimitiveType type, bool vertex_alpha, bool additive)
{
    static const GXColor channel[] = {{255,0,0,255}, {0,255,0,255}, {0,0,255,255}};
    const GXColor black = {0,0,0,255};
    if (!additive) {
        if (vertex_alpha) {
            submit_mesh(VertexMask, projection, shade, type, count, NULL, black);
            submit_mesh(MultiplyMask, projection, data, type, count, image, black);
        }
        submit_mesh(vertex_alpha ? Masked : Translucent, projection, data, type, count, image, black);
    }
    for (unsigned c = 0; c < 3; ++c) {
        vita2d_color_vertex* mask = vita2d_pool_memalign(count * sizeof(*mask), 16);
        CHECK(mask);
        for (unsigned j = 0; j < count; ++j) {
            mask[j] = shade[j];
            unsigned color = shade[j].color;
            unsigned a = (((color >> (8*c)) & 255) * (color >> 24) + 127) / 255;
            mask[j].color = a << 24;
        }
        submit_mesh(VertexMask, projection, mask, type, count, NULL, channel[c]);
        submit_mesh(MultiplyMask, projection, data, type, count, image, channel[c]);
        submit_mesh(MaskedAdditive, projection, data, type, count, image, channel[c]);
    }
}

void demo_cutout(const float* projection, const void* data, unsigned count,
                 vita2d_texture* image, const vita2d_color_vertex* shade)
{
    tinted_cutout(projection, data, count, image, shade, SCE_GXM_PRIMITIVE_TRIANGLES, false, false);
}

vita2d_texture* demo_hud_intensity(HSD_TObj* t)
{
    CHECK(t->imagedesc->format == GX_TF_I4 && !t->tlut);
    return menu_texture(t, tobj_alphamap(t) == TEX_ALPHAMAP_NONE ? Opaque : WhiteMask);
}

void demo_hud_blend(const float* projection, const vita2d_texture_vertex* data,
                    unsigned count, vita2d_texture* image, GXColor color, u8 weight)
{
    vita2d_color_vertex* base = vita2d_pool_memalign(count * sizeof(*base), 16);
    CHECK(base);
    unsigned m = 255 - weight;
    uint32_t rgba = RGBA8((color.r*m + 127)/255, (color.g*m + 127)/255,
                          (color.b*m + 127)/255, (color.a*m + 127)/255);
    for (unsigned i = 0; i < count; ++i)
        base[i] = (vita2d_color_vertex){data[i].x, data[i].y, data[i].z, rgba};
    GXColor tex = {weight, weight, weight, weight};
    // Interpolate coverage first, then apply it once to the sum of both colors.
    submit_mesh(VertexMask, projection, base, SCE_GXM_PRIMITIVE_TRIANGLES, count, NULL, color);
    submit_mesh(AddMask, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, tex);
    submit_mesh(Masked, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, tex);
    submit_mesh(VertexMaskedAdditive, projection, base, SCE_GXM_PRIMITIVE_TRIANGLES, count, NULL, color);
}

void demo_layer(const float* projection, const void* data, unsigned count,
                vita2d_texture* image, unsigned operation, u8 alpha)
{
    int pass;
    switch (operation) {
    case TEX_COLORMAP_RGB_MASK: pass = TextureRGBMask; break;
    case TEX_COLORMAP_ALPHA_MASK:
    case TEX_COLORMAP_BLEND: pass = Translucent; break;
    case TEX_COLORMAP_MODULATE: pass = TextureMultiply; break;
    case TEX_COLORMAP_REPLACE: pass = TextureCopy; break;
    case TEX_COLORMAP_SUB: pass = TextureSubtract; break;
    default: OSPanic(__FILE__, __LINE__, "unsupported surface layer %x", operation); return;
    }
    submit_mesh(pass, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count, image,
                (GXColor){255,255,255,alpha});
}

void demo_lines(const float* projection, const void* data, unsigned count)
{
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetFrontPointLineWidth(ctx, 2);
    submit_mesh(VertexColor, projection, data, SCE_GXM_PRIMITIVE_LINES, count, NULL, (GXColor){0});
    sceGxmSetFrontPointLineWidth(ctx, 1);
}

void demo_intensity_ramp(const float* projection, const void* data, unsigned count,
                         HSD_TObj* t, u8 alpha)
{
    HSD_TObjTev* tev = t->tev;
    CHECK(t->imagedesc->format == GX_TF_I8 && tev->color_a == TOBJ_TEV_CC_TEX0_RGB &&
          tev->color_b == TOBJ_TEV_CC_KONST_RGB && tev->color_c == GX_CC_TEXC &&
          tev->color_d == GX_CC_ZERO);
    GXColor low = tev->tev0, high = tev->konst;
    low.a = high.a = alpha;
    submit_mesh(Translucent, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count,
                menu_texture(t, Inverse), low);
    submit_mesh(Additive, projection, data, SCE_GXM_PRIMITIVE_TRIANGLES, count,
                menu_texture(t, Raw), high);
}

#if defined(VITA_STADIUM_FAST) && defined(VITA_STADIUM_BENCHMARK)
void demo_kept_stars(const float* p, const vita2d_color_vertex* centers, unsigned count, unsigned width)
{
    static SceGxmVertexProgram* program;
    static struct Uniform wvp;
    if (!program) {
        CHECK(star_v);
        SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
        SceGxmShaderPatcherId id;
        CHECK(!sceGxmShaderPatcherRegisterProgram(patcher, star_v, &id));
        const SceGxmProgramParameter* center = sceGxmProgramFindParameterByName(star_v, "aCenter");
        const SceGxmProgramParameter* color = sceGxmProgramFindParameterByName(star_v, "aColor");
        const SceGxmProgramParameter* corner = sceGxmProgramFindParameterByName(star_v, "aCorner");
        CHECK(center && color && corner);
        wvp = uniform_slot(star_v, "wvp", 16);
        SceGxmVertexAttribute attr[] = {
            {0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(center)},
            {0, 12, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, sceGxmProgramParameterGetResourceIndex(color)},
            {1, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, sceGxmProgramParameterGetResourceIndex(corner)}
        };
        SceGxmVertexStream streams[] = {
            {sizeof(*centers), SCE_GXM_INDEX_SOURCE_INSTANCE_16BIT},
            {2 * sizeof(float), SCE_GXM_INDEX_SOURCE_INDEX_16BIT}
        };
        CHECK(!sceGxmShaderPatcherCreateVertexProgram(patcher, id, attr, COUNT(attr),
                                                       streams, COUNT(streams), &program));
        bench_note("STARS instanced centers");
    }
    float x = width / 960.f, y = width / 544.f;
    float corners[] = {-x,-y, x,-y, x,y, -x,y};
    void* quad = vita2d_pool_memalign(sizeof(corners), 16);
    u16* indices = vita2d_pool_memalign(6 * sizeof(*indices), 16);
    CHECK(quad && indices && melee_vita_point_sprite_quad_indices(0, indices));
    memcpy(quad, corners, sizeof(corners));
    AUDIO_PUMP();
    SceGxmContext* ctx = vita2d_get_context();
    sceGxmSetVertexProgram(ctx, program);
    sceGxmSetFragmentProgram(ctx, fragment[VertexColor]);
    void* buffer;
    CHECK(!sceGxmReserveVertexDefaultUniformBuffer(ctx, &buffer));
    write_uniform(buffer, wvp, 16, p);
    CHECK(!sceGxmSetVertexStream(ctx, 1, quad));
    while (count) {
        unsigned n = count < 8192 ? count : 8192;
        CHECK(!sceGxmSetVertexStream(ctx, 0, centers));
        CHECK(!sceGxmDrawInstanced(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                                   indices, n * 6, 6));
        centers += n;
        count -= n;
    }
}
#endif

static void submit_stars(const vita2d_color_vertex* out, unsigned stars, const u16* elements)
{
    static const float identity[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    AUDIO_PUMP();
    submit_indexed(VertexColor, identity, out, SCE_GXM_PRIMITIVE_TRIANGLES, stars * 6,
                   NULL, (GXColor){0}, elements, NULL);
}

void demo_points(const float* p, const void* data, unsigned count, unsigned width)
{
    // The color shader has no PSIZE output. Expand visible centers after
    // projection so the GX point width stays constant at every depth.
    const vita2d_color_vertex* points_in = data;
    float dx = width / 960.f, dy = width / 544.f;
    vita2d_color_vertex* out = NULL;
    u16* elements = NULL;
    unsigned used = 0;
    for (unsigned i = 0; i < count; ++i) {
        const vita2d_color_vertex* v = &points_in[i];
        float w = p[3]*v->x + p[7]*v->y + p[11]*v->z + p[15];
        if (w <= 0) continue;
        float x = p[0]*v->x + p[4]*v->y + p[8]*v->z + p[12];
        float y = p[1]*v->x + p[5]*v->y + p[9]*v->z + p[13];
        // Leave a margin around the exact post-divide test for rounding.
        if (width == 3 && (fabsf(x) > 1.01f*w || fabsf(y) > 1.01f*w)) continue;
        x /= w;
        y /= w;
        if (fabsf(x) > 1 + dx || fabsf(y) > 1 + dy) continue;
        float z = (p[2]*v->x + p[6]*v->y + p[10]*v->z + p[14]) / w;
        if (z < 0 || z > 1) continue;
        if (!used) {
            unsigned remaining = count - i;
            unsigned capacity = remaining < 1024 ? remaining : 1024;
            if (!elements) {
                elements = vita2d_pool_memalign(capacity * 6 * sizeof(*elements), 16);
                CHECK(elements);
                for (unsigned j = 0; j < capacity; ++j)
                    CHECK(melee_vita_point_sprite_quad_indices(j, elements + 6*j));
            }
            out = vita2d_pool_memalign(capacity * 4 * sizeof(*out), 16);
            CHECK(out);
        }
        vita2d_color_vertex* quad = out + used * 4;
        quad[0] = (vita2d_color_vertex){x-dx,y-dy,z,v->color};
        quad[1] = (vita2d_color_vertex){x+dx,y-dy,z,v->color};
        quad[2] = (vita2d_color_vertex){x+dx,y+dy,z,v->color};
        quad[3] = (vita2d_color_vertex){x-dx,y+dy,z,v->color};
        if (++used == 1024) {
            submit_stars(out, used, elements);
            used = 0;
        }
    }
    if (used) submit_stars(out, used, elements);
}

void demo_emboss(const float* projection, const vita2d_texture_vertex* original, const void* shifted,
                 unsigned count, vita2d_texture* image, GXColor tint_color)
{
    // Base and both height samples use half range. An unsigned target would
    // otherwise clip before two equal height samples could cancel.
    tint_color.r /= 2;
    tint_color.g /= 2;
    tint_color.b /= 2;
    submit_mesh(EmbossAdd, projection, original, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, tint_color);
    submit_mesh(EmbossSubtract, projection, shifted, SCE_GXM_PRIMITIVE_TRIANGLES, count, image, tint_color);
    vita2d_color_vertex* white = vita2d_pool_memalign(count * sizeof(*white), 16);
    CHECK(white);
    for (unsigned i = 0; i < count; ++i)
        white[i] = (vita2d_color_vertex){original[i].x, original[i].y, original[i].z, 0xffffffff};
    submit_mesh(DoubleRGB, projection, white, SCE_GXM_PRIMITIVE_TRIANGLES, count, NULL, tint_color);
}

void demo_sprite(const float* projection, const vita2d_texture_vertex* data, unsigned count,
                 vita2d_texture* image, bool additive, GXColor color)
{
    if (!vertex[0]) {
        programs(0);
        programs(1);
    }
    submit_mesh(additive ? Additive : Translucent, projection, data,
                SCE_GXM_PRIMITIVE_TRIANGLES, count, image, color);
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
static GXColor menu_tint(HSD_MObj* mat, GXColor color, Mtx view, Mtx* joints,
                         Point* pt, unsigned n, HSD_LObj* lights, HSD_Fog* fog,
                         Vec3* transformed)
{
    Vec3 center = {0}, normal = {0};
    for (unsigned j = 0; j < n; ++j) {
        MtxPtr m = joints[pt[j].joint];
        C_MTXMultVec(m, &pt[j].pos, &transformed[j]);
        center.z += transformed[j].z;
        if (!(mat->rendermode & RENDER_DIFFUSE)) continue;
        center.x += transformed[j].x;
        center.y += transformed[j].y;
        Vec3 v = pt[j].normal;
        normal.x += m[0][0]*v.x + m[0][1]*v.y + m[0][2]*v.z;
        normal.y += m[1][0]*v.x + m[1][1]*v.y + m[1][2]*v.z;
        normal.z += m[2][0]*v.x + m[2][1]*v.y + m[2][2]*v.z;
    }
    center.x /= n; center.y /= n; center.z /= n;
    float shade[3] = {0};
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
            for (int k = 0; k < 3; ++k) shade[k] += intensity*((u8*)&l->color)[k]/255.f;
        }
    }
    float fade = fog ? saturate((-center.z-fog->start)/(fog->end-fog->start)) : 0;
    for (int k = 0; k < 3; ++k) {
        float c = ((u8*)&color)[k];
        if (mat->rendermode & RENDER_DIFFUSE) c *= saturate(shade[k]);
        if (fade) c += (((u8*)&fog->color)[k]-c)*fade;
        ((u8*)&color)[k] = c + 0.5f;
    }
    return color;
}

void menu_draw_object(HSD_DObj* object, Mtx view, Mtx model, float sx, float sy,
                      HSD_LObj* lights, HSD_Fog* fog)
{
    HSD_MObj* mat = object->mobj;
#ifdef VITA_CLASSIC_FIRST_MATCH
    if (menu_active == ClassicPanel && HSD_GObj_804D7818->gxlink_prios == 0x801) {
        extern bool classic_overlay;
        HSD_ImageDesc* im = mat->tobj ? mat->tobj->imagedesc : NULL;
        // IrAls lettering, small VS and loading mark sit over the portraits.
        // Leave the globe, black panels and animated wipes behind the route.
        bool lettering = im && ((im->width == 40 && im->height == 32) ||
                                (im->width == 44 && im->height == 64) ||
                                (im->width == 96 && im->height == 112) ||
                                (im->width == 225 && im->height == 20));
        if (classic_overlay != lettering) return;
    }
#endif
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
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
    for (HSD_TObj* t = mat->tobj; t; t = t->next) HSD_TOBJ_METHOD(t)->make_mtx(t);
    for (HSD_PObj* p = object->pobj; p; p = p->next) {
        unsigned id = 0;
        while (id < model_count && models[id].key != p->display) ++id;
        CHECK(id < model_count);
        Model* mesh = &models[id];
        if (!mesh->background) title_resolve();
        Mtx joints[10];
        f32 (*positions)[3] = NULL, (*normals)[3] = NULL;
        if ((p->flags & 0x3000) == POBJ_SHAPEANIM)
            menu_shape_buffers(p, &positions, &normals);
        unsigned count = menu_matrices(p, view, model, joints);
        float projection[16] = {[0] = sx / (mesh->background ? 362 : 480), [5] = -sy / 272,
                                [10] = -0.5f, [11] = -1};
        sceGxmSetCullMode(vita2d_get_context(), p->flags & 0x8000 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE);
        for (unsigned part = mesh->first; part < mesh->first + mesh->count; ++part) {
            unsigned n = parts[part].count;
            Point* pt = points + parts[part].first;
            for (unsigned j = 0; j < n; ++j) {
                CHECK(pt[j].joint < count);
                if (positions) {
                    memcpy(&pt[j].pos, positions[pt[j].shape_pos], sizeof(Vec3));
                    memcpy(&pt[j].normal, normals[pt[j].shape_normal], sizeof(Vec3));
                }
            }
            bool fog_surface = menu_active == StageSelect && fog && mat->tobj &&
                !mat->tobj->next && tobj_colormap(mat->tobj) == TEX_COLORMAP_BLEND &&
                tobj_alphamap(mat->tobj) == TEX_ALPHAMAP_NONE && mat->tobj->blending == 1;
            // CPU scratch only: each submitted layer owns its banked GXM vertices.
            static Vec3 transformed[COUNT(points)];
            GXColor base = menu_tint(mat, color, view, joints, pt, n, lights,
                                     fog_surface ? NULL : fog, transformed);
            int additive = mat->pe && mat->pe->dst_factor == GX_BL_ONE;
            vita2d_texture_vertex* first_uv = NULL;
            GXColor first_ink = base;
            for (HSD_TObj* t = mat->tobj; t; t = t->next) {
                vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v && (t->src == GX_TG_TEX0 || t->src == GX_TG_TEX1));
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q = transformed[j];
                    float* uv = pt[j].uv[t->src - GX_TG_TEX0];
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
                if (tobj_alphamap(t) == TEX_ALPHAMAP_NONE && !lut) {
                    // The Classic VS mark stores its coverage in intensity.
                    palette = menu_active == ClassicPanel && t->imagedesc->format == GX_TF_I4
                                  ? WhiteMask : Opaque;
                }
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
                if (!shutter && (active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) && t->tev->alpha_c == GX_CA_TEXA)
                    ink.a = color.a * t->tev->konst.a / 255;
                if (t->next) {
                    first_uv = v;
                    first_ink = ink;
                    if (tobj_colormap(t->next) != TEX_COLORMAP_PASS)
                        submit(Mask, projection, v, part, image, ink);
                } else if (fog_surface) {
                    // GX fog follows TEV. The dome's strips span both fog planes.
                    submit(Translucent, projection, v, part, image, (GXColor){255,255,255,color.a});
                    vita2d_color_vertex* veil = vita2d_pool_memalign(n * sizeof(*veil), 16);
                    CHECK(veil);
                    GXColor c = fog->color;
                    for (unsigned j = 0; j < n; ++j) {
                        float fade = saturate((-v[j].z-fog->start)/(fog->end-fog->start));
                        c.a = fade * color.a + 0.5f;
                        veil[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(c.r,c.g,c.b,c.a)};
                    }
                    submit(VertexColor, projection, veil, part, NULL, c);
                } else if (menu_active == StageSelect && first_uv &&
                           tobj_colormap(t) == TEX_COLORMAP_ALPHA_MASK) {
                    CHECK(tobj_alphamap(t) == TEX_ALPHAMAP_ALPHA_MASK &&
                          t->imagedesc->format == GX_TF_IA4 && additive &&
                          mat->pe->src_factor == GX_BL_SRCALPHA);
                    // Cursor coverage is a0*(1-a1)+a1*a1. Mix the two inks
                    // with that coverage, retaining independent UV transforms.
                    GXColor white = {255,255,255,255};
                    submit(BlendMask, projection, v, part, image, white);
                    if (active & TOBJ_TEVREG_ACTIVE_COLOR_TEV)
                        submit(MaskedAdditive, projection, v, part,
                               menu_texture(t, PremultipliedInverse), t->tev->tev0);
                    submit(MaskedAdditive, projection, v, part, menu_texture(t, Premultiplied),
                           active & TOBJ_TEVREG_ACTIVE_COLOR_TEV ? t->tev->konst : white);
                    submit(MultiplyMask, projection, v, part, menu_texture(t, InverseAlpha), white);
                    submit(MaskedAdditive, projection, first_uv, part,
                           menu_texture(mat->tobj, Raw), first_ink);
                } else if (tobj_colormap(t) == TEX_COLORMAP_RGB_MASK) {
                    // ConTop mixes the teal plate with its scrolling intensity
                    // map: both RGB and coverage use a*(1-x) + x*x.
                    CHECK(first_uv && tobj_alphamap(t) == TEX_ALPHAMAP_ALPHA_MASK);
                    GXColor white = {255,255,255,255};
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
                    bool varying = false;
                    for (unsigned j = 0; j < n; ++j) {
                        GXColor c = pt[j].color;
                        varying |= c.r != rgb.r || c.g != rgb.g || c.b != rgb.b;
                        vc[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(c.r,c.g,c.b,c.a)};
                    }
                    if (varying) {
                        CHECK(menu_active == ClassicPanel);
                        for (unsigned j = 0; j < n; ++j) {
                            GXColor c = pt[j].color;
                            vc[j].color = RGBA8(c.r * ink.r / 255, c.g * ink.g / 255,
                                                c.b * ink.b / 255, c.a);
                        }
                        tinted_cutout(projection, v, n, image, vc, parts[part].type, true, additive);
                        continue;
                    }
                    ink.r = rgb.r * ink.r / 255;
                    ink.g = rgb.g * ink.g / 255;
                    ink.b = rgb.b * ink.b / 255;
                    ink.a = 255;
                    submit(VertexMask, projection, vc, part, NULL, ink);
                    submit(MultiplyMask, projection, v, part, image, ink);
                    submit(Masked, projection, v, part, image, ink);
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
            if (!mat->tobj) {
                vita2d_color_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v);
                // IrRdMap packs opposing facets into one primitive. Their
                // normals cancel if the rotating marker is lit as a strip.
                bool route = menu_active == ClassicPanel &&
                             HSD_GObj_804D7818->gxlink_prios == 0x1001 &&
                             (mat->rendermode & RENDER_DIFFUSE) &&
                             !(mat->rendermode & RENDER_VERTEX);
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q = transformed[j];
                    GXColor c = mat->rendermode & RENDER_VERTEX ? pt[j].color : base;
                    if (route)
                        c = menu_tint(mat, color, view, joints, pt + j, 1, lights, fog, &q);
                    v[j] = (vita2d_color_vertex){q.x,q.y,q.z,RGBA8(c.r,c.g,c.b,c.a)};
                }
                submit(VertexColor, projection, v, part, NULL, color);
            }
        }
        ++menu_draws;
    }
    sceGxmSetCullMode(vita2d_get_context(), SCE_GXM_CULL_NONE);
}

void title_draw_object(HSD_DObj* object, Mtx m, float sx, float sy)
{
    unsigned id = 0;
    while (id < model_count && models[id].key != object->pobj->display) ++id;
    CHECK(id < model_count);
    Model* model = &models[id];
    if (!model->background) title_resolve();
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
    for (HSD_TObj* t = tex; t; t = t->next) HSD_TOBJ_METHOD(t)->make_mtx(t);
    for (unsigned part = model->first; part < model->first + model->count; ++part) {
        unsigned n = parts[part].count;
        Point* p = points + parts[part].first;
        for (HSD_TObj* t = colors ? NULL : tex; t; t = t->next) {
            vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
            CHECK(v && (t->src == GX_TG_TEX0 || t->src == GX_TG_TEX1));
            for (unsigned j = 0; j < n; ++j) {
                float* uv = p[j].uv[t->src - GX_TG_TEX0];
                v[j] = (vita2d_texture_vertex){p[j].pos.x, p[j].pos.y, p[j].pos.z,
                    t->mtx[0][0]*uv[0] + t->mtx[0][1]*uv[1] + t->mtx[0][3],
                    t->mtx[1][0]*uv[0] + t->mtx[1][1]*uv[1] + t->mtx[1][3]};
            }
            vita2d_texture* image = lookup(t->imagedesc, t->wrap_s | (t->wrap_t << 2), palette_for(id, t->id));
            int pass = t->next ? Mask : t == tex ? Translucent : Masked;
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
    if (model->background) ++background_draws;
    else ++title_draws;
}
