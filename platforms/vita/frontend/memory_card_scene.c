#include "memory_card_scene.h"

#include "../vita_log.h"

#include <stddef.h>

enum memory_card_state {
    MEMORY_CARD_STATE_CHECKING = 0,
    MEMORY_CARD_STATE_CREATE_PROMPT,
    MEMORY_CARD_STATE_NO_SAVE_NOTICE,
};

static const uint32_t COLOR_WHITE = RGBA8(245, 247, 255, 255);
static const uint32_t COLOR_DIM = RGBA8(139, 148, 167, 255);
static const uint32_t COLOR_GOLD = RGBA8(255, 204, 51, 255);

static void draw_centered(vita2d_pgf* font, int y, float scale,
                          uint32_t color, const char* text)
{
    const int width = vita2d_pgf_text_width(font, scale, text);
    vita2d_pgf_draw_text(font, (960 - width) / 2, y, color, scale, text);
}

static void draw_message_window(void)
{
    vita2d_draw_rectangle(152.0f, 119.0f, 656.0f, 306.0f,
                          RGBA8(6, 13, 25, 225));
    vita2d_draw_rectangle(158.0f, 125.0f, 644.0f, 294.0f,
                          RGBA8(31, 46, 72, 245));
    vita2d_draw_rectangle(166.0f, 133.0f, 628.0f, 278.0f,
                          RGBA8(12, 23, 43, 245));

    vita2d_draw_rectangle(166.0f, 133.0f, 628.0f, 3.0f,
                          RGBA8(100, 163, 210, 255));
    vita2d_draw_rectangle(166.0f, 408.0f, 628.0f, 3.0f,
                          RGBA8(47, 85, 126, 255));
}

void melee_vita_memory_card_scene_init(
    struct melee_vita_memory_card_scene* scene, bool force_no_save)
{
    if (scene == NULL) return;
    scene->state = MEMORY_CARD_STATE_CHECKING;
    scene->selection = 0u;
    scene->frame = 0u;
    scene->previous_buttons = 0u;
    scene->force_no_save = force_no_save;
    melee_vita_log_info("FRONTEND memcard enter force_no_save=%u",
                        force_no_save ? 1u : 0u);
}

enum melee_vita_memory_card_result melee_vita_memory_card_scene_update(
    struct melee_vita_memory_card_scene* scene, const SceCtrlData* pad)
{
    if (scene == NULL || pad == NULL)
        return MELEE_VITA_MEMCARD_RUNNING;

    const unsigned int pressed = pad->buttons & ~scene->previous_buttons;
    scene->previous_buttons = pad->buttons;
    ++scene->frame;

    if (scene->state == MEMORY_CARD_STATE_CHECKING) {
        /* Development override: deliberately do not inspect the Vita save.
         * This corresponds to the original game's no-file result from
         * lb_8001C87C(), while leaving real save data untouched. */
        if (scene->force_no_save && scene->frame >= 45u) {
            scene->state = MEMORY_CARD_STATE_CREATE_PROMPT;
            scene->selection = 0u;
            melee_vita_log_info("FRONTEND memcard forced result=no_save");
        }
        return MELEE_VITA_MEMCARD_RUNNING;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT) {
        if ((pressed & (SCE_CTRL_LEFT | SCE_CTRL_UP)) != 0u)
            scene->selection = 0u;
        if ((pressed & (SCE_CTRL_RIGHT | SCE_CTRL_DOWN)) != 0u)
            scene->selection = 1u;
        if ((pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) != 0u) {
            melee_vita_log_info("FRONTEND memcard choice=%s",
                                scene->selection == 0u ? "create" : "skip");
            scene->state = MEMORY_CARD_STATE_NO_SAVE_NOTICE;
            scene->frame = 0u;
        }
        return MELEE_VITA_MEMCARD_RUNNING;
    }

    if ((pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) != 0u) {
        melee_vita_log_info("FRONTEND memcard leave result=without_save");
        return MELEE_VITA_MEMCARD_CONTINUE_WITHOUT_SAVE;
    }
    return MELEE_VITA_MEMCARD_RUNNING;
}

void melee_vita_memory_card_scene_draw(
    const struct melee_vita_memory_card_scene* scene, vita2d_pgf* font)
{
    if (scene == NULL || font == NULL) return;

    /* Keep the original 4:3 presentation centered on the Vita display. */
    vita2d_draw_rectangle(0.0f, 0.0f, 960.0f, 544.0f,
                          RGBA8(0, 0, 0, 255));
    vita2d_draw_rectangle(117.0f, 0.0f, 726.0f, 544.0f,
                          RGBA8(15, 29, 52, 255));
    for (int y = 0; y < 544; y += 32) {
        const uint8_t shade = (uint8_t) (25 + y / 32);
        vita2d_draw_rectangle(117.0f, (float) y, 726.0f, 16.0f,
                              RGBA8(18, shade, 58, 255));
    }

    draw_message_window();
    draw_centered(font, 172, 1.05f, COLOR_GOLD, "MEMORY CARD");

    if (scene->state == MEMORY_CARD_STATE_CHECKING) {
        draw_centered(font, 265, 1.0f, COLOR_WHITE,
                      "Checking save data...");
        return;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT) {
        draw_centered(font, 226, 0.92f, COLOR_WHITE,
                      "No Super Smash Bros. Melee save data was found.");
        draw_centered(font, 265, 0.92f, COLOR_WHITE,
                      "Create new save data?");

        const uint32_t yes_color =
            scene->selection == 0u ? COLOR_GOLD : COLOR_DIM;
        const uint32_t no_color =
            scene->selection == 1u ? COLOR_GOLD : COLOR_DIM;
        vita2d_pgf_draw_text(font, 344, 333, yes_color, 1.0f,
                             scene->selection == 0u ? ">  YES" : "   YES");
        vita2d_pgf_draw_text(font, 526, 333, no_color, 1.0f,
                             scene->selection == 1u ? ">  NO" : "   NO");
        draw_centered(font, 388, 0.72f, COLOR_DIM,
                      "D-Pad: Select       X / START: Confirm");
        return;
    }

    draw_centered(font, 236, 0.94f, COLOR_WHITE,
                  "Save writing is disabled in this test build.");
    draw_centered(font, 276, 0.94f, COLOR_WHITE,
                  "The game will continue without saving.");
    if (((scene->frame / 30u) & 1u) == 0u)
        draw_centered(font, 352, 0.82f, COLOR_GOLD,
                      "Press X or START to continue");
}
