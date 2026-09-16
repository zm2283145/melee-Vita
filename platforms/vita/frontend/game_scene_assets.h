#ifndef MELEE_VITA_GAME_SCENE_ASSETS_H
#define MELEE_VITA_GAME_SCENE_ASSETS_H

#include <stdbool.h>

struct melee_vita_game_scene_assets;

struct melee_vita_game_scene_assets* melee_vita_game_scene_assets_load(void);
void melee_vita_game_scene_assets_free(
    struct melee_vita_game_scene_assets* assets);
bool melee_vita_game_scene_assets_ready(
    const struct melee_vita_game_scene_assets* assets);
void melee_vita_game_scene_assets_draw_window(
    const struct melee_vita_game_scene_assets* assets, bool show_choices,
    unsigned int selected_choice, unsigned int line_count);
bool melee_vita_game_scene_assets_project_text(
    const struct melee_vita_game_scene_assets* assets, float x, float y,
    float* screen_x, float* screen_y);

#endif
