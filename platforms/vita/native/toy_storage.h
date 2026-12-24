#pragma once
#include <stddef.h>
#include <melee/ty/types.h>

// The original linker placed these five objects at 804A26B8..804A2AA8.
typedef union {
    Toy26B8 state;
    struct {
        struct _Toy_804A26B8_t head;
        char first[0x8c];
        char second[0xfc];
        u16 slots[302];
        ToyAnimState anim;
    } parts;
} VitaToyStorage;

_Static_assert(offsetof(VitaToyStorage, parts.first) == 0xc &&
               offsetof(VitaToyStorage, parts.second) == 0x98 &&
               offsetof(VitaToyStorage, parts.slots) == 0x194 &&
               offsetof(VitaToyStorage, parts.anim) == 0x3f0, "trophy globals");
_Static_assert(offsetof(Toy26B8, x197) == 0x197 &&
               offsetof(Toy26B8, x19A) == 0x19a && offsetof(Toy26B8, x19C) == 0x19c &&
               offsetof(Toy26B8, trophy_flags) == 0x19e &&
               offsetof(Toy26B8, trophy_flags) + sizeof(((Toy26B8*)0)->trophy_flags) == 0x3e8 &&
               offsetof(Toy26B8, selectedIdx) == 0x3e8 &&
               offsetof(Toy26B8, selectedTrophyId) == 0x3ea &&
               offsetof(Toy26B8, trophy_count) == 0x3ec &&
               offsetof(Toy26B8, x3F0_u) == 0x3f0, "trophy reset bounds");

extern VitaToyStorage vita_toy;
#define _Toy_804A26B8 vita_toy.state
#define _Toy_devtext_buf_804A26C4 vita_toy.parts.first
#define _Toy_devtext_buf_804A2750 vita_toy.parts.second
#define Toy_804A284C vita_toy.parts.slots
#define Toy_804A2AA8 vita_toy.parts.anim
