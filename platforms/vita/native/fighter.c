#include "model.h"
#include "battlefield.h"
#include "../gx_decoder.h"
#include "../figatree.h"

#include <math.h>

enum { JointCount = 76, ObjectCount = 124, VisibleCount = 50, TriangleCount = 5345 };
static unsigned char fighter[197037], costume[515320];
static unsigned char animation[10984], slow[7443], middle[6925], fast[6759];
static struct {
    unsigned char* data;
    unsigned char* tree;
} clips[] = { {animation, NULL}, {slow, NULL}, {middle, NULL}, {fast, NULL} };
static struct {
    struct Floor floor;
    Mtx camera;
    float x, speed, frame, accel_mul, accel_base, max_speed, friction, rates[3];
    unsigned gait;
    int facing;
} walk;
static struct melee_vita_joint_pose poses[JointCount + 1];
static Mtx44 view;
static Mtx identity = { {1,0,0,0}, {0,1,0,0}, {0,0,1,0} };
static struct {
    const unsigned char* joint;
    Mtx44 world;
    Mtx skin;
} bones[JointCount];
static unsigned bone_count, batch_count, vertex_count;
static struct Material batches[VisibleCount];
static vita2d_texture_vertex vertices[TriangleCount * 3];
static Vec sources[TriangleCount * 3];
static uint8_t indices[TriangleCount * 3];
static const int8_t* band_normals[1266];
static unsigned normal_count;
static struct {
    const unsigned char* envelopes;
    const int8_t** normals;
    unsigned bone, first, count;
} polygons[76];
static unsigned polygon_count;

static Vec apply_channels(Vec base, const float values[3], unsigned mask)
{
    if (mask & 1) base.x = values[0];
    if (mask & 2) base.y = values[1];
    if (mask & 4) base.z = values[2];
    return base;
}

static int pose_joints(const unsigned char* joint, Mtx parent, Vec* parent_scale)
{
    for (; joint; joint = link_at(joint + 12)) {
        if (bone_count == JointCount) return -41;
        unsigned index = bone_count++;
        bones[index].joint = joint;
        Vec rotation = vector(joint + 20), scale = vector(joint + 32);
        Vec translation = vector(joint + 44);
        const struct melee_vita_joint_pose* pose = &poses[index];
        rotation = apply_channels(rotation, pose->rotation, pose->value_mask);
        translation = apply_channels(translation, pose->translation, pose->value_mask >> 4);
        scale = apply_channels(scale, pose->scale, pose->value_mask >> 7);
        Mtx local;
        HSD_MtxSRT(local, &scale, &rotation, &translation, parent_scale);
        C_MTXConcat(parent, local, bones[index].world);
        const unsigned char* inverse = link_at(joint + 56);
        if (inverse) {
            Mtx bind;
            for (unsigned r = 0; r < 3; ++r)
                for (unsigned c = 0; c < 4; ++c)
                    bind[r][c] = scalar(inverse + 4 * (4 * r + c));
            C_MTXConcat(bones[index].world, bind, bones[index].skin);
        }
        // Wait1 uses HSD's non-classical scale on this joint hierarchy.
        if (parent_scale) {
            scale.x *= parent_scale->x;
            scale.y *= parent_scale->y;
            scale.z *= parent_scale->z;
        }
        int result = pose_joints(link_at(joint + 8), bones[index].world, &scale);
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

static int append_polygon(const unsigned char* p, unsigned bone,
                          struct Material* batch, int tex1)
{
    // Largest expanded PObj in the selected costume is 333 triangles.
    static float positions[999 * 3], uv[999 * 2];
    static const unsigned char* records[999];
    uint32_t n;
    if (polygon_count == ARRAY_SIZE(polygons)) return -43;
    unsigned capacity = ARRAY_SIZE(vertices) - vertex_count;
    int result = melee_vita_gx_extract_mesh(p, costume + 32, word(costume + 4),
        positions, uv, indices + vertex_count, records,
        capacity < ARRAY_SIZE(records) ? capacity : ARRAY_SIZE(records), &n);
    if (result) return -43;
    polygons[polygon_count].envelopes = link_at(p + 20);
    polygons[polygon_count].bone = bone;
    polygons[polygon_count].first = vertex_count;
    if (batch->reflection) {
        // Rigid bands use INDEX16 position and signed 2.6 normal, no UV.
        const unsigned char* desc = link_at(p + 8) + 24;
        if (link_at(p + 20) || word(desc) != 10 || word(desc + 4) != 3 ||
            word(desc + 16) != 0x06000003 || n > ARRAY_SIZE(band_normals) - normal_count)
            return -44;
        polygons[polygon_count].normals = band_normals + normal_count;
        const int8_t* normals = (const int8_t*) link_at(desc + 20);
        for (unsigned i = 0; i < n; ++i)
            band_normals[normal_count++] = normals + 3 * (word(records[i]) & 0xffff);
    }
    polygons[polygon_count++].count = n;
    const unsigned char* tex = NULL;
    if (tex1) {
        // PNMTXIDX, POS, NBT, TEX0, TEX1; the first map is bump data.
        const unsigned char* desc = link_at(p + 8) + 4 * 24;
        if (word(desc) != 14 || word(desc + 16) != 0x0d000004) return -44;
        tex = link_at(desc + 20);
    }
    for (unsigned i = 0; i < n; ++i) {
        sources[vertex_count] = (Vec){ positions[3*i], positions[3*i+1], positions[3*i+2] };
        float s = uv[2*i], t = uv[2*i+1];
        if (tex) {
            const unsigned char* st = tex + 4 * (records[i][7] * 256 + records[i][8]);
            s = (int16_t) (word(st) >> 16) / 8192.0f;
            t = (int16_t) word(st) / 8192.0f;
        }
        vertices[vertex_count++] = (vita2d_texture_vertex){
            0, 0, 0,
            (s + batch->offset_s) * batch->scale_s,
            (t + batch->offset_t) * batch->scale_t
        };
    }
    batch->count += n;
    return 0;
}

static int skin_mesh(void)
{
    for (unsigned p = 0; p < polygon_count; ++p) {
        Mtx44 palette[10] = { 0 };
        const unsigned char* list = polygons[p].envelopes;
        int slots = list ? make_palette(list, palette) : 0;
        if (list && slots <= 0) return -42;
        unsigned end = polygons[p].first + polygons[p].count;
        Mtx44 normal_matrix;
        if (polygons[p].normals &&
            !C_MTXInvXpose(bones[polygons[p].bone].world, normal_matrix)) return -42;
        for (unsigned i = polygons[p].first; i < end; ++i) {
            unsigned slot = indices[i] / 3;
            if (list && (indices[i] % 3 || slot >= (unsigned) slots)) return -42;
            Vec model, v;
            C_MTXMultVec(list ? palette[slot] : bones[polygons[p].bone].world,
                         &sources[i], &model);
            C_MTXMultVec(view, &model, &v);
            vertices[i].x = v.x;
            vertices[i].y = v.y;
            vertices[i].z = 0.5f + v.z / 128.0f;
            if (polygons[p].normals) {
                const int8_t* n = polygons[p].normals[i - polygons[p].first];
                Vec local = { n[0], n[1], n[2] }, world;
                C_MTXMultVec(normal_matrix, &local, &world);
                float st[2];
                // Apply the same face-right rotation as the fighter camera.
                int facing = walk.facing ? walk.facing : 1;
                project_reflection(facing * world.z, world.y, -facing * world.x, st);
                vertices[i].u = st[0];
                vertices[i].v = st[1];
            }
        }
    }
    return 0;
}

static int sample_pose(unsigned gait, float frame)
{
    uint32_t joints, tracks;
    unsigned char* data = clips[gait].data;
    int result = melee_vita_figatree_sample(clips[gait].tree, data + 32, word(data + 4),
        frame, poses, ARRAY_SIZE(poses), &joints, &tracks);
    if (result || joints != JointCount || tracks != (gait ? 144u : 141u)) return -48;
    const unsigned char* root = bones[0].joint;
    bone_count = 0;
    if (pose_joints(root, identity, NULL) || bone_count != JointCount) return -41;
    return skin_mesh();
}

static int load_walk(const unsigned char* attrs, Mtx camera, const struct Floor* floor)
{
    static const unsigned char hashes[3][32] = {
        {0x37,0xc3,0xbe,0xbf,0xd4,0xec,0x36,0xa3,0x25,0xf4,0xf6,0xa9,0x7b,0x0e,0xb2,0x28,
         0x96,0x43,0xcb,0x63,0x35,0xb0,0x1b,0x56,0x35,0x47,0xd9,0x35,0x8d,0xe5,0x0a,0x61},
        {0x7d,0x82,0x97,0x52,0xa2,0x81,0xfa,0x45,0x2b,0xcd,0xf8,0x41,0x43,0x38,0xea,0xb8,
         0xb0,0x75,0xe5,0x46,0x52,0x1a,0x13,0x24,0x4f,0x66,0x57,0x9e,0xef,0x5d,0x53,0xfb},
        {0x94,0x27,0x53,0x5b,0x2d,0x94,0x57,0xfa,0x6b,0xec,0x66,0x39,0xf3,0x1a,0x9f,0x10,
         0x04,0xfb,0xb7,0x0a,0x58,0x49,0xf9,0x94,0x4c,0x7f,0x12,0xfd,0x65,0x26,0xae,0xff}
    };
    static const char* names[] = { "Slow", "Middle", "Fast" };
    static const unsigned sizes[] = { sizeof(slow), sizeof(middle), sizeof(fast) };
    for (unsigned i = 0; i < 3; ++i) {
        char path[64], symbol[64];
        snprintf(path, sizeof(path), "ux0:data/PlGkWalk%s.dat", names[i]);
        snprintf(symbol, sizeof(symbol), "PlyGkoopa5K_Share_ACTION_Walk%s_figatree", names[i]);
        int result = load_archive(path, clips[i+1].data, sizes[i], hashes[i], symbol,
                                  &clips[i+1].tree);
        if (result <= 0) return result ? result : -49;
        walk.rates[i] = scalar(attrs + 12 + i * 4);
    }
    walk.accel_mul = scalar(attrs);
    walk.accel_base = scalar(attrs + 4);
    walk.max_speed = scalar(attrs + 8);
    walk.friction = scalar(attrs + 24);
    walk.floor = *floor;
    walk.facing = 1;
    C_MTXCopy(camera, walk.camera);
    return 0;
}

void move_giga_bowser(float stick)
{
    // ftWalkCommon_800E0060 and ftCommon_CalcGroundAccel_DashRun,
    // normal ground. Common thresholds are PlCo.dat +0x24 through +0x30.
    float speed = walk.speed;
    if (fabsf(stick) >= 0.18f) {
        walk.facing = stick > 0 ? 1 : -1;
        float target = fabsf(stick) * walk.max_speed;
        float forward = speed * walk.facing;
        float accel = fabsf(stick) * walk.accel_mul + walk.accel_base;
        if (forward > 0 && forward < target)
            accel *= (1 - forward / target) * 0.5f;
        forward = forward + accel > target && forward >= 0 ?
                  fmaxf(target, forward - walk.friction) : forward + accel;
        speed = forward * walk.facing;
    } else {
        speed = copysignf(fmaxf(0, fabsf(speed) - walk.friction), speed);
    }
    walk.x += speed;
    if (walk.x <= walk.floor.left || walk.x >= walk.floor.right) {
        walk.x = fminf(walk.floor.right, fmaxf(walk.floor.left, walk.x));
        speed = 0;
    }
    walk.speed = speed;
    float velocity = fabsf(speed);
    unsigned gait = !velocity ? 0 : velocity >= 0.8f * walk.max_speed ? 3 :
                    velocity >= 0.4f * walk.max_speed ? 2 : 1;
    float length = scalar(clips[gait].tree + 8);
    if (gait != walk.gait) {
        // Preserve stride phase only between walking clips (ftWalkCommon_800DFEC8).
        walk.frame = gait && walk.gait ?
            floorf(length * (walk.frame / scalar(clips[walk.gait].tree + 8))) : 0;
        walk.gait = gait;
    } else {
        float rate = gait ? fmaxf(0, speed * walk.facing) / walk.rates[gait-1] : 1;
        walk.frame = fmodf(walk.frame + rate, length);
    }
    Mtx model = { {0,0,walk.facing,walk.x}, {0,1,0,walk.floor.y}, {-walk.facing,0,0,0} };
    C_MTXConcat(walk.camera, model, view);
}

int load_giga_bowser(Mtx camera, int idle, const struct Floor* floor)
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

    Mtx face_right = { {0,0,1,0}, {0,1,0,0}, {-1,0,0,0} };
    C_MTXConcat(camera, face_right, view);
    if (pose_joints(root, identity, NULL) || bone_count != JointCount) return -41;
    unsigned object = 0, textured = 0, reflected = 0;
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
            while (t && word(t + 64) != 0x50010 && word(t + 64) != 0x40081)
                t = link_at(t + 4);
            if (t) {
                result = load_map(batch, t, batches, batch_count);
                if (result) return result;
                if (word(t + 64) == 0x40081) {
                    batch->reflection = 1;
                    ++reflected;
                } else {
                    batch->color = RGBA8(255, 255, 255, 255);
                    ++textured;
                }
            }
            for (const unsigned char* p = link_at(d + 12); p; p = link_at(p + 4)) {
                result = append_polygon(p, i, batch, t && word(t + 12) == 5);
                if (result) return result;
            }
            ++batch_count;
        }
    }
    if (object != ObjectCount || batch_count != VisibleCount || polygon_count != ARRAY_SIZE(polygons) ||
        textured != 40 || reflected != 5 || normal_count != ARRAY_SIZE(band_normals) ||
        vertex_count != ARRAY_SIZE(vertices)) return -46;
    if (!idle) return skin_mesh();
    static const unsigned char wait_hash[32] = {
        0xcf,0x3f,0xce,0x89,0x30,0x66,0xb9,0x6c,0x64,0x41,0x48,0x07,0xa3,0x28,0x63,0xbd,
        0x0e,0x7d,0x75,0x62,0x2e,0x0d,0x2e,0xea,0x02,0xa5,0xc7,0x95,0xec,0x5c,0xcd,0x22
    };
    result = load_archive("ux0:data/PlGkWait1.dat", animation, sizeof(animation),
                          wait_hash, "PlyGkoopa5K_Share_ACTION_Wait1_figatree", &clips[0].tree);
    if (result <= 0) return result ? result : -47;
    if (scalar(clips[0].tree + 8) != 200) return -47;
    if (floor) {
        result = load_walk(link_at(ft), camera, floor);
        if (result) return result;
    }
    return sample_pose(0, 0);
}

int draw_giga_bowser(unsigned tick)
{
    if (walk.facing) {
        if (sample_pose(walk.gait, walk.frame)) return -48;
    } else if (clips[0].tree && tick && sample_pose(0, tick % 200)) return -48;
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
