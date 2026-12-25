#pragma once
#include <dolphin.h>
void vita_stream_packet(u32 base, u32 index, u32 bytes, u32 end);

// Convert metadata only. The encoded ADPCM samples stay in disc byte order.
static inline void vita_hps_pairs(u16* fields, unsigned count)
{
    for (unsigned i = 0; i < count; ++i) fields[i] = __builtin_bswap16(fields[i]);
}

static inline void vita_hps_header(u32* words)
{
    words[2] = __builtin_bswap32(words[2]);
    words[3] = __builtin_bswap32(words[3]);
    if (!words[2] || !words[3] || words[3] > 2)
        OSPanic(__FILE__, __LINE__, "invalid HPS channels");
    // AX consumes address halves in high/low order, not as native u32s.
    vita_hps_pairs((u16*)(words + 4), words[3] * 28);
}

static inline void vita_hps_block(void* header)
{
    u32* words = header;
    for (int i = 0; i < 3; ++i) words[i] = __builtin_bswap32(words[i]);
    if (!words[0] || words[0] > 0x10000 || (words[0] & 31) || words[1] >= words[0] * 2)
        OSPanic(__FILE__, __LINE__, "invalid HPS packet");
    vita_hps_pairs((u16*)(words + 3), 8);
}

static inline void vita_ssm_header(u32* header, u32 available, int entry, int bank)
{
    for (int i = 0; i < 4; ++i) header[i] = __builtin_bswap32(header[i]);
    if (!header[2] || header[2] > 0x10000 || header[3] > 0x10000 - header[2] ||
        header[0] < 72 * header[2] || header[0] > 136 * header[2] ||
        (header[0] & 7) || !header[1] || (header[1] & 31) || header[1] > available)
        OSPanic(__FILE__, __LINE__, "invalid SSM entry=%d bank=%d available=%u header=%u,%u,%u,%u",
                entry, bank, available, header[0], header[1], header[2], header[3]);
}

static inline void vita_ssm_records(u32* words, const u32* header)
{
    u32 left = header[0] / 4;
    for (u32 i = 0; i < header[2]; ++i) {
        if (left < 2) OSPanic(__FILE__, __LINE__, "short SSM record");
        u32 channels = words[0] = __builtin_bswap32(words[0]);
        words[1] = __builtin_bswap32(words[1]);
        if (!channels || channels > 2 || left < 2 + channels * 16)
            OSPanic(__FILE__, __LINE__, "invalid SSM channels");
        words += 2;
        left -= 2 + channels * 16;
        for (u32 ch = 0; ch < channels; ++ch, words += 16) {
            for (int j = 0; j < 16; ++j) {
                u32 value = __builtin_bswap32(words[j]);
                // Three nibble addresses are u32; the other fields are u16 pairs.
                words[j] = j >= 1 && j <= 3 ? value : (value << 16) | (value >> 16);
            }
            if (words[2] >= header[1] * 2 || words[3] > words[2])
                OSPanic(__FILE__, __LINE__, "SSM sample bounds");
        }
    }
    if (left) OSPanic(__FILE__, __LINE__, "trailing SSM metadata");
}

static inline void vita_sem(u32* words, u32 bytes)
{
    if (bytes & 3) OSPanic(__FILE__, __LINE__, "unaligned SEM");
    for (u32 i = 0; i < bytes / 4; ++i) words[i] = __builtin_bswap32(words[i]);
    u32 pos = 0;
    for (int i = 0; i < 5; ++i) {
        if (pos >= bytes / 4) OSPanic(__FILE__, __LINE__, "short SEM");
        u32 count = words[pos++];
        if (count > bytes / 4 - pos) OSPanic(__FILE__, __LINE__, "SEM count");
        if (i == 1 || i == 3 || i == 4) {
            for (u32 j = 0; j < count; ++j)
                if (words[pos + j] >= bytes || (words[pos + j] & 3))
                    OSPanic(__FILE__, __LINE__, "SEM relocation");
        }
        pos += count;
    }
}
