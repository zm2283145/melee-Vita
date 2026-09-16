#ifndef MELEE_VITA_OPENING_AUDIO_H
#define MELEE_VITA_OPENING_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

struct melee_vita_opening_audio;

/* Loads the original /audio/opening.hps stream from the user's disc image.
 * No Vita audio port is opened until start(), so this can run while the
 * memory-card scene still owns its menu-SFX port. */
struct melee_vita_opening_audio* melee_vita_opening_audio_load(void);
void melee_vita_opening_audio_start(
    struct melee_vita_opening_audio* audio);
void melee_vita_opening_audio_stop(
    struct melee_vita_opening_audio* audio);
void melee_vita_opening_audio_free(
    struct melee_vita_opening_audio* audio);

bool melee_vita_opening_audio_ready(
    const struct melee_vita_opening_audio* audio);
bool melee_vita_opening_audio_finished(
    const struct melee_vita_opening_audio* audio);
uint64_t melee_vita_opening_audio_played_frames(
    const struct melee_vita_opening_audio* audio);

#endif
