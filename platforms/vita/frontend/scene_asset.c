#include "scene_asset.h"

#include "../gx_decoder.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISC_HEADER_FST_OFFSET 0x424u
#define MAX_JOINTS 256u
#define MAX_POLYGONS 512u

struct joint_entry {
    unsigned char* joint;
    unsigned char* animation;
    float parent_world[12];
    uint8_t parent_hidden;
    uint8_t parent_group;
};

struct joint_record {
    unsigned char* joint;
    float world[12];
    uint8_t group;
};

struct polygon_entry {
    unsigned char* pobj;
    float world[12];
    uint32_t image_offset;
    float texture_scale[2];
    float texture_translate[2];
    uint8_t texture_wrap[2];
    uint32_t color;
    uint8_t group;
};

struct fobj_eval {
    const unsigned char* cursor;
    const unsigned char* end;
    uint8_t flags;
    uint8_t op;
    uint8_t interpolation;
    uint8_t frac_value;
    uint8_t frac_slope;
    uint16_t packed;
    uint16_t wait;
    uint32_t state;
    float time;
    float p0, p1, d0, d1;
};

static int range_valid(const void* pointer, size_t size,
                       const unsigned char* data, uint32_t data_size);
static uint32_t be32(const unsigned char* p);
static float be_float(const unsigned char* p);

static float wrap_texture_coordinate(float value, uint8_t wrap)
{
    if (wrap == 1u) {
        value -= floorf(value);
        return value;
    }
    if (wrap == 2u) {
        value = fmodf(value, 2.0f);
        if (value < 0.0f) value += 2.0f;
        return value <= 1.0f ? value : 2.0f - value;
    }
    if (value < 0.0f) return 0.0f;
    if (value > 1.0f) return 1.0f;
    return value;
}

static int parse_packed_float(struct fobj_eval* eval, uint8_t fraction,
                              float* value)
{
    const uint8_t storage = fraction & 0xe0u;
    const uint32_t denominator = UINT32_C(1) << (fraction & 0x1fu);
    if (storage == 0u) {
        if ((size_t) (eval->end - eval->cursor) < 4u) return 0;
        const uint32_t bits = (uint32_t) eval->cursor[0] |
            (uint32_t) eval->cursor[1] << 8u |
            (uint32_t) eval->cursor[2] << 16u |
            (uint32_t) eval->cursor[3] << 24u;
        memcpy(value, &bits, sizeof(*value));
        eval->cursor += 4u;
        return 1;
    }
    int32_t numerator;
    if (storage == 0x60u || storage == 0x80u) {
        if (eval->cursor == eval->end) return 0;
        numerator = storage == 0x60u
            ? (int8_t) *eval->cursor : *eval->cursor;
        ++eval->cursor;
    } else if (storage == 0x20u || storage == 0x40u) {
        if ((size_t) (eval->end - eval->cursor) < 2u) return 0;
        const uint16_t packed = (uint16_t) eval->cursor[0] |
                                (uint16_t) eval->cursor[1] << 8u;
        numerator = storage == 0x20u ? (int16_t) packed : packed;
        eval->cursor += 2u;
    } else {
        return 0;
    }
    *value = (float) numerator / (float) denominator;
    return 1;
}

static int parse_pack_info(struct fobj_eval* eval, uint32_t* count)
{
    if (eval->cursor == eval->end) return 0;
    uint8_t byte = *eval->cursor++;
    uint32_t result = ((byte >> 4u) & 7u) + 1u;
    uint32_t shift = 3u;
    while ((byte & 0x80u) != 0u) {
        if (eval->cursor == eval->end || shift >= 32u) return 0;
        byte = *eval->cursor++;
        result += (uint32_t) (byte & 0x7fu) << shift;
        shift += 7u;
    }
    *count = result;
    return 1;
}

static int parse_wait(struct fobj_eval* eval, uint16_t* wait)
{
    uint32_t result = 0u, shift = 0u;
    uint8_t byte;
    do {
        if (eval->cursor == eval->end || shift >= 28u) return 0;
        byte = *eval->cursor++;
        result |= (uint32_t) (byte & 0x7fu) << shift;
        shift += 7u;
    } while ((byte & 0x80u) != 0u);
    *wait = (uint16_t) result;
    return 1;
}

static float hermite(float inverse_term, float time, float p0, float p1,
                     float d0, float d1)
{
    const float time2 = time * time;
    const float inverse2 = inverse_term * inverse_term;
    const float t2_over_t = time2 * inverse_term;
    const float t3_over_t2 = inverse2 * (time2 * time);
    const float two_t3 = 2.0f * t3_over_t2 * inverse_term;
    const float three_t2 = 3.0f * time2 * inverse2;
    return d1 * (t3_over_t2 - t2_over_t) +
        d0 * (time + (t3_over_t2 - t2_over_t - t2_over_t)) +
        p0 * (1.0f + two_t3 - three_t2) + p1 * (-two_t3 + three_t2);
}

static int fobj_load_data(struct fobj_eval* eval)
{
    if (eval->cursor >= eval->end) {
        eval->state = 6u;
        return 1;
    }
    eval->interpolation = eval->op;
    if (eval->packed == 0u) {
        eval->op = *eval->cursor & 0x0fu;
        uint32_t count;
        if (!parse_pack_info(eval, &count) || count > UINT16_MAX) return 0;
        eval->packed = (uint16_t) count;
    }
    --eval->packed;
    const uint32_t initial = eval->state;
    float value;
    switch (eval->op) {
    case 1u:
    case 2u:
        eval->p0 = eval->p1;
        if (!parse_packed_float(eval, eval->frac_value, &eval->p1)) return 0;
        if (eval->interpolation != 5u) {
            eval->d0 = eval->d1;
            eval->d1 = 0.0f;
        }
        break;
    case 3u:
        eval->p0 = eval->p1;
        eval->d0 = eval->d1;
        if (!parse_packed_float(eval, eval->frac_value, &eval->p1)) return 0;
        eval->d1 = 0.0f;
        break;
    case 4u:
        eval->p0 = eval->p1;
        if (!parse_packed_float(eval, eval->frac_value, &eval->p1))
            return 0;
        eval->d0 = eval->d1;
        if (!parse_packed_float(eval, eval->frac_slope, &eval->d1))
            return 0;
        break;
    case 5u:
        eval->d0 = eval->d1;
        if (!parse_packed_float(eval, eval->frac_slope, &eval->d1)) return 0;
        break;
    case 6u:
        if ((eval->flags & 0x40u) != 0u) {
            eval->interpolation = eval->op;
            eval->flags = (uint8_t) ((eval->flags & ~0x40u) | 0x80u);
            eval->p0 = eval->p1;
        }
        if (!parse_packed_float(eval, eval->frac_value, &value)) return 0;
        eval->p1 = value;
        eval->flags |= 0x40u;
        break;
    default:
        return 0;
    }
    eval->state = initial == 1u ? 3u : 4u;
    return 1;
}

static int fobj_value_at_zero(const unsigned char* descriptor,
                              const unsigned char* data, uint32_t data_size,
                              float* value)
{
    if (!range_valid(descriptor, 0x14u, data, data_size)) return 0;
    void* stream = NULL;
    memcpy(&stream, descriptor + 0x10u, sizeof(stream));
    const uint32_t length = be32(descriptor + 4u);
    if (!range_valid(stream, length, data, data_size)) return 0;
    struct fobj_eval eval;
    memset(&eval, 0, sizeof(eval));
    eval.cursor = stream;
    eval.end = eval.cursor + length;
    eval.frac_value = descriptor[0x0du];
    eval.frac_slope = descriptor[0x0eu];
    eval.time = be_float(descriptor + 8u);
    eval.state = 1u;
    for (uint32_t guard = 0u; guard < 4096u; ++guard) {
        if (eval.state == 1u || eval.state == 2u) {
            if (!fobj_load_data(&eval)) return 0;
            continue;
        }
        if (eval.state == 3u) {
            if ((eval.flags & 0x80u) != 0u) {
                *value = eval.p0;
                eval.flags &= (uint8_t) ~0x80u;
            }
            if (!parse_wait(&eval, &eval.wait)) {
                eval.state = 6u;
            } else {
                eval.flags |= 0x20u;
                eval.state = 2u;
            }
            continue;
        }
        if (eval.state == 4u) {
            if ((float) eval.wait <= eval.time) {
                eval.time -= eval.wait;
                eval.state = 3u;
                continue;
            }
            switch (eval.interpolation) {
            case 1u:
                *value = eval.time >= eval.wait ? eval.p1 : eval.p0;
                break;
            case 2u:
                if ((eval.flags & 0x20u) != 0u) {
                    eval.flags &= (uint8_t) ~0x20u;
                    if (eval.wait != 0u)
                        eval.d0 = (eval.p1 - eval.p0) / eval.wait;
                    else {
                        eval.d0 = 0.0f;
                        eval.p0 = eval.p1;
                    }
                }
                *value = eval.d0 * eval.time + eval.p0;
                break;
            case 3u:
            case 4u:
            case 5u:
                *value = eval.wait != 0u
                    ? hermite(1.0f / eval.wait, eval.time, eval.p0, eval.p1,
                              eval.d0, eval.d1)
                    : eval.p1;
                break;
            case 6u:
                if ((eval.flags & 0x80u) == 0u) return 1;
                *value = eval.p0;
                eval.flags &= (uint8_t) ~0x80u;
                break;
            default:
                return 0;
            }
            return 1;
        }
        if (eval.state == 6u) {
            if ((eval.flags & 0x40u) != 0u) {
                eval.interpolation = eval.op;
                eval.flags = (uint8_t) ((eval.flags & ~0x40u) | 0x80u);
                eval.p0 = eval.p1;
            }
            if ((eval.flags & 0x80u) != 0u) *value = eval.p0;
            return 1;
        }
    }
    return 0;
}

static int apply_joint_animation(unsigned char* animation,
                                 const unsigned char* data, uint32_t data_size,
                                 float rotation[3], float scale[3],
                                 float translation[3])
{
    if (animation == NULL) return 1;
    if (!range_valid(animation, 0x14u, data, data_size)) return 0;
    void* aobj = NULL;
    memcpy(&aobj, animation + 8u, sizeof(aobj));
    if (aobj == NULL) return 1;
    if (!range_valid(aobj, 0x10u, data, data_size)) return 0;
    void* fobj = NULL;
    memcpy(&fobj, (unsigned char*) aobj + 8u, sizeof(fobj));
    for (uint32_t guard = 0u; fobj != NULL && guard < 128u; ++guard) {
        if (!range_valid(fobj, 0x14u, data, data_size)) return 0;
        float value = 0.0f;
        if (!fobj_value_at_zero(fobj, data, data_size, &value)) return 0;
        const uint8_t type = ((unsigned char*) fobj)[0x0cu];
        if (type >= 1u && type <= 3u) rotation[type - 1u] = value;
        else if (type >= 5u && type <= 7u) translation[type - 5u] = value;
        else if (type >= 8u && type <= 10u) scale[type - 8u] = value;
        void* next = NULL;
        memcpy(&next, fobj, sizeof(next));
        fobj = next;
    }
    return 1;
}

static uint32_t be32(const unsigned char* p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
           (uint32_t) p[2] << 8 | p[3];
}

static uint16_t be16(const unsigned char* p)
{
    return (uint16_t) ((uint16_t) p[0] << 8u | p[1]);
}

static float be_float(const unsigned char* p)
{
    const uint32_t bits = be32(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static int load_scene_camera(const unsigned char* public_object,
                             const unsigned char* data, uint32_t data_size,
                             struct melee_vita_bringup_info* info)
{
    void* cameras = NULL;
    if (!range_valid(public_object, 8u, data, data_size)) return 0;
    memcpy(&cameras, public_object + 4u, sizeof(cameras));
    if (!range_valid(cameras, sizeof(void*), data, data_size)) return 0;

    void* camera = NULL;
    memcpy(&camera, cameras, sizeof(camera));
    if (!range_valid(camera, 0x38u, data, data_size)) return 0;
    const unsigned char* desc = camera;
    const uint16_t projection = be16(desc + 6u);
    if (projection != 1u) return 0;

    void* eye_object = NULL;
    void* interest_object = NULL;
    void* up_vector = NULL;
    memcpy(&eye_object, desc + 0x18u, sizeof(eye_object));
    memcpy(&interest_object, desc + 0x1cu, sizeof(interest_object));
    memcpy(&up_vector, desc + 0x24u, sizeof(up_vector));
    if (!range_valid(eye_object, 0x10u, data, data_size) ||
        !range_valid(interest_object, 0x10u, data, data_size))
        return 0;

    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        info->scene_camera_eye[axis] =
            be_float((const unsigned char*) eye_object + 4u + axis * 4u);
        info->scene_camera_interest[axis] =
            be_float((const unsigned char*) interest_object + 4u + axis * 4u);
    }
    if (range_valid(up_vector, 12u, data, data_size)) {
        for (uint32_t axis = 0u; axis < 3u; ++axis)
            info->scene_camera_up[axis] =
                be_float((const unsigned char*) up_vector + axis * 4u);
    } else {
        const float roll = be_float(desc + 0x20u);
        info->scene_camera_up[0] = -sinf(roll);
        info->scene_camera_up[1] = cosf(roll);
        info->scene_camera_up[2] = 0.0f;
    }
    for (uint32_t i = 0u; i < 4u; ++i)
        info->scene_camera_viewport[i] =
            (int16_t) be16(desc + 8u + i * 2u);
    info->scene_camera_fov = be_float(desc + 0x30u);
    info->scene_camera_aspect = be_float(desc + 0x34u);
    info->scene_camera_projection = (uint8_t) projection;
    info->scene_camera_valid =
        info->scene_camera_fov > 0.0f && info->scene_camera_aspect > 0.0f;
    return info->scene_camera_valid != 0u;
}

static int read_at(FILE* file, uint32_t offset, void* destination, size_t size)
{
    return fseek(file, (long) offset, SEEK_SET) == 0 &&
           fread(destination, 1, size, file) == size;
}

static int range_valid(const void* pointer, size_t size,
                       const unsigned char* data, uint32_t data_size)
{
    if (pointer == NULL) return size == 0u;
    const unsigned char* bytes = pointer;
    return bytes >= data && size <= data_size &&
           bytes <= data + data_size - size;
}

static unsigned char* joint_link(unsigned char* joint, uint32_t offset,
                                 const unsigned char* data,
                                 uint32_t data_size)
{
    if (!range_valid(joint, 0x40u, data, data_size)) return NULL;
    void* result = NULL;
    memcpy(&result, joint + offset, sizeof(result));
    return range_valid(result, result == NULL ? 0u : 0x40u, data, data_size)
        ? result : NULL;
}

static void matrix_identity(float m[12])
{
    memset(m, 0, sizeof(float) * 12u);
    m[0] = m[5] = m[10] = 1.0f;
}

static void matrix_concat(const float a[12], const float b[12], float out[12])
{
    float result[12];
    for (uint32_t row = 0; row < 3u; ++row) {
        for (uint32_t column = 0; column < 3u; ++column) {
            result[row * 4u + column] =
                a[row * 4u] * b[column] +
                a[row * 4u + 1u] * b[4u + column] +
                a[row * 4u + 2u] * b[8u + column];
        }
        result[row * 4u + 3u] =
            a[row * 4u] * b[3] + a[row * 4u + 1u] * b[7] +
            a[row * 4u + 2u] * b[11] + a[row * 4u + 3u];
    }
    memcpy(out, result, sizeof(result));
}

static void matrix_srt(float m[12], const float scale[3],
                       const float rotation[3], const float translation[3])
{
    const float sx = sinf(rotation[0]), cx = cosf(rotation[0]);
    const float sy = sinf(rotation[1]), cy = cosf(rotation[1]);
    const float sz = sinf(rotation[2]), cz = cosf(rotation[2]);
    m[0] = scale[0] * cz * cy;
    m[4] = scale[0] * sz * cy;
    m[8] = -scale[0] * sy;
    m[1] = scale[1] * (cz * sx * sy - cx * sz);
    m[5] = scale[1] * (sz * sx * sy + cx * cz);
    m[9] = scale[1] * cy * sx;
    m[2] = scale[2] * (cz * cx * sy + sx * sz);
    m[6] = scale[2] * (sz * cx * sy - sx * cz);
    m[10] = scale[2] * cy * cx;
    m[3] = translation[0];
    m[7] = translation[1];
    m[11] = translation[2];
}

static void transform(float* positions, uint32_t count, const float m[12])
{
    for (uint32_t i = 0; i < count; ++i) {
        const float x = positions[i * 3u];
        const float y = positions[i * 3u + 1u];
        const float z = positions[i * 3u + 2u];
        positions[i * 3u] = m[0] * x + m[1] * y + m[2] * z + m[3];
        positions[i * 3u + 1u] = m[4] * x + m[5] * y + m[6] * z + m[7];
        positions[i * 3u + 2u] = m[8] * x + m[9] * y + m[10] * z + m[11];
    }
}

static const struct joint_record* find_joint_record(
    const struct joint_record* records, uint32_t count,
    const unsigned char* joint)
{
    for (uint32_t i = 0u; i < count; ++i) {
        if (records[i].joint == joint) return &records[i];
    }
    return NULL;
}

/* Reproduce SetupEnvelopeModelMtx for the memory-card scene's skeleton-root
 * PObjs. GX matrix indices are PNMTX0, PNMTX1, ... encoded as 0, 3, ...;
 * each corresponding envelope list contains one or more joint/weight pairs. */
static int envelope_matrix(const unsigned char* lists, uint32_t matrix_slot,
                           const struct joint_record* records,
                           uint32_t record_count,
                           const unsigned char* data, uint32_t data_size,
                           float out[12], uint8_t* group_out)
{
    if (matrix_slot >= 10u ||
        !range_valid(lists + matrix_slot * sizeof(void*), sizeof(void*),
                     data, data_size))
        return 0;

    void* envelope_pointer = NULL;
    memcpy(&envelope_pointer, lists + matrix_slot * sizeof(void*),
           sizeof(envelope_pointer));
    unsigned char* envelope = envelope_pointer;
    if (!range_valid(envelope, 8u, data, data_size)) return 0;

    void* first_joint_pointer = NULL;
    memcpy(&first_joint_pointer, envelope, sizeof(first_joint_pointer));
    const struct joint_record* first = find_joint_record(
        records, record_count, first_joint_pointer);
    if (first == NULL) return 0;

    *group_out = first->group;
    const float first_weight = be_float(envelope + 4u);
    if (first_weight >= 1.0f - 1.1920929e-7f) {
        memcpy(out, first->world, sizeof(float) * 12u);
        return 1;
    }

    memset(out, 0, sizeof(float) * 12u);
    for (uint32_t guard = 0u; guard < 64u; ++guard, envelope += 8u) {
        if (!range_valid(envelope, 8u, data, data_size)) return 0;
        void* joint_pointer = NULL;
        memcpy(&joint_pointer, envelope, sizeof(joint_pointer));
        if (joint_pointer == NULL) return guard != 0u;
        const struct joint_record* record = find_joint_record(
            records, record_count, joint_pointer);
        if (record == NULL) return 0;
        *group_out |= record->group;

        void* bind_pointer = NULL;
        memcpy(&bind_pointer, (unsigned char*) joint_pointer + 0x38u,
               sizeof(bind_pointer));
        const unsigned char* bind = bind_pointer;
        if (!range_valid(bind, sizeof(float) * 12u, data, data_size)) return 0;
        float bind_matrix[12], weighted[12];
        for (uint32_t i = 0u; i < 12u; ++i)
            bind_matrix[i] = be_float(bind + i * 4u);
        matrix_concat(record->world, bind_matrix, weighted);
        const float weight = be_float(envelope + 4u);
        for (uint32_t i = 0u; i < 12u; ++i)
            out[i] += weighted[i] * weight;
    }
    return 0;
}

static int find_disc_file(FILE* file, const char* wanted,
                          uint32_t* offset_out, uint32_t* size_out,
                          uint32_t* fst_offset_out, uint32_t* fst_size_out,
                          uint32_t* entries_out)
{
    unsigned char header[12];
    if (!read_at(file, DISC_HEADER_FST_OFFSET, header, sizeof(header)))
        return 0;
    const uint32_t fst_offset = be32(header);
    const uint32_t fst_size = be32(header + 4u);
    unsigned char root[12];
    if (fst_size < 12u || !read_at(file, fst_offset, root, sizeof(root)) ||
        (be32(root) >> 24u) != 1u)
        return 0;
    const uint32_t entries = be32(root + 8u);
    const uint32_t strings = fst_offset + entries * 12u;
    if (entries == 0u || strings >= fst_offset + fst_size) return 0;
    for (uint32_t i = 1u; i < entries; ++i) {
        unsigned char entry[12];
        if (!read_at(file, fst_offset + i * 12u, entry, sizeof(entry)))
            return 0;
        const uint32_t type_name = be32(entry);
        if ((type_name >> 24u) != 0u) continue;
        const uint32_t name_offset = type_name & UINT32_C(0x00ffffff);
        if (strings + name_offset >= fst_offset + fst_size) continue;
        char name[96] = { 0 };
        if (fseek(file, (long) (strings + name_offset), SEEK_SET) != 0)
            return 0;
        for (uint32_t n = 0u; n + 1u < sizeof(name); ++n) {
            const int c = fgetc(file);
            if (c <= 0) break;
            name[n] = (char) c;
        }
        if (strcmp(name, wanted) == 0) {
            *offset_out = be32(entry + 4u);
            *size_out = be32(entry + 8u);
            *fst_offset_out = fst_offset;
            *fst_size_out = fst_size;
            *entries_out = entries;
            return 1;
        }
    }
    return 0;
}

static int relocate_archive(unsigned char* archive, uint32_t archive_size,
                            const char* wanted_public,
                            unsigned char** data_out, uint32_t* data_size_out,
                            void** public_out)
{
    if (archive_size < 0x20u || be32(archive) != archive_size) return 0;
    const uint32_t data_size = be32(archive + 4u);
    const uint32_t relocations = be32(archive + 8u);
    const uint32_t publics = be32(archive + 12u);
    const uint32_t externs = be32(archive + 16u);
    const uint64_t relocation_table = UINT64_C(0x20) + data_size;
    const uint64_t public_table = relocation_table + (uint64_t) relocations * 4u;
    const uint64_t extern_table = public_table + (uint64_t) publics * 8u;
    const uint64_t strings = extern_table + (uint64_t) externs * 8u;
    if (strings > archive_size) return 0;
    unsigned char* data = archive + 0x20u;
    for (uint32_t i = 0u; i < relocations; ++i) {
        const uint32_t slot = be32(archive + (uint32_t) relocation_table + i * 4u);
        if (data_size < 4u || slot > data_size - 4u) return 0;
        const uint32_t target_offset = be32(data + slot);
        if (target_offset >= data_size) return 0;
        void* target = data + target_offset;
        memcpy(data + slot, &target, sizeof(target));
    }
    *public_out = NULL;
    for (uint32_t i = 0u; i < publics; ++i) {
        const uint32_t entry = (uint32_t) public_table + i * 8u;
        const uint32_t object_offset = be32(archive + entry);
        const uint32_t name_offset = be32(archive + entry + 4u);
        if (object_offset >= data_size || strings + name_offset >= archive_size)
            return 0;
        const char* name = (const char*) archive + (uint32_t) strings + name_offset;
        if (strcmp(name, wanted_public) == 0)
            *public_out = data + object_offset;
    }
    *data_out = data;
    *data_size_out = data_size;
    return *public_out != NULL;
}

int melee_vita_load_scene_model(const char* disc_path,
                                const char* archive_name,
                                const char* public_name,
                                uint32_t model_index,
                                struct melee_vita_bringup_info* info)
{
    memset(info, 0, sizeof(*info));
    FILE* file = fopen(disc_path, "rb");
    if (file == NULL) return -1;
    if (!find_disc_file(file, archive_name, &info->archive_offset,
                        &info->archive_size, &info->fst_offset,
                        &info->fst_size, &info->fst_entries)) {
        fclose(file);
        return -2;
    }
    if (info->archive_size < 0x20u || info->archive_size > 2u * 1024u * 1024u) {
        fclose(file);
        return -3;
    }
    unsigned char* archive = malloc(info->archive_size);
    if (archive == NULL) {
        fclose(file);
        return -4;
    }
    if (!read_at(file, info->archive_offset, archive, info->archive_size)) {
        free(archive);
        fclose(file);
        return -5;
    }
    fclose(file);
    unsigned char* data = NULL;
    void* public_object = NULL;
    if (!relocate_archive(archive, info->archive_size, public_name, &data,
                          &info->archive_data_size, &public_object)) {
        free(archive);
        return -6;
    }
    strncpy(info->archive_name, archive_name, sizeof(info->archive_name) - 1u);
    strncpy(info->public_name, public_name, sizeof(info->public_name) - 1u);
    load_scene_camera(public_object, data, info->archive_data_size, info);

    void* models_pointer = NULL;
    memcpy(&models_pointer, public_object, sizeof(models_pointer));
    if (!range_valid(models_pointer, (model_index + 1u) * sizeof(void*), data,
                     info->archive_data_size)) {
        free(archive);
        return -7;
    }
    void* model = NULL;
    memcpy(&model, (unsigned char*) models_pointer + model_index * sizeof(void*),
           sizeof(model));
    if (!range_valid(model, 0x10u, data, info->archive_data_size)) {
        free(archive);
        return -8;
    }
    void* root_pointer = NULL;
    memcpy(&root_pointer, model, sizeof(root_pointer));
    if (!range_valid(root_pointer, 0x40u, data, info->archive_data_size)) {
        free(archive);
        return -9;
    }
    void* animation_array = NULL;
    void* root_animation = NULL;
    memcpy(&animation_array, (unsigned char*) model + 4u,
           sizeof(animation_array));
    if (animation_array != NULL) {
        if (!range_valid(animation_array, sizeof(void*), data,
                         info->archive_data_size)) {
            free(archive);
            return -9;
        }
        memcpy(&root_animation, animation_array, sizeof(root_animation));
        if (!range_valid(root_animation, root_animation == NULL ? 0u : 0x14u,
                         data, info->archive_data_size)) {
            free(archive);
            return -9;
        }
    }

    struct joint_entry stack[MAX_JOINTS];
    struct joint_record joint_records[MAX_JOINTS];
    struct polygon_entry polygons[MAX_POLYGONS];
    uint32_t stack_count = 1u, joint_record_count = 0u, polygon_count = 0u;
    stack[0].joint = root_pointer;
    stack[0].animation = root_animation;
    matrix_identity(stack[0].parent_world);
    stack[0].parent_hidden = 0u;
    stack[0].parent_group = 0u;

    /* gm_801AECC4 hides these two model-1 branches after loading NtMsgWin.
     * They are alternate dialog decorations, not part of the normal window.
     * Including them also pollutes the bounds used by the Vita 2D mapper. */
    unsigned char* hidden_branch_a = NULL;
    unsigned char* hidden_branch_b = NULL;
    unsigned char* line_adjust_joint = NULL;
    unsigned char* no_choice_adjust_joint = NULL;
    if (model_index == 1u) {
        unsigned char* root_child = joint_link(
            root_pointer, 8u, data, info->archive_data_size);
        unsigned char* root_grandchild = joint_link(
            root_child, 8u, data, info->archive_data_size);
        unsigned char* message_branch = joint_link(
            root_grandchild, 0x0cu, data, info->archive_data_size);
        unsigned char* message_child = joint_link(
            message_branch, 8u, data, info->archive_data_size);
        hidden_branch_a = joint_link(
            message_child, 0x0cu, data, info->archive_data_size);
        hidden_branch_b = joint_link(
            message_branch, 0x0cu, data, info->archive_data_size);
        unsigned char* line_parent = joint_link(
            joint_link(joint_link(root_pointer, 8u, data,
                                  info->archive_data_size),
                       8u, data, info->archive_data_size),
            8u, data, info->archive_data_size);
        line_adjust_joint = joint_link(
            line_parent, 0x0cu, data, info->archive_data_size);
        no_choice_adjust_joint = joint_link(
            line_adjust_joint, 8u, data, info->archive_data_size);
    }
    while (stack_count != 0u) {
        const struct joint_entry entry = stack[--stack_count];
        unsigned char* joint = entry.joint;
        if (!range_valid(joint, 0x40u, data, info->archive_data_size)) {
            free(archive);
            return -10;
        }
        ++info->joint_count;
        void* child = NULL;
        void* next = NULL;
        void* animation_child = NULL;
        void* animation_next = NULL;
        void* dobj_pointer = NULL;
        memcpy(&child, joint + 8u, sizeof(child));
        memcpy(&next, joint + 0x0cu, sizeof(next));
        memcpy(&dobj_pointer, joint + 0x10u, sizeof(dobj_pointer));
        if (entry.animation != NULL) {
            memcpy(&animation_child, entry.animation, sizeof(animation_child));
            memcpy(&animation_next, entry.animation + 4u,
                   sizeof(animation_next));
            if (!range_valid(animation_child,
                             animation_child == NULL ? 0u : 0x14u,
                             data, info->archive_data_size) ||
                !range_valid(animation_next,
                             animation_next == NULL ? 0u : 0x14u,
                             data, info->archive_data_size)) {
                free(archive);
                return -10;
            }
        }
        float rotation[3], scale[3], translation[3];
        for (uint32_t axis = 0u; axis < 3u; ++axis) {
            rotation[axis] = be_float(joint + 0x14u + axis * 4u);
            scale[axis] = be_float(joint + 0x20u + axis * 4u);
            translation[axis] = be_float(joint + 0x2cu + axis * 4u);
        }
        if (!apply_joint_animation(entry.animation, data,
                                   info->archive_data_size, rotation, scale,
                                   translation)) {
            free(archive);
            return -33;
        }
        const uint8_t hidden = entry.parent_hidden ||
            joint == hidden_branch_a || joint == hidden_branch_b;
        uint8_t group = entry.parent_group;
        if (joint == line_adjust_joint) group |= 1u;
        if (joint == no_choice_adjust_joint) group |= 2u;

        float local[12], world[12];
        matrix_srt(local, scale, rotation, translation);
        matrix_concat(entry.parent_world, local, world);
        if (joint_record_count == MAX_JOINTS) {
            free(archive);
            return -10;
        }
        joint_records[joint_record_count].joint = joint;
        memcpy(joint_records[joint_record_count].world, world, sizeof(world));
        joint_records[joint_record_count].group = group;
        ++joint_record_count;
        /* Model 1's first child is a full-screen translucent black shade.
         * The native frontend already clears to black; including this quad in
         * the layer bounds makes the actual message window appear tiny. */
        const uint8_t fullscreen_shade =
            model_index == 1u && joint == joint_link(
                root_pointer, 8u, data, info->archive_data_size);
        unsigned char* dobj = hidden || fullscreen_shade
            ? NULL : dobj_pointer;
        for (uint32_t guard = 0u; dobj != NULL && guard < 256u; ++guard) {
            if (!range_valid(dobj, 0x10u, data, info->archive_data_size)) {
                free(archive);
                return -11;
            }
            ++info->display_object_count;
            void* next_dobj = NULL;
            void* material = NULL;
            void* polygon = NULL;
            memcpy(&next_dobj, dobj + 4u, sizeof(next_dobj));
            memcpy(&material, dobj + 8u, sizeof(material));
            memcpy(&polygon, dobj + 0x0cu, sizeof(polygon));
            uint32_t image_offset = UINT32_MAX;
            uint32_t material_color = UINT32_C(0xffffffff);
            float texture_scale[2] = { 1.0f, 1.0f };
            float texture_translate[2] = { 0.0f, 0.0f };
            uint8_t texture_wrap[2] = { 0u, 0u };
            if (material != NULL &&
                range_valid(material, 0x18u, data, info->archive_data_size)) {
                ++info->material_count;
                void* material_desc = NULL;
                memcpy(&material_desc, (unsigned char*) material + 0x0cu,
                       sizeof(material_desc));
                if (material_desc != NULL &&
                    range_valid(material_desc, 0x14u, data,
                                info->archive_data_size)) {
                    const unsigned char* desc = material_desc;
                    float alpha = be_float(desc + 0x0cu);
                    if (alpha < 0.0f) alpha = 0.0f;
                    if (alpha > 1.0f) alpha = 1.0f;
                    material_color = (uint32_t) desc[4] |
                        (uint32_t) desc[5] << 8u |
                        (uint32_t) desc[6] << 16u |
                        (uint32_t) (alpha * 255.0f + 0.5f) << 24u;
                }
                void* tobj_pointer = NULL;
                memcpy(&tobj_pointer, (unsigned char*) material + 8u,
                       sizeof(tobj_pointer));
                if (tobj_pointer != NULL &&
                    range_valid(tobj_pointer, 0x5cu, data,
                                info->archive_data_size)) {
                    unsigned char* tobj = tobj_pointer;
                    ++info->texture_count;
                    const float source_scale[2] = {
                        be_float(tobj + 0x1cu), be_float(tobj + 0x20u),
                    };
                    const float source_translate[2] = {
                        be_float(tobj + 0x28u), be_float(tobj + 0x2cu),
                    };
                    texture_wrap[0] = (uint8_t) be32(tobj + 0x34u);
                    texture_wrap[1] = (uint8_t) be32(tobj + 0x38u);
                    const uint8_t repeat[2] = {
                        tobj[0x3cu] == 0u ? 1u : tobj[0x3cu],
                        tobj[0x3du] == 0u ? 1u : tobj[0x3du],
                    };
                    for (uint32_t axis = 0u; axis < 2u; ++axis) {
                        texture_scale[axis] = fabsf(source_scale[axis]) <
                                0.000001f
                            ? 0.0f
                            : (float) repeat[axis] / source_scale[axis];
                        texture_translate[axis] =
                            -source_translate[axis] * texture_scale[axis];
                    }
                    if (texture_wrap[1] == 2u &&
                        fabsf(texture_scale[1]) >= 0.000001f)
                        texture_translate[1] -= 1.0f;
                    void* image = NULL;
                    memcpy(&image, tobj + 0x4cu, sizeof(image));
                    if (image != NULL &&
                        range_valid(image, 0x18u, data,
                                    info->archive_data_size)) {
                        image_offset = (uint32_t) ((unsigned char*) image - data);
                        ++info->image_count;
                    }
                }
            }
            for (uint32_t guard_p = 0u; polygon != NULL && guard_p < 256u;
                 ++guard_p) {
                if (!range_valid(polygon, 0x18u, data, info->archive_data_size) ||
                    polygon_count == MAX_POLYGONS) {
                    free(archive);
                    return -12;
                }
                struct polygon_entry* out = &polygons[polygon_count++];
                out->pobj = polygon;
                memcpy(out->world, world, sizeof(world));
                out->image_offset = image_offset;
                out->color = material_color;
                out->group = group;
                memcpy(out->texture_scale, texture_scale, sizeof(texture_scale));
                memcpy(out->texture_translate, texture_translate,
                       sizeof(texture_translate));
                memcpy(out->texture_wrap, texture_wrap, sizeof(texture_wrap));
                ++info->polygon_object_count;
                void* next_polygon = NULL;
                memcpy(&next_polygon, (unsigned char*) polygon + 4u,
                       sizeof(next_polygon));
                polygon = next_polygon;
            }
            dobj = next_dobj;
        }
        if (next != NULL) {
            if (stack_count == MAX_JOINTS) {
                free(archive);
                return -13;
            }
            stack[stack_count].joint = next;
            stack[stack_count].animation = animation_next;
            memcpy(stack[stack_count].parent_world, entry.parent_world,
                   sizeof(entry.parent_world));
            stack[stack_count].parent_hidden = entry.parent_hidden;
            stack[stack_count].parent_group = entry.parent_group;
            ++stack_count;
        }
        if (child != NULL) {
            if (stack_count == MAX_JOINTS) {
                free(archive);
                return -13;
            }
            stack[stack_count].joint = child;
            stack[stack_count].animation = animation_child;
            memcpy(stack[stack_count].parent_world, world, sizeof(world));
            stack[stack_count].parent_hidden = hidden;
            stack[stack_count].parent_group = group;
            ++stack_count;
        }
    }

    for (uint32_t p = 0u; p < polygon_count; ++p) {
        const uint32_t first = info->mesh_vertex_count;
        uint32_t extracted = 0u;
        const int result = melee_vita_gx_extract_positions(
            polygons[p].pobj, data, info->archive_data_size,
            info->mesh_positions + first * 3u,
            info->mesh_texture_coordinates + first * 2u,
            info->mesh_matrix_indices + first,
            MELEE_VITA_MESH_VERTEX_CAPACITY - first, &extracted);
        if (result != 0 && result != -7) {
            free(archive);
            return -20 + result;
        }
        for (uint32_t i = 0u; i < extracted; ++i) {
            info->mesh_image_offsets[first + i] = polygons[p].image_offset;
            info->mesh_colors[first + i] = polygons[p].color;
            info->mesh_scene_groups[first + i] = polygons[p].group;
            info->mesh_cull_modes[first + i] =
                (uint8_t) (be16(polygons[p].pobj + 0x0cu) >> 14u);
            float* uv = info->mesh_texture_coordinates + (first + i) * 2u;
            const uint8_t bake_mirrored_repeat =
                polygons[p].texture_wrap[0] == 2u &&
                polygons[p].texture_wrap[1] == 2u &&
                fabsf(polygons[p].texture_scale[0] - 2.0f) < 0.000001f &&
                fabsf(polygons[p].texture_scale[1] - 2.0f) < 0.000001f &&
                fabsf(polygons[p].texture_translate[0]) < 0.000001f &&
                fabsf(polygons[p].texture_translate[1] + 1.0f) < 0.000001f;
            info->mesh_texture_bake_modes[first + i] =
                bake_mirrored_repeat;
            if (bake_mirrored_repeat) {
                /* Mirror wrap is non-linear at each repeat boundary. Folding
                 * only the triangle vertices makes a triangle spanning the
                 * boundary interpolate through the wrong part of the image.
                 * Keep the authored UVs and let the atlas bake this common
                 * 2x2 mirrored layout into the texture itself. */
                uv[0] = wrap_texture_coordinate(uv[0], 0u);
                uv[1] = wrap_texture_coordinate(uv[1], 0u);
            } else {
                uv[0] = wrap_texture_coordinate(
                    uv[0] * polygons[p].texture_scale[0] +
                        polygons[p].texture_translate[0],
                    polygons[p].texture_wrap[0]);
                uv[1] = wrap_texture_coordinate(
                    uv[1] * polygons[p].texture_scale[1] +
                        polygons[p].texture_translate[1],
                    polygons[p].texture_wrap[1]);
            }
        }
        const uint16_t pobj_flags = be16(polygons[p].pobj + 0x0cu);
        const uint16_t pobj_type = pobj_flags & UINT16_C(0x3000);
        void* binding = NULL;
        memcpy(&binding, polygons[p].pobj + 0x14u, sizeof(binding));
        if (pobj_type == 0u && binding != NULL) {
            const float* shared_world = NULL;
            for (uint32_t record = 0u; record < joint_record_count; ++record) {
                if (joint_records[record].joint == binding) {
                    shared_world = joint_records[record].world;
                    break;
                }
            }
            if (shared_world == NULL) {
                free(archive);
                return -31;
            }
            for (uint32_t i = 0u; i < extracted; ++i) {
                const uint8_t matrix_index =
                    info->mesh_matrix_indices[first + i];
                if (matrix_index != 0u && matrix_index != 3u) {
                    free(archive);
                    return -32;
                }
                transform(info->mesh_positions + (first + i) * 3u, 1u,
                          matrix_index == 0u ? polygons[p].world
                                             : shared_world);
            }
            ++info->mesh_shared_pobjs;
            info->mesh_skinned_vertices += extracted;
        } else if (pobj_type == UINT16_C(0x2000) && binding != NULL) {
            const unsigned char* envelope_lists = binding;
            for (uint32_t i = 0u; i < extracted; ++i) {
                const uint8_t matrix_index =
                    info->mesh_matrix_indices[first + i];
                if (matrix_index % 3u != 0u) {
                    free(archive);
                    return -34;
                }
                float envelope_world[12];
                uint8_t envelope_group = 0u;
                if (!envelope_matrix(envelope_lists, matrix_index / 3u,
                                     joint_records, joint_record_count,
                                     data, info->archive_data_size,
                                     envelope_world, &envelope_group)) {
                    free(archive);
                    return -35;
                }
                transform(info->mesh_positions + (first + i) * 3u, 1u,
                          envelope_world);
                info->mesh_scene_groups[first + i] |= envelope_group;
            }
            ++info->mesh_envelope_pobjs;
            info->mesh_skinned_vertices += extracted;
        } else {
            transform(info->mesh_positions + first * 3u, extracted,
                      polygons[p].world);
            if (pobj_type == UINT16_C(0x2000))
                ++info->mesh_envelope_pobjs;
            else
                ++info->mesh_rigid_pobjs;
        }
        info->mesh_vertex_count += extracted;
        if (result == -7) {
            info->mesh_truncated = 1u;
            break;
        }
    }
    free(archive);
    return info->mesh_vertex_count == 0u ? -30 : 0;
}
