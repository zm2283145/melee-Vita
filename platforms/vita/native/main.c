#include <dolphin/mtx.h>
#include <errno.h>
#include <math.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <vita2d.h>
#include "battlefield.h"
#include "match.h"

int draw_overlay(uint64_t now);
enum FrameMode { Present, PrimeReadback, Capture };
static uint64_t draw_us, wait_us;

static int report(const char* message)
{
    puts(message);
    fflush(stdout);
    int fd = sceIoOpen("ux0:data/MLNAT0001.txt",
                       SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
    if (fd < 0) return 1;
    int length = strlen(message);
    int written = sceIoWrite(fd, message, length);
    int newline = sceIoWrite(fd, "\n", 1);
    return sceIoClose(fd) < 0 || written != length || newline != 1;
}

static int draw_flat(const vita2d_color_vertex* stage, unsigned count, unsigned ink)
{
    Vec points[] = { { -3, -1, 0 }, { 3, -1, 0 }, { 0, 2, 0 } };
    Mtx44 screen = { { 100, 0, 0, 480 }, { 0, -100, 0, 272 },
                     { 0, 0, 1, 0 }, { 0, 0, 0, 1 } };
    if (!stage) count = ARRAY_SIZE(points);
    vita2d_color_vertex* vertices = vita2d_pool_memalign(sizeof(*vertices) * count, 16);
    if (!vertices) return 1;
    if (stage) {
        memcpy(vertices, stage, sizeof(*vertices) * count);
    } else {
        for (unsigned i = 0; i < count; ++i) {
            Vec v;
            C_MTXMultVec(screen, &points[i], &v);
            vertices[i] = (vita2d_color_vertex){ v.x, v.y, v.z, ink };
        }
    }
    vita2d_draw_array(SCE_GXM_PRIMITIVE_TRIANGLES, vertices, count);
    return 0;
}

static int draw_fixture(const vita2d_color_vertex* stage, unsigned count,
                        enum StageMode textured, unsigned tick, enum FrameMode mode,
                        uint64_t overlay_time)
{
    const unsigned int ink = RGBA8(32, 208, 176, 255);
    const unsigned int background = RGBA8(12, 18, 32, 255);
    vita2d_set_clear_color(background);
    vita2d_start_drawing();
    vita2d_clear_screen();
    int result = textured ? draw_textured_battlefield(tick) : draw_flat(stage, count, ink);
    if (!result && match.active) result = draw_match_hud();
    if (!result && overlay_time) result = draw_overlay(overlay_time);
    vita2d_end_drawing();
    if (result) {
        report("NATIVE FAIL draw");
        return 1;
    }
    // The next scene reuses the same Vita2D vertex pool.
    uint64_t queued = 0;
    if (match.active && mode == Present && tick >= 120)
        queued = sceKernelGetProcessTimeWide();
    vita2d_wait_rendering_done();
    vita2d_swap_buffers();
    if (queued) {
        draw_us += queued - overlay_time;
        wait_us += sceKernelGetProcessTimeWide() - queued;
    }
    if (mode == Present) return 0;
    SceDisplayFrameBuf fb = { .size = sizeof(fb) };
    if (sceGxmDisplayQueueFinish() < 0 ||
        sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 ||
        !fb.base || fb.width != 960 || fb.height != 544 || fb.pitch < 960) {
        report("NATIVE FAIL display");
        return 1;
    }
    // Vita3K learns which surfaces require CPU synchronization on first read.
    const volatile unsigned int* pixels = fb.base;
    unsigned offset = fighter_camera_offset();
    // A double jump from the top can move both side platforms offscreen.
    int high = offset >= fb.height - 197;
    unsigned row = offset ? (high ? 61 : 197) + offset : stage ? 330 : 272;
    if (row >= fb.height) {
        report("NATIVE FAIL camera");
        return 1;
    }
    unsigned sample = pixels[row * fb.pitch + (high ? 403 : offset ? 209 : 480)];
    unsigned corner = pixels[16 * fb.pitch + 16];
    if (mode == PrimeReadback) return 0;
    unsigned expected = textured ? RGBA8(248, 246, 251, 255) :
                        stage ? RGBA8(102, 180, 192, 255) : ink;
    if (offset) {
        // Either side platform may be obscured by the fighter.
        expected = RGBA8(110, 86, 155, 255);
        if (!high && sample != expected) sample = pixels[row * fb.pitch + 597];
    }
    unsigned center = pixels[272 * fb.pitch + 480];
    unsigned expected_corner = textured >= Background ? RGBA8(14, 19, 26, 194) : background;
    unsigned expected_center = textured >= Background ? RGBA8(17, 20, 29, 194) : background;
    if (textured == Animated) {
        if (tick == 100 || tick == 300) expected_corner = RGBA8(17, 20, 29, 194);
        if (tick == 200) expected_corner = RGBA8(14, 19, 29, 194);
    }
    if (textured == GigaBowser) expected_center = RGBA8(120, 106, 58, 255);
    int wrong_center = textured < GigaWalk &&
        (textured == GigaIdle ? center == expected_center : center != expected_center);
    if (sample != expected || (!(overlay_time && textured == Animated) &&
        (corner != expected_corner || (stage && wrong_center)))) {
        char message[96];
        snprintf(message, sizeof(message), "NATIVE FAIL pixels %08x %08x %08x",
                 sample, corner, center);
        report(message);
        return 1;
    }
    char path[64] = "ux0:data/MLNAT0001.rgba";
    if ((textured == Animated || textured >= GigaIdle) && !overlay_time)
        snprintf(path, sizeof(path), "ux0:data/MLNAT0001-%u.rgba", tick);
    int fd = sceIoOpen(path,
                       SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) {
        report("NATIVE FAIL capture open");
        return 1;
    }
    for (unsigned y = 0; y < fb.height; ++y) {
        const unsigned* row = (const unsigned*) fb.base + y * fb.pitch;
        if (sceIoWrite(fd, row, fb.width * 4) != (int) fb.width * 4) {
            sceIoClose(fd);
            report("NATIVE FAIL capture write");
            return 1;
        }
    }
    if (sceIoClose(fd) < 0) {
        report("NATIVE FAIL capture close");
        return 1;
    }
    return 0;
}

static float horizontal(const SceCtrlData* pad)
{
    if (pad->buttons & (SCE_CTRL_RIGHT | SCE_CTRL_LEFT))
        return !!(pad->buttons & SCE_CTRL_RIGHT) - !!(pad->buttons & SCE_CTRL_LEFT);
    return (pad->lx - 128) / (pad->lx < 128 ? 128.0f : 127.0f);
}

struct Input { unsigned until, buttons; unsigned char lx; };
static const struct Input inputs[] = {
    {0, 0, 128}, {2, SCE_CTRL_RIGHT, 128}, {7, SCE_CTRL_RIGHT, 128},
    {45, SCE_CTRL_RIGHT, 128}, {65, 0, 128}, {95, 0, 128},
    {140, 0, 0}, {330, 0, 0}, {360, SCE_CTRL_LEFT, 128}, {700, 0, 255},
    // Jump past the right edge, then hold jump through the center respawn.
    {723, SCE_CTRL_CROSS, 255}, {758, SCE_CTRL_CROSS, 128}, {769, SCE_CTRL_CROSS, 128},
    {780, 0, 128}, {786, SCE_CTRL_CROSS, 128}, {787, SCE_CTRL_CROSS, 128},
    {794, 0, 128}, {803, 0, 128}, {816, 0, 128}, {824, 0, 128},
    // Resume walking, jump through the right platform, land and walk off.
    {860, 0, 128}, {905, SCE_CTRL_RIGHT, 128}, {935, SCE_CTRL_RIGHT, 128},
    {950, 0, 128}, {973, SCE_CTRL_CROSS, 128}, {979, 0, 128},
    {1010, 0, 128}, {1053, SCE_CTRL_LEFT, 128}, {1080, 0, 128},
    // Tap jump opposite facing to take a backward short hop.
    {1100, 0, 128}, {1101, SCE_CTRL_CROSS, 255}, {1113, 0, 255}, {1125, 0, 128},
    // Climb from the right platform to the high center platform.
    {1160, 0, 128}, {1180, 0, 255}, {1195, 0, 128},
    {1224, SCE_CTRL_CROSS, 128}, {1255, 0, 128},
    {1278, SCE_CTRL_CROSS, 0}, {1284, 0, 128}, {1315, 0, 128},
    // Same jump with Cross held, stale Down, then a fresh descent flick.
    {1339, SCE_CTRL_CROSS, 128}, {1340, SCE_CTRL_CROSS, 128}, {1345, SCE_CTRL_CROSS, 128},
    {1359, SCE_CTRL_CROSS, 128}, {1390, 0, 128},
    {1397, SCE_CTRL_CROSS, 128}, {1414, SCE_CTRL_DOWN, 128}, {1415, SCE_CTRL_DOWN, 128},
    {1420, SCE_CTRL_DOWN, 128}, {1434, 0, 128}, {1465, 0, 128},
    {1472, SCE_CTRL_CROSS, 128}, {1489, 0, 128}, {1490, SCE_CTRL_DOWN, 128},
    {1495, 0, 128}, {1505, 0, 128}, {1540, 0, 128},
    // Compare a rejected third press with a clean double jump after landing.
    {1547, SCE_CTRL_CROSS, 128}, {1563, 0, 128}, {1564, SCE_CTRL_CROSS, 128},
    {1579, 0, 128}, {1581, SCE_CTRL_CROSS, 128}, {1586, 0, 128}, {1650, 0, 128},
    {1657, SCE_CTRL_CROSS, 128}, {1673, 0, 128}, {1674, SCE_CTRL_CROSS, 128},
    {1689, 0, 128}, {1696, 0, 128}, {1760, 0, 128},
    // Backward double jump from the top to the left platform.
    {1767, SCE_CTRL_CROSS, 128}, {1783, 0, 128}, {1784, SCE_CTRL_CROSS, 0},
    {1799, 0, 0}, {1836, 0, 0}, {1850, 0, 128}
};

static const struct Input strikes[] = {
    {0, 0, 128}, {1, SCE_CTRL_SQUARE, 128}, {7, SCE_CTRL_SQUARE, 128},
    {8, SCE_CTRL_SQUARE, 128}, {9, SCE_CTRL_SQUARE, 128},
    {11, SCE_CTRL_SQUARE, 128}, {12, SCE_CTRL_SQUARE, 128},
    {25, SCE_CTRL_SQUARE, 128}, {26, SCE_CTRL_SQUARE, 128}, {30, SCE_CTRL_SQUARE, 128},
    {31, 0, 128}, {32, SCE_CTRL_SQUARE, 128}, {39, 0, 128},
    {52, SCE_CTRL_LEFT, 128}, {53, SCE_CTRL_LEFT, 128}, {57, 0, 128},
    {58, SCE_CTRL_SQUARE, 128}, {65, 0, 128}, {66, 0, 128}, {68, 0, 128}, {69, 0, 128},
    {83, 0, 128}, {90, SCE_CTRL_RIGHT, 128}
};

static int check_strike(unsigned tick)
{
    static const Vec targets[] = { {22,8,0}, {-22,8,0}, {0,12,0}, {35,8,0} };
    struct Jab* jab = current_jab();
    unsigned frame = tick >= 57 ? tick - 57 : tick >= 31 ? tick - 31 : tick;
    int active = frame >= 7 && frame < 11;
    if (jab->active != active) {
        report("NATIVE FAIL jab timing");
        return 1;
    }
    for (unsigned i = 0; i < ARRAY_SIZE(targets); ++i) {
        unsigned damage = jab_damage(jab, i, targets[i], 2);
        int hit = (frame == 7 && i == 2) || (frame == 8 && i == (unsigned)(tick >= 57));
        if (damage != (hit ? 5u : 0u)) {
            char line[80];
            snprintf(line, sizeof(line), "NATIVE FAIL jab tick %u target %u damage %u",
                     tick, i, damage);
            report(line);
            return 1;
        }
    }
    return 0;
}

static struct Controls cpu(unsigned i, unsigned tick)
{
    const struct Player* p = &match.players[i];
    const struct Player* other = &match.players[1-i];
    float dx = other->x - p->x;
    struct Controls input = {0};
    if (other->respawn) return input;
    if (fabsf(dx) > 30 || dx * p->facing < 0) input.stick = dx > 0 ? 1 : -1;
    else input.attack = (tick + i*23) % (i ? 73 : 61) == 0;
    input.jump = other->y > p->y + 25 && tick % 40 == 0;
    return input;
}

static int update_fighter(const SceCtrlData* pad, unsigned tick, int replay)
{
    float down = pad->buttons & SCE_CTRL_DOWN ? 1.0f : (pad->ly - 128) / 127.0f;
    if (match.active) {
        static int manual, select_held;
        if ((pad->buttons & SCE_CTRL_SELECT) && !select_held) manual = !manual;
        select_held = pad->buttons & SCE_CTRL_SELECT;
        struct Controls a = {horizontal(pad), down, !!(pad->buttons & SCE_CTRL_CROSS),
                             !!(pad->buttons & SCE_CTRL_SQUARE)};
        struct Controls b = {(pad->rx - 128) / 128.0f, (pad->ry - 128) / 127.0f,
                             !!(pad->buttons & SCE_CTRL_TRIANGLE), !!(pad->buttons & SCE_CTRL_CIRCLE)};
        if (replay) a = cpu(0, tick);
        if (!manual) b = cpu(1, tick);
        if (!update_match(a, b, pad->buttons & SCE_CTRL_START)) return 0;
        report("NATIVE FAIL match update");
        return 1;
    }
    if (move_giga_bowser(horizontal(pad), !!(pad->buttons & SCE_CTRL_CROSS), down,
                         !!(pad->buttons & SCE_CTRL_SQUARE))) {
        report("NATIVE FAIL fighter update");
        return 1;
    }
    return 0;
}

static int capture_pose(const vita2d_color_vertex* stage, int count, enum StageMode mode,
                        unsigned tick, uint64_t now)
{
    // Prime all three surfaces then capture at a frozen pose and timestamp
    // so readback stalls never enter the FPS window.
    for (int i = 1; i <= 6; ++i)
        if (draw_fixture(stage, count, mode, tick, i == 6 ? Capture : PrimeReadback, now))
            return 1;
    return 0;
}

static int match_replay(const vita2d_color_vertex* stage, int count)
{
    struct Player* a = &match.players[0];
    struct Player* b = &match.players[1];
    unsigned losses = 0, returns = 0, hits = 0;
    int launched = 0, recovered = 0, edge_hit = 0;
    for (unsigned tick = 0; tick < 1500; ++tick) {
        struct Controls p1 = {0}, p2 = {0};
        p1.attack = tick == 0 || tick == 50 || tick == 152;
        p2.attack = tick == 100;
        if (tick >= 150) p1.stick = -1;
        // Push P1 over the edge with a real hit. On later stocks jump past it.
        if (tick >= 180 && !losses) {
            if (b->x > a->floors[0].left + 30) p2.stick = -1;
            else if (a->x == a->floors[0].left && !edge_hit) p2.attack = 1;
        } else if (losses && !a->respawn && a->x < -79) {
            p1.jump = 1;
        }
        unsigned before = b->percent, stocks = a->stocks, returning = a->respawn == 1;
        if (update_match(p1, p2, 0)) break;
        if (b->percent != before) {
            if (b->percent != before + 5 || !b->stun || b->gait != DamageN1) break;
            ++hits;
        }
        if (!losses && a->percent == 10 && a->stun && a->x < a->floors[0].left)
            edge_hit = 1;
        if (b->stun && b->y > 0.9f && b->x > 16) launched = 1;
        if (launched && !b->stun && b->gait == Wait) recovered = 1;
        if (tick == 49 && (!recovered || b->percent != 5)) break;
        if (tick == 149 && (hits != 2 || a->percent != 5 || b->percent != 10)) break;
        if (tick == 175 && (b->percent != 10 || a->facing != -1)) break;
        if (stocks != a->stocks) {
            if (a->stocks + 1 != stocks || !a->respawn || !edge_hit) break;
            ++losses;
        }
        if (returning) {
            if (a->percent || !a->protection || a->y != match.arena.rebirth[0].y) break;
            ++returns;
        }
        if (tick == 0 || tick == 11 || tick == 49 || tick == 61 || tick == 111 ||
            tick == 160 || (returning && returns == 1) || match.winner) {
            if (capture_pose(stage, count, Versus, tick, 0)) return 1;
        }
        if (match.winner) {
            if (losses != 3 || returns != 2 || match.winner != 2 || hits != 2) break;
            if (update_match(p1, p2, 1) || match.winner || a->stocks != 3 ||
                b->stocks != 3 || a->percent || b->percent) break;
            return capture_pose(stage, count, Versus, tick + 1, 0);
        }
    }
    char line[144];
    snprintf(line, sizeof(line), "NATIVE FAIL match hits=%u damage=%u,%u KO=%u return=%u launch=%d recovery=%d x=%d,%d gait=%d,%d edge=%d",
             hits, a->percent, b->percent, losses, returns, launched, recovered,
             (int)(a->x*100), (int)(b->x*100), a->gait, b->gait, edge_hit);
    report(line);
    return 1;
}

int main(void)
{
    if (report("NATIVE START")) return 1;
    FILE* mode = fopen("ux0:data/MLNAT0001.textured", "rb");
    enum StageMode textured = Geometry;
    if (mode) {
        int value = fgetc(mode);
        if (value == EOF && feof(mode)) value = Textured;
        if (fclose(mode) || value < Textured || value > Versus) {
            report("NATIVE FAIL mode");
            return 1;
        }
        textured = value;
    } else if (errno != ENOENT) {
        report("NATIVE FAIL mode");
        return 1;
    }
    int seconds = 30;
    FILE* duration = fopen("ux0:data/MLNAT0001.duration", "rb");
    if (duration) {
        seconds = fgetc(duration);
        if (fclose(duration) || seconds == EOF) {
            report("NATIVE FAIL duration");
            return 1;
        }
    } else if (errno != ENOENT) {
        report("NATIVE FAIL duration");
        return 1;
    }
    if (!vita2d_init_advanced((textured == Versus ? 2 : 1) * 1024 * 1024)) {
        report("NATIVE FAIL init");
        return 1;
    }
    const vita2d_color_vertex* stage = NULL;
    int count = load_battlefield(&stage, textured);
    if (count < 0 || (textured && !count)) {
        char message[64];
        snprintf(message, sizeof(message), "NATIVE FAIL Battlefield %d", count);
        report(message);
        return 1;
    }
    int result = 0;
    int replay = 0;
    const struct Input* sequence = inputs;
    unsigned steps = ARRAY_SIZE(inputs);
    if (textured >= GigaWalk) {
        FILE* file = fopen("ux0:data/MLNAT0001.replay", "rb");
        if (file) {
            int value = fgetc(file);
            int valid = value == 'J' || (value == EOF && feof(file));
            if (fclose(file) || !valid) {
                report("NATIVE FAIL replay");
                return 1;
            }
            if (value == 'J') {
                sequence = strikes;
                steps = ARRAY_SIZE(strikes);
            }
            replay = 1;
        } else if (errno != ENOENT) {
            report("NATIVE FAIL replay");
            return 1;
        }
    }
    if (seconds) {
        if (textured >= GigaWalk && !replay && sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG) < 0) {
            report("NATIVE FAIL controller mode");
            return 1;
        }
        uint64_t deadline = sceKernelGetProcessTimeWide() + seconds * 1000000ULL;
        uint64_t warm = 0, slowest = 0, previous = 0, updates = 0;
        unsigned over20 = 0;
        for (unsigned tick = 0; !result; ++tick) {
            uint64_t now = sceKernelGetProcessTimeWide();
            if (match.active && tick >= 120) {
                if (!warm) warm = now;
                else {
                    uint64_t dt = now - previous;
                    if (dt > slowest) slowest = dt;
                    if (dt > 20000) ++over20;
                }
                previous = now;
            }
            if (now >= deadline && tick >= 6) {
                if (warm && tick > 120) {
                    char line[192];
                    snprintf(line, sizeof(line), "MATCH frames=%u us=%u max_us=%u over20=%u update_us=%u draw_us=%u wait_us=%u damage=%u,%u",
                             tick-120, (unsigned)(now-warm), (unsigned)slowest, over20,
                             (unsigned)updates, (unsigned)(draw_us-updates), (unsigned)wait_us,
                             match.players[0].percent, match.players[1].percent);
                    if (report(line)) return 1;
                }
                result = capture_pose(stage, count, textured, tick, now);
                break;
            }
            if (textured >= GigaWalk) {
                SceCtrlData pad = { .ly = 128 };
                if (replay && match.active) {
                    pad.lx = pad.rx = pad.ry = 128;
                } else if (replay) {
                    unsigned i = 1;
                    unsigned step = sequence == strikes ? tick % 31 : tick;
                    while (i + 1 < steps && step >= sequence[i].until) ++i;
                    pad.buttons = sequence[i].buttons;
                    pad.lx = sequence[i].lx;
                } else if (sceCtrlPeekBufferPositive(0, &pad, 1) != 1) {
                    report("NATIVE FAIL controller read");
                    return 1;
                }
                if (update_fighter(&pad, tick, replay)) return 1;
                if (warm) updates += sceKernelGetProcessTimeWide() - now;
            }
            result = draw_fixture(stage, count, textured, tick, Present, now);
        }
    } else if (match.active) {
        result = match_replay(stage, count);
    } else if (textured == GigaWalk) {
        // Replay controller samples through the live update, rendering checkpoints only.
        unsigned tick = 0;
        for (unsigned i = 0; i < steps && !result; ++i) {
            SceCtrlData pad = { .buttons = sequence[i].buttons, .lx = sequence[i].lx, .ly = 128 };
            for (; tick < sequence[i].until; ++tick) {
                if (update_fighter(&pad, tick, 0)) return 1;
                if (sequence == strikes && check_strike(tick)) return 1;
            }
            result = capture_pose(stage, count, textured, tick, 0);
        }
    } else {
        for (int frame = 1; frame <= 60 && !result; ++frame)
            result = draw_fixture(stage, count, textured, 0,
                                  frame == 60 ? Capture : PrimeReadback, 0);
        if (textured == Animated || textured == GigaIdle) {
            unsigned end = textured == Animated ? 400 : 200;
            for (unsigned tick = 1; tick <= end && !result; ++tick) {
                int capture = tick % (end / 4) == 0 || (textured == GigaIdle && tick == 199);
                result = draw_fixture(stage, count, textured, tick,
                                      capture ? Capture : PrimeReadback, 0);
            }
        }
    }
    // The queue is drained. Let process exit reclaim this one-shot context;
    // vita2d_fini hangs on stock Vita3K 4221 after framebuffer readback.
    if (!result)
        result = report(match.active ? "NATIVE PASS match" :
                        sequence == strikes ? "NATIVE PASS jab" :
                        textured == GigaWalk ? "NATIVE PASS giga-walk" :
                        textured == GigaIdle ? "NATIVE PASS giga-idle" :
                        textured == GigaBowser ? "NATIVE PASS giga-bowser" :
                        textured == Animated ? "NATIVE PASS animated" :
                        textured == Background ? "NATIVE PASS background" :
                        textured == Reflections ? "NATIVE PASS reflections" :
                        textured ? "NATIVE PASS textured" :
                        stage ? "NATIVE PASS Battlefield" : "NATIVE PASS pixels");
    sceKernelExitProcess(result);
    return result;
}
