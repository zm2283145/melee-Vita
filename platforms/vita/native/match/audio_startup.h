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
    unsigned late, starved, max_wait_us;
    u64 first, last, last_nonzero;
};
extern struct MovieAudio movie_audio;
#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
void vita_movie_pcm_finish(void);
#endif
#endif
extern int vita_cpu3, vita_pcm_mask, vita_pcm_set, vita_pcm_read;
int vita_audio_full(void);
int vita_audio_queued(void);
#if defined(VITA_CLASSIC_BENCHMARK) || defined(VITA_ADVENTURE_BENCHMARK)
void classic_audio_sample(int page, unsigned age);
#endif
void vita_audio_drain(void);
#endif
void vita_audio_poll(void);
#if defined(VITA_MIX_WORKER) || defined(VITA_REGULAR_ENDING)
void vita_audio_pump(void);
#endif
#ifdef VITA_MIX_WORKER
void vita_mix_join(void);
#endif
u32 vita_audio_frames(void);
const s16* vita_audio_last(void);
