#pragma once

#include <dolphin/dsp.h>

void vita_ar_dispatch(void);
void vita_ax_bind(DSPTaskInfo* task);
const u8* vita_aram(void);
void vita_audio_submit(const s16* samples);
#ifdef VITA_MIXER
enum { VitaPacket = 320 };
#ifdef DIRECT_NOTICE
struct MovieAudio {
    unsigned blocks, nonzero, silent, longest_silence, max_gap_us;
    u64 first, last, last_nonzero;
};
extern struct MovieAudio movie_audio;
struct MenuAudio {
    unsigned blocks, silent, clipped, peak, late, max_gap_us, starved, max_wait_us;
};
void vita_menu_audio_sample(struct MenuAudio* sample);
unsigned vita_audio_lead_us(void);
void vita_audio_refill(void);
#endif
extern int vita_cpu3, vita_pcm_mask, vita_pcm_set, vita_pcm_read;
int vita_audio_full(void);
void vita_audio_drain(void);
#endif
void vita_audio_poll(void);
u32 vita_audio_frames(void);
const s16* vita_audio_last(void);
