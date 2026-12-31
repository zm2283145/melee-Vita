#include "gx_decoder.h"

#include <stddef.h>
#include <string.h>

#define GX_VA_POS 9u
#define GX_VA_NRM 10u
#define GX_VA_CLR0 11u
#define GX_VA_CLR1 12u
#define GX_VA_TEX0 13u
#define GX_VA_NBT 25u
#define GX_VA_NULL 0xffu
#define GX_NONE 0u
#define GX_DIRECT 1u
#define GX_INDEX8 2u
#define GX_INDEX16 3u

static uint16_t be16(const unsigned char* p)
{
    return (uint16_t) ((uint16_t) p[0] << 8 | p[1]);
}

static uint32_t be32(const unsigned char* p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
           (uint32_t) p[2] << 8 | p[3];
}

static int in_archive(const void* pointer, size_t size,
                      const unsigned char* data, uint32_t data_size)
{
    if (pointer == NULL) return size == 0;
    const unsigned char* bytes = pointer;
    return bytes >= data && size <= data_size &&
           bytes <= data + data_size - size;
}

static uint32_t index_count(uint32_t attr, uint32_t component_count)
{
    return (attr == GX_VA_NRM || attr == GX_VA_NBT) &&
                   component_count == 2u ? 3u : 1u;
}

static uint32_t direct_size(uint32_t attr, uint32_t component_count,
                            uint32_t component_type)
{
    if (attr <= 8u) return 1u;
    if (attr == GX_VA_CLR0 || attr == GX_VA_CLR1) {
        if (component_type == 0u || component_type == 3u) return 2u;
        if (component_type == 1u || component_type == 4u) return 3u;
        return 4u;
    }
    uint32_t components;
    if (attr == GX_VA_POS) components = component_count == 0u ? 2u : 3u;
    else if (attr == GX_VA_NRM || attr == GX_VA_NBT)
        components = component_count == 0u ? 3u : 9u;
    else components = component_count == 0u ? 1u : 2u;
    const uint32_t element = component_type <= 1u ? 1u :
                             component_type <= 3u ? 2u : 4u;
    return components * element;
}

int melee_vita_gx_decode(const unsigned char* pobj,
                         const unsigned char* archive_data,
                         uint32_t archive_size,
                         struct melee_vita_gx_stats* stats)
{
    void* descriptors_ptr = NULL;
    void* display_ptr = NULL;
    memcpy(&descriptors_ptr, pobj + 8u, sizeof(descriptors_ptr));
    memcpy(&display_ptr, pobj + 0x10u, sizeof(display_ptr));
    const uint32_t display_size = (uint32_t) be16(pobj + 0x0eu) << 5;
    if (!in_archive(display_ptr, display_size, archive_data, archive_size) ||
        !in_archive(descriptors_ptr, 0x18u, archive_data, archive_size))
        return -1;

    const unsigned char* descriptors = descriptors_ptr;
    uint32_t descriptor_count = 0;
    uint32_t vertex_size = 0;
    for (; descriptor_count < 26u; ++descriptor_count) {
        const unsigned char* desc = descriptors + descriptor_count * 0x18u;
        if (!in_archive(desc, 0x18u, archive_data, archive_size)) return -2;
        const uint32_t attr = be32(desc);
        if (attr == GX_VA_NULL) break;
        const uint32_t type = be32(desc + 4u);
        const uint32_t component_count = be32(desc + 8u);
        const uint32_t component_type = be32(desc + 0x0cu);
        if (type > GX_INDEX16) return -3;
        if (type == GX_DIRECT) {
            vertex_size += direct_size(attr, component_count, component_type);
            ++stats->direct_attributes;
        } else if (type == GX_INDEX8 || type == GX_INDEX16) {
            vertex_size += (type == GX_INDEX8 ? 1u : 2u) *
                           index_count(attr, component_count);
            ++stats->indexed_attributes;
            ++stats->vertex_arrays;
        }
    }
    if (descriptor_count == 26u || vertex_size == 0u) return -4;

    const unsigned char* display = display_ptr;
    uint32_t cursor = 0;
    while (cursor < display_size) {
        const uint8_t command = display[cursor];
        if (command == 0u) break;
        const uint8_t primitive = command & 0xf8u;
        if (primitive < 0x80u || primitive > 0xb8u ||
            cursor + 3u > display_size) return -5;
        const uint32_t count = be16(display + cursor + 1u);
        cursor += 3u;
        if (count > (display_size - cursor) / vertex_size) return -6;
        ++stats->batches;
        stats->vertices += count;
        if (primitive == 0x80u) stats->triangles += count / 4u * 2u;
        else if (primitive == 0x90u) stats->triangles += count / 3u;
        else if (primitive == 0x98u || primitive == 0xa0u)
            stats->triangles += count >= 3u ? count - 2u : 0u;

        for (uint32_t vertex = 0; vertex < count; ++vertex) {
            for (uint32_t i = 0; i < descriptor_count; ++i) {
                const unsigned char* desc = descriptors + i * 0x18u;
                const uint32_t attr = be32(desc);
                const uint32_t type = be32(desc + 4u);
                const uint32_t component_count = be32(desc + 8u);
                const uint32_t component_type = be32(desc + 0x0cu);
                if (type == GX_NONE) continue;
                if (type == GX_DIRECT) {
                    cursor += direct_size(attr, component_count, component_type);
                    continue;
                }
                void* array = NULL;
                memcpy(&array, desc + 0x14u, sizeof(array));
                const uint32_t stride = be16(desc + 0x12u);
                if (array == NULL || stride == 0u) return -7;
                const uint32_t indices = index_count(attr, component_count);
                for (uint32_t j = 0; j < indices; ++j) {
                    const uint32_t index = type == GX_INDEX8
                        ? display[cursor++] : be16(display + cursor);
                    if (type == GX_INDEX16) cursor += 2u;
                    if (index > stats->max_index) stats->max_index = index;
                    const uint64_t needed = (uint64_t) (index + 1u) * stride;
                    if (needed > UINT32_MAX ||
                        !in_archive(array, (uint32_t) needed, archive_data,
                                    archive_size)) return -8;
                }
            }
        }
    }
    return 0;
}

static float position_component(const unsigned char* p, uint32_t type,
                                uint32_t fraction)
{
    float value;
    if (type == 0u) value = p[0];
    else if (type == 1u) value = (int8_t) p[0];
    else if (type == 2u) value = be16(p);
    else if (type == 3u) value = (int16_t) be16(p);
    else {
        const uint32_t bits = be32(p);
        memcpy(&value, &bits, sizeof(value));
        return value;
    }
    return value / (float) (UINT32_C(1) << fraction);
}

int melee_vita_gx_extract_positions(const unsigned char* pobj,
                                    const unsigned char* archive_data,
                                    uint32_t archive_size, float* positions,
                                    float* texture_coordinates,
                                    uint8_t* position_matrix_indices,
                                    uint32_t capacity, uint32_t* count)
{
    return melee_vita_gx_extract_mesh(
        pobj, archive_data, archive_size, positions, texture_coordinates,
        position_matrix_indices, NULL, capacity, count);
}

static uint32_t descriptor32(const unsigned char* p, int native);
static uint16_t descriptor16(const unsigned char* p, int native);

static const unsigned char* attribute(const unsigned char* pobj, const unsigned char* archive_data,
                                      uint32_t archive_size, uint32_t target, uint32_t* offset, int native)
{
    const unsigned char* d;
    memcpy(&d, pobj + 8, sizeof(d));
    *offset = 0;
    for (unsigned i = 0; i < 26; ++i, d += 24) {
        if (!in_archive(d, 24, archive_data, archive_size)) return NULL;
        uint32_t attr = descriptor32(d, native), type = descriptor32(d + 4, native);
        uint32_t comp = descriptor32(d + 8, native), fmt = descriptor32(d + 12, native);
        if (attr == GX_VA_NULL || type > GX_INDEX16) return NULL;
        if (type == GX_NONE) continue;
        if (attr == target || (target == GX_VA_NRM && attr == GX_VA_NBT)) return d;
        if (type == GX_DIRECT) *offset += direct_size(attr, comp, fmt);
        if (type == GX_INDEX8 || type == GX_INDEX16)
            *offset += (type == GX_INDEX8 ? 1u : 2u) * index_count(attr, comp);
    }
    return NULL;
}

int melee_vita_gx_texture_slots(const unsigned char* pobj, const unsigned char* data,
                                uint32_t size, const unsigned char** records,
                                uint32_t count, uint8_t* slots, int native)
{
    uint32_t offset;
    const unsigned char* d = attribute(pobj, data, size, 1, &offset, native);
    if (!d) return 0;
    if (descriptor32(d + 4, native) != GX_DIRECT) return -1;
    for (uint32_t i = 0; i < count; ++i) {
        if (!in_archive(records[i], offset + 1, data, size)) return -2;
        unsigned id = records[i][offset];
        // HSD stores either a position matrix or the corresponding TEXMTX row.
        if (id >= 60 || id % 3) return -3;
        slots[i] = (id % 30) / 3;
    }
    return 1;
}

int melee_vita_gx_basis(const unsigned char* pobj, const unsigned char* data,
                        uint32_t size, const unsigned char** records,
                        uint32_t count, struct melee_vita_basis* out, int native)
{
    uint32_t offset;
    const unsigned char* d = attribute(pobj, data, size, GX_VA_NRM, &offset, native);
    if (!d) return -1;
    unsigned type = descriptor32(d + 4, native), comp = descriptor32(d + 8, native);
    unsigned fmt = descriptor32(d + 12, native);
    if (comp > 2 || (fmt != 1 && fmt != 3 && fmt != 4)) return -2;
    unsigned width = type == GX_INDEX8 ? 1 : 2;
    unsigned indices = index_count(GX_VA_NRM, comp);
    unsigned bytes = type == GX_DIRECT ? direct_size(GX_VA_NRM, comp, fmt) : width * indices;
    unsigned step = fmt == 1 ? 1 : fmt == 3 ? 2 : 4;
    unsigned vectors = comp ? 3 : 1;
    unsigned stride = descriptor16(d + 18, native);
    const unsigned char* array;
    memcpy(&array, d + 20, sizeof(array));
    if (type != GX_DIRECT && stride < vectors / indices * 3 * step) return -3;
    for (uint32_t v = 0; v < count; ++v) {
        if (!in_archive(records[v], offset + bytes, data, size)) return -4;
        const unsigned char* encoded = records[v] + offset;
        float* dst[] = {out[v].normal, out[v].binormal, out[v].tangent};
        for (unsigned j = 0; j < vectors; ++j) {
            const unsigned char* src = encoded;
            if (type != GX_DIRECT) {
                // Packed NBT shares one index; NBT3 indexes three XYZ records.
                const unsigned char* p = encoded + (indices == 3 ? j * width : 0);
                unsigned index = width == 1 ? *p : be16(p);
                if (!in_archive(array, (index + 1) * stride, data, size)) return -5;
                src = array + index * stride;
            }
            if (type == GX_DIRECT || indices == 1) src += j * 3 * step;
            for (unsigned c = 0; c < 3; ++c)
                dst[j][c] = position_component(src + c * step, fmt, fmt == 1 ? 6 : 14);
        }
    }
    return vectors;
}

int melee_vita_gx_tex1(const unsigned char* pobj, const unsigned char* archive_data,
                       uint32_t archive_size, const unsigned char** records,
                       uint32_t count, float (*uv)[2], int native)
{
    return melee_vita_gx_indexed_uv(pobj, archive_data, archive_size, records, count, 1, uv, native);
}

int melee_vita_gx_indexed_uv(const unsigned char* pobj, const unsigned char* archive_data,
                             uint32_t archive_size, const unsigned char** records,
                             uint32_t count, unsigned channel, float (*uv)[2], int native)
{
    if (channel >= 8) return -1;
    uint32_t offset;
    const unsigned char* d = attribute(pobj, archive_data, archive_size, GX_VA_TEX0 + channel, &offset, native);
    if (!d || descriptor32(d + 8, native) != 1) return -1;
    unsigned type = descriptor32(d + 4, native), fmt = descriptor32(d + 12, native);
    if ((type != GX_INDEX8 && type != GX_INDEX16) || fmt > 4) return -1;
    unsigned step = fmt <= 1 ? 1 : fmt <= 3 ? 2 : 4;
    const unsigned char* array;
    memcpy(&array, d + 20, sizeof(array));
    uint32_t stride = descriptor16(d + 18, native);
    if (stride < 2 * step || d[16] > 31) return -2;
    for (unsigned j = 0; j < count; ++j) {
        if (!in_archive(records[j], offset + (type == GX_INDEX8 ? 1 : 2),
                        archive_data, archive_size)) return -3;
        uint32_t index = type == GX_INDEX8 ? records[j][offset] : be16(records[j] + offset);
        if (!in_archive(array, (index + 1) * stride, archive_data, archive_size)) return -3;
        const unsigned char* p = array + index * stride;
        uv[j][0] = position_component(p, fmt, d[16]);
        uv[j][1] = position_component(p + step, fmt, d[16]);
    }
    return 0;
}

int melee_vita_gx_direct_colors(const unsigned char* pobj, const unsigned char* archive_data,
                                uint32_t archive_size, const unsigned char** records,
                                uint32_t count, uint32_t* colors, int native)
{
    uint32_t offset;
    const unsigned char* d = attribute(pobj, archive_data, archive_size, GX_VA_CLR0, &offset, native);
    if (!d) return 0;
    uint32_t type = descriptor32(d + 4, native), fmt = descriptor32(d + 12, native);
    uint32_t stride = descriptor16(d + 18, native);
    if (fmt != 0 && fmt != 3 && fmt != 4 && fmt != 5) return -2;
    unsigned bytes = direct_size(GX_VA_CLR0, descriptor32(d + 8, native), fmt);
    const unsigned char* array = NULL;
    if (type != GX_DIRECT) {
        if (stride < bytes) return -2;
        memcpy(&array, d + 20, sizeof(array));
        if (!array) return -2;
    }
    unsigned width = type == GX_DIRECT ? bytes : type == GX_INDEX8 ? 1 : 2;
    for (unsigned j = 0; j < count; ++j) {
        if (!in_archive(records[j], offset + width, archive_data, archive_size)) return -3;
        const unsigned char* p = records[j] + offset;
        if (array) {
            unsigned index = type == GX_INDEX8 ? *p : be16(p);
            if (!in_archive(array, index * stride + bytes, archive_data, archive_size)) return -3;
            p = array + index * stride;
        }
        unsigned v = be16(p);
        if (fmt == 0) {
            unsigned r = v >> 11, g = (v >> 5) & 63, b = v & 31;
            colors[j] = (r << 3 | r >> 2) | (g << 2 | g >> 4) << 8 |
                        (b << 3 | b >> 2) << 16 | 0xff000000u;
        } else if (fmt == 3) {
            colors[j] = ((v >> 12) | (v & 0xf00) | (v & 0xf0) << 12 | (v & 15) << 24) * 17u;
        } else if (fmt == 4) {
            v = (v << 8) | p[2];
            colors[j] = 0;
            for (unsigned k = 0; k < 4; ++k) {
                unsigned c = (v >> (18 - 6*k)) & 63;
                colors[j] |= ((c << 2) | (c >> 4)) << (8*k);
            }
        } else {
            memcpy(&colors[j], p, 4);
        }
    }
    return 1;
}

// Stock HSD descriptors are already native, but vertex arrays and display lists
// remain in disc order.
static uint32_t descriptor32(const unsigned char* p, int native)
{
    uint32_t value;
    if (!native) return be32(p);
    memcpy(&value, p, sizeof(value));
    return value;
}

static uint16_t descriptor16(const unsigned char* p, int native)
{
    uint16_t value;
    if (!native) return be16(p);
    memcpy(&value, p, sizeof(value));
    return value;
}

enum vertex_channel { Mesh, Tex1, Normals };

static int extract_vertices(const unsigned char* pobj,
                               const unsigned char* archive_data,
                               uint32_t archive_size, float* positions,
                               float* texture_coordinates,
                               uint8_t* position_matrix_indices,
                               const unsigned char** records,
                               uint32_t capacity, uint32_t* count, int points, int native,
                               enum vertex_channel channel)
{
    void* descriptors_ptr = NULL;
    void* display_ptr = NULL;
    memcpy(&descriptors_ptr, pobj + 8u, sizeof(descriptors_ptr));
    memcpy(&display_ptr, pobj + 0x10u, sizeof(display_ptr));
    const uint32_t display_size = (uint32_t) descriptor16(pobj + 0x0eu, native) << 5;
    if (!in_archive(display_ptr, display_size, archive_data, archive_size))
        return -1;
    const unsigned char* descriptors = descriptors_ptr;
    uint32_t vertex_size = 0, position_offset = 0, position_type = 0;
    uint32_t position_components = 0, position_component_type = 0;
    uint32_t position_fraction = 0, position_stride = 0;
    uint32_t matrix_offset = 0, matrix_type = GX_NONE;
    uint32_t texture_offset = 0, texture_type = GX_NONE;
    uint32_t texture_components = 0, texture_component_type = 0;
    uint32_t texture_fraction = 0, texture_stride = 0;
    void* position_array = NULL;
    void* texture_array = NULL;
    int found_position = 0;
    for (uint32_t i = 0; i < 26u; ++i) {
        const unsigned char* d = descriptors + i * 0x18u;
        if (!in_archive(d, 0x18u, archive_data, archive_size)) return -2;
        const uint32_t attr = descriptor32(d, native);
        if (attr == GX_VA_NULL) break;
        const uint32_t type = descriptor32(d + 4u, native);
        const uint32_t comp = descriptor32(d + 8u, native);
        const uint32_t ctype = descriptor32(d + 0x0cu, native);
        uint32_t size = 0;
        if (type == GX_DIRECT) size = direct_size(attr, comp, ctype);
        else if (type == GX_INDEX8 || type == GX_INDEX16)
            size = (type == GX_INDEX8 ? 1u : 2u) * index_count(attr, comp);
        if (channel == Normals ? (attr == GX_VA_NRM || attr == GX_VA_NBT) : attr == GX_VA_POS) {
            found_position = 1;
            position_offset = vertex_size;
            position_type = type;
            position_components = comp == 0u ? 2u : 3u;
            position_component_type = ctype;
            position_fraction = d[0x10u];
            position_stride = descriptor16(d + 0x12u, native);
            if (channel == Normals) {
                // NBT starts with the normal; GX fixes fractional bits for signed normals.
                if (comp > 2 || (ctype != 1 && ctype != 3 && ctype != 4) ||
                    (type != GX_DIRECT && type != GX_INDEX8 && type != GX_INDEX16) ||
                    (type != GX_DIRECT && position_stride < direct_size(attr, comp, ctype) / index_count(attr, comp)))
                    return -6;
                position_components = 3;
                position_fraction = ctype == 1 ? 6 : 14;
            }
            memcpy(&position_array, d + 0x14u, sizeof(position_array));
        }
        if (attr == 0u) {
            matrix_offset = vertex_size;
            matrix_type = type;
        }
        if (channel != Normals && attr == GX_VA_TEX0 + (channel == Tex1)) {
            texture_offset = vertex_size;
            texture_type = type;
            texture_components = comp == 0u ? 1u : 2u;
            texture_component_type = ctype;
            texture_fraction = d[0x10u];
            texture_stride = descriptor16(d + 0x12u, native);
            memcpy(&texture_array, d + 0x14u, sizeof(texture_array));
        }
        vertex_size += size;
    }
    if (channel == Tex1 && (texture_type == GX_NONE || texture_components != 2 ||
                     texture_component_type > 4 || texture_fraction > 31 ||
                     (texture_type != GX_DIRECT &&
                      texture_stride < direct_size(GX_VA_TEX0, 1, texture_component_type))))
        return -9;
    if (!found_position || position_type == GX_NONE || vertex_size == 0u)
        return -3;
    const unsigned char* dl = display_ptr;
    uint32_t cursor = 0;
    *count = 0;
    while (cursor + 3u <= display_size) {
        const uint32_t primitive = dl[cursor] & 0xf8u;
        if (dl[cursor] == 0u) break;
        if (points ? primitive != 0xb8u : (primitive < 0x80u || primitive > 0xa0u)) return -4;
        const uint32_t n = be16(dl + cursor + 1u);
        cursor += 3u;
        if (n > (display_size - cursor) / vertex_size) return -5;
        if (!points && (n < 3 || (primitive == 0x80u && n % 4) ||
                        (primitive == 0x90u && n % 3) || primitive == 0x88u)) return -4;
        if (points && n > capacity - *count) return -7;
        // Keep the fan origin and a rolling quad, even for very long strips.
        float batch[5][3], batch_texture[5][2];
        uint8_t batch_matrix[5];
        const unsigned char* batch_start = dl + cursor;
        for (uint32_t v = 0; v < n; ++v) {
            unsigned slot = v ? 1 + (v & 3) : 0;
            const unsigned char* vertex_data =
                dl + cursor + v * vertex_size;
            const unsigned char* encoded = dl + cursor + v * vertex_size +
                                           position_offset;
            const unsigned char* source = encoded;
            if (position_type == GX_INDEX8 || position_type == GX_INDEX16) {
                const uint32_t index = position_type == GX_INDEX8
                    ? encoded[0] : be16(encoded);
                if (position_array == NULL || position_stride == 0u ||
                    !in_archive(position_array,
                                (index + 1u) * position_stride,
                                archive_data, archive_size)) return -6;
                source = (const unsigned char*) position_array +
                         index * position_stride;
            }
            const uint32_t element = position_component_type <= 1u ? 1u :
                                     position_component_type <= 3u ? 2u : 4u;
            float* dst = points ? positions + *count * 3u : batch[slot];
            for (uint32_t c = 0; c < 3u; ++c) {
                dst[c] = c < position_components
                    ? position_component(source + c * element,
                                         position_component_type,
                                         position_fraction) : 0.0f;
            }
            if (points) {
                records[(*count)++] = vertex_data;
                continue;
            }
            batch_matrix[slot] = matrix_type == GX_DIRECT
                ? vertex_data[matrix_offset] : 0u;
            batch_texture[slot][0] = batch_texture[slot][1] = 0.0f;
            if (texture_type != GX_NONE) {
                const unsigned char* encoded_texture =
                    vertex_data + texture_offset;
                const unsigned char* texture_source = encoded_texture;
                if (texture_type == GX_INDEX8 ||
                    texture_type == GX_INDEX16) {
                    const uint32_t index = texture_type == GX_INDEX8
                        ? encoded_texture[0] : be16(encoded_texture);
                    if (texture_array == NULL || texture_stride == 0u ||
                        !in_archive(texture_array,
                                    (index + 1u) * texture_stride,
                                    archive_data, archive_size)) return -9;
                    texture_source =
                        (const unsigned char*) texture_array +
                        index * texture_stride;
                }
                const uint32_t texture_element =
                    texture_component_type <= 1u ? 1u :
                    texture_component_type <= 3u ? 2u : 4u;
                for (uint32_t c = 0; c < 2u; ++c) {
                    batch_texture[slot][c] = c < texture_components
                        ? position_component(texture_source +
                                                 c * texture_element,
                                             texture_component_type,
                                             texture_fraction)
                        : 0.0f;
                }
            }
            if (v < 2 || (primitive == 0x90u && v % 3 != 2) ||
                (primitive == 0x80u && v % 4 < 2)) continue;
            uint32_t first = v - 2, second = v - 1;
            if (primitive == 0xa0u) first = 0;
            if (primitive == 0x80u && v % 4 == 3) first = v - 3;
            if (primitive == 0x98u && (v & 1)) {
                first = v - 1;
                second = v - 2;
            }
            if (capacity - *count < 3) return -7;
            const uint32_t triangle[] = {first, second, v};
            for (unsigned i = 0; i < 3; ++i) {
                uint32_t index = triangle[i], src = index ? 1 + (index & 3) : 0;
                if (records) records[*count] = batch_start + index * vertex_size;
                if (positions) memcpy(positions + *count * 3u, batch[src], sizeof(batch[src]));
                if (texture_coordinates)
                    memcpy(texture_coordinates + *count * 2u, batch_texture[src], sizeof(batch_texture[src]));
                if (position_matrix_indices) position_matrix_indices[*count] = batch_matrix[src];
                ++*count;
            }
        }
        cursor += n * vertex_size;
    }
    return *count != 0 ? 0 : -8;
}

int melee_vita_gx_extract_mesh(const unsigned char* pobj, const unsigned char* data,
                               uint32_t size, float* positions, float* uv, uint8_t* matrices,
                               const unsigned char** records, uint32_t capacity, uint32_t* count)
{
    return extract_vertices(pobj, data, size, positions, uv, matrices, records, capacity, count, 0, 0, Mesh);
}

int melee_vita_gx_native_mesh(const unsigned char* pobj, const unsigned char* data,
                              uint32_t size, float* positions, float* uv, uint8_t* matrices,
                              const unsigned char** records, uint32_t capacity, uint32_t* count)
{
    return extract_vertices(pobj, data, size, positions, uv, matrices, records, capacity, count, 0, 1, Mesh);
}

int melee_vita_gx_native_normals(const unsigned char* pobj, const unsigned char* data,
                                 uint32_t size, float (*normals)[3], uint32_t count)
{
    uint32_t decoded;
    if (!normals || !count) return -6;
    int error = extract_vertices(pobj, data, size, normals[0], NULL, NULL, NULL, count, &decoded, 0, 1, Normals);
    if (error) return error;
    return decoded == count ? 0 : -6;
}

int melee_vita_gx_native_tex1(const unsigned char* pobj, const unsigned char* data,
                              uint32_t size, float (*uv)[2], uint32_t count)
{
    uint32_t decoded;
    if (!uv || !count) return -9;
    int error = extract_vertices(pobj, data, size, NULL, uv[0], NULL, NULL, count, &decoded, 0, 1, Tex1);
    if (error) return error;
    return decoded == count ? 0 : -9;
}

int melee_vita_gx_extract_points(const unsigned char* pobj, const unsigned char* data,
                                 uint32_t size, float* positions, const unsigned char** records,
                                 uint32_t capacity, uint32_t* count, int native)
{
    return extract_vertices(pobj, data, size, positions, NULL, NULL, records, capacity, count, 1, native, Mesh);
}
