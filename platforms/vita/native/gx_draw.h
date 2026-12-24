#pragma once
struct SceGxmContext;

void vita_clear_desc(void);
void vita_GXPosition3f32(float x, float y, float z);
void vita_GXTexCoord2f32(float s, float t);
void vita_GXEnd(void);
void vita_draw_init(struct SceGxmContext* context, void* (*alloc)(const char*, unsigned, int));
void vita_draw_complete(void);
