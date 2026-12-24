#pragma once

#include <vita2d.h>

// Returns the vertex count, zero for absent data, or a negative load error.
int load_battlefield(const vita2d_color_vertex** vertices, int textured);
int draw_textured_battlefield(void);
