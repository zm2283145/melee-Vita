#include "memory_card_scene.h"

#include "../vita_log.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <vita2d.h>

#include <stdbool.h>
#include <string.h>

enum frontend_scene {
    FRONTEND_SCENE_MEMORY_CARD = 0,
    FRONTEND_SCENE_OPENING_MOVIE,
};

static void draw_opening_handoff(vita2d_pgf* font)
{
    vita2d_draw_rectangle(0.0f, 0.0f, 960.0f, 544.0f,
                          RGBA8(0, 0, 0, 255));
    const char* title = "MEMORY CARD FLOW COMPLETE";
    const char* next = "Next scene: opening movie";
    int width = vita2d_pgf_text_width(font, 1.1f, title);
    vita2d_pgf_draw_text(font, (960 - width) / 2, 245,
                         RGBA8(255, 204, 51, 255), 1.1f, title);
    width = vita2d_pgf_text_width(font, 0.9f, next);
    vita2d_pgf_draw_text(font, (960 - width) / 2, 292,
                         RGBA8(220, 226, 238, 255), 0.9f, next);
}

int main(void)
{
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    const bool logging = melee_vita_log_start() == 0;
    if (logging) melee_vita_log_info("MELEE_VITA native frontend start");

    if (vita2d_init_advanced(1024u * 1024u) == 0) {
        if (logging) melee_vita_log_info("FRONTEND vita2d init failed");
        if (logging) melee_vita_log_stop();
        sceKernelExitProcess(1);
        return 1;
    }
    vita2d_set_vblank_wait(1);
    vita2d_pgf* font = vita2d_load_default_pgf();
    if (font == NULL) {
        if (logging) melee_vita_log_info("FRONTEND default font failed");
        vita2d_fini();
        if (logging) melee_vita_log_stop();
        sceKernelExitProcess(2);
        return 2;
    }

    enum frontend_scene current = FRONTEND_SCENE_MEMORY_CARD;
    struct melee_vita_memory_card_scene memory_card;
    melee_vita_memory_card_scene_init(&memory_card, true);

    bool running = true;
    while (running) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);

        if (current == FRONTEND_SCENE_MEMORY_CARD) {
            const enum melee_vita_memory_card_result result =
                melee_vita_memory_card_scene_update(&memory_card, &pad);
            if (result == MELEE_VITA_MEMCARD_CONTINUE_WITHOUT_SAVE) {
                current = FRONTEND_SCENE_OPENING_MOVIE;
                if (logging)
                    melee_vita_log_info("FRONTEND scene=opening_movie");
            }
        } else if ((pad.buttons & SCE_CTRL_START) != 0u) {
            running = false;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        if (current == FRONTEND_SCENE_MEMORY_CARD)
            melee_vita_memory_card_scene_draw(&memory_card, font);
        else
            draw_opening_handoff(font);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        sceKernelDelayThread(1000);
    }

    vita2d_wait_rendering_done();
    melee_vita_memory_card_scene_fini(&memory_card);
    vita2d_free_pgf(font);
    vita2d_fini();
    if (logging) melee_vita_log_info("MELEE_VITA native frontend exit");
    if (logging) melee_vita_log_stop();
    sceKernelExitProcess(0);
    return 0;
}
