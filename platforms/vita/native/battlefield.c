#include "model.h"
#include "battlefield.h"
#include "match.h"
#include "../gx_decoder.h"
#include "../texture_decoder.h"
#include "../game/texture_swizzle.h"

#include <errno.h>
#include <math.h>
#include <mbedtls/sha256.h>
#include <stdlib.h>

enum { StripTriangles = 7054, QuadTriangles = 866, ArchiveSize = 452171 };
static unsigned char archive[ArchiveSize];
static unsigned char* const data = archive + 32;
static vita2d_color_vertex mesh[(StripTriangles + QuadTriangles) * 3];
static float positions[ARRAY_SIZE(mesh) * 3];
static float uv[ARRAY_SIZE(mesh) * 2];
static const unsigned char* records[ARRAY_SIZE(mesh)];
static vita2d_texture_vertex mapped[ARRAY_SIZE(mesh)];
static vita2d_texture_vertex sky_vertices[456 * 3];
static struct {
    Mtx parent;
    Vec scale, rotation, translation;
    Vec points[ARRAY_SIZE(sky_vertices)];
    const unsigned char* normals;
    const unsigned char* records[ARRAY_SIZE(sky_vertices)];
    float start, slope;
    unsigned period;
} sky_anim;
static vita2d_texture_vertex reflected[142 * 3];
static unsigned reflected_vertices;

static struct Material materials[54];
static struct Material sky;
static unsigned material_count;
static struct Material gradient;
static SceGxmFragmentProgram* multiply;

// Use the SDK's Vita2D texture shaders with a native RGB-only multiply blend.
extern const unsigned char texture_v_gxp_start[], texture_f_gxp_start[];

static int prepare_multiply(void)
{
    SceGxmShaderPatcher* patcher = vita2d_get_shader_patcher();
    SceGxmShaderPatcherId id;
    SceGxmBlendInfo blend = {
        .colorMask = SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B,
        .colorFunc = SCE_GXM_BLEND_FUNC_ADD,
        .colorSrc = SCE_GXM_BLEND_FACTOR_DST_COLOR,
        .colorDst = SCE_GXM_BLEND_FACTOR_ZERO
    };
    if (sceGxmShaderPatcherRegisterProgram(
            patcher, (const SceGxmProgram*) texture_f_gxp_start, &id) < 0)
        return -27;
    return sceGxmShaderPatcherCreateFragmentProgram(
        patcher, id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
        SCE_GXM_MULTISAMPLE_NONE, &blend,
        (const SceGxmProgram*) texture_v_gxp_start, &multiply);
}

int load_map(struct Material* material, const unsigned char* t,
             const struct Material* cache, unsigned count)
{
    // HSD TObjMakeMtx for unrotated UV maps.
    material->scale_s = t[0x3c] / scalar(t + 0x1c);
    material->scale_t = t[0x3d] / scalar(t + 0x20);
    material->offset_s = -scalar(t + 0x28);
    material->offset_t = -scalar(t + 0x2c);
    if (word(t + 0x38) == 2) material->offset_t -= 1 / material->scale_t;
    const unsigned char* image = link_at(t + 0x4c);
    const unsigned char* tlut = link_at(t + 0x50);
    material->image = link_at(image);
    material->palette = tlut ? link_at(tlut) : NULL;
    // Shared image/palette pairs in this pinned model also share wrap modes.
    for (unsigned i = 0; i < count; ++i) {
        if (cache[i].image == material->image &&
            cache[i].palette == material->palette) {
            material->texture = cache[i].texture;
            return 0;
        }
    }

    unsigned w = word(image + 4) >> 16, h = word(image + 4) & 0xffff;
    unsigned format = word(image + 8);
    if (format == 9 && (!tlut || word(tlut + 4) != 1 ||
                        (word(tlut + 12) >> 16) != 256)) return -20;
    vita2d_texture* texture = vita2d_create_empty_texture(w, h);
    if (!texture || vita2d_texture_get_stride(texture) != w * 4) return -21;
    static uint32_t pixels[128 * 128];
    if (!melee_vita_swizzle_supported(w, h)) return -21;
    if (melee_vita_decode_texture_raw(
            material->image, w, h, format, material->palette,
            tlut ? word(tlut + 4) : 0, tlut ? word(tlut + 12) >> 16 : 0,
            pixels, ARRAY_SIZE(pixels))) return -22;
    if (!(word(t + 0x40) & 0xf00000)) {
        for (unsigned i = 0; i < w * h; ++i) pixels[i] |= 0xff000000u;
    }
    uint32_t* destination = vita2d_texture_get_datap(texture);
    melee_vita_swizzle_rgba8(destination, pixels, w, h);
    if (sceGxmTextureInitSwizzled(&texture->gxm_tex, destination,
                                  SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, w, h, 0))
        return -23;
    static const SceGxmTextureAddrMode modes[] = {
        SCE_GXM_TEXTURE_ADDR_CLAMP, SCE_GXM_TEXTURE_ADDR_REPEAT,
        SCE_GXM_TEXTURE_ADDR_MIRROR
    };
    if (sceGxmTextureSetUAddrMode(&texture->gxm_tex, modes[word(t + 0x34)]) ||
        sceGxmTextureSetVAddrMode(&texture->gxm_tex, modes[word(t + 0x38)]))
        return -23;
    vita2d_texture_set_filters(texture, SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);
    material->texture = texture;
    return 0;
}

static int load_material(const unsigned char* m, unsigned first, enum StageMode mode)
{
    if (material_count >= ARRAY_SIZE(materials)) return -24;
    struct Material* material = &materials[material_count];
    material->first = first;
    material->translucent = (word(m + 4) & 0x40000000) != 0;
    const unsigned char* diffuse = link_at(m + 12) + 4;
    unsigned alpha = (unsigned) (scalar(diffuse + 8) * 255.0f + 0.5f);
    material->color = RGBA8(diffuse[0], diffuse[1], diffuse[2], alpha);
    const unsigned char* t = link_at(m + 8);
    if (t) {
        material->reflection = (word(t + 0x40) & 0xf) == 1;
        int result = load_map(material, t, materials, material_count);
        if (result) return result;
        const unsigned char* layer = link_at(t + 4);
        if (mode >= Reflections && layer) {
            if (word(layer + 0x40) != 0x40081 || layer[0x3d] != 1) return -28;
            if (!gradient.texture) {
                result = load_map(&gradient, layer, materials, material_count);
                if (result) return result;
            } else if (gradient.image != link_at(link_at(layer + 0x4c))) {
                return -28;
            }
            material->reflection_start = reflected_vertices;
            material->reflection_repeat = layer[0x3c];
        }
    }

    ++material_count;
    return 0;
}

// The foreground reflection joints are translation-only. Transform
// their signed 2.14 normals into the fixed camera's normalized viewing basis.
static void reflection_uv(const unsigned char* normals, const unsigned char* record,
                          float* st)
{
    const unsigned char* normal = normals + (word(record) & 0xffff) * 6;
    float x = (int16_t) (word(normal) >> 16);
    float y = (int16_t) word(normal);
    float z = (int16_t) word(normal + 2);
    project_reflection(x, y, z, st);
}

void project_reflection(float x, float y, float z, float* st)
{
    float length = sqrtf(x * x + y * y + z * z);
    st[0] = 0.5f + 0.5f * x / length;
    st[1] = 0.5f - 0.5f * (y - 0.175f * z) / (length * sqrtf(1 + 0.175f * 0.175f));
}

// Model 1 uses INDEX8 positions and signed 2.6 normals. Its rigid transform
// includes rotation, so use the normalized screen axes of the joint matrix.
static void sky_uv(const unsigned char* normals, const unsigned char* record,
                   Mtx world, float* st)
{
    const int8_t* n = (const int8_t*) normals + record[1] * 3;
    float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (unsigned i = 0; i < 2; ++i) {
        const float* axis = world[i];
        float scale = sqrtf(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
        float dot = axis[0] * n[0] + axis[1] * n[1] + axis[2] * n[2];
        st[i] = 0.5f + 0.5f * dot / (length * scale);
    }
}

// grAnime_801C8138 selects animation zero. Follow the drawable branch,
// not the sibling carrying the stage event track.
static int load_sky_animation(const unsigned char* model)
{
    const unsigned char* root = link_at(link_at(model + 4));
    const unsigned char* branch = link_at(link_at(link_at(root)) + 4);
    const unsigned char* aobj = link_at(link_at(branch) + 8);
    const unsigned char* track = link_at(aobj + 8);
    const unsigned char* keys = link_at(track + 16);
    // HSD_A_J_ROTZ, two HSD_A_OP_LIN keys, little-endian S16.9 values
    // and a two-byte base-128 wait. Only this pinned track is supported.
    if (!link_at(model + 0x28)[0] || scalar(aobj + 4) != 400 ||
        word(track + 4) != 8 || scalar(track + 8) != 0 ||
        track[12] != 3 || track[13] != 0x29 || keys[0] != 0x12 ||
        !(keys[3] & 0x80) || (keys[4] & 0x80) || keys[7]) return -31;
    unsigned wait = (keys[3] & 0x7f) | (keys[4] << 7);
    sky_anim.period = (unsigned) scalar(aobj + 4);
    if (wait < sky_anim.period) return -31;
    sky_anim.start = (int16_t) (keys[1] | keys[2] << 8) / 512.0f;
    float end = (int16_t) (keys[5] | keys[6] << 8) / 512.0f;
    sky_anim.slope = (end - sky_anim.start) / wait;
    return 0;
}

static void transform_sky(float angle)
{
    Mtx local;
    Mtx44 world = { 0 };
    sky_anim.rotation.z = angle;
    HSD_MtxSRT(local, &sky_anim.scale, &sky_anim.rotation, &sky_anim.translation, NULL);
    C_MTXConcat(sky_anim.parent, local, world);
    for (unsigned i = 0; i < sky.count; ++i) {
        Vec v;
        float st[2];
        C_MTXMultVec(world, &sky_anim.points[i], &v);
        sky_uv(sky_anim.normals, sky_anim.records[i], world, st);
        sky_vertices[i] = (vita2d_texture_vertex){ v.x, v.y, 0, st[0], st[1] };
    }
}

static void copy_textured(vita2d_texture_vertex* dst, const vita2d_texture_vertex* src,
                          unsigned count, unsigned offset)
{
    memcpy(dst, src, count * sizeof(*src));
    if (offset)
        for (unsigned i = 0; i < count; ++i) dst[i].y += offset;
}

static int draw_reflection(SceGxmContext* context, const struct Material* m, unsigned offset)
{
    size_t size = m->count * sizeof(*reflected);
    void* vertices = vita2d_pool_memalign(size, 16);
    if (!vertices) return -1;
    copy_textured(vertices, reflected + m->reflection_start, m->count, offset);
    // Reuse the preceding base draw's vertex program and orthographic matrix.
    sceGxmSetFragmentProgram(context, multiply);
    sceGxmSetFrontDepthFunc(context, SCE_GXM_DEPTH_FUNC_EQUAL);
    sceGxmSetBackDepthFunc(context, SCE_GXM_DEPTH_FUNC_EQUAL);
    int failed = sceGxmSetVertexStream(context, 0, vertices) < 0 ||
                 sceGxmSetFragmentTexture(context, 0, &gradient.texture->gxm_tex) < 0 ||
                 sceGxmDraw(context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
                            vita2d_get_linear_indices(), m->count) < 0;
    sceGxmSetFrontDepthFunc(context, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetBackDepthFunc(context, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    return failed ? -2 : 0;
}

int draw_textured_battlefield(unsigned tick)
{
    unsigned offset = fighter_camera_offset();
    SceGxmContext* context = vita2d_get_context();
    if (sky.texture) {
        if (sky_anim.period)
            transform_sky(sky_anim.start + sky_anim.slope * (tick % sky_anim.period));
        void* vertices = vita2d_pool_memalign(sizeof(sky_vertices), 16);
        if (!vertices) return -1;
        memcpy(vertices, sky_vertices, sizeof(sky_vertices));
        sceGxmSetFrontDepthWriteEnable(context, SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetBackDepthWriteEnable(context, SCE_GXM_DEPTH_WRITE_DISABLED);
        vita2d_draw_array_textured(sky.texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                                    vertices, sky.count, sky.color);
    }
    sceGxmSetFrontDepthFunc(context, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    sceGxmSetBackDepthFunc(context, SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
    for (int pass = 0; pass < 2; ++pass) {
        SceGxmDepthWriteMode write = pass ? SCE_GXM_DEPTH_WRITE_DISABLED
                                         : SCE_GXM_DEPTH_WRITE_ENABLED;
        sceGxmSetFrontDepthWriteEnable(context, write);
        sceGxmSetBackDepthWriteEnable(context, write);
        for (unsigned i = 0; i < material_count; ++i) {
            const struct Material* m = &materials[i];
            if (m->translucent != pass) continue;
            size_t size = m->count * (m->texture ? sizeof(*mapped) : sizeof(*mesh));
            void* vertices = vita2d_pool_memalign(size, 16);
            if (!vertices) return -1;
            if (m->texture) {
                copy_textured(vertices, mapped + m->first, m->count, offset);
                vita2d_draw_array_textured(m->texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                                            vertices, m->count, m->color);
                if (m->reflection_repeat && draw_reflection(context, m, offset)) return -2;
            } else {
                memcpy(vertices, mesh + m->first, size);
                if (offset) {
                    vita2d_color_vertex* colors = vertices;
                    for (unsigned j = 0; j < m->count; ++j) colors[j].y += offset;
                }
                vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, m->count);
            }
        }
        if (!pass && draw_giga_bowser(tick)) return -3;
    }
    sceGxmSetFrontDepthFunc(context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(context, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetFrontDepthWriteEnable(context, SCE_GXM_DEPTH_WRITE_ENABLED);
    sceGxmSetBackDepthWriteEnable(context, SCE_GXM_DEPTH_WRITE_ENABLED);
    return 0;
}

static int depth_order(const void* left, const void* right)
{
    const vita2d_color_vertex* a = left;
    const vita2d_color_vertex* b = right;
    float za = a[0].z + a[1].z + a[2].z;
    float zb = b[0].z + b[1].z + b[2].z;
    return (za > zb) - (za < zb);
}

// HSD_Joint -> HSD_DObjDesc -> HSD_PObjDesc. Decode rigid geometry once,
// before the first frame, without executing any GX state or draw calls.
static int visit(unsigned char* joint, Mtx parent, unsigned* count, enum StageMode mode,
                 int backdrop)
{
    for (; joint; joint = link_at(joint + 12)) {
        Vec rotation = vector(joint + 0x14);
        Vec scale = vector(joint + 0x20);
        Vec translation = vector(joint + 0x2c);
        Mtx local;
        Mtx44 world = { 0 };
        HSD_MtxSRT(local, &scale, &rotation, &translation, NULL);
        C_MTXConcat(parent, local, world);
        for (unsigned char* d = link_at(joint + 16); d; d = link_at(d + 4)) {
            struct Material* material = NULL;
            if (backdrop) {
                if (sky.texture) return -30;
                const unsigned char* m = link_at(d + 8);
                const unsigned char* t = link_at(m + 8);
                if (word(t + 0x40) != 0x30081 || scalar(t + 0x44) != 1) return -30;
                int result = load_map(&sky, t, materials, material_count);
                if (result) return result;
                unsigned alpha = (unsigned) (scalar(link_at(m + 12) + 12) * 255 + 0.5f);
                sky.color = RGBA8(255, 255, 255, alpha);
                C_MTXCopy(parent, sky_anim.parent);
                sky_anim.scale = scale;
                sky_anim.rotation = rotation;
                sky_anim.translation = translation;
                material = &sky;
            } else if (mode != Geometry) {
                int result = load_material(link_at(d + 8), *count, mode);
                if (result) return result;
                material = &materials[material_count - 1];
            }
            for (unsigned char* p = link_at(d + 12); p; p = link_at(p + 4)) {
                uint32_t n;
                unsigned capacity = backdrop ? ARRAY_SIZE(sky_vertices) : ARRAY_SIZE(mesh);
                int result = melee_vita_gx_extract_mesh(
                    p, data, word(archive + 4), positions, material ? uv : NULL, NULL,
                    material ? records : NULL, capacity - *count, &n);
                if (result) return result;
                // The verified foreground uses INDEX16 XYZ followed by NRM,
                // direct RGBA8, TEX0 or the attribute terminator.
                const unsigned char* second = link_at(p + 8) + 0x18;
                const unsigned char* normals =
                    word(second) == 10 ? link_at(second + 0x14) : NULL;
                if (material && !normals &&
                    (backdrop || material->reflection || material->reflection_repeat))
                    return -26;
                for (unsigned i = 0; i < n; ++i) {
                    float* xyz = positions + i * 3;
                    Vec src = { xyz[0], xyz[1], xyz[2] }, v;
                    C_MTXMultVec(world, &src, &v);
                    unsigned index = (*count)++;
                    if (material) {
                        ++material->count;
                        if (backdrop) {
                            sky_anim.points[index] = src;
                            sky_anim.normals = normals;
                            sky_anim.records[index] = records[i];
                            continue;
                        }
                        v.z = 0.5f + v.z / 128.0f;
                        if (material->texture) {
                            if (material->reflection)
                                reflection_uv(normals, records[i], uv + i * 2);
                            if (material->reflection_repeat) {
                                if (reflected_vertices >= ARRAY_SIZE(reflected)) return -29;
                                float st[2];
                                reflection_uv(normals, records[i], st);
                                reflected[reflected_vertices++] = (vita2d_texture_vertex){
                                    v.x, v.y, v.z, st[0] * material->reflection_repeat, st[1]
                                };
                            }
                            mapped[index] = (vita2d_texture_vertex){
                                v.x, v.y, v.z,
                                (uv[i * 2] + material->offset_s) * material->scale_s,
                                (uv[i * 2 + 1] + material->offset_t) * material->scale_t
                            };
                            continue;
                        }
                    }
                    mesh[index] = (vita2d_color_vertex){
                        v.x, v.y, v.z, material ? material->color : 0
                    };
                    if (material && word(second) == 11) {
                        const unsigned char* rgba = records[i] + 2;
                        mesh[index].color = RGBA8(rgba[0], rgba[1], rgba[2], rgba[3]);
                    }
                }
            }
        }
        int result = visit(link_at(joint + 8), world, count, mode, backdrop);
        if (result) return result;
    }
    return 0;
}

static int find_symbol(unsigned char* archive, const char* name, unsigned char** root)
{
    unsigned char* data = archive + 32;
    const unsigned char* symbols = data + word(archive + 4) + word(archive + 8) * 4;
    unsigned public_count = word(archive + 12);
    const char* names = (const char*) symbols + 8 * (public_count + word(archive + 16));
    for (unsigned i = 0; i < public_count; ++i) {
        const unsigned char* entry = symbols + i * 8;
        if (strcmp(names + word(entry + 4), name)) continue;
        *root = data + word(entry);
        return 1;
    }
    return -14;
}

int load_archive(const char* path, unsigned char* archive, size_t capacity,
                 const unsigned char expected[32], const char* name, unsigned char** root)
{
    FILE* file = fopen(path, "rb");
    if (!file) return errno == ENOENT ? 0 : -10;
    size_t size = fread(archive, 1, capacity, file);
    int extra = fgetc(file);
    int failed = ferror(file);
    if (fclose(file) || failed || size != capacity || extra != EOF)
        return -11;

    // Only the pinned Rev 2 graphs are safe to relocate and traverse.
    unsigned char* data = archive + 32;
    unsigned char digest[32];
    if (mbedtls_sha256(archive, size, digest, 0) ||
        memcmp(expected, digest, sizeof(digest))) return -12;

    const unsigned char* reloc = data + word(archive + 4);
    unsigned reloc_count = word(archive + 8);
    for (unsigned i = 0; i < reloc_count; ++i) {
        unsigned char* field = data + word(reloc + i * 4);
        unsigned char* target = data + word(field);
        memcpy(field, &target, sizeof(target));
    }
    return find_symbol(archive, name, root);
}

static int load_floors(struct Floor* floor)
{
    unsigned char* collision;
    if (find_symbol(archive, "coll_data", &collision) < 0) return -31;
    const unsigned char* points = link_at(collision);
    const unsigned char* lines = link_at(collision + 8);
    // Battlefield's solid floor is the connected MapLine chain 0 -> 1 -> 5.
    unsigned end = 0;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned char* line = lines + 16 * end;
        const unsigned char* a = points + 8 * (word(line) >> 16);
        const unsigned char* b = points + 8 * (word(line) & 0xffff);
        if (!i) {
            floor->left = floor->right = scalar(a);
            floor->y = scalar(a + 4);
        }
        if (scalar(a) != floor->right || scalar(a + 4) != floor->y ||
            scalar(b + 4) != floor->y || scalar(b) <= floor->right) return -31;
        floor->right = scalar(b);
        end = word(line + 4) & 0xffff;
        if (end >= word(collision + 12)) return -31;
    }
    // The other three floor lines are pass-through platforms.
    for (unsigned i = 1; i < FloorCount; ++i) {
        const unsigned char* line = lines + 16 * (i + 1);
        const unsigned char* a = points + 8 * (word(line) >> 16);
        const unsigned char* b = points + 8 * (word(line) & 0xffff);
        if (word(line + 12) != 0x00010100 || scalar(a + 4) != scalar(b + 4) ||
            scalar(a) >= scalar(b)) return -31;
        floor[i] = (struct Floor){ scalar(a), scalar(b), scalar(a + 4) };
    }
    return 0;
}

int load_battlefield(const vita2d_color_vertex** vertices, enum StageMode mode)
{
    static const unsigned char expected[32] = {
        0x5b, 0x91, 0x4b, 0x8f, 0x28, 0xc0, 0xdc, 0x16,
        0xb1, 0xba, 0xfa, 0xd6, 0x87, 0x04, 0xe7, 0x43,
        0xd4, 0x95, 0xea, 0xd4, 0x1f, 0x0b, 0x95, 0x4c,
        0xca, 0x84, 0x47, 0x9d, 0x68, 0x68, 0xa3, 0xb7
    };
    unsigned char* root;
    int loaded = load_archive("ux0:data/GrNBa.dat", archive, sizeof(archive),
                              expected, "map_head", &root);
    if (loaded <= 0) return loaded;
    // grBattle_OnInit creates GObj 6 for the foreground (UnkStageDat_x8_t).
    unsigned char* models = link_at(root + 8);
    Mtx camera = { { 4, 0, 0, 480 }, { 0, -4, 0.7f, 308 },
                   { 0, 0.175f, 1, 0 } };
    unsigned count = 0;
    int result = visit(link_at(models + 6 * 0x34), camera, &count, mode, 0);
    if (result) return result;
    if (count != ARRAY_SIZE(mesh)) return -13;
    *vertices = mesh;
    if (mode == Geometry) {
        qsort(mesh, count / 3, 3 * sizeof(*mesh), depth_order);
        for (unsigned j = 0; j < count; ++j) {
            int light = (int) (100 + mesh[j].z * 2);
            light = light < 0 ? 0 : light > 210 ? 210 : light;
            mesh[j].color = RGBA8(30 + light / 2, 35 + light, 120 + light / 2, 255);
            mesh[j].z = 0;
        }
        return count;
    }
    if (mode >= Reflections) {
        if (reflected_vertices != ARRAY_SIZE(reflected)) return -29;
        if (prepare_multiply() < 0) return -27;
    }
    if (mode >= Background) {
        unsigned sky_count = 0;
        result = visit(link_at(models + 0x34), camera, &sky_count, mode, 1);
        if (result) return result;
        if (sky_count != ARRAY_SIZE(sky_vertices)) return -30;
        if (mode == Animated) {
            result = load_sky_animation(models + 0x34);
            if (result) return result;
        } else {
            transform_sky(sky_anim.rotation.z);
        }
    }
    unsigned mapped_count = 0, reflected_count = 0;
    for (unsigned j = 0; j < material_count; ++j) {
        if (materials[j].reflection) reflected_count += materials[j].count;
        else if (materials[j].texture) mapped_count += materials[j].count;
    }
    if (material_count != ARRAY_SIZE(materials) || mapped_count != 5770 * 3 ||
        reflected_count != 424 * 3)
        return -25;
    if (mode >= GigaBowser) {
        struct Floor floors[FloorCount];
        if (mode >= GigaWalk && load_floors(floors)) return -31;
        match.active = mode == Versus;
        result = load_giga_bowser(camera, mode >= GigaIdle, mode >= GigaWalk ? floors : NULL);
        if (result) return result;
        if (match.active) {
            // Battlefield's point group has an identity root and 21 direct children.
            const unsigned char* group = link_at(root);
            const unsigned char* ids = link_at(group + 4);
            const unsigned char* joint = link_at(link_at(group) + 8);
            struct Arena arena = {0};
            unsigned found = 0;
            for (unsigned i = 0; i < word(group + 8); ++i, joint = link_at(joint + 12)) {
                if (!joint || word(ids + 4*i) >> 16 != i + 1) return -52;
                Vec point = vector(joint + 44);
                switch (word(ids + 4*i) & 65535) {
                case 0x97: arena.upper_left = point; found |= 1; break;
                case 0x98: arena.lower_right = point; found |= 2; break;
                case 4: arena.rebirth[0] = point; found |= 4; break;
                case 5: arena.rebirth[1] = point; found |= 8; break;
                }
            }
            if (found != 15) return -52;
            result = load_match(&arena);
            if (result) return result;
        }
    }
    return count;
}
