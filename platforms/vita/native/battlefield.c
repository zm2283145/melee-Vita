#include <dolphin/mtx.h>
#include "battlefield.h"
#include "../gx_decoder.h"
#include "../texture_decoder.h"
#include "../game/texture_swizzle.h"

#include <errno.h>
#include <math.h>
#include <mbedtls/sha256.h>
#include <stdlib.h>

void HSD_MtxSRT(Mtx m, Vec3* scale, Vec3* rotation, Vec3* position, Vec3* parent);

enum { StripTriangles = 7054, QuadTriangles = 866, ArchiveSize = 452171 };
static unsigned char archive[ArchiveSize];
static unsigned char* const data = archive + 32;
static vita2d_color_vertex mesh[(StripTriangles + QuadTriangles) * 3];
static float positions[ARRAY_SIZE(mesh) * 3];
static float uv[ARRAY_SIZE(mesh) * 2];
static const unsigned char* records[ARRAY_SIZE(mesh)];
static vita2d_texture_vertex mapped[ARRAY_SIZE(mesh)];

struct Material {
    unsigned first, count;
    unsigned color;
    int translucent;
    int reflection;
    const unsigned char* image;
    const unsigned char* palette;
    vita2d_texture* texture;
    float scale_s, scale_t, offset_s, offset_t;
};

static struct Material materials[54];
static unsigned material_count;

static uint32_t word(const unsigned char* p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
           (uint32_t) p[2] << 8 | p[3];
}

static unsigned char* link_at(const unsigned char* p)
{
    unsigned char* result;
    memcpy(&result, p, sizeof(result));
    return result;
}

static float scalar(const unsigned char* p)
{
    uint32_t bits = word(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static Vec vector(const unsigned char* p)
{
    return (Vec){ scalar(p), scalar(p + 4), scalar(p + 8) };
}

static int load_image(struct Material* material, const unsigned char* t)
{
    const unsigned char* image = link_at(t + 0x4c);
    const unsigned char* tlut = link_at(t + 0x50);
    material->image = link_at(image);
    material->palette = tlut ? link_at(tlut) : NULL;
    // Shared image/palette pairs in this pinned model also share wrap modes.
    for (unsigned i = 0; i < material_count; ++i) {
        if (materials[i].image == material->image &&
            materials[i].palette == material->palette) {
            material->texture = materials[i].texture;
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

static int load_material(const unsigned char* m, unsigned first)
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
        // HSD TObjMakeMtx, specialized for the unrotated TEX0 maps on model 6.
        material->scale_s = t[0x3c] / scalar(t + 0x1c);
        material->scale_t = t[0x3d] / scalar(t + 0x20);
        material->offset_s = -scalar(t + 0x28);
        material->offset_t = -scalar(t + 0x2c);
        if (word(t + 0x38) == 2) material->offset_t -= 1 / material->scale_t;
        int result = load_image(material, t);
        if (result) return result;
    }

    ++material_count;
    return 0;
}

// Both reflection-only joints in this model are translation-only. Transform
// their signed 2.14 normals into the fixed camera's normalized viewing basis.
static void reflection_uv(const unsigned char* normals, const unsigned char* record,
                          float* st)
{
    const unsigned char* normal = normals + (word(record) & 0xffff) * 6;
    float x = (int16_t) (word(normal) >> 16);
    float y = (int16_t) word(normal);
    float z = (int16_t) word(normal + 2);
    float length = sqrtf(x * x + y * y + z * z);
    st[0] = 0.5f + 0.5f * x / length;
    st[1] = 0.5f - 0.5f * (y - 0.175f * z) / (length * sqrtf(1 + 0.175f * 0.175f));
}

int draw_textured_battlefield(void)
{
    SceGxmContext* context = vita2d_get_context();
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
                memcpy(vertices, mapped + m->first, size);
                vita2d_draw_array_textured(m->texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                                            vertices, m->count, m->color);
            } else {
                memcpy(vertices, mesh + m->first, size);
                vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, m->count);
            }
        }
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
static int visit(unsigned char* joint, Mtx parent, unsigned* count, int textured)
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
            if (textured) {
                int result = load_material(link_at(d + 8), *count);
                if (result) return result;
                material = &materials[material_count - 1];
            }
            for (unsigned char* p = link_at(d + 12); p; p = link_at(p + 4)) {
                uint32_t n;
                int result = melee_vita_gx_extract_mesh(
                    p, data, word(archive + 4), positions, textured ? uv : NULL, NULL,
                    textured ? records : NULL, ARRAY_SIZE(mesh) - *count, &n);
                if (result) return result;
                // The verified archive uses INDEX16 XYZ followed by NRM,
                // direct RGBA8, TEX0 or the attribute terminator.
                const unsigned char* second = link_at(p + 8) + 0x18;
                const unsigned char* normals =
                    word(second) == 10 ? link_at(second + 0x14) : NULL;
                if (material && material->reflection && !normals) return -26;
                for (unsigned i = 0; i < n; ++i) {
                    float* xyz = positions + i * 3;
                    Vec src = { xyz[0], xyz[1], xyz[2] }, v;
                    C_MTXMultVec(world, &src, &v);
                    unsigned index = (*count)++;
                    if (material) {
                        ++material->count;
                        v.z = 0.5f + v.z / 128.0f;
                        if (material->texture) {
                            if (material->reflection)
                                reflection_uv(normals, records[i], uv + i * 2);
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
        int result = visit(link_at(joint + 8), world, count, textured);
        if (result) return result;
    }
    return 0;
}

int load_battlefield(const vita2d_color_vertex** vertices, int textured)
{
    FILE* file = fopen("ux0:data/GrNBa.dat", "rb");
    if (!file) return errno == ENOENT ? 0 : -10;
    size_t size = fread(archive, 1, sizeof(archive), file);
    int extra = fgetc(file);
    int failed = ferror(file);
    if (fclose(file) || failed || size != sizeof(archive) || extra != EOF)
        return -11;

    // Only this exact GALE01 Rev 2 graph has been checked for rigid joints,
    // valid pointer ranges and acyclic child/sibling lists.
    static const unsigned char expected[32] = {
        0x5b, 0x91, 0x4b, 0x8f, 0x28, 0xc0, 0xdc, 0x16,
        0xb1, 0xba, 0xfa, 0xd6, 0x87, 0x04, 0xe7, 0x43,
        0xd4, 0x95, 0xea, 0xd4, 0x1f, 0x0b, 0x95, 0x4c,
        0xca, 0x84, 0x47, 0x9d, 0x68, 0x68, 0xa3, 0xb7
    };
    unsigned char digest[32];
    if (mbedtls_sha256(archive, size, digest, 0) ||
        memcmp(expected, digest, sizeof(expected))) return -12;

    const unsigned char* reloc = data + word(archive + 4);
    unsigned reloc_count = word(archive + 8);
    for (unsigned i = 0; i < reloc_count; ++i) {
        unsigned char* field = data + word(reloc + i * 4);
        unsigned char* target = data + word(field);
        memcpy(field, &target, sizeof(target));
    }
    const unsigned char* symbols = reloc + reloc_count * 4;
    unsigned public_count = word(archive + 12);
    const char* names =
        (const char*) symbols + 8 * (public_count + word(archive + 16));
    for (unsigned i = 0; i < public_count; ++i) {
        const unsigned char* entry = symbols + i * 8;
        if (strcmp(names + word(entry + 4), "map_head")) continue;
        // grBattle_OnInit creates GObj 6 for the foreground (UnkStageDat_x8_t).
        unsigned char* models = link_at(data + word(entry) + 8);
        Mtx camera = { { 4, 0, 0, 480 }, { 0, -4, 0.7f, 308 },
                       { 0, 0.175f, 1, 0 } };
        unsigned count = 0;
        int result = visit(link_at(models + 6 * 0x34), camera, &count, textured);
        if (result) return result;
        if (count != ARRAY_SIZE(mesh)) return -13;
        *vertices = mesh;
        if (textured) {
            unsigned mapped_count = 0, reflected_count = 0;
            for (unsigned j = 0; j < material_count; ++j) {
                if (materials[j].reflection) reflected_count += materials[j].count;
                else if (materials[j].texture) mapped_count += materials[j].count;
            }
            if (material_count != ARRAY_SIZE(materials) || mapped_count != 5770 * 3 ||
                reflected_count != 424 * 3)
                return -25;
            return count;
        }
        qsort(mesh, count / 3, 3 * sizeof(*mesh), depth_order);
        for (unsigned j = 0; j < count; ++j) {
            int light = (int) (100 + mesh[j].z * 2);
            light = light < 0 ? 0 : light > 210 ? 210 : light;
            mesh[j].color = RGBA8(30 + light / 2, 35 + light, 120 + light / 2, 255);
            mesh[j].z = 0;
        }
        return count;
    }
    return -14;
}
