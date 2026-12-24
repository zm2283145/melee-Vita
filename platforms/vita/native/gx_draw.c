#include <dolphin.h>
#include <dolphin/gx.h>
#include <__gx.h>
#include <psp2/gxm.h>
#include <stdlib.h>
#include <string.h>
#include "gx_draw.h"
#include "texture_swizzle.h"

// Only the unlit GX formats used by the two notice archives and SIS.
#define REQUIRE(expr) do { if (!(expr)) OSPanic(__FILE__, __LINE__, #expr); } while (0)
#define GXM(expr) do { int rc = (expr); if (rc < 0) OSPanic(__FILE__, __LINE__, #expr ": %x", rc); } while (0)

typedef struct {
    float xyz[3];
    union { float uv[2]; GXColor color; };
} Vertex;

typedef struct {
    const u8* pixels;
    u16 width, height;
    GXTexWrapMode s, t;
    GXTexFilter min, mag;
} Image;

typedef struct {
    u8 in[4], dest, konst;
    GXBool clamp;
} Combiner;

typedef struct {
    const u8* base;
    u8 stride, frac;
    GXAttrType mode;
    GXCompType type;
} Attribute;

static struct {
    Mtx pos[10], tex;
    unsigned current, texmtx, stages, texgens, channels;
    GXColor mat, amb, k[4];
    GXColorSrc color_src, alpha_src;
    GXColorS10 reg[4];
    Combiner stage[4][2];
    GXTexMapID map[4];
    Image image;
    Attribute attr[GX_VA_TEX0 + 1];
    int blend, alpha_test, early_z;
} state;

enum { PoolSize = 2 * 1024 * 1024, MaxVertices = 256 };
static struct {
    SceGxmContext* ctx;
    SceGxmShaderPatcher* patcher;
    SceGxmVertexProgram* vp[2];
    SceGxmFragmentProgram* fp[2][2];
    const SceGxmProgramParameter* wvp[2];
    u8* pool;
    unsigned used;
    u16* indices;
} gpu;

extern const SceGxmProgram texture_v_gxp_start, texture_f_gxp_start;
extern const SceGxmProgram color_v_gxp_start, color_f_gxp_start;

static void* host_alloc(void* user, SceSize size) { return malloc(size); }
static void host_free(void* user, void* ptr) { free(ptr); }

static void shaders(int textured, const SceGxmProgram* v, const SceGxmProgram* f)
{
    SceGxmShaderPatcherId vid, fid;
    GXM(sceGxmShaderPatcherRegisterProgram(gpu.patcher, v, &vid));
    GXM(sceGxmShaderPatcherRegisterProgram(gpu.patcher, f, &fid));
    gpu.wvp[textured] = sceGxmProgramFindParameterByName(v, "wvp");
    const SceGxmProgramParameter* pos = sceGxmProgramFindParameterByName(v, "aPosition");
    const SceGxmProgramParameter* arg = sceGxmProgramFindParameterByName(v, textured ? "aTexcoord" : "aColor");
    REQUIRE(pos && arg && gpu.wvp[textured]);
    SceGxmVertexAttribute attr[] = {
        { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3, sceGxmProgramParameterGetResourceIndex(pos) },
        { 0, 12, textured ? SCE_GXM_ATTRIBUTE_FORMAT_F32 : SCE_GXM_ATTRIBUTE_FORMAT_U8N,
          textured ? 2 : 4, sceGxmProgramParameterGetResourceIndex(arg) }
    };
    SceGxmVertexStream stream = { sizeof(Vertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    GXM(sceGxmShaderPatcherCreateVertexProgram(gpu.patcher, vid, attr, 2, &stream, 1, &gpu.vp[textured]));
    for (int b = 0; b < 2; b++) {
        SceGxmBlendInfo blend = {
            .colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B,
            .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
            .colorSrc = b ? SCE_GXM_BLEND_FACTOR_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ONE,
            .colorDst = b ? SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : SCE_GXM_BLEND_FACTOR_ZERO
        };
        GXM(sceGxmShaderPatcherCreateFragmentProgram(gpu.patcher, fid,
            SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, &blend, v, &gpu.fp[textured][b]));
    }
}

void vita_draw_init(SceGxmContext* context, void* (*alloc)(const char*, unsigned, int))
{
    gpu.ctx = context;
    gpu.pool = alloc("GX draw pool", PoolSize, 1);
    gpu.indices = alloc("GX indices", MaxVertices * 2, 1);
    for (int i = 0; i < MaxVertices; ++i) gpu.indices[i] = i;
    SceGxmShaderPatcherParams p = {
        .hostAllocCallback = host_alloc, .hostFreeCallback = host_free,
        .bufferMem = alloc("GX patcher", 65536, 1), .bufferMemSize = 65536,
        .vertexUsseMem = alloc("GX vertex USSE", 65536, 0), .vertexUsseMemSize = 65536,
        .fragmentUsseMem = alloc("GX fragment USSE", 65536, 0), .fragmentUsseMemSize = 65536
    };
    GXM(sceGxmMapVertexUsseMemory(p.vertexUsseMem, p.vertexUsseMemSize, &p.vertexUsseOffset));
    GXM(sceGxmMapFragmentUsseMemory(p.fragmentUsseMem, p.fragmentUsseMemSize, &p.fragmentUsseOffset));
    GXM(sceGxmShaderPatcherCreate(&p, &gpu.patcher));
    shaders(0, &color_v_gxp_start, &color_f_gxp_start);
    shaders(1, &texture_v_gxp_start, &texture_f_gxp_start);
}

static void* reserve(unsigned bytes)
{
    unsigned start = (gpu.used + 63) & ~63u;
    REQUIRE(start <= PoolSize && bytes <= PoolSize - start);
    gpu.used = start + bytes;
    return gpu.pool + start;
}

void vita_draw_complete(void) { gpu.used = 0; }

// Each draw decodes fresh data from CPU memory. Never recycle mapped storage
// before GXCopyDisp has fenced the preceding GXM scene.
void GXInvalidateVtxCache(void) { REQUIRE(!gpu.used); __sync_synchronize(); }
void GXInvalidateTexAll(void) { REQUIRE(!gpu.used); __sync_synchronize(); }

void vita_clear_desc(void)
{
    for (unsigned i = 0; i <= GX_VA_TEX0; ++i) state.attr[i].mode = GX_NONE;
}

void GXSetArray(GXAttr a, const void* base, u8 stride)
{
    REQUIRE(a <= GX_VA_TEX0 && base && stride);
    state.attr[a].base = base;
    state.attr[a].stride = stride;
}

void GXSetVtxDesc(GXAttr a, GXAttrType type)
{
    REQUIRE(a == GX_VA_POS || a == GX_VA_PNMTXIDX || a == GX_VA_TEX0 || a == GX_VA_CLR0);
    REQUIRE(type == GX_INDEX8 || type == GX_DIRECT);
    state.attr[a].mode = type;
}

void GXSetVtxAttrFmt(GXVtxFmt fmt, GXAttr a, GXCompCnt n, GXCompType type, u8 frac)
{
    REQUIRE(fmt == GX_VTXFMT0 && a <= GX_VA_TEX0 && n == 1 && frac <= 15);
    state.attr[a].type = type;
    state.attr[a].frac = frac;
}

void GXSetCurrentMtx(u32 id) { REQUIRE(id % 3 == 0 && id < 30); state.current = id; }
void GXLoadPosMtxImm(Mtx m, u32 id)
{
    REQUIRE(id % 3 == 0 && id < 30);
    memcpy(state.pos[id / 3], m, sizeof(Mtx));
}
void GXLoadNrmMtxImm(Mtx m, u32 id) { OSPanic(__FILE__, __LINE__, "lit GX geometry"); }
void GXLoadTexMtxImm(f32 m[][4], u32 id, GXTexMtxType type)
{
    REQUIRE(id == GX_TEXMTX0 || id == GX_PTTEXMTX0);
    memcpy(state.tex, m, (type == GX_MTX2x4 ? 2 : 3) * sizeof(*m));
}
void GXSetTexCoordGen2(GXTexCoordID id, GXTexGenType type, GXTexGenSrc src, u32 m, GXBool norm, u32 post)
{
    REQUIRE(!id && type == GX_TG_MTX2x4 && src == GX_TG_TEX0 && !norm);
    REQUIRE((m == GX_IDENTITY && (post == GX_PTIDENTITY || post == GX_PTTEXMTX0)) ||
            (m == GX_TEXMTX0 && post == GX_PTIDENTITY));
    state.texmtx = m != GX_IDENTITY || post != GX_PTIDENTITY;
}
void GXSetNumTexGens(u8 n) { REQUIRE(n <= 1); state.texgens = n; }
void GXSetNumChans(u8 n) { REQUIRE(n <= 2); state.channels = n; }
void GXSetChanCtrl(GXChannelID id, GXBool enable, GXColorSrc amb, GXColorSrc mat,
                   u32 lights, GXDiffuseFn diffuse, GXAttnFn attn)
{
    REQUIRE(!enable && id <= GX_COLOR1A1);
    if (id == GX_COLOR0 || id == GX_COLOR0A0) state.color_src = mat;
    if (id == GX_ALPHA0 || id == GX_COLOR0A0) state.alpha_src = mat;
}
static void channel(GXColor* dst, GXChannelID id, GXColor c)
{
    REQUIRE(id == GX_COLOR0 || id == GX_ALPHA0 || id == GX_COLOR0A0);
    if (id != GX_ALPHA0) memcpy(dst, &c, 3);
    if (id != GX_COLOR0) dst->a = c.a;
}
void GXSetChanAmbColor(GXChannelID id, GXColor c) { channel(&state.amb, id, c); }
void GXSetChanMatColor(GXChannelID id, GXColor c) { channel(&state.mat, id, c); }
void GXSetCullMode(GXCullMode mode)
{
    REQUIRE(mode <= GX_CULL_BACK);
    sceGxmSetCullMode(gpu.ctx, mode == GX_CULL_NONE ? SCE_GXM_CULL_NONE :
                      mode == GX_CULL_BACK ? SCE_GXM_CULL_CCW : SCE_GXM_CULL_CW);
}
void GXSetBlendMode(GXBlendMode type, GXBlendFactor src, GXBlendFactor dst, GXLogicOp op)
{
    REQUIRE(type == GX_BM_NONE || (type == GX_BM_BLEND && src == GX_BL_SRCALPHA && dst == GX_BL_INVSRCALPHA));
    state.blend = type == GX_BM_BLEND;
}
void GXSetDither(GXBool enabled) { REQUIRE(!enabled); }
void GXSetFog(GXFogType type, f32 start, f32 end, f32 nearz, f32 farz, GXColor color)
{
    REQUIRE(type == GX_FOG_NONE);
}
void GXSetDstAlpha(GXBool enabled, u8 a) { REQUIRE(!enabled); }
void GXSetZCompLoc(GXBool early) { state.early_z = early; }
void GXSetAlphaCompare(GXCompare a, u8 x, GXAlphaOp op, GXCompare b, u8 y)
{
    REQUIRE((a == GX_ALWAYS && b == GX_ALWAYS && op == GX_AOP_AND) ||
            (a == GX_GREATER && b == GX_GREATER && !x && !y && (op == GX_AOP_OR || op == GX_AOP_AND)));
    state.alpha_test = a == GX_GREATER;
}

void GXInitTexObj(GXTexObj* o, void* pixels, u16 w, u16 h, GXTexFmt fmt, GXTexWrapMode s, GXTexWrapMode t, u8 mip)
{
    _Static_assert(sizeof(Image) <= sizeof(GXTexObj), "texture state");
    REQUIRE(fmt == GX_TF_I4 && !mip && pixels && w && h && !(w % 8) && !(h % 8) && w <= 128 && h <= 128);
    Image i = { pixels, w, h, s, t, GX_LINEAR, GX_LINEAR };
    memcpy(o, &i, sizeof(i));
}
void GXInitTexObjLOD(GXTexObj* o, GXTexFilter min, GXTexFilter mag, f32 lo, f32 hi,
                     f32 bias, GXBool clamp, GXBool edge, GXAnisotropy aniso)
{
    Image i;
    memcpy(&i, o, sizeof(i));
    REQUIRE(min <= GX_LINEAR && mag <= GX_LINEAR && !lo && !hi);
    i.min = min;
    i.mag = mag;
    memcpy(o, &i, sizeof(i));
}
void GXLoadTexObj(GXTexObj* o, GXTexMapID id)
{
    REQUIRE(id == GX_TEXMAP0);
    memcpy(&state.image, o, sizeof(Image));
}
void GXInitTexObjCI(GXTexObj* o, void* p, u16 w, u16 h, GXTexFmt f, GXTexWrapMode s, GXTexWrapMode t, u8 mip, u32 name)
{
    OSPanic(__FILE__, __LINE__, "indexed texture format %d", f);
}
void GXInitTlutObj(GXTlutObj* o, void* lut, GXTlutFmt fmt, u16 n) { OSPanic(__FILE__, __LINE__, "GX palette"); }
void GXLoadTlut(GXTlutObj* o, u32 name) { OSPanic(__FILE__, __LINE__, "GX palette load"); }

void GXSetNumTevStages(u8 n) { REQUIRE(n && n <= 4); state.stages = n; }
void GXSetTevOrder(GXTevStageID i, GXTexCoordID coord, GXTexMapID map, GXChannelID color)
{
    REQUIRE(i < 4 && (coord == GX_TEXCOORD0 || coord == GX_TEXCOORD_NULL));
    REQUIRE(map == GX_TEXMAP_NULL || map == GX_TEXMAP0);
    REQUIRE(color == GX_COLOR_NULL || color == GX_COLOR0A0 || color == GX_COLOR0);
    state.map[i] = map;
}
void GXSetTevColorIn(GXTevStageID i, GXTevColorArg a, GXTevColorArg b, GXTevColorArg c, GXTevColorArg d)
{
    REQUIRE(i < 4);
    memcpy(state.stage[i][0].in, (u8[]){a,b,c,d}, 4);
}
void GXSetTevAlphaIn(GXTevStageID i, GXTevAlphaArg a, GXTevAlphaArg b, GXTevAlphaArg c, GXTevAlphaArg d)
{
    REQUIRE(i < 4);
    memcpy(state.stage[i][1].in, (u8[]){a,b,c,d}, 4);
}
static void operation(unsigned i, int alpha, GXTevOp op, GXTevBias bias, GXTevScale scale, GXBool clamp, GXTevRegID dest)
{
    REQUIRE(i < 4 && op == GX_TEV_ADD && bias == GX_TB_ZERO && scale == GX_CS_SCALE_1 && dest < 4);
    state.stage[i][alpha].dest = dest;
    state.stage[i][alpha].clamp = clamp;
}
void GXSetTevColorOp(GXTevStageID i, GXTevOp op, GXTevBias b, GXTevScale s, GXBool c, GXTevRegID r)
{ operation(i, 0, op, b, s, c, r); }
void GXSetTevAlphaOp(GXTevStageID i, GXTevOp op, GXTevBias b, GXTevScale s, GXBool c, GXTevRegID r)
{ operation(i, 1, op, b, s, c, r); }
void GXSetTevColorS10(GXTevRegID id, GXColorS10 c) { REQUIRE(id < 4); state.reg[id] = c; }
void GXSetTevColor(GXTevRegID id, GXColor c) { GXSetTevColorS10(id, (GXColorS10){c.r,c.g,c.b,c.a}); }
void GXSetTevKColor(GXTevKColorID id, GXColor c) { REQUIRE(id < 4); state.k[id] = c; }
void GXSetTevKColorSel(GXTevStageID i, GXTevKColorSel k) { REQUIRE(i < 4); state.stage[i][0].konst = k; }
void GXSetTevKAlphaSel(GXTevStageID i, GXTevKAlphaSel k) { REQUIRE(i < 4); state.stage[i][1].konst = k; }
void GXSetTevSwapMode(GXTevStageID i, GXTevSwapSel r, GXTevSwapSel t) { REQUIRE(!r && !t); }

static int konst(unsigned k, int channel)
{
    if (k < 8) return k ? 256 - k * 32 : 255;
    REQUIRE(k >= 12 && k < 32);
    return ((u8*)&state.k[k % 4])[k < 16 ? channel : (k - 16) / 4];
}

// For I4 with constant raster color the entire TEV program has just 16
// possible inputs. Evaluate those once, then let GXM filter the result.
static GXColor shade(GXColor raster, int intensity)
{
    int reg[4][4];
    for (int i = 0; i < 4; ++i) {
        GXColorS10 c = state.reg[i];
        memcpy(reg[i], (int[]){c.r,c.g,c.b,c.a}, sizeof(reg[i]));
    }
    for (unsigned i = 0; i < state.stages; ++i) {
        int out[4];
        for (int j = 0; j < 4; ++j) {
            Combiner* c = &state.stage[i][j == 3];
            int v[4];
            for (int l = 0; l < 4; ++l) {
                unsigned a = c->in[l];
                if (j == 3) a = a < 4 ? 2 * a + 1 : a == 4 ? GX_CC_TEXA :
                                a == 5 ? GX_CC_RASA : a == 6 ? GX_CC_KONST : GX_CC_ZERO;
                if (a < 8) v[l] = reg[a / 2][a & 1 ? 3 : j];
                else if (a <= GX_CC_TEXA) {
                    REQUIRE(state.map[i] == GX_TEXMAP0);
                    v[l] = intensity;
                } else if (a <= GX_CC_RASA) v[l] = ((u8*)&raster)[a == GX_CC_RASA ? 3 : j];
                else if (a == GX_CC_ONE) v[l] = 255;
                else if (a == GX_CC_HALF) v[l] = 128;
                else if (a == GX_CC_KONST) v[l] = konst(c->konst, j);
                else { REQUIRE(a == GX_CC_ZERO); v[l] = 0; }
            }
            int weight = (v[2] & 255) + ((v[2] & 255) >> 7);
            int x = v[3] + (((v[0] & 255) * (256 - weight) + (v[1] & 255) * weight + 128) >> 8);
            out[j] = c->clamp ? (x < 0 ? 0 : x > 255 ? 255 : x) : x;
        }
        for (int j = 0; j < 4; ++j) reg[state.stage[i][j == 3].dest][j] = out[j];
    }
    return (GXColor){reg[0][0],reg[0][1],reg[0][2],reg[0][3]};
}

static void bind_texture(void)
{
    Image* img = &state.image;
    REQUIRE(img->pixels && img->s <= GX_MIRROR && img->t <= GX_MIRROR);
    GXColor palette[16];
    for (int i = 0; i < 16; ++i) palette[i] = shade(state.mat, i * 17);
    GXColor* pixels = reserve(img->width * img->height * 4);
    int wrapped = img->s != GX_CLAMP || img->t != GX_CLAMP;
    REQUIRE(!wrapped || melee_vita_swizzle_supported(img->width, img->height));
    for (unsigned y = 0; y < img->height; ++y) {
        for (unsigned x = 0; x < img->width; ++x) {
            unsigned tile = (y / 8 * (img->width / 8) + x / 8) * 32;
            u8 pair = img->pixels[tile + (y & 7) * 4 + (x & 7) / 2];
            unsigned index = wrapped ? melee_vita_swizzle_index(x, y, img->width, img->height) :
                                       y * img->width + x;
            pixels[index] = palette[x & 1 ? pair & 15 : pair >> 4];
        }
    }
    SceGxmTexture tex;
    if (wrapped) {
        GXM(sceGxmTextureInitSwizzled(&tex, pixels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, img->width, img->height, 0));
    } else {
        GXM(sceGxmTextureInitLinear(&tex, pixels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, img->width, img->height, 0));
    }
    static const SceGxmTextureAddrMode wrap[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT, SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    GXM(sceGxmTextureSetUAddrMode(&tex, wrap[img->s]));
    GXM(sceGxmTextureSetVAddrMode(&tex, wrap[img->t]));
    GXM(sceGxmTextureSetMinFilter(&tex, img->min ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT));
    GXM(sceGxmTextureSetMagFilter(&tex, img->mag ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT));
    GXM(sceGxmSetFragmentTexture(gpu.ctx, 0, &tex));
}

static void draw(Vertex* verts, unsigned count, SceGxmPrimitiveType type, int textured)
{
    REQUIRE(count >= 3 && count <= MaxVertices && state.stages);
    REQUIRE(!state.alpha_test || state.blend);
    sceGxmSetVertexProgram(gpu.ctx, gpu.vp[textured]);
    sceGxmSetFragmentProgram(gpu.ctx, gpu.fp[textured][state.blend]);
    if (textured) bind_texture();
    // GX clips z in [-w,0]; map it to [0,w] for GXM.
    float* p = gx->projMtx;
    int ortho = gx->projType == GX_ORTHOGRAPHIC;
    float projection[16] = {
        p[0],0,0,0, 0,p[2],0,0,
        ortho ? 0 : p[1],ortho ? 0 : p[3],p[4] - !ortho,-!ortho,
        ortho ? p[1] : 0,ortho ? p[3] : 0,p[5] + ortho,ortho
    };
    void* uniforms;
    GXM(sceGxmReserveVertexDefaultUniformBuffer(gpu.ctx, &uniforms));
    GXM(sceGxmSetUniformDataF(uniforms, gpu.wvp[textured], 0, 16, projection));
    GXM(sceGxmSetVertexStream(gpu.ctx, 0, verts));
    GXM(sceGxmDraw(gpu.ctx, type, SCE_GXM_INDEX_FORMAT_U16, gpu.indices, count));
}

static void position(Vertex* v, unsigned id, float x, float y, float z)
{
    REQUIRE(id < 30 && !(id % 3));
    for (int j = 0; j < 3; ++j) {
        float* m = state.pos[id / 3][j];
        v->xyz[j] = m[0]*x + m[1]*y + m[2]*z + m[3];
    }
}
static void uv(Vertex* v, float s, float t)
{
    if (state.texmtx) {
        for (int j = 0; j < 2; ++j) {
            float* m = state.tex[j];
            v->uv[j] = m[0]*s + m[1]*t + m[3];
        }
    } else {
        v->uv[0] = s;
        v->uv[1] = t;
    }
}

static Vertex* quad;
static unsigned written;
void GXBegin(GXPrimitive type, GXVtxFmt fmt, u16 count)
{
    REQUIRE(!quad && type == GX_QUADS && !fmt && count == 4);
    REQUIRE(state.attr[GX_VA_POS].mode == GX_DIRECT && state.attr[GX_VA_TEX0].mode == GX_DIRECT);
    quad = reserve(4 * sizeof(Vertex));
    written = 0;
}
void vita_GXPosition3f32(float x, float y, float z)
{
    REQUIRE(quad && written < 8 && !(written & 1));
    position(&quad[written++ / 2], state.current, x, y, z);
}
void vita_GXTexCoord2f32(float s, float t)
{
    REQUIRE(quad && written < 8 && (written & 1));
    uv(&quad[written++ / 2], s, t);
}
void vita_GXEnd(void)
{
    REQUIRE(quad && written == 8);
    Vertex tmp = quad[2];
    quad[2] = quad[3];
    quad[3] = tmp;
    int textured = state.stage[0][1].in[1] == GX_CA_TEXA;
    if (!textured)
        for (int i = 0; i < 4; ++i) quad[i].color = shade(state.mat, 0);
    draw(quad, 4, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, textured);
    quad = NULL;
}

static unsigned be16(const u8* p) { return p[0] * 256 + p[1]; }

void GXCallDisplayList(void* list, u32 bytes)
{
    const u8* p = list;
    const u8* end = p + bytes;
    Attribute* a = state.attr;
    REQUIRE(a[GX_VA_POS].mode == GX_INDEX8 && a[GX_VA_POS].type == GX_S16);
    int matrix = a[GX_VA_PNMTXIDX].mode == GX_DIRECT;
    int textured = a[GX_VA_TEX0].mode == GX_INDEX8;
    int color = a[GX_VA_CLR0].mode;
    REQUIRE(!textured || (!color && state.texgens && a[GX_VA_TEX0].type == GX_U16));
    unsigned stride = matrix + 1 + textured + (color == GX_DIRECT ? 2 : color == GX_INDEX8);
    while (p < end) {
        unsigned cmd = *p++;
        if (!cmd) continue;
        REQUIRE((cmd == GX_TRIANGLESTRIP || cmd == GX_TRIANGLES) && end - p >= 2);
        unsigned count = be16(p);
        p += 2;
        REQUIRE(count <= MaxVertices && count * stride <= end - p);
        Vertex* v = reserve(count * sizeof(Vertex));
        for (unsigned i = 0; i < count; ++i) {
            unsigned id = matrix ? *p++ : state.current;
            const u8* xyz = a[GX_VA_POS].base + *p++ * a[GX_VA_POS].stride;
            float scale = 1.0f / (1 << a[GX_VA_POS].frac);
            position(&v[i], id, (s16)be16(xyz)*scale, (s16)be16(xyz+2)*scale, (s16)be16(xyz+4)*scale);
            if (textured) {
                const u8* st = a[GX_VA_TEX0].base + *p++ * a[GX_VA_TEX0].stride;
                scale = 1.0f / (1 << a[GX_VA_TEX0].frac);
                uv(&v[i], be16(st)*scale, be16(st+2)*scale);
            } else {
                GXColor c = state.mat;
                if (color == GX_DIRECT) {
                    REQUIRE(a[GX_VA_CLR0].type == GX_RGBA4);
                    c = (GXColor){(p[0]>>4)*17,(p[0]&15)*17,(p[1]>>4)*17,(p[1]&15)*17};
                    p += 2;
                } else if (color == GX_INDEX8) {
                    REQUIRE(a[GX_VA_CLR0].type == GX_RGBA8);
                    memcpy(&c, a[GX_VA_CLR0].base + *p++ * a[GX_VA_CLR0].stride, 4);
                }
                if (state.color_src == GX_SRC_REG) memcpy(&c, &state.mat, 3);
                if (state.alpha_src == GX_SRC_REG) c.a = state.mat.a;
                v[i].color = shade(c, 0);
            }
        }
        draw(v, count, cmd == GX_TRIANGLES ? SCE_GXM_PRIMITIVE_TRIANGLES :
             SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, textured);
    }
}
