#pragma once

#include <sysdolphin/baselib/forward.h>
#include <dolphin/gx.h>
#include <dolphin/mtx.h>

void notice_init(void);
extern int card_route;
void notice_black(void);
void notice_movie(HSD_SObj* sprite);
extern unsigned movie_draws;
void notice_movie_load(int entry, void* header);
void notice_clear(GXColor color);
enum { NoticeDisplayModes = 1 };
void vita_input_schedule(s64 period, void (*sample)(void));
void notice_begin(void);
void notice_camera(Mtx44 projection);
void notice_material(HSD_MObj* material);
void notice_mesh(HSD_Archive* archive, HSD_PObjDesc* polygon);
void notice_draw_object(HSD_DObj* object, Mtx view, Mtx model);
void notice_background(Mtx view, GXColor color, float l, float t, float r, float b, float z);
void notice_glyph(Mtx view, GXColor color, unsigned glyph, float l, float t, float r, float b,
                  float z, float u0, float v0, float u1, float v1);
void notice_flush_text(void);
void notice_present(void);
void notice_finish(void);
