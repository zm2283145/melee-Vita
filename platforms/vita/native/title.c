#include "notice.h"
#include "texture_decoder.h"
#include "texture_swizzle.h"
#include <sysdolphin/baselib/archive.h>
#include <sysdolphin/baselib/displayfunc.h>
#include <sysdolphin/baselib/dobj.h>
#include <sysdolphin/baselib/jobj.h>
#include <sysdolphin/baselib/mobj.h>
#include <sysdolphin/baselib/pobj.h>
#include <sysdolphin/baselib/tobj.h>
#include <dolphin/os.h>
#include <string.h>
#include <vita2d.h>

#define CHECK(x) do { if (!(x)) OSPanic(__FILE__, __LINE__, #x); } while (0)
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

typedef struct {
    Vec3 pos;
    GXColor color;
    float uv[2][2];
    unsigned joint;
} Point;

typedef struct {
    const void* key;
    unsigned first, count;
    int background;
} Model;

static Point points[8192];
static struct { unsigned first, count; SceGxmPrimitiveType type; } parts[1024];
static Model models[163];
int menu_active;
unsigned menu_draws;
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
                if (menu_active && attr->attr == GX_VA_NRM) continue;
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
} images[317 + 59];
static unsigned image_count;

void title_release(void)
{
    while (image_count) vita2d_free_texture(images[--image_count].texture);
    model_count = part_count = point_count = 0;
    memset(models, 0, sizeof(models));
}

enum { Raw, Opaque, WhiteMask, SkyMask, SkyBlue, SkyRed, LabelOutline };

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
        if (palette == Opaque) pixels[i] |= 0xff000000u;
        if (palette == WhiteMask) pixels[i] |= 0xffffff;
        if (palette == LabelOutline) pixels[i] ^= 0xffffff;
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

static int menu_label(HSD_ImageDesc* im)
{
    return im->format == GX_TF_IA4 && im->width == 176 && im->height == 30;
}

void title_texture(HSD_ImageDesc* im, HSD_TObjDesc* tex)
{
    if (!menu_active) {
        load_texture(im, tex, palette_for(model_count - 1, tex->id));
        return;
    }
    load_texture(im, tex, menu_palette(tex->tlutdesc ? tex->tlutdesc->lut : NULL, im->format,
                                       tex->tev ? tex->tev->active : 0));
    if (menu_label(im)) load_texture(im, tex, LabelOutline);
}

// Title letters and background layers have independent mask and color UVs.
// Keep coverage in destination alpha between the two native GXM draws.
enum { Mask, MultiplyMask, Masked, Translucent, Additive, MaskedAdditive, VertexColor, PassCount };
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

void menu_draw_object(HSD_DObj* object, Mtx view, Mtx model, float sx, float sy)
{
    HSD_MObj* mat = object->mobj;
    GXColor color = mat->mat->diffuse;
    color.a = mat->mat->alpha * 255 + 0.5f;
    if (!color.a) return;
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
            for (HSD_TObj* t = mat->tobj; t; t = t->next) {
                vita2d_texture_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v && (t->src == GX_TG_TEX0 || t->src == GX_TG_TEX1));
                for (unsigned j = 0; j < n; ++j) {
                    CHECK(pt[j].joint < count);
                    Vec3 q;
                    C_MTXMultVec(joints[pt[j].joint], &pt[j].pos, &q);
                    float* uv = pt[j].uv[t->src - GX_TG_TEX0];
                    v[j] = (vita2d_texture_vertex){q.x,q.y,q.z,
                        t->mtx[0][0]*uv[0] + t->mtx[0][1]*uv[1] + t->mtx[0][3],
                        t->mtx[1][0]*uv[0] + t->mtx[1][1]*uv[1] + t->mtx[1][3]};
                }
                unsigned active = t->tev ? t->tev->active : 0;
                unsigned palette = menu_palette(t->tlut ? t->tlut->lut : NULL, t->imagedesc->format, active);
                vita2d_texture* image = lookup(t->imagedesc, t->wrap_s | t->wrap_t << 2, palette);
                GXColor ink = color;
                if (active & TOBJ_TEVREG_ACTIVE_COLOR_TEV) {
                    ink.r = color.r * t->tev->konst.r / 255;
                    ink.g = color.g * t->tev->konst.g / 255;
                    ink.b = color.b * t->tev->konst.b / 255;
                }
                if ((active & TOBJ_TEVREG_ACTIVE_ALPHA_TEV) && t->tev->alpha_c == 4)
                    ink.a = color.a * t->tev->konst.a / 255;
                if (menu_label(t->imagedesc)) {
                    // IA4 stores the fill/outline mix independently of coverage.
                    // Apply coverage once, then add the animated fill contribution.
                    CHECK(t->tev && !t->next && !t->wrap_s && !t->wrap_t);
                    GXColor outline = t->tev->tev0;
                    outline.a = ink.a;
                    submit(Translucent, projection, v, part, lookup(t->imagedesc, 0, LabelOutline), outline);
                    submit(Additive, projection, v, part, image, ink);
                } else {
                    submit(t->next ? Mask : t == mat->tobj ? Translucent : Masked,
                           projection, v, part, image, ink);
                }
            }
            if (!mat->tobj) {
                vita2d_color_vertex* v = vita2d_pool_memalign(n * sizeof(*v), 16);
                CHECK(v);
                for (unsigned j = 0; j < n; ++j) {
                    CHECK(pt[j].joint < count);
                    Vec3 q;
                    C_MTXMultVec(joints[pt[j].joint], &pt[j].pos, &q);
                    GXColor c = mat->rendermode & RENDER_VERTEX ? pt[j].color : color;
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
