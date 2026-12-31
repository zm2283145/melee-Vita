#pragma once

#include <sysdolphin/baselib/forward.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>
#include <psp2/kernel/processmgr.h>

void notice_init(void);
extern int card_route;
static inline bool live_movie(void) { return card_route == 3; }
extern bool live_css;
extern bool css_stress;
void live_title(void);
void live_menu_exit(void);
void card_log(const char* operation, int raw, int result);
void notice_black(void);
void notice_movie(HSD_SObj* sprite);
extern unsigned movie_draws;
extern unsigned movie_packets;
void notice_movie_next(unsigned index);
void notice_movie_close(void);
void notice_mark_load(HSD_ImageDesc* image);
void notice_mark(HSD_SObj* sprite);
extern unsigned mark_draws;
void notice_fog(HSD_CObj* camera, HSD_Fog* fog);
void notice_lights(HSD_CObj* camera, HSD_LObj* lights);
void notice_movie_load(int entry, void* header);
void notice_clear(GXColor color);
enum { NoticeDisplayModes = 1, NoticeFrameBytes = 1024 * 1024, CssFrameBanks = 3 };
void notice_axis(Mtx view, Vec3 center, Vec3 axis, GXColor color);
void vita_input_schedule(s64 period, void (*sample)(void));
void notice_begin(void);
void notice_camera(Mtx44 projection);
void title_mesh(HSD_Archive* archive, HSD_PObjDesc* polygon, int background);
struct _HSD_TObjDesc;
void model_texture(HSD_ImageDesc* image, struct _HSD_TObjDesc* texture, bool stage);
bool stage_texture_ready(HSD_TObj* texture);
void menu_queue_texture(HSD_ImageDesc* image, struct _HSD_TObjDesc* texture);
void menu_warm_texture(void);
void title_release(void);
void menu_release_prize(HSD_Archive* archive);
unsigned title_bind_images(HSD_Archive* archive);
void title_begin(bool overlap, bool standalone);
void title_resolve(void);
extern bool title_probe;
void title_measure(void);
void title_draw_object(HSD_DObj* object, Mtx model, float sx, float sy);
extern unsigned title_draws, background_draws;
extern const void* css_ready_backdrop;
extern int menu_active;
enum { SharedMenu = 1, CharacterSelect = 2, TrophyLottery = 3 };
extern bool lottery_timing;
static inline bool live_lottery(void)
{
    return menu_active == TrophyLottery && (card_route == 3 || lottery_timing);
}
extern bool lottery_prize_active;
int lottery_prize(int id);
void css_drain_reads(void);
void css_read_frame(void);
extern unsigned css_cache_bytes;
extern unsigned css_reads, css_read_us, css_read_bytes, css_drain_us;
extern unsigned css_relay_reads, css_relay_bytes, css_menu_hits;
extern unsigned menu_draws;
extern unsigned menu_archive_us, menu_upload_us;
extern uint64_t menu_archive_start, menu_first_draw, menu_title_end;
void menu_draw_object(HSD_DObj* object, Mtx view, Mtx model, float sx, float sy,
                      HSD_LObj* lights, HSD_Fog* fog, float depth_scale, float depth_offset);
void notice_material(HSD_MObj* material);
void notice_mesh(HSD_Archive* archive, HSD_PObjDesc* polygon);
void notice_draw_object(HSD_DObj* object, Mtx view, Mtx model);
void notice_background(Mtx view, GXColor color, float l, float t, float r, float b, float z);
void notice_font(unsigned font, HSD_Archive* archive, const u8* images);
unsigned notice_external_glyph(unsigned font, unsigned index);
void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1);
void notice_flush_text(void);
void notice_present(void);
void menu_tick_start(void);
struct OpeningTimes {
    uint64_t begin, tick_start;
    uint64_t post_end, events_end, input_end;
    unsigned pre_audio, pre_output, pre_blocks, polls;
    unsigned css_sound, css_preload;
    unsigned read, prepare, decode, upload, wait, draw, finish, submit;
    unsigned ticks, packets, skipped, cpu;
    unsigned background, bands, glow, lettering, hud, passes, culled;
    unsigned background_passes, reduced_passes, reduced_rays;
    unsigned probe, layers, backdrop_wait, gpu_wait, pipelined;
    unsigned unique, repeated, superseded, hidden;
};
void opening_codec(int stage, int code);
void archives_closed(unsigned count, unsigned displayed, unsigned draws);
extern struct OpeningTimes opening_times;
void notice_finish(void);
