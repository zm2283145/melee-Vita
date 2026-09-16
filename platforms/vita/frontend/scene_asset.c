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
    float parent_world[12];
    uint8_t parent_hidden;
};

struct joint_record {
    unsigned char* joint;
    float world[12];
};

struct polygon_entry {
    unsigned char* pobj;
    float world[12];
    uint32_t image_offset;
    float texture_scale[2];
    float texture_translate[2];
    uint32_t color;
};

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

    struct joint_entry stack[MAX_JOINTS];
    struct joint_record joint_records[MAX_JOINTS];
    struct polygon_entry polygons[MAX_POLYGONS];
    uint32_t stack_count = 1u, joint_record_count = 0u, polygon_count = 0u;
    stack[0].joint = root_pointer;
    matrix_identity(stack[0].parent_world);
    stack[0].parent_hidden = 0u;

    /* gm_801AECC4 hides these two model-1 branches after loading NtMsgWin.
     * They are alternate dialog decorations, not part of the normal window.
     * Including them also pollutes the bounds used by the Vita 2D mapper. */
    unsigned char* hidden_branch_a = NULL;
    unsigned char* hidden_branch_b = NULL;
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
        void* dobj_pointer = NULL;
        memcpy(&child, joint + 8u, sizeof(child));
        memcpy(&next, joint + 0x0cu, sizeof(next));
        memcpy(&dobj_pointer, joint + 0x10u, sizeof(dobj_pointer));
        float rotation[3], scale[3], translation[3];
        for (uint32_t axis = 0u; axis < 3u; ++axis) {
            rotation[axis] = be_float(joint + 0x14u + axis * 4u);
            scale[axis] = be_float(joint + 0x20u + axis * 4u);
            translation[axis] = be_float(joint + 0x2cu + axis * 4u);
        }
        float local[12], world[12];
        matrix_srt(local, scale, rotation, translation);
        matrix_concat(entry.parent_world, local, world);
        if (joint_record_count == MAX_JOINTS) {
            free(archive);
            return -10;
        }
        joint_records[joint_record_count].joint = joint;
        memcpy(joint_records[joint_record_count].world, world, sizeof(world));
        ++joint_record_count;

        const uint8_t hidden = entry.parent_hidden ||
            joint == hidden_branch_a || joint == hidden_branch_b;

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
                    texture_scale[0] = be_float(tobj + 0x1cu);
                    texture_scale[1] = be_float(tobj + 0x20u);
                    texture_translate[0] = be_float(tobj + 0x28u);
                    texture_translate[1] = be_float(tobj + 0x2cu);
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
                memcpy(out->texture_scale, texture_scale, sizeof(texture_scale));
                memcpy(out->texture_translate, texture_translate,
                       sizeof(texture_translate));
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
            memcpy(stack[stack_count].parent_world, entry.parent_world,
                   sizeof(entry.parent_world));
            stack[stack_count].parent_hidden = entry.parent_hidden;
            ++stack_count;
        }
        if (child != NULL) {
            if (stack_count == MAX_JOINTS) {
                free(archive);
                return -13;
            }
            stack[stack_count].joint = child;
            memcpy(stack[stack_count].parent_world, world, sizeof(world));
            stack[stack_count].parent_hidden = hidden;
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
            info->mesh_cull_modes[first + i] =
                (uint8_t) (be16(polygons[p].pobj + 0x0cu) >> 14u);
            float* uv = info->mesh_texture_coordinates + (first + i) * 2u;
            uv[0] = uv[0] * polygons[p].texture_scale[0] +
                    polygons[p].texture_translate[0];
            uv[1] = uv[1] * polygons[p].texture_scale[1] +
                    polygons[p].texture_translate[1];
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
