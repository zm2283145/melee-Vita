#include "game_scene_assets.h"

#include "scene_asset.h"
#include "../disc_probe.h"
#include "../texture_atlas.h"
#include "../vita_log.h"

#include <psp2/gxm.h>
#include <vita2d.h>

#include <float.h>
#include <stdlib.h>
#include <string.h>

struct scene_layer {
    struct melee_vita_bringup_info* mesh;
    vita2d_texture* texture;
    bool textured;
    float min_x, max_x, min_y, max_y;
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

    layer->min_x = layer->min_y = FLT_MAX;
    layer->max_x = layer->max_y = -FLT_MAX;
    for (uint32_t i = 0u; i < layer->mesh->mesh_vertex_count; ++i) {
        const float x = layer->mesh->mesh_positions[i * 3u];
        const float y = layer->mesh->mesh_positions[i * 3u + 1u];
        if (x < layer->min_x) layer->min_x = x;
        if (x > layer->max_x) layer->max_x = x;
        if (y < layer->min_y) layer->min_y = y;
        if (y > layer->max_y) layer->max_y = y;
    }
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

static void draw_layer(const struct scene_layer* layer, float x, float y,
                       float width, float height, bool override_rgb,
                       uint32_t rgb)
{
    if (layer == NULL || layer->mesh == NULL ||
        layer->mesh->mesh_vertex_count == 0u)
        return;
    const float source_width = layer->max_x - layer->min_x;
    const float source_height = layer->max_y - layer->min_y;
    if (source_width <= 0.0001f || source_height <= 0.0001f) return;
    const uint32_t count = layer->mesh->mesh_vertex_count;
    if (layer->textured) {
        vita2d_texture_vertex* vertices =
            vita2d_pool_memalign(sizeof(*vertices) * count, 16u);
        if (vertices == NULL) return;
        for (uint32_t i = 0u; i < count; ++i) {
            vertices[i].x = x + (layer->mesh->mesh_positions[i * 3u] -
                                 layer->min_x) * width / source_width;
            vertices[i].y = y + (layer->max_y -
                                 layer->mesh->mesh_positions[i * 3u + 1u]) *
                                 height / source_height;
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
            vertices[i].x = x + (layer->mesh->mesh_positions[i * 3u] -
                                 layer->min_x) * width / source_width;
            vertices[i].y = y + (layer->max_y -
                                 layer->mesh->mesh_positions[i * 3u + 1u]) *
                                 height / source_height;
            vertices[i].z = 0.5f;
            vertices[i].color = layer->mesh->mesh_colors[i];
        }
        vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, count);
    }
}

void melee_vita_game_scene_assets_draw_window(
    const struct melee_vita_game_scene_assets* assets, bool show_choices,
    unsigned int selected_choice)
{
    if (!melee_vita_game_scene_assets_ready(assets)) return;
    /* Map the original 800x600 GameCube coordinates into a centered 4:3
     * 726x544 Vita viewport. Model zero is one option plate; the game creates
     * two separate instances rather than stretching it across the tray. */
    draw_layer(&assets->window, 232.0f, 134.0f, 472.0f, 242.0f,
               false, 0u);
    if (!show_choices) return;

    const uint32_t selected = RGBA8(255, 204, 51, 255);
    const uint32_t unselected = RGBA8(102, 102, 102, 255);
    draw_layer(&assets->choice, 313.0f, 303.0f, 150.0f, 55.0f,
               true, selected_choice == 0u ? selected : unselected);
    draw_layer(&assets->choice, 493.0f, 303.0f, 150.0f, 55.0f,
               true, selected_choice == 1u ? selected : unselected);
}
