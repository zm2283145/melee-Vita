#pragma once

#include <sysdolphin/baselib/forward.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>

void notice_init(void);
extern int card_route;
extern bool manual_vs;
static inline bool live_movie(void) { return manual_vs; }
void css_read_frame(void);
void css_drain_reads(void);
void opening_codec(int stage, int code);
void notice_stats(int scene, unsigned frames, unsigned elapsed);
#ifdef VITA_MENU_HANDOFF
bool menu_title_active(void);
extern unsigned menu_pages, menu_pooled, menu_images, menu_retire_us, menu_archive_total;
#endif
#ifdef VITA_STADIUM_BENCHMARK
#ifdef VITA_STADIUM_CPU
int benchmark_fighter_thread(void);
#endif
#ifdef VITA_STADIUM_PROFILE
bool benchmark_item_link(unsigned link);
#endif
#ifdef VITA_STADIUM_ANGLES
void benchmark_angle(float angle, float* s, float* c);
#endif
#ifdef VITA_STADIUM_MOTION
void benchmark_motion_tick(unsigned tick);
void benchmark_motion_draw(unsigned batch, float vertex_y, float root_y, float screen_y);
#endif
#ifdef VITA_STADIUM_CLOAK
extern unsigned benchmark_refracted;
#endif
extern const char* benchmark_phase;
#define BENCH_PHASE(name) __atomic_store_n(&benchmark_phase, name, __ATOMIC_RELAXED)
#else
#define BENCH_PHASE(name) ((void)0)
#endif
#ifdef MANUAL_VS_HARDWARE
struct ManualTimes {
#ifdef VITA_STADIUM_PROFILE
    unsigned item_update_us, item_calls;
    unsigned run_us;
    unsigned sprites, sprite_vertices, decode_px, ramp_px, copy_px;
#endif
#if defined(VITA_STADIUM_PROFILE) || defined(VITA_STADIUM_BENCHMARK)
    unsigned item_us, accessory_us, effect_us;
#ifdef VITA_STADIUM_BENCHMARK
    unsigned fountain_setup, fountain_bind, fountain_stars, fountain_halo;
    unsigned item_models, item_lit, item_reused;
#endif
#endif
#ifdef VITA_STADIUM_ANGLES
    unsigned angle_hit, angle_miss;
#endif
    unsigned feed, ground, fighters, objects, particles, world_wait, hud, finish, swap;
#ifdef VITA_CLASSIC_BENCHMARK
    unsigned spark_wait, spark_count, spark_draws;
#endif
    unsigned title_frames, title_begin_us, title_resolve_us;
    unsigned elements, unique, lit, reused, fighter_lit, bone_saved;
    unsigned ground_saved, ground_indices, fighter_indices, ground_dynamic, ground_refresh;
    unsigned indexed, adjacent, matrix_saved, tint_saved, slot_wait, slot_reuses;
    unsigned worker_lit, worker_wait, early_lit, early_us, direct_lit, early_refract;
#ifdef VITA_STADIUM_PREP
    unsigned prep_frames, prep_us, prep_stage, prep_objects, stage_used, objects_used, prep_full;
#endif
#ifdef VITA_STADIUM_480
    unsigned world_width, world_height, upscales, composite_us;
#endif
#ifdef VITA_STADIUM_FAST
    unsigned gpu_cam, gpu_world, gpu_disp, t_pose, t_pal, t_vert;
    unsigned f_ground, f_fighters, f_objects, f_particles;  // the same phases inside offscreen cameras
    unsigned f_mid;  // fighter batches: palette and uniforms before the skinned draw
    unsigned f_pre, f_cpu;  // fighter batches: time before the skinning choice, time on the CPU path
    unsigned g_a, g_c, g_miss;  // ground batch: time before the stream stage, time in it, batches rebuilt
    unsigned g_calls, g_batches;  // ground: draw_model calls, batches that reach the stream stage
    unsigned g_cb, g_model, g_submit;  // ground: stage callbacks, draw_model inside them, submission inside that
#endif
};
extern struct ManualTimes manual_times;
#ifndef VITA_MIX_WORKER
bool manual_movie_active(void);
void manual_movie_finished(void);
#endif
void manual_update_begin(unsigned tick);
void manual_update_end(unsigned tick);
void manual_present_end(void);
void manual_timing_reset(int scene, uint64_t exit_start, uint64_t drained);
extern bool css_hover, css_pick;
extern unsigned css_preload_us;
unsigned manual_proc_time(void);
#define PASS_START(name) uint64_t name = sceKernelGetProcessTimeWide()
#define PASS_END(name, field) do { \
    uint64_t now_us = sceKernelGetProcessTimeWide(); \
    manual_times.field += now_us - (name); \
    (name) = now_us; \
} while (0)
#else
#define PASS_START(name) ((void)0)
#define PASS_END(name, field) ((void)0)
#endif
#if defined(VITA_MIX_WORKER) || defined(VITA_REGULAR_ENDING)
void vita_draw_pump(void);
#define AUDIO_PUMP() vita_draw_pump()
#else
#define AUDIO_PUMP() ((void)0)
#endif
#ifdef VITA_STADIUM_FAST
// Only the benchmark reads a .tune file. Manual play selects rendering bits by stage.
// ticks: length of a short match. stocks: stock count. kinds: a character for each
// player, or -1 for the lineup that players selects.
struct Tune { int w, h, vblank, serial, arm, gpu, cpu3, cached, aux, skip, players, stage, ticks, stocks, kinds[4]; };
extern struct Tune tune;
enum { SkipGround = 1, SkipFighters = 2, SkipObjects = 4, SkipParticles = 8, SkipHud = 16 };
#define SKIPPED(what) (tune.skip & (what))
#else
#define SKIPPED(what) 0
#endif
void notice_black(void);
void notice_movie(HSD_SObj* sprite);
#ifdef VITA_REGULAR_ENDING
bool vita_ending_model(HSD_Archive* archive);
void classic_still_load(const char* path);
void classic_still_draw(HSD_GObj* gobj, intptr_t pass);
#endif
extern unsigned movie_draws;
extern unsigned movie_packets;
void notice_movie_next(unsigned index);
void notice_movie_close(void);
void notice_mark_load(HSD_ImageDesc* image);
void notice_mark(HSD_SObj* sprite);
extern unsigned mark_draws;
void notice_fog(HSD_CObj* camera, HSD_Fog* fog);
void notice_lights(HSD_CObj* camera, HSD_LObj* lights);
void notice_begin_hud_camera(void);
void notice_movie_load(int entry, void* header);
void notice_clear(GXColor color);
enum { NoticeDisplayModes = 1 };
void vita_input_schedule(s64 period, void (*sample)(void));
void notice_begin(void);
void notice_begin_after_world(void);
void retire_stadium_frame(void);
void release_stadium_frame(void);
void stadium_pool_begin(void);
int stadium_pipe_display(void);
void bench_note(const char* line);
void skin_probe(void);
bool stadium_frame_pending(void);
void defer_stadium_frame(void);
struct IndexedRun {
    int pass;
    float projection[16];
    GXColor color;
    const void* image;
};
enum { ResultPanelBytes = 3 * 1024 * 1024 };
void results_prepare(void);
#ifdef VITA_CLASSIC_FIRST_MATCH
void classic_prepare(void);
void classic_pose(int count);
void classic_capture(HSD_CObj* camera, int slot, HSD_ImageDesc* image);
void classic_draw(HSD_CObj* camera, bool team);
void classic_tile(HSD_SObj* sprite);
#endif
void results_background(GXColor color);
void results_fade(GXColor color);
void results_capture(int slot, HSD_ImageDesc* desc, int x, int y);
void results_winner(HSD_CObj* camera, int slot);
void camera_particles(unsigned links, unsigned pass);
void results_effect(HSD_GObj* gobj, intptr_t pass);
#ifdef VITA_ONE_PLAYER
void adventure_ground(HSD_CObj* camera);
#endif
#ifdef VITA_REGULAR_ENDING
void classic_staff_draw(HSD_GObj* gobj, intptr_t pass);
void classic_staff_text(HSD_CObj* camera);
void classic_staff_clear(GXColor color);
#endif
struct vita2d_texture* results_texture(HSD_ImageDesc* desc);
void results_release(void);
void notice_camera(Mtx44 projection);
void title_mesh(HSD_Archive* archive, HSD_PObjDesc* polygon, int background);
void menu_shape_buffers(HSD_PObj* pobj, f32 (**positions)[3], f32 (**normals)[3]);
struct _HSD_TObjDesc;
struct vita2d_texture;
struct vita2d_texture* demo_texture(struct _HSD_TObjDesc* texture);
bool stage_texture_ready(HSD_TObj* texture);
void title_texture(HSD_ImageDesc* image, struct _HSD_TObjDesc* texture);
void menu_queue_texture(HSD_ImageDesc* image, struct _HSD_TObjDesc* texture);
void menu_warm_texture(void);
void title_release(void);
enum { MenuBanks = 3 };
void title_begin(bool reduced, unsigned bank);
void title_resolve(void);
void title_draw_object(HSD_DObj* object, Mtx model, float sx, float sy);
extern unsigned title_draws, background_draws;
extern const void* css_ready_backdrop;
extern int menu_active;
enum { SharedMenu = 1, CharacterSelect = 2, StageSelect = 3, ResultsPanel = 4, ClassicPanel = 5, PanelHalfWidth = 362 };
extern unsigned menu_draws;
extern unsigned menu_archive_us, menu_upload_us;
extern uint64_t menu_archive_start, menu_first_draw, menu_title_end;
void menu_draw_object(HSD_DObj* object, Mtx view, Mtx model, float sx, float sy,
                      HSD_LObj* lights, HSD_Fog* fog);
void notice_material(HSD_MObj* material);
void notice_mesh(HSD_Archive* archive, HSD_PObjDesc* polygon);
void notice_draw_object(HSD_DObj* object, Mtx view, Mtx model);
void notice_background(Mtx view, GXColor color, float l, float t, float r, float b, float z);
void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1);
void notice_font(unsigned font, HSD_Archive* archive, const u8* images);
unsigned notice_external_glyph(unsigned font, unsigned index);
void notice_flush_text(void);
void notice_text_clip(HSD_CObj* camera, Vec3 top, Vec3 bottom);
void notice_present(void);
void notice_finish(void);
#ifdef VITA_DEBUG_FRAME_DUMP
#define NOTICE_END_FRAME 278
#else
#define NOTICE_END_FRAME 272
#endif
