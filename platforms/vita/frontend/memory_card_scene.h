#ifndef MELEE_VITA_MEMORY_CARD_SCENE_H
#define MELEE_VITA_MEMORY_CARD_SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include <psp2/ctrl.h>
#include <vita2d.h>

struct melee_vita_game_scene_assets;
struct melee_vita_game_text;
struct melee_vita_menu_sfx;

enum melee_vita_memory_card_result {
    MELEE_VITA_MEMCARD_RUNNING = 0,
    MELEE_VITA_MEMCARD_CONTINUE_WITHOUT_SAVE,
    MELEE_VITA_MEMCARD_SAVE_LOADED,
    MELEE_VITA_MEMCARD_SAVE_CREATED,
};

struct melee_vita_memory_card_scene {
    unsigned int state;
    unsigned int selection;
    unsigned int frame;
    unsigned int previous_buttons;
    bool force_no_save;
    bool create_failed;
    struct melee_vita_game_scene_assets* game_assets;
    struct melee_vita_game_text* game_text;
    struct melee_vita_menu_sfx* menu_sfx;
};

void melee_vita_memory_card_scene_init(
    struct melee_vita_memory_card_scene* scene, bool force_no_save);

enum melee_vita_memory_card_result melee_vita_memory_card_scene_update(
    struct melee_vita_memory_card_scene* scene, const SceCtrlData* pad);

void melee_vita_memory_card_scene_draw(
    const struct melee_vita_memory_card_scene* scene, vita2d_pgf* font);
void melee_vita_memory_card_scene_fini(
    struct melee_vita_memory_card_scene* scene);

#endif
