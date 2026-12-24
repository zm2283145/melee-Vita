#pragma once

#include "model.h"

struct JabBox {
    unsigned bone, damage;
    float radius;
    Vec offset, center, previous;
};

struct Jab {
    struct JabBox boxes[3];
    unsigned start, end, interrupt;
    unsigned angle, growth, fixed, base;
    unsigned victims;
    int active;
};

int load_jab(struct Jab* jab, const unsigned char* ft, unsigned joints, unsigned size);
struct Jab* current_jab(void);
unsigned jab_damage(struct Jab* jab, unsigned target, Vec center, float radius);
unsigned jab_contact(struct Jab* jab, unsigned target, Vec a, Vec b, float radius);
