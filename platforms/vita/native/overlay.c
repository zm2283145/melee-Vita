#include <vita2d.h>
#include <stdio.h>
#include <string.h>
#include "match.h"

// Five-bit rows keep the probe independent of installed firmware fonts.
static const unsigned char glyphs[][7] = {
    {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14}, {0,0,0,0,0,6,6}, {31,16,16,30,16,16,16},
    {30,17,17,30,16,16,16}, {15,16,16,14,1,1,30}, {17,27,21,21,17,17,17},
    {0,0,0,14,0,0,0}, {25,26,2,4,8,11,19}, {17,17,17,21,21,21,10},
    {14,4,4,4,4,4,14}, {17,25,25,21,19,19,17}, {31,4,4,4,4,4,4},
    {14,17,17,31,17,17,17}, {30,17,17,30,20,18,17}, {30,17,17,17,17,17,30}
};

static void quad(vita2d_color_vertex** next, int x, int y, int w, int h, unsigned color)
{
    vita2d_color_vertex* v = *next;
    v[0] = (vita2d_color_vertex){ x, y, 0, color };
    v[1] = (vita2d_color_vertex){ x + w, y, 0, color };
    v[2] = (vita2d_color_vertex){ x, y + h, 0, color };
    v[3] = v[2];
    v[4] = v[1];
    v[5] = (vita2d_color_vertex){ x + w, y + h, 0, color };
    *next += 6;
}

static void text(vita2d_color_vertex** next, int x, int top, const char* value, unsigned color)
{
    static const char alphabet[] = "0123456789.FPSM-%WINTARD";
    for (; *value; ++value, x += 12) {
        if (*value == ' ') continue;
        const unsigned char* rows = glyphs[strchr(alphabet, *value) - alphabet];
        for (int y = 0; y < 7; ++y)
            for (int col = 0; col < 5; ++col)
                if (rows[y] & (16 >> col))
                    quad(next, x + col * 2, top + y * 2, 2, 2, color);
    }
}

int draw_match_hud(void)
{
    vita2d_color_vertex* v = vita2d_pool_memalign(6 * (7 + 44 * 35) * sizeof(*v), 16);
    if (!v) return -1;
    vita2d_color_vertex* next = v;
    unsigned panel = RGBA8(5, 11, 20, 255);
    for (unsigned i = 0; i < 2; ++i) {
        const struct Player* p = &match.players[i];
        unsigned ink = i ? RGBA8(90,200,255,255) : RGBA8(255,128,100,255);
        int x = i ? 660 : 100;
        char label[20];
        snprintf(label, sizeof(label), "P%u %3u%%  S %u", i+1, p->percent, p->stocks);
        quad(&next, x, 486, 176, 34, panel);
        text(&next, x+12, 496, label, ink);
        if (!p->respawn && p->stocks) {
            int left = (int)(480 + 4*p->x);
            int top = (int)(308 - 4*p->y + fighter_camera_offset()) + 12;
            quad(&next, left-12, top, 24, 4, ink);
            if (p->protection) quad(&next, left-12, top+5, 24, 2, RGBA8(255,255,255,255));
        }
    }
    if (match.winner) {
        quad(&next, 358, 88, 244, 34, panel);
        text(&next, 378, 98, match.winner == 1 ? "P1 WINS - START" :
             match.winner == 2 ? "P2 WINS - START" : "DRAW - START", RGBA8(255,255,255,255));
    }
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, v, next - v);
    return 0;
}

int draw_overlay(uint64_t now)
{
    enum { Window = 30 };
    static uint64_t previous, intervals[Window], total;
    static unsigned cursor, count;
    if (previous && now > previous) {
        total -= intervals[cursor];
        intervals[cursor] = now - previous;
        total += intervals[cursor];
        cursor = (cursor + 1) % Window;
        if (count < Window) ++count;
    }
    previous = now;
    char fps[12] = "   --.-", ms[12] = "   --.-";
    if (count) {
        // Both values come from the same window of frame-start timestamps.
        unsigned rate = (10000000ULL * count + total / 2) / total;
        unsigned duration = (total + 50 * count) / (100 * count);
        snprintf(fps, sizeof(fps), "%5u.%u", rate / 10, rate % 10);
        snprintf(ms, sizeof(ms), "%5u.%u", duration / 10, duration % 10);
    }
    vita2d_color_vertex* vertices = vita2d_pool_memalign(
        (2 + (5 + strlen(fps) + strlen(ms)) * 35) * 6 * sizeof(*vertices), 16);
    if (!vertices) return -1;
    vita2d_color_vertex* next = vertices;
    unsigned accent = RGBA8(73, 225, 197, 255);
    unsigned white = RGBA8(245, 248, 255, 255);
    quad(&next, 24, 12, 266, 34, RGBA8(5, 11, 20, 255));
    quad(&next, 24, 12, 3, 34, accent);
    text(&next, 36, 22, "FPS", accent);
    text(&next, 70, 22, fps, white);
    text(&next, 166, 22, "MS", accent);
    text(&next, 194, 22, ms, white);
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, next - vertices);
    return 0;
}
