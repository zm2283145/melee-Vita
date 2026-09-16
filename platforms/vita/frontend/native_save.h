#ifndef MELEE_VITA_NATIVE_SAVE_H
#define MELEE_VITA_NATIVE_SAVE_H

#include <stdbool.h>

#define MELEE_VITA_SAVE_DIRECTORY "ux0:data/melee/save"
#define MELEE_VITA_SAVE_PATH MELEE_VITA_SAVE_DIRECTORY "/gamedata.sav"

/* Native-frontend game data.  This stands in for the "SuperSmashBros0110290334"
 * memory-card file until the original lbMemCard save logic is wired in; the
 * payload keeps the same size so it can later be replaced in place. */
bool melee_vita_save_exists(void);
int melee_vita_save_create(void);

#endif
