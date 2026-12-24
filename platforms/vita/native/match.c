#include "match.h"
#include <math.h>

// Field adapters for ftColl_80079AB0, not binary overlays of PowerPC structs.
typedef struct {
    int x2225_b7, stamina_dead;
    struct { float x1830_percent, x1838_percentTemp; } dmg;
} Fighter;
typedef struct { int x24, x28, x2C; } HitCapsule;
typedef struct {
    float xF4, xF8, x108, x110, x114, x118, x11C, x120;
    int x6D4, x6D8;
} ftCommonData;
static ftCommonData common;
static ftCommonData* const p_ftCommonData = &common;
#include <knockback.inc>

struct Match match;
static struct Player initial;
static float launch_scale, stun_scale, decay;

static void spawn(unsigned i, unsigned stocks, int rebirth)
{
    struct Player* p = &match.players[i];
    *p = initial;
    p->facing = i ? -1 : 1;
    p->stocks = stocks;
    p->x = -16 * p->facing;
    if (rebirth) {
        p->x = match.arena.rebirth[i].x;
        p->y = match.arena.rebirth[i].y;
        p->protection = 60;
        p->gait = Fall;
        p->jumps_used = 1;
    }
}

static void restart(void)
{
    match.winner = 0;
    for (unsigned i = 0; i < 2; ++i) spawn(i, 3, 0);
}

int load_match(const struct Arena* arena)
{
    static unsigned char data[149101];
    static const unsigned char hash[] = {
        0x63,0x84,0x13,0x36,0x33,0x7e,0xb5,0xa7,0x36,0x6b,0x06,0xcc,0xc6,0x0e,0xa4,0xbd,
        0x37,0xc3,0x60,0x4a,0xb5,0x6e,0x19,0x93,0x9d,0x78,0xb9,0xaa,0x9c,0xdd,0x23,0x4c
    };
    unsigned char* root;
    int result = load_archive("ux0:data/PlCo.dat", data, sizeof(data), hash, "ftLoadCommonData", &root);
    if (result <= 0) return result ? result : -53;
    const unsigned char* c = link_at(root);
    common = (ftCommonData){ scalar(c+0xf4), scalar(c+0xf8), scalar(c+0x108),
        scalar(c+0x110), scalar(c+0x114), scalar(c+0x118), scalar(c+0x11c), scalar(c+0x120),
        0, 0 };
    launch_scale = scalar(c+0x100);
    stun_scale = scalar(c+0x154);
    decay = scalar(c+0x204);
    initial = match.players[0];
    match.arena = *arena;
    restart();
    return 0;
}

static void launch(struct Player* p, const struct Player* attacker, unsigned damage)
{
    const struct Jab* j = &attacker->jab;
    Fighter victim = { .dmg = {p->percent, damage} };
    HitCapsule hit = { j->growth, j->fixed, j->base };
    float kb = ftColl_80079AB0(&victim, &hit, damage, 1, 1, 1, scalar(p->attrs + 0x88));
    float angle = j->angle * (3.14159265f / 180);
    p->percent += damage;
    if (p->percent > 999) p->percent = 999;
    p->stun = (unsigned)fmaxf(1, kb * stun_scale);
    p->facing = p->x < attacker->x ? 1 : -1;
    p->kb_x = -p->facing * kb * launch_scale * cosf(angle);
    p->kb_y = kb * launch_scale * sinf(angle);
    p->frame = p->speed = p->vy = 0;
    p->gait = DamageN1;
    p->jab.active = p->fast_fall = 0;
    if (!p->jumps_used) p->jumps_used = 1;
}

static int advance(unsigned i, struct Controls input)
{
    struct Player* p = &match.players[i];
    if (p->respawn) {
        if (!--p->respawn) spawn(i, p->stocks, 1);
        return 0;
    }
    if (p->protection) --p->protection;
    if (input.attack) p->protection = 0;
    if (!p->stun) return step_player(p, input.stick, input.jump, input.down, input.attack);

    p->held = input.jump;
    p->attack_held = input.attack;
    p->frame = fminf(11, p->frame + 1);
    float speed = hypotf(p->kb_x, p->kb_y);
    float factor = speed > decay ? (speed - decay) / speed : 0;
    p->kb_x *= factor;
    p->kb_y *= factor;
    p->speed = p->kb_x;
    p->vy = fmaxf(-scalar(p->attrs + 0x60), p->vy - scalar(p->attrs + 0x5c));
    float gravity = p->vy;
    p->vy += p->kb_y;
    fall_step(p);
    if (!p->jumps_used) {
        p->stun = 0;
    } else {
        p->vy = gravity;
        if (!--p->stun) {
            p->gait = Fall;
            p->frame = 0;
            p->vy += p->kb_y;
        }
    }
    return 0;
}

int update_match(struct Controls a, struct Controls b, int start)
{
    int pressed = start && !match.start_held;
    match.start_held = start;
    if (match.winner) {
        if (pressed) restart();
        return 0;
    }
    if (advance(0, a) || advance(1, b)) return -1;
    struct Player* p = match.players;
    unsigned damage[2] = {0};
    // Fighter_procAttackColl precedes Fighter_procCollResolve for both players.
    for (unsigned i = 0; i < 2; ++i)
        if (hit_player(&p[i], &p[1-i].jab, &damage[i])) return -1;
    for (unsigned i = 0; i < 2; ++i) {
        struct Player* v = &p[i];
        if (damage[i]) launch(v, &p[1-i], damage[i]);
        if (v->respawn) continue;
        Vec hi = match.arena.upper_left, lo = match.arena.lower_right;
        if (v->x < hi.x || v->x > lo.x || v->y < lo.y || v->y > hi.y) {
            --v->stocks;
            v->respawn = 60;
            v->jab.active = 0;
            v->y = 0;
        }
    }
    if (!p[0].stocks || !p[1].stocks)
        match.winner = p[0].stocks ? 1 : p[1].stocks ? 2 : 3;
    return 0;
}
