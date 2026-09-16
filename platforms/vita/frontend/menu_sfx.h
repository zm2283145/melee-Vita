#ifndef MELEE_VITA_MENU_SFX_H
#define MELEE_VITA_MENU_SFX_H

struct melee_vita_menu_sfx;

enum melee_vita_menu_sound {
    MELEE_VITA_MENU_SOUND_CANCEL = 0,
    MELEE_VITA_MENU_SOUND_ACCEPT = 1,
    MELEE_VITA_MENU_SOUND_MOVE = 2,
};

struct melee_vita_menu_sfx* melee_vita_menu_sfx_load(void);
void melee_vita_menu_sfx_play(struct melee_vita_menu_sfx* audio,
                              enum melee_vita_menu_sound sound);
void melee_vita_menu_sfx_free(struct melee_vita_menu_sfx* audio);

#endif
