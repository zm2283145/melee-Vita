#include "jab.h"

#include <math.h>

int load_jab(struct Jab* jab, const unsigned char* ft, unsigned joints, unsigned size)
{
    // ftData.xC[ftCo_SM_Attack11], a Fighter_WaitAnimData in the pinned PlGk.
    const unsigned char* action = link_at(ft + 12) + 46 * 24;
    if (word(action + 4) != 278240 || word(action + 8) != size ||
        strcmp((const char*) link_at(action), "PlyGkoopa5K_Share_ACTION_Attack11_figatree"))
        return -50;
    const unsigned char* cmd = link_at(action + 12);
    const unsigned char* limit = link_at(action + 24 + 12);
    unsigned time = 0, count = 0;
    // Only the commands used by this straight-line, single-group jab.
    while (cmd < limit) {
        unsigned value = word(cmd);
        switch (value >> 26) {
        case 0:
            return count == ARRAY_SIZE(jab->boxes) && jab->start < jab->end &&
                   jab->end <= jab->interrupt ? 0 : -50;
        case 1: time += value & 0x03ffffff; break;
        case 2: time = value & 0x03ffffff; break;
        case 10: cmd += 16; break; // effect
        case 11: {
            // ftAction_8007121C: direct part IDs, signed offsets in joint space.
            if (limit - cmd < 20 || count >= ARRAY_SIZE(jab->boxes) ||
                ((value >> 23) & 7) != count || (value & 0x00780400) ||
                !(word(cmd + 16) & 2)) return -50;
            if (!count) jab->start = time;
            struct JabBox* box = &jab->boxes[count++];
            box->bone = (value >> 11) & 255;
            box->damage = value & 1023;
            unsigned launch = word(cmd + 12);
            unsigned angle = launch >> 23, growth = (launch >> 14) & 511;
            unsigned fixed = (launch >> 5) & 511, base = word(cmd + 16) >> 23;
            if (count > 1 && (angle != jab->angle || growth != jab->growth ||
                fixed != jab->fixed || base != jab->base)) return -50;
            jab->angle = angle;
            jab->growth = growth;
            jab->fixed = fixed;
            jab->base = base;
            box->radius = (word(cmd + 4) >> 16) * 0.003906f;
            box->offset.x = (int16_t) word(cmd + 4) * 0.003906f;
            box->offset.y = (int16_t) (word(cmd + 8) >> 16) * 0.003906f;
            box->offset.z = (int16_t) word(cmd + 8) * 0.003906f;
            if (time != jab->start || box->bone >= joints || !box->damage || !box->radius)
                return -50;
            cmd += 16;
            break;
        }
        case 16: jab->end = time; break;
        case 17: cmd += 8; break; // sound
        case 23: jab->interrupt = time; break;
        case 29: case 43: break;
        default: return -50;
        }
        cmd += 4;
    }
    return -50;
}

static float dot(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

unsigned jab_damage(struct Jab* jab, unsigned target, Vec center, float radius)
{
    return jab_contact(jab, target, center, center, radius);
}

static float clamp_unit(float value)
{
    return fminf(1, fmaxf(0, value));
}

unsigned jab_contact(struct Jab* jab, unsigned target, Vec center, Vec end, float radius)
{
    if (!jab->active || target >= 32 || (jab->victims & (1u << target))) return 0;
    for (unsigned i = 0; i < ARRAY_SIZE(jab->boxes); ++i) {
        const struct JabBox* box = &jab->boxes[i];
        Vec p = box->previous, q = box->center;
        Vec d = { q.x - p.x, q.y - p.y, q.z - p.z };
        Vec v = { center.x - p.x, center.y - p.y, center.z - p.z };
        // Closest points on the swept hit and posed hurt segments. Either can be a sphere.
        Vec e = { end.x - center.x, end.y - center.y, end.z - center.z };
        float a = dot(d,d), b = dot(d,e), c = dot(e,e), dv = dot(d,v), ev = dot(e,v);
        float det = a*c - b*b;
        float t = det > 0 ? clamp_unit((c*dv - b*ev) / det) : 0;
        float s = c ? clamp_unit((b*t - ev) / c) : 0;
        t = a ? clamp_unit((dv + b*s) / a) : 0;
        Vec gap = { v.x + s*e.x - t*d.x, v.y + s*e.y - t*d.y, v.z + s*e.z - t*d.z };
        float reach = radius + box->radius;
        if (dot(gap, gap) <= reach * reach) {
            jab->victims |= 1u << target;
            return box->damage;
        }
    }
    return 0;
}
