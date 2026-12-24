#pragma once

#include <dolphin/mtx.h>
#include <vita2d.h>

void HSD_MtxSRT(Mtx m, Vec3* scale, Vec3* rotation, Vec3* position, Vec3* parent);

static inline uint32_t word(const unsigned char* p)
{
    return (uint32_t) p[0] << 24 | (uint32_t) p[1] << 16 |
           (uint32_t) p[2] << 8 | p[3];
}

static inline unsigned char* link_at(const unsigned char* p)
{
    unsigned char* result;
    memcpy(&result, p, sizeof(result));
    return result;
}

static inline float scalar(const unsigned char* p)
{
    uint32_t bits = word(p);
    float value;
    memcpy(&value, &bits, sizeof(value));
    return value;
}

static inline Vec vector(const unsigned char* p)
{
    return (Vec){ scalar(p), scalar(p + 4), scalar(p + 8) };
}

struct Material {
    unsigned first, count;
    unsigned color;
    int translucent;
    int reflection;
    const unsigned char* image;
    const unsigned char* palette;
    vita2d_texture* texture;
    float scale_s, scale_t, offset_s, offset_t;
    unsigned reflection_start, reflection_repeat;
};

int load_archive(const char* path, unsigned char* archive, size_t capacity,
                 const unsigned char expected[32], const char* name, unsigned char** root);
int load_map(struct Material* material, const unsigned char* t,
             const struct Material* cache, unsigned count);
struct Floor;
int load_giga_bowser(Mtx camera, int idle, const struct Floor* floor);
int draw_giga_bowser(unsigned tick);
void project_reflection(float x, float y, float z, float* st);
