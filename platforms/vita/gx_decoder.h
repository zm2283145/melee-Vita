#pragma once

#include <stdint.h>

struct melee_vita_gx_stats {
    uint32_t batches;
    uint32_t vertices;
    uint32_t triangles;
    uint32_t indexed_attributes;
    uint32_t direct_attributes;
    uint32_t vertex_arrays;
    uint32_t max_index;
};

struct melee_vita_basis {
    float normal[3], binormal[3], tangent[3];
};

// Return 0 if absent, 1 for decoded palette slots, or a negative error.
int melee_vita_gx_texture_slots(const unsigned char* pobj, const unsigned char* data,
                                uint32_t size, const unsigned char** records,
                                uint32_t count, uint8_t* slots, int native);

// Returns the number of vectors per expanded vertex (1 or 3), or an error.
int melee_vita_gx_basis(const unsigned char* pobj, const unsigned char* data,
                        uint32_t size, const unsigned char** records,
                        uint32_t count, struct melee_vita_basis* out, int native);

int melee_vita_gx_decode(const unsigned char* pobj,
                         const unsigned char* archive_data,
                         uint32_t archive_size,
                         struct melee_vita_gx_stats* stats);

int melee_vita_gx_extract_positions(const unsigned char* pobj,
                                    const unsigned char* archive_data,
                                    uint32_t archive_size, float* positions,
                                    float* texture_coordinates,
                                    uint8_t* position_matrix_indices,
                                    uint32_t capacity, uint32_t* count);

// Optional source records follow the same triangle expansion as positions.
int melee_vita_gx_direct_colors(const unsigned char* pobj, const unsigned char* archive_data,
                                uint32_t archive_size, const unsigned char** records,
                                uint32_t count, uint32_t* colors, int native);
int melee_vita_gx_indexed_uv(const unsigned char* pobj, const unsigned char* archive_data,
                             uint32_t archive_size, const unsigned char** records,
                             uint32_t count, unsigned channel, float (*uv)[2], int native);
int melee_vita_gx_tex1(const unsigned char* pobj, const unsigned char* archive_data,
                       uint32_t archive_size, const unsigned char** records,
                       uint32_t count, float (*uv)[2], int native);

int melee_vita_gx_extract_mesh(const unsigned char* pobj,
                               const unsigned char* archive_data,
                               uint32_t archive_size, float* positions,
                               float* texture_coordinates,
                               uint8_t* position_matrix_indices,
                               const unsigned char** records,
                               uint32_t capacity, uint32_t* count);

int melee_vita_gx_native_mesh(const unsigned char* pobj, const unsigned char* data,
                              uint32_t size, float* positions, float* uv, uint8_t* matrices,
                              const unsigned char** records, uint32_t capacity, uint32_t* count);

int melee_vita_gx_native_normals(const unsigned char* pobj, const unsigned char* data,
                                 uint32_t size, float (*normals)[3], uint32_t count);

int melee_vita_gx_native_tex1(const unsigned char* pobj, const unsigned char* data,
                              uint32_t size, float (*uv)[2], uint32_t count);

int melee_vita_gx_extract_points(const unsigned char* pobj, const unsigned char* data,
                                 uint32_t size, float* positions, const unsigned char** records,
                                 uint32_t capacity, uint32_t* count, int native);
