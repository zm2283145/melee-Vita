#ifndef MELEE_VITA_GAME_TEXT_H
#define MELEE_VITA_GAME_TEXT_H

#include <stdbool.h>
#include <stdint.h>

struct melee_vita_game_scene_assets;
struct melee_vita_game_text;

struct melee_vita_game_text* melee_vita_game_text_load(void);
void melee_vita_game_text_free(struct melee_vita_game_text* text);
bool melee_vita_game_text_ready(const struct melee_vita_game_text* text);
void melee_vita_game_text_draw_message(
    const struct melee_vita_game_text* text,
    const struct melee_vita_game_scene_assets* assets, unsigned int message_id,
    float x, float y, float box_width, float scale_x, float scale_y,
    unsigned int alignment, uint32_t color);

#endif
