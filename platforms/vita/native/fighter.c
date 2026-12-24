#include "model.h"
#include "../gx_decoder.h"

#include <math.h>

enum { JointCount = 76, ObjectCount = 124, VisibleCount = 50, TriangleCount = 5345 };
static unsigned char fighter[197037], costume[515320];
static struct {
    const unsigned char* joint;
    Mtx44 world;
    Mtx skin;
} bones[JointCount];
static unsigned bone_count, batch_count, vertex_count;
static struct Material batches[VisibleCount];
static vita2d_texture_vertex vertices[TriangleCount * 3];

static int bind_joints(const unsigned char* joint, Mtx parent)
{
    for (; joint; joint = link_at(joint + 12)) {
        if (bone_count == JointCount) return -41;
        unsigned index = bone_count++;
        bones[index].joint = joint;
        Vec rotation = vector(joint + 20), scale = vector(joint + 32);
        Vec translation = vector(joint + 44);
        Mtx local;
        HSD_MtxSRT(local, &scale, &rotation, &translation, NULL);
        C_MTXConcat(parent, local, bones[index].world);
        const unsigned char* inverse = link_at(joint + 56);
        if (inverse) {
            Mtx bind;
            for (unsigned r = 0; r < 3; ++r)
                for (unsigned c = 0; c < 4; ++c)
                    bind[r][c] = scalar(inverse + 4 * (4 * r + c));
            C_MTXConcat(bones[index].world, bind, bones[index].skin);
        }
        int result = bind_joints(link_at(joint + 8), bones[index].world);
        if (result) return result;
    }
    return 0;
}

// SetupEnvelopeModelMtx: single-bone vertices are already joint-local.
// Blended vertices use world * inverse bind for each contributing bone.
static int make_palette(const unsigned char* list, Mtx44 palette[10])
{
    unsigned count = 0;
    for (; count < 10 && link_at(list + count * 4); ++count) {
        const unsigned char* e = link_at(list + count * 4);
        float total = 0;
        for (; link_at(e); e += 8) {
            unsigned i = 0;
            while (i < bone_count && bones[i].joint != link_at(e)) ++i;
            if (i == bone_count) return -42;
            float weight = scalar(e + 4);
            total += weight;
            if (weight == 1 && !link_at(e + 8)) {
                C_MTXCopy(bones[i].world, palette[count]);
            } else {
                if (!link_at(bones[i].joint + 56)) return -42;
                for (unsigned r = 0; r < 3; ++r)
                    for (unsigned c = 0; c < 4; ++c)
                        palette[count][r][c] += bones[i].skin[r][c] * weight;
            }
        }
        if (fabsf(total - 1) > 0.001f) return -42;
    }
    return count;
}

static int append_polygon(const unsigned char* p, Mtx44 world, Mtx44 view,
                          struct Material* batch, int tex1)
{
    // Largest expanded PObj in the selected costume is 333 triangles.
    static float positions[999 * 3], uv[999 * 2];
    static uint8_t indices[999];
    static const unsigned char* records[999];
    uint32_t n;
    int result = melee_vita_gx_extract_mesh(p, costume + 32, word(costume + 4),
        positions, uv, indices, records, ARRAY_SIZE(indices), &n);
    if (result || n > ARRAY_SIZE(vertices) - vertex_count) return -43;
    Mtx44 palette[10] = { 0 };
    const unsigned char* list = link_at(p + 20);
    int slots = list ? make_palette(list, palette) : 0;
    if (list && slots <= 0) return -42;
    const unsigned char* tex = NULL;
    if (tex1) {
        // PNMTXIDX, POS, NBT, TEX0, TEX1; the first map is bump data.
        const unsigned char* desc = link_at(p + 8) + 4 * 24;
        if (word(desc) != 14 || word(desc + 16) != 0x0d000004) return -44;
        tex = link_at(desc + 20);
    }
    for (unsigned i = 0; i < n; ++i) {
        if (list && (indices[i] % 3 || indices[i] / 3 >= slots)) return -42;
        Vec src = { positions[3*i], positions[3*i+1], positions[3*i+2] }, model, v;
        C_MTXMultVec(list ? palette[indices[i] / 3] : world, &src, &model);
        C_MTXMultVec(view, &model, &v);
        float s = uv[2*i], t = uv[2*i+1];
        if (tex) {
            const unsigned char* st = tex + 4 * (records[i][7] * 256 + records[i][8]);
            s = (int16_t) (word(st) >> 16) / 8192.0f;
            t = (int16_t) word(st) / 8192.0f;
        }
        vertices[vertex_count++] = (vita2d_texture_vertex){
            v.x, v.y, 0.5f + v.z / 128.0f,
            (s + batch->offset_s) * batch->scale_s,
            (t + batch->offset_t) * batch->scale_t
        };
    }
    batch->count += n;
    return 0;
}

int load_giga_bowser(Mtx camera)
{
    static const unsigned char fighter_hash[32] = {
        0xd5,0xab,0xcb,0x67,0x3e,0x2d,0xd8,0x31,0x23,0x71,0x34,0x50,0x3a,0xb5,0x73,0xc1,
        0x01,0xd7,0xa5,0xc7,0x45,0xcf,0xcc,0xdd,0x19,0x14,0xd0,0xce,0xf8,0xa4,0x76,0x07
    };
    static const unsigned char costume_hash[32] = {
        0x87,0x7f,0x48,0xc7,0x3b,0xfa,0x7f,0x89,0x68,0xdd,0x48,0x6e,0x54,0x3b,0xab,0x26,
        0x8f,0x82,0x4d,0xce,0x92,0xab,0x64,0x35,0x1c,0x80,0x96,0xc5,0x08,0xf1,0xd8,0x0f
    };
    unsigned char *ft, *root;
    int result = load_archive("ux0:data/PlGk.dat", fighter, sizeof(fighter),
                              fighter_hash, "ftDataGkoopa", &ft);
    if (result <= 0) return result ? result : -40;
    result = load_archive("ux0:data/PlGkNr.dat", costume, sizeof(costume),
                          costume_hash, "PlyGkoopa5K_Share_joint", &root);
    if (result <= 0) return result ? result : -40;

    // ftGk_Init_OnDeath selects model group 0, variant 0. The normal and
    // alternate lists partition all 124 DObjs in this costume.
    const unsigned char* parts = link_at(ft + 8);
    const unsigned char* normal = link_at(link_at(parts + 4));
    const unsigned char* variant = link_at(normal + 4);
    if (word(parts) != 1 || word(variant) != VisibleCount) return -45;
    unsigned char visible[ObjectCount] = { 0 };
    for (unsigned i = 0; i < VisibleCount; ++i) {
        unsigned id = link_at(variant + 4)[i];
        if (id >= ObjectCount || visible[id]) return -45;
        visible[id] = 1;
    }

    Mtx identity = { {1,0,0,0}, {0,1,0,0}, {0,0,1,0} };
    Mtx face_right = { {0,0,1,0}, {0,1,0,0}, {-1,0,0,0} };
    Mtx44 view = { 0 };
    C_MTXConcat(camera, face_right, view);
    if (bind_joints(root, identity) || bone_count != JointCount) return -41;
    unsigned object = 0, polygons = 0, textured = 0;
    for (unsigned i = 0; i < bone_count; ++i) {
        for (const unsigned char* d = link_at(bones[i].joint + 16); d; d = link_at(d + 4)) {
            if (object >= ObjectCount) return -45;
            if (!visible[object++]) continue;
            struct Material* batch = &batches[batch_count];
            batch->first = vertex_count;
            const unsigned char* m = link_at(d + 8);
            const unsigned char* color = link_at(m + 12) + 4;
            batch->color = RGBA8(color[0], color[1], color[2], 255);
            const unsigned char* t = link_at(m + 8);
            while (t && word(t + 64) != 0x50010) t = link_at(t + 4);
            if (t) {
                result = load_map(batch, t, batches, batch_count);
                if (result) return result;
                batch->color = RGBA8(255, 255, 255, 255);
                ++textured;
            }
            for (const unsigned char* p = link_at(d + 12); p; p = link_at(p + 4)) {
                result = append_polygon(p, bones[i].world, view, batch, t && word(t + 12) == 5);
                if (result) return result;
                ++polygons;
            }
            ++batch_count;
        }
    }
    if (object != ObjectCount || batch_count != VisibleCount || polygons != 76 ||
        textured != 40 || vertex_count != ARRAY_SIZE(vertices)) return -46;
    return 0;
}

int draw_giga_bowser(void)
{
    for (unsigned i = 0; i < batch_count; ++i) {
        const struct Material* m = &batches[i];
        const vita2d_texture_vertex* src = vertices + m->first;
        if (m->texture) {
            size_t size = m->count * sizeof(*src);
            void* dst = vita2d_pool_memalign(size, 16);
            if (!dst) return -1;
            memcpy(dst, src, size);
            vita2d_draw_array_textured(m->texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                                        dst, m->count, m->color);
        } else {
            vita2d_color_vertex* dst = vita2d_pool_memalign(m->count * sizeof(*dst), 16);
            if (!dst) return -1;
            for (unsigned j = 0; j < m->count; ++j)
                dst[j] = (vita2d_color_vertex){ src[j].x, src[j].y, src[j].z, m->color };
            vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, dst, m->count);
        }
    }
    return 0;
}
