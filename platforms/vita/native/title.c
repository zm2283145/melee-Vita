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
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    Vec3 pos;
    Vec3 normal;
    GXColor color;
    float uv[2][2];
    unsigned joint;
} Point;

typedef struct {
    const void* key;
    unsigned first, count;
    int background;
} Model;

static Point points[10045];
static struct { unsigned first, count; SceGxmPrimitiveType type; } parts[1024];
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
                    if (menu_active && attr->comp_type == GX_S16 && attr->stride == 6) {
                        v->pos = (Vec3){(s16)word(src)*unit, (s16)word(src+2)*unit, (s16)word(src+4)*unit};
                        continue;
                    }
                    CHECK(attr->stride == 12 && attr->comp_type == GX_F32);
                    v->pos = (Vec3){scalar(src), scalar(src + 4), scalar(src + 8)};
                } else {
                    if (menu_active == CharacterSelect && attr->attr == GX_VA_TEX0 &&
                        attr->stride == 2 && attr->comp_type == GX_U8) {
                        v->uv[0][0] = src[0] * unit;
                        v->uv[0][1] = src[1] * unit;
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
static struct {
    HSD_ImageDesc* image;
    HSD_TObjDesc* texture;
} pending[317];
static unsigned pending_count;

void title_release(void)
{
    pending_count = menu_upload_us = 0;
    while (image_count) vita2d_free_texture(images[--image_count].texture);
    model_count = part_count = point_count = 0;
    memset(models, 0, sizeof(models));
}

enum { Raw, Opaque, WhiteMask, SkyMask, SkyBlue, SkyRed, Inverse, InverseOpaque, Squared, InverseAlpha,
       DoubleAlpha, DoubleInverseAlpha };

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
    for (unsigned i = 0; i < image_count; ++i)
        if (images[i].data == im->image_ptr && images[i].w == im->width &&
            images[i].h == im->height && images[i].format == im->format && images[i].wrap == wrap &&
            images[i].palette == palette)
            return images[i].texture;
    return NULL;
}

static void load_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex, unsigned palette)
{
    static const SceGxmTextureAddrMode modes[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    unsigned w = im->width, h = im->height, wrap = tex->wrap_s;
    CHECK((menu_active || wrap == tex->wrap_t) && wrap < COUNT(modes) && tex->wrap_t < COUNT(modes));
    if (menu_active) wrap |= tex->wrap_t << 2;
    HSD_TlutDesc* lut = tex->tlutdesc;
    if (lookup(im, wrap, palette)) return;
    CHECK(image_count < COUNT(images));
    static uint32_t pixels[512 * 256];
    CHECK(!melee_vita_decode_texture_raw(im->image_ptr, w, h, im->format,
                                         lut ? (const u8*)lut->lut : NULL, lut ? lut->fmt : 0, lut ? lut->n_entries : 0,
                                         pixels, COUNT(pixels)));
    for (unsigned i = 0; i < w*h; ++i) {
        unsigned x = pixels[i] & 255;
        if (palette == Opaque || palette == InverseOpaque) pixels[i] |= 0xff000000u;
        if (palette == WhiteMask) pixels[i] |= 0xffffff;
        if (palette == InverseAlpha) pixels[i] ^= 0xff000000u;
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
    if (wrap && melee_vita_swizzle_supported(w, h)) {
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
    images[image_count++] = (typeof(images[0])){im->image_ptr, w, h, im->format, wrap, palette, image};
}

void title_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex)
{
    load_texture(im, tex, palette_for(model_count - 1, tex->id));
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

// Title letters and background layers have independent mask and color UVs.
// Keep coverage in destination alpha between the two native GXM draws.
enum { Mask, MultiplyMask, AddMask, BlendMask, Masked, Translucent, Additive, MaskedAdditive,
       VertexColor, VertexMask, PassCount };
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
            .colorMask = i <= BlendMask || i == VertexMask ? SCE_GXM_COLOR_MASK_A : SCE_GXM_COLOR_MASK_ALL & ~SCE_GXM_COLOR_MASK_A,
            .alphaFunc = SCE_GXM_BLEND_FUNC_ADD,
            .alphaSrc = i == MultiplyMask ? SCE_GXM_BLEND_FACTOR_DST_ALPHA :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE,
            .alphaDst = i == AddMask ? SCE_GXM_BLEND_FACTOR_ONE :
                        i == BlendMask ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ZERO,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = masked ? SCE_GXM_BLEND_FACTOR_DST_ALPHA : SCE_GXM_BLEND_FACTOR_SRC_ALPHA,
            .colorDst = additive ? SCE_GXM_BLEND_FACTOR_ONE :
                        masked ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA : SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA
        };
        CHECK(!sceGxmShaderPatcherCreateFragmentProgram(patcher, fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
              SCE_GXM_MULTISAMPLE_NONE, &blend, v, &fragment[i]));
    }
}

static void submit(int pass, const float* projection, const void* data, unsigned part,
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
    CHECK(!sceGxmDraw(ctx, parts[part].type, SCE_GXM_INDEX_FORMAT_U16,
                      vita2d_get_linear_indices(), parts[part].count));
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
                         Point* pt, unsigned n, HSD_LObj* lights, HSD_Fog* fog)
{
    Vec3 center = {0}, normal = {0};
    for (unsigned j = 0; j < n; ++j) {
        MtxPtr m = joints[pt[j].joint];
        Vec3 q, v = pt[j].normal;
        C_MTXMultVec(m, &pt[j].pos, &q);
        center.x += q.x; center.y += q.y; center.z += q.z;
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
    GXColor color = mat->mat->diffuse;
    color.a = mat->mat->alpha * 255 + 0.5f;
    if (!color.a) return;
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
        Mtx joints[10];
        unsigned count = menu_matrices(p, view, model, joints);
        float projection[16] = {[0] = sx / (mesh->background ? 362 : 480), [5] = -sy / 272,
                                [10] = -0.5f, [11] = -1};
        sceGxmSetCullMode(vita2d_get_context(), p->flags & 0x8000 ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_NONE);
        for (unsigned part = mesh->first; part < mesh->first + mesh->count; ++part) {
            unsigned n = parts[part].count;
            Point* pt = points + parts[part].first;
            for (unsigned j = 0; j < n; ++j) CHECK(pt[j].joint < count);
            GXColor base = menu_tint(mat, color, view, joints, pt, n, lights, fog);
            int additive = mat->pe && mat->pe->dst_factor == GX_BL_ONE;
            vita2d_texture_vertex* first_uv = NULL;
            GXColor first_ink = base;
            for (HSD_TObj* t = mat->tobj; t; t = t->next) {
                vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v && (t->src == GX_TG_TEX0 || t->src == GX_TG_TEX1));
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q;
                    C_MTXMultVec(joints[pt[j].joint], &pt[j].pos, &q);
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
                if (tobj_alphamap(t) == TEX_ALPHAMAP_NONE && !lut) palette = Opaque;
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
                    // These strips have constant RGB but varying vertex alpha.
                    // IA4 intensity still selects black vs. the animated ink.
                    vita2d_color_vertex* vc = vita2d_pool_memalign(n * sizeof(*vc), 16);
                    CHECK(vc && !t->next);
                    GXColor rgb = pt[0].color;
                    for (unsigned j = 0; j < n; ++j) {
                        GXColor c = pt[j].color;
                        CHECK(c.r == rgb.r && c.g == rgb.g && c.b == rgb.b);
                        vc[j] = (vita2d_color_vertex){v[j].x,v[j].y,v[j].z,RGBA8(c.r,c.g,c.b,c.a)};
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
                for (unsigned j = 0; j < n; ++j) {
                    Vec3 q;
                    C_MTXMultVec(joints[pt[j].joint], &pt[j].pos, &q);
                    GXColor c = mat->rendermode & RENDER_VERTEX ? pt[j].color : base;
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
            vita2d_texture* image = lookup(t->imagedesc, t->wrap_s, palette_for(id, t->id));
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
