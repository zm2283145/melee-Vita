#pragma once

#include <vita2d.h>

enum StageMode { Geometry, Textured, Reflections, Background, Animated, GigaBowser, GigaIdle, GigaWalk };

struct Floor { float left, right, y; };
void move_giga_bowser(float stick);

// Returns the vertex count, zero for absent data, or a negative load error.
int load_battlefield(const vita2d_color_vertex** vertices, enum StageMode mode);
int draw_textured_battlefield(unsigned tick);
