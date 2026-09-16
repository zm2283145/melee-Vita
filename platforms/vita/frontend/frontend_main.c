#include "memory_card_scene.h"
#include "opening_movie.h"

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
    FRONTEND_SCENE_OPENING_HANDOFF,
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
#ifdef MELEE_VITA_FRONTEND_FORCE_NO_SAVE
    melee_vita_memory_card_scene_init(&memory_card, true);
#else
    melee_vita_memory_card_scene_init(&memory_card, false);
#endif
    bool memory_card_live = true;
    struct melee_vita_opening_movie* opening_movie =
        melee_vita_opening_movie_load();
#ifdef MELEE_VITA_FRONTEND_AUTOSTART_MOVIE
    /* Test hook: jump straight to the opening movie so playback can be
     * profiled over DebugNet without pressing through the memory-card flow. */
    if (melee_vita_opening_movie_ready(opening_movie)) {
        melee_vita_memory_card_scene_fini(&memory_card);
        memory_card_live = false;
        melee_vita_opening_movie_start(opening_movie, 0u);
        current = FRONTEND_SCENE_OPENING_MOVIE;
        if (logging) melee_vita_log_info("FRONTEND autostart scene=opening_movie");
    }
#endif

    bool running = true;
    while (running) {
        SceCtrlData pad;
        memset(&pad, 0, sizeof(pad));
        sceCtrlPeekBufferPositive(0, &pad, 1);

        if (current == FRONTEND_SCENE_MEMORY_CARD) {
            const enum melee_vita_memory_card_result result =
                melee_vita_memory_card_scene_update(&memory_card, &pad);
            if (result != MELEE_VITA_MEMCARD_RUNNING) {
                current = melee_vita_opening_movie_ready(opening_movie)
                    ? FRONTEND_SCENE_OPENING_MOVIE
                    : FRONTEND_SCENE_OPENING_HANDOFF;
                if (current == FRONTEND_SCENE_OPENING_MOVIE)
                    melee_vita_opening_movie_start(opening_movie, pad.buttons);
                vita2d_wait_rendering_done();
                melee_vita_memory_card_scene_fini(&memory_card);
                memory_card_live = false;
                if (logging)
                    melee_vita_log_info("FRONTEND scene=opening_movie");
            }
        } else if (current == FRONTEND_SCENE_OPENING_MOVIE) {
            const enum melee_vita_opening_movie_result result =
                melee_vita_opening_movie_update(opening_movie, &pad);
            if (result != MELEE_VITA_OPENING_MOVIE_PLAYING) {
                current = FRONTEND_SCENE_OPENING_HANDOFF;
                if (logging)
                    melee_vita_log_info("FRONTEND scene=opening_handoff result=%d",
                                        result);
            }
        } else if ((pad.buttons & SCE_CTRL_START) != 0u) {
            running = false;
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        if (current == FRONTEND_SCENE_MEMORY_CARD)
            melee_vita_memory_card_scene_draw(&memory_card, font);
        else if (current == FRONTEND_SCENE_OPENING_MOVIE)
            melee_vita_opening_movie_draw(opening_movie);
        else
            draw_opening_handoff(font);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        sceKernelDelayThread(1000);
    }

    vita2d_wait_rendering_done();
    melee_vita_opening_movie_free(opening_movie);
    if (memory_card_live) melee_vita_memory_card_scene_fini(&memory_card);
    vita2d_free_pgf(font);
    vita2d_fini();
    if (logging) melee_vita_log_info("MELEE_VITA native frontend exit");
    if (logging) melee_vita_log_stop();
    sceKernelExitProcess(0);
    return 0;
}
