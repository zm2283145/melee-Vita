#ifndef MELEE_VITA_SCENE_ASSET_H
#define MELEE_VITA_SCENE_ASSET_H

#include <stdint.h>

#include "../bringup_probe.h"

int melee_vita_load_scene_model(const char* disc_path,
                                const char* archive_name,
                                const char* public_name,
                                uint32_t model_index,
                                struct melee_vita_bringup_info* info);

#endif
