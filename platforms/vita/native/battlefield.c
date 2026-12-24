#include <dolphin/mtx.h>
#include "battlefield.h"
#include "../gx_decoder.h"

#include <errno.h>
#include <mbedtls/sha256.h>
#include <stdlib.h>

void HSD_MtxSRT(Mtx m, Vec3* scale, Vec3* rotation, Vec3* position, Vec3* parent);

enum { StripTriangles = 7054, QuadTriangles = 866, ArchiveSize = 452171 };
static unsigned char archive[ArchiveSize];
static unsigned char* const data = archive + 32;
static vita2d_color_vertex mesh[(StripTriangles + QuadTriangles) * 3];
static float positions[ARRAY_SIZE(mesh) * 3];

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
static int visit(unsigned char* joint, Mtx parent, unsigned* count)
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
            for (unsigned char* p = link_at(d + 12); p; p = link_at(p + 4)) {
                uint32_t n;
                int result = melee_vita_gx_extract_positions(
                    p, data, word(archive + 4), positions, NULL, NULL,
                    ARRAY_SIZE(mesh) - *count, &n);
                if (result) return result;
                for (unsigned i = 0; i < n; ++i) {
                    float* xyz = positions + i * 3;
                    Vec src = { xyz[0], xyz[1], xyz[2] }, v;
                    C_MTXMultVec(world, &src, &v);
                    mesh[(*count)++] = (vita2d_color_vertex){ v.x, v.y, v.z, 0 };
                }
            }
        }
        int result = visit(link_at(joint + 8), world, count);
        if (result) return result;
    }
    return 0;
}

int load_battlefield(const vita2d_color_vertex** vertices)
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
        int result = visit(link_at(models + 6 * 0x34), camera, &count);
        if (result) return result;
        if (count != ARRAY_SIZE(mesh)) return -13;
        qsort(mesh, count / 3, 3 * sizeof(*mesh), depth_order);
        for (unsigned j = 0; j < count; ++j) {
            int light = (int) (100 + mesh[j].z * 2);
            light = light < 0 ? 0 : light > 210 ? 210 : light;
            mesh[j].color = RGBA8(30 + light / 2, 35 + light, 120 + light / 2, 255);
            mesh[j].z = 0;
        }
        *vertices = mesh;
        return count;
    }
    return -14;
}
