#pragma once

#include "battlefield.h"
#include "jab.h"

enum Motion { Wait, Slow, Middle, Fast, Squat, JumpF, JumpB, Fall, Landing,
              JumpAerialF, JumpAerialB, FallAerial, Attack11, DamageN1 };
struct Player {
    struct Floor floors[FloorCount];
    unsigned ground;
    Mtx camera;
    float x, speed, frame, accel_mul, accel_base, max_speed, friction, rates[3];
    float y, vy;
    const unsigned char* attrs;
    int held, short_hop, attack_held;
    unsigned jumps_used, down_ticks;
    int fast_fall;
    enum Motion gait;
    int facing;
    struct Jab jab;
    unsigned stocks, percent, stun, respawn, protection;
    float kb_x, kb_y;
};

struct Controls { float stick, down; int jump, attack; };
struct Arena { Vec upper_left, lower_right, rebirth[2]; };
struct Match {
    struct Player players[2];
    struct Arena arena;
    unsigned winner;
    int active, start_held;
};
extern struct Match match;
int load_match(const struct Arena* arena);
int update_match(struct Controls a, struct Controls b, int start);
int draw_match_hud(void);
int step_player(struct Player* walk, float stick, int jump, float down, int attack);
int hit_player(struct Player* victim, struct Jab* attack, unsigned* damage);
void fall_step(struct Player* walk);
