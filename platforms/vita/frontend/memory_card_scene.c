#include "memory_card_scene.h"

#include "game_scene_assets.h"
#include "game_text.h"
#include "menu_sfx.h"
#include "../vita_log.h"

#include <stddef.h>

enum memory_card_state {
    MEMORY_CARD_STATE_CHECKING = 0,
    MEMORY_CARD_STATE_CREATE_PROMPT,
    MEMORY_CARD_STATE_CREATING,
    MEMORY_CARD_STATE_CREATED,
    MEMORY_CARD_STATE_CONTINUE_PROMPT,
};

static const uint32_t COLOR_WHITE = RGBA8(255, 255, 255, 255);
static const uint32_t COLOR_DIM = RGBA8(102, 102, 102, 255);
static const uint32_t COLOR_GOLD = RGBA8(255, 204, 51, 255);

static void draw_centered(vita2d_pgf* font, int y, float scale,
                          uint32_t color, const char* text)
{
    const int width = vita2d_pgf_text_width(font, scale, text);
    vita2d_pgf_draw_text(font, (960 - width) / 2, y, color, scale, text);
}

static void draw_choice_label(vita2d_pgf* font, float center_x, int baseline_y,
                              float scale, uint32_t color, const char* text)
{
    const int width = vita2d_pgf_text_width(font, scale, text);
    vita2d_pgf_draw_text(font, (int) (center_x - width * 0.5f), baseline_y,
                         color, scale, text);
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
    scene->game_assets = melee_vita_game_scene_assets_load();
    scene->game_text = melee_vita_game_text_load();
    scene->menu_sfx = melee_vita_menu_sfx_load();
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

    if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT ||
        scene->state == MEMORY_CARD_STATE_CONTINUE_PROMPT) {
        const unsigned int previous_selection = scene->selection;
        if ((pressed & (SCE_CTRL_LEFT | SCE_CTRL_UP)) != 0u)
            scene->selection = 0u;
        if ((pressed & (SCE_CTRL_RIGHT | SCE_CTRL_DOWN)) != 0u)
            scene->selection = 1u;
        if (scene->selection != previous_selection)
            melee_vita_menu_sfx_play(scene->menu_sfx,
                                      MELEE_VITA_MENU_SOUND_MOVE);
        if ((pressed & SCE_CTRL_CIRCLE) != 0u) {
            melee_vita_menu_sfx_play(scene->menu_sfx,
                                      MELEE_VITA_MENU_SOUND_CANCEL);
            if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT)
                scene->state = MEMORY_CARD_STATE_CONTINUE_PROMPT;
            else
                scene->state = MEMORY_CARD_STATE_CREATE_PROMPT;
            scene->frame = 0u;
            scene->selection = 0u;
            return MELEE_VITA_MEMCARD_RUNNING;
        }
        if ((pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) != 0u) {
            melee_vita_menu_sfx_play(scene->menu_sfx,
                                      MELEE_VITA_MENU_SOUND_ACCEPT);
            melee_vita_log_info("FRONTEND memcard choice=%s",
                                scene->selection == 0u ? "left" : "right");
            if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT) {
                scene->state = scene->selection == 0u
                    ? MEMORY_CARD_STATE_CREATING
                    : MEMORY_CARD_STATE_CONTINUE_PROMPT;
            } else if (scene->selection == 0u) {
                melee_vita_log_info(
                    "FRONTEND memcard leave result=without_save");
                return MELEE_VITA_MEMCARD_CONTINUE_WITHOUT_SAVE;
            } else {
                scene->state = MEMORY_CARD_STATE_CREATE_PROMPT;
            }
            scene->frame = 0u;
            scene->selection = 0u;
        }
        return MELEE_VITA_MEMCARD_RUNNING;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATING) {
        if (scene->frame >= 120u) {
            scene->state = MEMORY_CARD_STATE_CREATED;
            scene->frame = 0u;
            melee_vita_log_info("FRONTEND memcard simulated_create_complete");
        }
        return MELEE_VITA_MEMCARD_RUNNING;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATED &&
        (pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) != 0u) {
        melee_vita_menu_sfx_play(scene->menu_sfx,
                                  MELEE_VITA_MENU_SOUND_ACCEPT);
        melee_vita_log_info("FRONTEND memcard leave result=simulated_save");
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

    if (scene->state == MEMORY_CARD_STATE_CHECKING) {
        draw_centered(font, 265, 1.0f, COLOR_WHITE,
                      "Checking save data...");
        return;
    }

    if (melee_vita_game_scene_assets_ready(scene->game_assets)) {
        const bool show_choices =
            scene->state == MEMORY_CARD_STATE_CREATE_PROMPT ||
            scene->state == MEMORY_CARD_STATE_CONTINUE_PROMPT;
        unsigned int line_count = 3u;
        if (scene->state == MEMORY_CARD_STATE_CREATED) line_count = 5u;
        else if (scene->state == MEMORY_CARD_STATE_CONTINUE_PROMPT)
            line_count = 2u;
        melee_vita_game_scene_assets_draw_window(
            scene->game_assets, show_choices, scene->selection, line_count);
    }
    else
        draw_message_window();

    if (scene->state == MEMORY_CARD_STATE_CREATE_PROMPT) {
        if (melee_vita_game_text_ready(scene->game_text)) {
            melee_vita_game_text_draw_message(
                scene->game_text, scene->game_assets, 10u, -14.0f, -9.0f,
                30.8f, 0.079f, 0.079f, 0u, COLOR_WHITE);
            melee_vita_game_text_draw_message(
                scene->game_text, scene->game_assets, 3u, -8.7f, 1.2f,
                2.0f, 0.1f, 0.1f, 1u,
                scene->selection == 0u ? COLOR_GOLD : COLOR_DIM);
            melee_vita_game_text_draw_message(
                scene->game_text, scene->game_assets, 4u, 6.7f, 1.2f,
                2.0f, 0.1f, 0.1f, 1u,
                scene->selection == 1u ? COLOR_GOLD : COLOR_DIM);
            return;
        }
        vita2d_pgf_draw_text(font, 315, 199, COLOR_WHITE, 0.84f,
                             "The Memory Card in Slot A");
        vita2d_pgf_draw_text(font, 315, 228, COLOR_WHITE, 0.84f,
                             "has no saved Game Data.");
        vita2d_pgf_draw_text(font, 315, 257, COLOR_WHITE, 0.84f,
                             "Create Game Data?");

        const uint32_t yes_color =
            scene->selection == 0u ? COLOR_GOLD : COLOR_DIM;
        const uint32_t no_color =
            scene->selection == 1u ? COLOR_GOLD : COLOR_DIM;
        draw_choice_label(font, 381.0f, 317, 1.0f, yes_color, "Yes");
        draw_choice_label(font, 579.0f, 317, 1.0f, no_color, "No");
        return;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATING) {
        if (melee_vita_game_text_ready(scene->game_text)) {
            melee_vita_game_text_draw_message(
                scene->game_text, scene->game_assets, 11u, -14.0f, -9.0f,
                30.8f, 0.079f, 0.079f, 0u, COLOR_WHITE);
            return;
        }
        vita2d_pgf_draw_text(font, 315, 212, COLOR_WHITE, 0.84f,
                             "Creating new Game Data.");
        vita2d_pgf_draw_text(font, 315, 241, COLOR_WHITE, 0.84f,
                             "Do not touch the Memory Card");
        vita2d_pgf_draw_text(font, 315, 270, COLOR_WHITE, 0.84f,
                             "or POWER Button!");
        return;
    }

    if (scene->state == MEMORY_CARD_STATE_CREATED) {
        if (melee_vita_game_text_ready(scene->game_text)) {
            melee_vita_game_text_draw_message(
                scene->game_text, scene->game_assets, 12u, -14.0f, -9.0f,
                30.8f, 0.079f, 0.079f, 0u, COLOR_WHITE);
            return;
        }
        vita2d_pgf_draw_text(font, 315, 198, COLOR_WHITE, 0.72f,
                             "Game Data has been created.");
        vita2d_pgf_draw_text(font, 315, 224, COLOR_WHITE, 0.72f,
                             "This game saves data automatically");
        vita2d_pgf_draw_text(font, 315, 250, COLOR_WHITE, 0.72f,
                             "while you play. Please do not");
        vita2d_pgf_draw_text(font, 315, 276, COLOR_WHITE, 0.72f,
                             "touch the Memory Card or POWER");
        vita2d_pgf_draw_text(font, 315, 302, COLOR_WHITE, 0.72f,
                             "Button while saving or copying.");
        return;
    }

    if (melee_vita_game_text_ready(scene->game_text)) {
        melee_vita_game_text_draw_message(
            scene->game_text, scene->game_assets, 24u, -14.0f, -9.0f,
            30.8f, 0.079f, 0.079f, 0u, COLOR_WHITE);
        melee_vita_game_text_draw_message(
            scene->game_text, scene->game_assets, 2u, -8.7f, -1.3f,
            2.0f, 0.1f, 0.1f, 1u,
            scene->selection == 0u ? COLOR_GOLD : COLOR_DIM);
        melee_vita_game_text_draw_message(
            scene->game_text, scene->game_assets, 5u, 6.7f, -1.3f,
            2.0f, 0.1f, 0.1f, 1u,
            scene->selection == 1u ? COLOR_GOLD : COLOR_DIM);
        return;
    }
    vita2d_pgf_draw_text(font, 315, 219, COLOR_WHITE, 0.82f,
                         "Continue without saving");
    vita2d_pgf_draw_text(font, 315, 249, COLOR_WHITE, 0.82f,
                         "or loading Game Data?");
    const uint32_t ok_color = scene->selection == 0u ? COLOR_GOLD : COLOR_DIM;
    const uint32_t retry_color = scene->selection == 1u ? COLOR_GOLD : COLOR_DIM;
    draw_choice_label(font, 381.0f, 295, 0.96f, ok_color, "OK");
    draw_choice_label(font, 579.0f, 295, 0.80f, retry_color, "Try Again");
}

void melee_vita_memory_card_scene_fini(
    struct melee_vita_memory_card_scene* scene)
{
    if (scene == NULL) return;
    melee_vita_game_scene_assets_free(scene->game_assets);
    scene->game_assets = NULL;
    melee_vita_game_text_free(scene->game_text);
    scene->game_text = NULL;
    melee_vita_menu_sfx_free(scene->menu_sfx);
    scene->menu_sfx = NULL;
}
