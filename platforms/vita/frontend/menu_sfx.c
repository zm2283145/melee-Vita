#include "menu_sfx.h"

#include "../disc_probe.h"
#include "../vita_log.h"

#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISC_HEADER_FST_OFFSET 0x424u
#define OUTPUT_RATE 32000u
#define OUTPUT_GRAIN 512u
#define MENU_SOUND_COUNT 3u
/* lbAudioAx_80024030 submits event IDs AC/AD/AE. smash2.sem resolves those
 * command streams to main.ssm sample IDs 75/76/77 respectively. */
#define MENU_SOUND_FIRST_ID 0x75u

struct menu_sound {
    uint32_t rate;
    uint16_t loop;
    uint16_t format;
    uint32_t loop_address;
    uint32_t end_address;
    uint32_t start_address;
    int16_t coefficients[8][2];
    uint16_t predictor_scale;
    int16_t yn1;
    int16_t yn2;
};

struct decoder_state {
    const struct menu_sound* sound;
    uint32_t address;
    uint32_t phase;
    uint16_t predictor_scale;
    int32_t yn1;
    int32_t yn2;
    int16_t previous;
    int16_t current;
    int active;
};

struct melee_vita_menu_sfx {
    unsigned char* ssm;
    uint32_t ssm_size;
    uint32_t sample_offset;
    struct menu_sound sounds[MENU_SOUND_COUNT];
    volatile int requested_sound;
    volatile int running;
    SceUID thread;
};

static uint16_t be16(const unsigned char* p)
{
    return (uint16_t) ((uint16_t) p[0] << 8u | p[1]);
}

static uint32_t be32(const unsigned char* p)
{
    return (uint32_t) p[0] << 24u | (uint32_t) p[1] << 16u |
           (uint32_t) p[2] << 8u | p[3];
}

static int16_t be_s16(const unsigned char* p)
{
    return (int16_t) be16(p);
}

static int read_at(FILE* file, uint32_t offset, void* destination, size_t size)
{
    return fseek(file, (long) offset, SEEK_SET) == 0 &&
           fread(destination, 1, size, file) == size;
}

static int find_disc_file(FILE* file, const char* wanted,
                          uint32_t* offset_out, uint32_t* size_out)
{
    unsigned char header[12];
    if (!read_at(file, DISC_HEADER_FST_OFFSET, header, sizeof(header)))
        return 0;
    const uint32_t fst_offset = be32(header);
    const uint32_t fst_size = be32(header + 4u);
    unsigned char root[12];
    if (fst_size < 12u || !read_at(file, fst_offset, root, sizeof(root)) ||
        (be32(root) >> 24u) != 1u)
        return 0;
    const uint32_t entries = be32(root + 8u);
    const uint32_t strings = fst_offset + entries * 12u;
    if (entries == 0u || strings >= fst_offset + fst_size) return 0;
    for (uint32_t i = 1u; i < entries; ++i) {
        unsigned char entry[12];
        if (!read_at(file, fst_offset + i * 12u, entry, sizeof(entry)))
            return 0;
        const uint32_t type_name = be32(entry);
        if ((type_name >> 24u) != 0u) continue;
        const uint32_t name_offset = type_name & UINT32_C(0x00ffffff);
        if (strings + name_offset >= fst_offset + fst_size) continue;
        char name[64] = { 0 };
        if (fseek(file, (long) (strings + name_offset), SEEK_SET) != 0)
            return 0;
        for (uint32_t n = 0u; n + 1u < sizeof(name); ++n) {
            const int c = fgetc(file);
            if (c <= 0) break;
            name[n] = (char) c;
        }
        if (strcmp(name, wanted) == 0) {
            *offset_out = be32(entry + 4u);
            *size_out = be32(entry + 8u);
            return 1;
        }
    }
    return 0;
}

static int parse_sounds(struct melee_vita_menu_sfx* audio)
{
    if (audio->ssm_size < 0x20u) return 0;
    const uint32_t header_size = be32(audio->ssm);
    const uint32_t entry_count = be32(audio->ssm + 8u);
    const uint32_t first_id = be32(audio->ssm + 12u);
    audio->sample_offset = (header_size + 0x10u + 31u) & ~31u;
    if (header_size > audio->ssm_size - 0x10u ||
        audio->sample_offset >= audio->ssm_size ||
        first_id > MENU_SOUND_FIRST_ID)
        return 0;

    const unsigned char* cursor = audio->ssm + 0x10u;
    const unsigned char* header_end = cursor + header_size;
    uint32_t loaded = 0u;
    for (uint32_t entry = 0u; entry < entry_count; ++entry) {
        if ((size_t) (header_end - cursor) < 8u) return 0;
        const uint32_t voices = be32(cursor);
        const uint32_t rate = be32(cursor + 4u);
        const uint64_t entry_size = 8u + (uint64_t) voices * 0x40u;
        if (voices == 0u || entry_size > (uint64_t) (header_end - cursor))
            return 0;
        const uint32_t sound_id = first_id + entry;
        if (sound_id >= MENU_SOUND_FIRST_ID &&
            sound_id < MENU_SOUND_FIRST_ID + MENU_SOUND_COUNT) {
            const unsigned char* voice = cursor + 8u;
            struct menu_sound* sound =
                &audio->sounds[sound_id - MENU_SOUND_FIRST_ID];
            sound->rate = rate;
            sound->loop = be16(voice);
            sound->format = be16(voice + 2u);
            sound->loop_address = be32(voice + 4u);
            sound->end_address = be32(voice + 8u);
            sound->start_address = be32(voice + 12u);
            for (uint32_t coefficient = 0u; coefficient < 8u; ++coefficient) {
                sound->coefficients[coefficient][0] =
                    be_s16(voice + 0x10u + coefficient * 4u);
                sound->coefficients[coefficient][1] =
                    be_s16(voice + 0x12u + coefficient * 4u);
            }
            sound->predictor_scale = be16(voice + 0x32u);
            sound->yn1 = be_s16(voice + 0x34u);
            sound->yn2 = be_s16(voice + 0x36u);
            ++loaded;
        }
        cursor += (uint32_t) entry_size;
    }
    return loaded == MENU_SOUND_COUNT;
}

static int16_t clamp_s16(int64_t value)
{
    return value > 32767 ? 32767 : value < -32768 ? -32768 : (int16_t) value;
}

static int decode_one(const struct melee_vita_menu_sfx* audio,
                      struct decoder_state* decoder, int16_t* sample)
{
    const struct menu_sound* sound = decoder->sound;
    const unsigned char* data = audio->ssm + audio->sample_offset;
    const uint32_t data_size = audio->ssm_size - audio->sample_offset;
    if (!decoder->active || sound->format != 0u) return 0;
    if ((decoder->address & 15u) == 0u) {
        if ((decoder->address >> 1u) >= data_size) return 0;
        decoder->predictor_scale = data[decoder->address >> 1u];
        decoder->address += 2u;
    }
    if ((decoder->address >> 1u) >= data_size) return 0;
    const uint8_t packed = data[decoder->address >> 1u];
    int32_t nibble = (decoder->address & 1u) != 0u
        ? packed & 15u : packed >> 4u;
    if (nibble >= 8) nibble -= 16;
    const uint32_t coefficient = (decoder->predictor_scale >> 4u) & 7u;
    const int32_t scale = 1 << (decoder->predictor_scale & 15u);
    const int64_t decoded = (int64_t) nibble * scale * 2048 + 1024 +
        (int64_t) sound->coefficients[coefficient][0] * decoder->yn1 +
        (int64_t) sound->coefficients[coefficient][1] * decoder->yn2;
    *sample = clamp_s16(decoded >> 11u);
    decoder->yn2 = decoder->yn1;
    decoder->yn1 = *sample;
    if (decoder->address == sound->end_address) {
        if (sound->loop != 0u) {
            decoder->address = sound->loop_address;
        } else {
            decoder->active = 0;
        }
    } else {
        ++decoder->address;
    }
    return 1;
}

static int audio_thread(SceSize argument_size, void* argument)
{
    (void) argument_size;
    struct melee_vita_menu_sfx* audio = *(struct melee_vita_menu_sfx**) argument;
    const int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM,
        OUTPUT_GRAIN, OUTPUT_RATE, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) {
        melee_vita_log_info("FRONTEND menu audio port failed=%d", port);
        return port;
    }
    int16_t output[OUTPUT_GRAIN * 2u];
    struct decoder_state decoder;
    memset(&decoder, 0, sizeof(decoder));
    while (audio->running != 0) {
        const int requested = audio->requested_sound;
        if (requested >= 0 && requested < (int) MENU_SOUND_COUNT) {
            audio->requested_sound = -1;
            memset(&decoder, 0, sizeof(decoder));
            decoder.sound = &audio->sounds[requested];
            decoder.address = decoder.sound->start_address;
            decoder.predictor_scale = decoder.sound->predictor_scale;
            decoder.yn1 = decoder.sound->yn1;
            decoder.yn2 = decoder.sound->yn2;
            decoder.active = 1;
            decode_one(audio, &decoder, &decoder.current);
        }
        for (uint32_t frame = 0u; frame < OUTPUT_GRAIN; ++frame) {
            if (decoder.active) {
                decoder.phase += decoder.sound->rate;
                while (decoder.phase >= OUTPUT_RATE && decoder.active) {
                    decoder.previous = decoder.current;
                    decode_one(audio, &decoder, &decoder.current);
                    decoder.phase -= OUTPUT_RATE;
                }
            }
            const int32_t mixed = decoder.active
                ? (int32_t) decoder.previous +
                  ((int32_t) (decoder.current - decoder.previous) *
                   (int32_t) decoder.phase) / (int32_t) OUTPUT_RATE
                : 0;
            output[frame * 2u] = (int16_t) mixed;
            output[frame * 2u + 1u] = (int16_t) mixed;
        }
        sceAudioOutOutput(port, output);
    }
    sceAudioOutReleasePort(port);
    return 0;
}

struct melee_vita_menu_sfx* melee_vita_menu_sfx_load(void)
{
    struct melee_vita_menu_sfx* audio = calloc(1, sizeof(*audio));
    if (audio == NULL) return NULL;
    audio->requested_sound = -1;
    audio->thread = -1;
    FILE* disc = fopen(MELEE_VITA_DISC_PATH, "rb");
    uint32_t file_offset = 0u;
    if (disc == NULL || !find_disc_file(disc, "main.ssm", &file_offset,
                                        &audio->ssm_size) ||
        audio->ssm_size > 4u * 1024u * 1024u) {
        if (disc != NULL) fclose(disc);
        free(audio);
        return NULL;
    }
    audio->ssm = malloc(audio->ssm_size);
    if (audio->ssm == NULL ||
        !read_at(disc, file_offset, audio->ssm, audio->ssm_size)) {
        fclose(disc);
        free(audio->ssm);
        free(audio);
        return NULL;
    }
    fclose(disc);
    if (!parse_sounds(audio)) {
        free(audio->ssm);
        free(audio);
        return NULL;
    }
    audio->running = 1;
    audio->thread = sceKernelCreateThread("melee menu audio", audio_thread,
                                          0x10000100, 0x10000, 0, 0, NULL);
    if (audio->thread < 0 ||
        sceKernelStartThread(audio->thread, sizeof(audio), &audio) < 0) {
        if (audio->thread >= 0) sceKernelDeleteThread(audio->thread);
        free(audio->ssm);
        free(audio);
        return NULL;
    }
    melee_vita_log_info(
        "FRONTEND original menu SFX ready events=AC,AD,AE samples=75,76,77");
    return audio;
}

void melee_vita_menu_sfx_play(struct melee_vita_menu_sfx* audio,
                              enum melee_vita_menu_sound sound)
{
    if (audio == NULL || (unsigned int) sound >= MENU_SOUND_COUNT) return;
    audio->requested_sound = (int) sound;
}

void melee_vita_menu_sfx_free(struct melee_vita_menu_sfx* audio)
{
    if (audio == NULL) return;
    audio->running = 0;
    if (audio->thread >= 0) {
        sceKernelWaitThreadEnd(audio->thread, NULL, NULL);
        sceKernelDeleteThread(audio->thread);
    }
    free(audio->ssm);
    free(audio);
}
