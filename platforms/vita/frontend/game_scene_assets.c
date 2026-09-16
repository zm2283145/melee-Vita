#include "game_scene_assets.h"

#include "scene_asset.h"
#include "../disc_probe.h"
#include "../texture_atlas.h"
#include "../vita_log.h"

#include <psp2/gxm.h>
#include <vita2d.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DEG_TO_RAD 0.01745329251994329577f
#define MELEE_PRESENTATION_ASPECT (73.0f / 60.0f)

struct scene_layer {
    struct melee_vita_bringup_info* mesh;
    vita2d_texture* texture;
    bool textured;
};

struct melee_vita_game_scene_assets {
    struct scene_layer window;
    struct scene_layer choice;
    bool ready;
};

static void free_layer(struct scene_layer* layer)
{
    if (layer->texture != NULL) vita2d_free_texture(layer->texture);
    free(layer->mesh);
    memset(layer, 0, sizeof(*layer));
}

static int prepare_layer(struct scene_layer* layer, const char* archive,
                         uint32_t model_index)
{
    layer->mesh = calloc(1, sizeof(*layer->mesh));
    if (layer->mesh == NULL) return -1;
    int result = melee_vita_load_scene_model(
        MELEE_VITA_DISC_PATH, archive, "ScNtcCommon_scene_data", model_index,
        layer->mesh);
    if (result != 0) return result;

    struct melee_vita_texture_atlas atlas;
    memset(&atlas, 0, sizeof(atlas));
    result = 0;
    if (layer->mesh->image_count != 0u)
        result = melee_vita_build_texture_atlas(
            MELEE_VITA_DISC_PATH, layer->mesh, &atlas);
    if (result == 0 && atlas.image_count != 0u) {
        layer->texture = vita2d_create_empty_texture(atlas.width, atlas.height);
        if (layer->texture == NULL) {
            melee_vita_free_texture_atlas(&atlas);
            return -2;
        }
        unsigned char* destination = vita2d_texture_get_datap(layer->texture);
        const unsigned int stride = vita2d_texture_get_stride(layer->texture);
        for (uint32_t y = 0u; y < atlas.height; ++y) {
            memcpy(destination + (size_t) y * stride,
                   atlas.pixels + (size_t) y * atlas.width,
                   (size_t) atlas.width * sizeof(*atlas.pixels));
        }
        vita2d_texture_set_filters(layer->texture,
                                   SCE_GXM_TEXTURE_FILTER_LINEAR,
                                   SCE_GXM_TEXTURE_FILTER_LINEAR);
        layer->textured = true;
    }
    if (result == 0) melee_vita_free_texture_atlas(&atlas);
    if (result != 0 && result != -6) return result;

    return 0;
}

struct melee_vita_game_scene_assets* melee_vita_game_scene_assets_load(void)
{
    struct melee_vita_game_scene_assets* assets = calloc(1, sizeof(*assets));
    if (assets == NULL) return NULL;
    const int window_result = prepare_layer(&assets->window, "NtMsgWin.dat", 1u);
    const int choice_result = prepare_layer(&assets->choice, "NtMsgWin.dat", 0u);
    assets->ready = window_result == 0 && choice_result == 0;
    melee_vita_log_info(
        "FRONTEND game assets window=%d vertices=%u images=%u choice=%d vertices=%u images=%u",
        window_result,
        assets->window.mesh != NULL ? assets->window.mesh->mesh_vertex_count : 0u,
        assets->window.textured ? 1u : 0u, choice_result,
        assets->choice.mesh != NULL ? assets->choice.mesh->mesh_vertex_count : 0u,
        assets->choice.textured ? 1u : 0u);
    return assets;
}

void melee_vita_game_scene_assets_free(
    struct melee_vita_game_scene_assets* assets)
{
    if (assets == NULL) return;
    free_layer(&assets->choice);
    free_layer(&assets->window);
    free(assets);
}

bool melee_vita_game_scene_assets_ready(
    const struct melee_vita_game_scene_assets* assets)
{
    return assets != NULL && assets->ready;
}

static float vector_length(const float v[3])
{
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void normalize(float v[3])
{
    const float length = vector_length(v);
    if (length > 0.00001f) {
        v[0] /= length;
        v[1] /= length;
        v[2] /= length;
    }
}

static void cross(const float a[3], const float b[3], float out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static float dot(const float a[3], const float b[3])
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static bool project_vertex(const struct melee_vita_bringup_info* mesh,
                           const float position[3], float instance_x,
                           float instance_y, float* screen_x, float* screen_y)
{
    if (mesh->scene_camera_valid == 0u) return false;
    float forward[3], right[3], up[3];
    for (uint32_t axis = 0u; axis < 3u; ++axis) {
        forward[axis] = mesh->scene_camera_interest[axis] -
                        mesh->scene_camera_eye[axis];
        up[axis] = mesh->scene_camera_up[axis];
    }
    normalize(forward);
    normalize(up);
    cross(forward, up, right);
    normalize(right);
    cross(right, forward, up);
    normalize(up);

    const float world[3] = {
        position[0] + instance_x,
        position[1] + instance_y,
        position[2],
    };
    float relative[3];
    for (uint32_t axis = 0u; axis < 3u; ++axis)
        relative[axis] = world[axis] - mesh->scene_camera_eye[axis];
    const float depth = dot(relative, forward);
    if (depth <= 0.001f) return false;
    const float half_height = depth *
        tanf(mesh->scene_camera_fov * DEG_TO_RAD * 0.5f);
    if (half_height <= 0.0001f) return false;
    const float ndc_x = dot(relative, right) /
        (half_height * mesh->scene_camera_aspect);
    const float ndc_y = dot(relative, up) / half_height;
    const float viewport_width = (float) (mesh->scene_camera_viewport[1] -
                                           mesh->scene_camera_viewport[0]);
    const float viewport_height = (float) (mesh->scene_camera_viewport[3] -
                                            mesh->scene_camera_viewport[2]);
    if (viewport_width <= 0.0f || viewport_height <= 0.0f) return false;
    const float game_x = mesh->scene_camera_viewport[0] +
                         (ndc_x + 1.0f) * viewport_width * 0.5f;
    const float game_y = mesh->scene_camera_viewport[2] +
                         (1.0f - ndc_y) * viewport_height * 0.5f;
    /* Melee's 640x480 framebuffer is presented with the GameCube's
     * non-square 73:80 pixels.  Dolphin and the PC port therefore expose a
     * 73:60 display image, not a square-pixel 4:3 image.  Preserve that final
     * presentation transform here; otherwise the camera's 1.18 projection
     * makes every model and SIS glyph about 10 percent too wide on Vita. */
    const float display_height = 544.0f;
    const float display_width = display_height * MELEE_PRESENTATION_ASPECT;
    /* A camera viewport is a rectangle inside the 640x480 EFB, not a new
     * logical framebuffer.  Map its resulting EFB coordinates globally so a
     * future partial viewport retains its position and size. */
    const float scale_x = display_width / 640.0f;
    const float scale_y = display_height / 480.0f;
    *screen_x = (960.0f - display_width) * 0.5f + game_x * scale_x;
    *screen_y = game_y * scale_y;
    return true;
}

bool melee_vita_game_scene_assets_project_text(
    const struct melee_vita_game_scene_assets* assets, float x, float y,
    float* screen_x, float* screen_y)
{
    if (!melee_vita_game_scene_assets_ready(assets)) return false;
    const float position[3] = { x, -y, 0.0f };
    return project_vertex(assets->window.mesh, position, 0.0f, 0.0f,
                          screen_x, screen_y);
}

static void draw_layer(const struct scene_layer* layer, float instance_x,
                       float instance_y, float line_shift,
                       float no_choice_shift, bool override_rgb, uint32_t rgb)
{
    if (layer == NULL || layer->mesh == NULL ||
        layer->mesh->mesh_vertex_count == 0u)
        return;
    const uint32_t count = layer->mesh->mesh_vertex_count;
    if (layer->textured) {
        vita2d_texture_vertex* vertices =
            vita2d_pool_memalign(sizeof(*vertices) * count, 16u);
        if (vertices == NULL) return;
        for (uint32_t i = 0u; i < count; ++i) {
            const float* position = layer->mesh->mesh_positions + i * 3u;
            const uint8_t group = layer->mesh->mesh_scene_groups[i];
            const float vertex_y = instance_y +
                ((group & 1u) != 0u ? line_shift : 0.0f) +
                ((group & 2u) != 0u ? no_choice_shift : 0.0f);
            if (!project_vertex(layer->mesh, position, instance_x, vertex_y,
                                &vertices[i].x, &vertices[i].y))
                return;
            vertices[i].z = 0.5f;
            vertices[i].u = layer->mesh->mesh_texture_coordinates[i * 2u];
            vertices[i].v =
                layer->mesh->mesh_texture_coordinates[i * 2u + 1u];
        }
        /* The GameCube combines each texture with its material diffuse color.
         * Vita2D accepts one tint per call, so retain triangle order and batch
         * adjacent triangles that share the same material. Without this the
         * untextured portions of NtMsgWin become a solid white rectangle. */
        for (uint32_t first = 0u; first < count;) {
            uint32_t color = layer->mesh->mesh_colors[first];
            if (override_rgb)
                color = (color & UINT32_C(0xff000000)) |
                        (rgb & UINT32_C(0x00ffffff));
            uint32_t end = first + 3u;
            if (end > count) end = count;
            while (end + 3u <= count &&
                   layer->mesh->mesh_colors[end] == color)
                end += 3u;
            vita2d_draw_array_textured(
                layer->texture, SCE_GXM_PRIMITIVE_TRIANGLES,
                vertices + first, end - first, color);
            first = end;
        }
    } else {
        vita2d_color_vertex* vertices =
            vita2d_pool_memalign(sizeof(*vertices) * count, 16u);
        if (vertices == NULL) return;
        for (uint32_t i = 0u; i < count; ++i) {
            const float* position = layer->mesh->mesh_positions + i * 3u;
            const uint8_t group = layer->mesh->mesh_scene_groups[i];
            const float vertex_y = instance_y +
                ((group & 1u) != 0u ? line_shift : 0.0f) +
                ((group & 2u) != 0u ? no_choice_shift : 0.0f);
            if (!project_vertex(layer->mesh, position, instance_x, vertex_y,
                                &vertices[i].x, &vertices[i].y))
                return;
            vertices[i].z = 0.5f;
            vertices[i].color = layer->mesh->mesh_colors[i];
        }
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, count);
    }
}

void melee_vita_game_scene_assets_draw_window(
    const struct melee_vita_game_scene_assets* assets, bool show_choices,
    unsigned int selected_choice, unsigned int line_count)
{
    if (!melee_vita_game_scene_assets_ready(assets)) return;
    /* Use the scene's own perspective camera. The original code places two
     * instances of model zero at +/-3.5 world units and shifts them down by
     * 1.12 units for this three-line message. */
    const float line_shift = -1.12f * ((float) line_count - 2.0f);
    const float no_choice_shift = show_choices ? 0.0f : 2.0f;
    draw_layer(&assets->window, 0.0f, 0.0f, line_shift, no_choice_shift,
               false, 0u);
    if (!show_choices) return;

    const uint32_t selected = RGBA8(255, 204, 51, 255);
    const uint32_t unselected = RGBA8(102, 102, 102, 255);
    draw_layer(&assets->choice, -3.5f, line_shift, 0.0f, 0.0f, true,
               selected_choice == 0u ? selected : unselected);
    draw_layer(&assets->choice, 3.5f, line_shift, 0.0f, 0.0f, true,
               selected_choice == 1u ? selected : unselected);
}
