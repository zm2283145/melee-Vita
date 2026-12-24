#pragma once

#include <dolphin/dsp.h>

void vita_ar_dispatch(void);
void vita_ax_bind(DSPTaskInfo* task);
const u8* vita_aram(void);
void vita_audio_submit(const s16* samples);
#ifdef VITA_MIXER
enum { VitaPacket = 320 };
int vita_audio_full(void);
void vita_audio_drain(void);
#endif
void vita_audio_poll(void);
u32 vita_audio_frames(void);
const s16* vita_audio_last(void);
