#include "opening_movie.h"
#include "opening_audio.h"

#include "../disc_probe.h"
#include "../vita_log.h"

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/gxm.h>
#include <turbojpeg.h>
#include <vita2d.h>

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DISC_HEADER_FST_OFFSET 0x424u
#define MTH_HEADER_SIZE 0x40u
#define MTH_MAX_COMPRESSED_SIZE (4u * 1024u * 1024u)
#define MTH_MAX_FRAME_COUNT (128u * 1024u)
#define MTH_READ_CACHE_SIZE (1u * 1024u * 1024u)
#define OPENING_FIRST_RATE_FRAMES 1250u
#define OPENING_FAST_RATE_FRAMES 394u
#define OPENING_DECODE_SCALE_NUMERATOR 1
#define OPENING_DECODE_SCALE_DENOMINATOR 2
#define OPENING_AUDIO_RATE 32000u
#define VIDEO_THREAD_PRIORITY 0x10000100
#define VIDEO_THREAD_STACK (128u * 1024u)

enum decode_state {
    DECODE_IDLE = 0,
    DECODE_REQUESTED,
    DECODE_BUSY,
};

struct mth_frame_entry {
    uint32_t offset;
    uint32_t size;
};

struct melee_vita_opening_movie {
    FILE* disc;
    uint32_t file_offset;
    uint32_t file_size;
    uint32_t maximum_frame_size;
    uint32_t compressed_capacity;
    uint32_t width;
    uint32_t height;
    uint32_t decoded_width;
    uint32_t decoded_height;
    uint32_t frame_rate;
    uint32_t frame_count;
    uint32_t first_frame_offset;
    uint32_t first_frame_size;
    struct mth_frame_entry* frame_index;
    struct melee_vita_opening_audio* audio;

    unsigned char* read_cache;
    uint32_t read_cache_capacity;
    uint32_t read_cache_offset;
    uint32_t read_cache_size;
    unsigned char* compressed;
    unsigned char* standard_jpeg;
    size_t standard_jpeg_capacity;
    vita2d_texture* textures[2];
    tjhandle jpeg;
    SceUID thread;

    volatile int running;
    volatile int decode_state;
    volatile int ready;
    volatile int fatal_error;
    volatile uint32_t requested_frame;
    volatile int requested_buffer;
    volatile uint32_t ready_frame;
    volatile int ready_buffer;

    int current_buffer;
    uint32_t current_frame;
    uint32_t previous_buttons;
    uint64_t start_time;
    uint64_t last_present_time;
    uint64_t read_us;
    uint64_t bridge_us;
    uint64_t decode_us;
    uint64_t read_cache_bytes;
    uint32_t decoded_frames;
    uint32_t decode_warnings;
    uint32_t read_cache_hits;
    uint32_t read_cache_refills;
    uint32_t direct_reads;
    bool active;
    bool clock_started;
    bool audio_stopped;
};

static uint32_t be32(const unsigned char* p)
{
    return (uint32_t) p[0] << 24u | (uint32_t) p[1] << 16u |
           (uint32_t) p[2] << 8u | p[3];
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
    if (fst_size < sizeof(root) ||
        !read_at(file, fst_offset, root, sizeof(root)) ||
        (be32(root) >> 24u) != 1u)
        return 0;
    const uint32_t entries = be32(root + 8u);
    const uint32_t strings = fst_offset + entries * 12u;
    if (entries == 0u || strings >= fst_offset + fst_size) return 0;

    for (uint32_t index = 1u; index < entries; ++index) {
        unsigned char entry[12];
        if (!read_at(file, fst_offset + index * 12u, entry, sizeof(entry)))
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

static int frame_in_file(const struct melee_vita_opening_movie* movie,
                         uint32_t offset, uint32_t size)
{
    return size >= 8u && size <= MTH_MAX_COMPRESSED_SIZE &&
           offset <= movie->file_size && size <= movie->file_size - offset;
}

static int frame_range_valid(const struct melee_vita_opening_movie* movie,
                             uint32_t offset, uint32_t size)
{
    return size <= movie->compressed_capacity &&
           frame_in_file(movie, offset, size);
}

/* Keep ISO access forward and coarse-grained.  Seeking to every compressed
 * frame costs substantially more on Vita than copying it from a small cache.
 * Offsets are relative to the MTH, while read_at() takes an ISO offset. */
static int cached_range(struct melee_vita_opening_movie* movie,
                        uint32_t offset, uint32_t size,
                        const unsigned char** data_out)
{
    if (movie->read_cache == NULL || data_out == NULL ||
        offset > movie->file_size || size > movie->file_size - offset ||
        size > movie->read_cache_capacity)
        return 0;

    if (offset >= movie->read_cache_offset) {
        const uint32_t relative = offset - movie->read_cache_offset;
        if (relative <= movie->read_cache_size &&
            size <= movie->read_cache_size - relative) {
            *data_out = movie->read_cache + relative;
            ++movie->read_cache_hits;
            return 1;
        }
    }

    uint32_t refill_size = movie->file_size - offset;
    if (refill_size > movie->read_cache_capacity)
        refill_size = movie->read_cache_capacity;
    if (refill_size < size ||
        !read_at(movie->disc, movie->file_offset + offset,
                 movie->read_cache, refill_size)) {
        movie->read_cache_size = 0u;
        return 0;
    }

    movie->read_cache_offset = offset;
    movie->read_cache_size = refill_size;
    movie->read_cache_bytes += refill_size;
    ++movie->read_cache_refills;
    *data_out = movie->read_cache;
    return 1;
}

static void reset_read_cache_stats(struct melee_vita_opening_movie* movie)
{
    movie->read_cache_offset = 0u;
    movie->read_cache_size = 0u;
    movie->read_cache_bytes = 0u;
    movie->read_cache_hits = 0u;
    movie->read_cache_refills = 0u;
    movie->direct_reads = 0u;
}

/* MTH frames form a forward chain: the first big-endian word of each frame is
 * the byte size of the following frame.  Resolve that chain once at load time
 * instead of seeking through every skipped header on the decode thread.  The
 * resulting table is 24,288 bytes for MvOpen's 3,036 frames and also gives us
 * the true maximum frame size (the file's header is short by 0x20 bytes). */
static int build_frame_index(struct melee_vita_opening_movie* movie)
{
    if (movie->frame_count == 0u ||
        movie->frame_count > MTH_MAX_FRAME_COUNT ||
        movie->frame_count > movie->file_size / 8u ||
        movie->frame_count > SIZE_MAX / sizeof(*movie->frame_index))
        return 0;

    movie->frame_index = calloc(movie->frame_count,
                                sizeof(*movie->frame_index));
    if (movie->frame_index == NULL) return 0;

    uint32_t offset = movie->first_frame_offset;
    uint32_t size = movie->first_frame_size;
    uint32_t true_maximum = 0u;
    const uint64_t started = sceKernelGetProcessTimeWide();
    for (uint32_t frame = 0u; frame < movie->frame_count; ++frame) {
        if (!frame_in_file(movie, offset, size)) return 0;

        movie->frame_index[frame].offset = offset;
        movie->frame_index[frame].size = size;
        if (size > true_maximum) true_maximum = size;

        const unsigned char* next_bytes = NULL;
        if (!cached_range(movie, offset, sizeof(uint32_t), &next_bytes))
            return 0;

        const uint32_t end = offset + size;
        if (frame + 1u == movie->frame_count) {
            /* The FST size is authoritative.  Reject truncated chains and
             * unexpected trailing data rather than indexing beyond the MTH. */
            if (end != movie->file_size) return 0;
        } else {
            offset = end;
            size = be32(next_bytes);
        }
    }

    movie->compressed_capacity = true_maximum;
    melee_vita_log_info(
        "FRONTEND movie index build_us=%llu refills=%u hits=%u bytes=%llu",
        (unsigned long long) (sceKernelGetProcessTimeWide() - started),
        movie->read_cache_refills, movie->read_cache_hits,
        (unsigned long long) movie->read_cache_bytes);
    reset_read_cache_stats(movie);
    return true_maximum >= 8u;
}

static void choose_decode_size(struct melee_vita_opening_movie* movie)
{
    movie->decoded_width = movie->width;
    movie->decoded_height = movie->height;

    int factor_count = 0;
    const tjscalingfactor* factors = tjGetScalingFactors(&factor_count);
    for (int i = 0; factors != NULL && i < factor_count; ++i) {
        if (factors[i].num == OPENING_DECODE_SCALE_NUMERATOR &&
            factors[i].denom == OPENING_DECODE_SCALE_DENOMINATOR) {
            movie->decoded_width = (uint32_t) TJSCALED(
                (int) movie->width, factors[i]);
            movie->decoded_height = (uint32_t) TJSCALED(
                (int) movie->height, factors[i]);
            return;
        }
    }
}

/* THP stores an otherwise ordinary baseline JPEG with the entropy-coded scan
 * already unescaped.  A normal JPEG decoder interprets an unescaped 0xff byte
 * in that scan as a marker, so TurboJPEG stops early and returns a mostly
 * neutral frame.  Restore JPEG byte stuffing (0xff -> 0xff 0x00) between the
 * SOS header and the final EOI marker before handing the frame to TurboJPEG.
 *
 * MvOpen.mth does not use JPEG restart intervals.  Reject one if it appears
 * rather than accidentally converting a restart marker into entropy data. */
static int make_standard_jpeg(const unsigned char* source,
                              size_t source_size,
                              unsigned char* destination,
                              size_t destination_capacity,
                              size_t* destination_size,
                              uint32_t* stuffed_bytes)
{
    if (source == NULL || destination == NULL || destination_size == NULL ||
        source_size < 4u || source[0] != 0xffu || source[1] != 0xd8u)
        return 0;

    size_t position = 2u;
    size_t scan_start = 0u;
    int has_restart_interval = 0;
    while (position + 1u < source_size) {
        if (source[position] != 0xffu) return 0;
        while (position < source_size && source[position] == 0xffu)
            ++position;
        if (position >= source_size) return 0;
        const unsigned char marker = source[position++];
        if (marker == 0xd8u) continue;
        if (marker == 0xd9u) return 0;
        if (marker >= 0xd0u && marker <= 0xd7u) continue;
        if (marker == 0x01u) continue;
        if (position + 2u > source_size) return 0;
        const size_t segment_size =
            ((size_t) source[position] << 8u) | source[position + 1u];
        if (segment_size < 2u || segment_size > source_size - position)
            return 0;
        if (marker == 0xddu) has_restart_interval = 1;
        position += segment_size;
        if (marker == 0xdau) {
            scan_start = position;
            break;
        }
    }
    if (scan_start == 0u || has_restart_interval) return 0;

    size_t eoi = source_size;
    for (size_t i = source_size - 1u; i > scan_start; --i) {
        if (source[i - 1u] == 0xffu && source[i] == 0xd9u) {
            eoi = i - 1u;
            break;
        }
    }
    if (eoi == source_size) return 0;

    if (scan_start > destination_capacity) return 0;
    memcpy(destination, source, scan_start);
    size_t output = scan_start;
    uint32_t stuffing = 0u;
    for (size_t i = scan_start; i < eoi; ++i) {
        if (output >= destination_capacity) return 0;
        destination[output++] = source[i];
        if (source[i] == 0xffu) {
            if (output >= destination_capacity) return 0;
            destination[output++] = 0x00u;
            ++stuffing;
        }
    }
    if (destination_capacity - output < 2u) return 0;
    destination[output++] = 0xffu;
    destination[output++] = 0xd9u;
    *destination_size = output;
    if (stuffed_bytes != NULL) *stuffed_bytes = stuffing;
    return 1;
}

static int decode_thread(SceSize argument_size, void* argument)
{
    (void) argument_size;
    struct melee_vita_opening_movie* movie =
        *(struct melee_vita_opening_movie**) argument;

    while (__atomic_load_n(&movie->running, __ATOMIC_ACQUIRE) != 0) {
        if (__atomic_load_n(&movie->decode_state, __ATOMIC_ACQUIRE) !=
            DECODE_REQUESTED) {
            sceKernelDelayThread(1000u);
            continue;
        }
        __atomic_store_n(&movie->decode_state, DECODE_BUSY,
                         __ATOMIC_RELEASE);
        const uint32_t target = __atomic_load_n(
            &movie->requested_frame, __ATOMIC_RELAXED);
        const int buffer = __atomic_load_n(
            &movie->requested_buffer, __ATOMIC_RELAXED);
        int failed = target >= movie->frame_count || buffer < 0 || buffer > 1;
        uint32_t source_offset = 0u;
        uint32_t source_size = 0u;
        const unsigned char* source = NULL;
        if (!failed) {
            source_offset = movie->frame_index[target].offset;
            source_size = movie->frame_index[target].size;
            const uint64_t started = sceKernelGetProcessTimeWide();
            if (!frame_range_valid(movie, source_offset, source_size)) {
                failed = 1;
            } else if (source_size <= movie->read_cache_capacity) {
                if (!cached_range(movie, source_offset, source_size,
                                  &source))
                    failed = 1;
            } else {
                ++movie->direct_reads;
                if (!read_at(movie->disc,
                             movie->file_offset + source_offset,
                             movie->compressed, source_size)) {
                    failed = 1;
                } else {
                    source = movie->compressed;
                }
            }
            movie->read_us += sceKernelGetProcessTimeWide() - started;
        }

        if (!failed) {
            size_t jpeg_size = 0u;
            uint32_t stuffed_bytes = 0u;
            const uint64_t bridge_started = sceKernelGetProcessTimeWide();
            if (!make_standard_jpeg(
                    source + 4u, (size_t) source_size - 4u,
                    movie->standard_jpeg, movie->standard_jpeg_capacity,
                    &jpeg_size, &stuffed_bytes)) {
                melee_vita_log_info(
                    "FRONTEND movie THP-JPEG bridge failed frame=%u bytes=%u",
                    target, source_size - 4u);
                failed = 1;
            }
            movie->bridge_us +=
                sceKernelGetProcessTimeWide() - bridge_started;
            unsigned char* output = vita2d_texture_get_datap(
                movie->textures[buffer]);
            const int pitch = (int) vita2d_texture_get_stride(
                movie->textures[buffer]);
            const uint64_t started = sceKernelGetProcessTimeWide();
            const int result = failed ? -1 : tjDecompress2(
                movie->jpeg, movie->standard_jpeg, (unsigned long) jpeg_size,
                output, (int) movie->decoded_width, pitch,
                (int) movie->decoded_height, TJPF_RGBA,
                TJFLAG_FASTUPSAMPLE | TJFLAG_FASTDCT);
            const uint64_t elapsed = sceKernelGetProcessTimeWide() - started;
            movie->decode_us += elapsed;
            ++movie->decoded_frames;
            if (!failed && result != 0 &&
                tjGetErrorCode(movie->jpeg) == TJERR_FATAL) {
                melee_vita_log_info(
                    "FRONTEND movie fatal JPEG frame=%u error=%s", target,
                    tjGetErrorStr2(movie->jpeg));
                failed = 1;
            } else if (!failed && result != 0) {
                ++movie->decode_warnings;
                if (movie->decode_warnings == 1u) {
                    melee_vita_log_info(
                        "FRONTEND movie first JPEG warning frame=%u "
                        "error=%s input=%u bridged=%u stuffed=%u",
                        target, tjGetErrorStr2(movie->jpeg), source_size - 4u,
                        (unsigned int) jpeg_size, stuffed_bytes);
                }
            }
            if (!failed &&
                (movie->decoded_frames == 1u ||
                 movie->decoded_frames % 120u == 0u)) {
                melee_vita_log_info(
                    "FRONTEND movie perf frame=%u read_us=%llu bridge_us=%llu "
                    "decode_us=%llu total_us=%llu cache=%u/%u bytes=%llu "
                    "direct=%u warnings=%u",
                    target,
                    (unsigned long long) (movie->read_us /
                                           movie->decoded_frames),
                    (unsigned long long) (movie->bridge_us /
                                           movie->decoded_frames),
                    (unsigned long long) (movie->decode_us /
                                           movie->decoded_frames),
                    (unsigned long long) ((movie->read_us +
                                           movie->bridge_us +
                                           movie->decode_us) /
                                          movie->decoded_frames),
                    movie->read_cache_hits, movie->read_cache_refills,
                    (unsigned long long) movie->read_cache_bytes,
                    movie->direct_reads,
                    movie->decode_warnings);
            }
        }

        if (failed) {
            __atomic_store_n(&movie->fatal_error, 1, __ATOMIC_RELEASE);
            __atomic_store_n(&movie->decode_state, DECODE_IDLE,
                             __ATOMIC_RELEASE);
            continue;
        }

        __atomic_store_n(&movie->ready_frame, target, __ATOMIC_RELAXED);
        __atomic_store_n(&movie->ready_buffer, buffer, __ATOMIC_RELAXED);
        __atomic_store_n(&movie->ready, 1, __ATOMIC_RELEASE);
        __atomic_store_n(&movie->decode_state, DECODE_IDLE,
                         __ATOMIC_RELEASE);
    }
    return 0;
}

static uint64_t opening_total_ticks(uint32_t frame_count)
{
    const uint32_t first = frame_count < OPENING_FIRST_RATE_FRAMES
        ? frame_count : OPENING_FIRST_RATE_FRAMES;
    const uint32_t after_first = frame_count - first;
    const uint32_t fast = after_first < OPENING_FAST_RATE_FRAMES
        ? after_first : OPENING_FAST_RATE_FRAMES;
    const uint32_t final = after_first - fast;
    return (uint64_t) first * 2u + fast + (uint64_t) final * 2u;
}

static uint32_t frame_for_tick(uint64_t tick, uint32_t frame_count)
{
    if (frame_count == 0u) return 0u;
    const uint64_t first_ticks =
        (uint64_t) OPENING_FIRST_RATE_FRAMES * 2u;
    if (tick < first_ticks)
        return (uint32_t) (tick / 2u) < frame_count
            ? (uint32_t) (tick / 2u) : frame_count - 1u;
    tick -= first_ticks;
    if (tick < OPENING_FAST_RATE_FRAMES) {
        const uint64_t frame = OPENING_FIRST_RATE_FRAMES + tick;
        return frame < frame_count ? (uint32_t) frame : frame_count - 1u;
    }
    tick -= OPENING_FAST_RATE_FRAMES;
    const uint64_t frame = OPENING_FIRST_RATE_FRAMES +
                           OPENING_FAST_RATE_FRAMES + tick / 2u;
    return frame < frame_count ? (uint32_t) frame : frame_count - 1u;
}

static uint32_t frame_ticks(uint32_t frame)
{
    return frame >= OPENING_FIRST_RATE_FRAMES &&
                   frame < OPENING_FIRST_RATE_FRAMES + OPENING_FAST_RATE_FRAMES
        ? 1u : 2u;
}

static void request_frame(struct melee_vita_opening_movie* movie,
                          uint32_t frame, int buffer)
{
    if (frame >= movie->frame_count ||
        __atomic_load_n(&movie->ready, __ATOMIC_ACQUIRE) != 0 ||
        __atomic_load_n(&movie->decode_state, __ATOMIC_ACQUIRE) != DECODE_IDLE)
        return;
    /* The worker writes directly into texture memory.  Make sure the previous
     * frame has finished sampling the inactive texture before handing it back
     * to the decoder. */
    vita2d_wait_rendering_done();
    __atomic_store_n(&movie->requested_frame, frame, __ATOMIC_RELAXED);
    __atomic_store_n(&movie->requested_buffer, buffer, __ATOMIC_RELAXED);
    __atomic_store_n(&movie->decode_state, DECODE_REQUESTED,
                     __ATOMIC_RELEASE);
}

static void discard_ready(struct melee_vita_opening_movie* movie)
{
    __atomic_store_n(&movie->ready, 0, __ATOMIC_RELEASE);
}

static void present_ready(struct melee_vita_opening_movie* movie,
                          uint64_t now)
{
    movie->current_frame = __atomic_load_n(
        &movie->ready_frame, __ATOMIC_RELAXED);
    movie->current_buffer = __atomic_load_n(
        &movie->ready_buffer, __ATOMIC_RELAXED);
    movie->last_present_time = now;
    discard_ready(movie);
}

static void stop_opening_audio(struct melee_vita_opening_movie* movie,
                               const char* reason)
{
    if (movie == NULL || movie->audio == NULL || movie->audio_stopped) return;
    movie->audio_stopped = true;
    const uint64_t played =
        melee_vita_opening_audio_played_frames(movie->audio);
    uint64_t wall_frames = 0u;
    if (movie->clock_started) {
        const uint64_t now = sceKernelGetProcessTimeWide();
        wall_frames = (now - movie->start_time) * OPENING_AUDIO_RATE /
                      UINT64_C(1000000);
    }
    melee_vita_log_info(
        "FRONTEND opening audio stop reason=%s played=%llu wall=%llu "
        "delta=%lld finished=%u",
        reason,
        (unsigned long long) played,
        (unsigned long long) wall_frames,
        (long long) played - (long long) wall_frames,
        melee_vita_opening_audio_finished(movie->audio) ? 1u : 0u);
    melee_vita_opening_audio_stop(movie->audio);
}

struct melee_vita_opening_movie* melee_vita_opening_movie_load(void)
{
    struct melee_vita_opening_movie* movie = calloc(1, sizeof(*movie));
    if (movie == NULL) return NULL;
    movie->thread = -1;
    movie->current_buffer = -1;
    movie->current_frame = UINT32_MAX;
    movie->disc = fopen(MELEE_VITA_DISC_PATH, "rb");
    unsigned char header[MTH_HEADER_SIZE];
    int valid = movie->disc != NULL &&
        find_disc_file(movie->disc, "MvOpen.mth", &movie->file_offset,
                       &movie->file_size) &&
        read_at(movie->disc, movie->file_offset, header, sizeof(header));
    if (valid) {
        movie->maximum_frame_size = be32(header + 0x0cu);
        movie->width = be32(header + 0x10u);
        movie->height = be32(header + 0x14u);
        movie->frame_rate = be32(header + 0x18u);
        movie->frame_count = be32(header + 0x1cu);
        movie->first_frame_offset = be32(header + 0x20u);
        movie->first_frame_size = be32(header + 0x28u);
        valid = memcmp(header, "MTHP", 4u) == 0 &&
            be32(header + 8u) <= 2u && movie->width != 0u &&
            movie->height != 0u && movie->width <= 2048u &&
            movie->height <= 2048u && movie->frame_count != 0u &&
            movie->maximum_frame_size >= 8u &&
            movie->maximum_frame_size <= MTH_MAX_COMPRESSED_SIZE &&
            movie->first_frame_offset >= MTH_HEADER_SIZE;
        if (valid) {
            movie->read_cache_capacity = movie->file_size;
            if (movie->read_cache_capacity > MTH_READ_CACHE_SIZE)
                movie->read_cache_capacity = MTH_READ_CACHE_SIZE;
            movie->read_cache = malloc(movie->read_cache_capacity);
            valid = movie->read_cache != NULL &&
                    build_frame_index(movie);
        }
    }
    if (!valid) {
        melee_vita_log_info("FRONTEND MvOpen.mth header failed");
        melee_vita_opening_movie_free(movie);
        return NULL;
    }

    movie->compressed = malloc(movie->compressed_capacity);
    movie->standard_jpeg_capacity =
        (size_t) movie->compressed_capacity * 2u;
    movie->standard_jpeg = malloc(movie->standard_jpeg_capacity);
    movie->jpeg = tjInitDecompress();
    choose_decode_size(movie);
    movie->textures[0] = vita2d_create_empty_texture(movie->decoded_width,
                                                      movie->decoded_height);
    movie->textures[1] = vita2d_create_empty_texture(movie->decoded_width,
                                                      movie->decoded_height);
    if (movie->compressed == NULL || movie->standard_jpeg == NULL ||
        movie->textures[0] == NULL || movie->textures[1] == NULL ||
        movie->jpeg == NULL) {
        melee_vita_log_info("FRONTEND movie allocation failed");
        melee_vita_opening_movie_free(movie);
        return NULL;
    }
    vita2d_texture_set_filters(movie->textures[0],
                               SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);
    vita2d_texture_set_filters(movie->textures[1],
                               SCE_GXM_TEXTURE_FILTER_LINEAR,
                               SCE_GXM_TEXTURE_FILTER_LINEAR);

    movie->audio = melee_vita_opening_audio_load();
    if (movie->audio == NULL)
        melee_vita_log_info("FRONTEND opening audio unavailable");

    movie->running = 1;
    movie->thread = sceKernelCreateThread(
        "melee opening movie", decode_thread, VIDEO_THREAD_PRIORITY,
        VIDEO_THREAD_STACK, 0, 0, NULL);
    if (movie->thread < 0 ||
        sceKernelStartThread(movie->thread, sizeof(movie), &movie) < 0) {
        melee_vita_log_info("FRONTEND movie thread failed=%d", movie->thread);
        melee_vita_opening_movie_free(movie);
        return NULL;
    }
    melee_vita_log_info(
        "FRONTEND movie loaded %ux%u decode=%ux%u frames=%u header_fps=%u "
        "bytes=%u header_max=%u indexed_max=%u index_bytes=%u cache=%u",
        movie->width, movie->height, movie->decoded_width,
        movie->decoded_height, movie->frame_count, movie->frame_rate,
        movie->file_size, movie->maximum_frame_size,
        movie->compressed_capacity,
        movie->frame_count * (uint32_t) sizeof(*movie->frame_index),
        movie->read_cache_capacity);
    request_frame(movie, 0u, 0);
    return movie;
}

void melee_vita_opening_movie_start(
    struct melee_vita_opening_movie* movie, uint32_t held_buttons)
{
    if (movie == NULL) return;
    movie->active = true;
    movie->previous_buttons = held_buttons;
    movie->clock_started = false;
    melee_vita_log_info("FRONTEND movie start");
}

enum melee_vita_opening_movie_result melee_vita_opening_movie_update(
    struct melee_vita_opening_movie* movie, const SceCtrlData* pad)
{
    if (movie == NULL || pad == NULL)
        return MELEE_VITA_OPENING_MOVIE_FAILED;
    const uint32_t pressed = pad->buttons & ~movie->previous_buttons;
    movie->previous_buttons = pad->buttons;
    if (!movie->active) return MELEE_VITA_OPENING_MOVIE_PLAYING;
    if ((pressed & (SCE_CTRL_START | SCE_CTRL_CROSS)) != 0u) {
        melee_vita_log_info("FRONTEND movie skipped frame=%u",
                            movie->current_frame);
        stop_opening_audio(movie, "skip");
        return MELEE_VITA_OPENING_MOVIE_SKIPPED;
    }
    if (__atomic_load_n(&movie->fatal_error, __ATOMIC_ACQUIRE) != 0) {
        stop_opening_audio(movie, "video_failure");
        return MELEE_VITA_OPENING_MOVIE_FAILED;
    }

    const uint64_t now = sceKernelGetProcessTimeWide();
    if (!movie->clock_started) {
        if (__atomic_load_n(&movie->ready, __ATOMIC_ACQUIRE) != 0 &&
            __atomic_load_n(&movie->ready_frame, __ATOMIC_RELAXED) == 0u) {
            present_ready(movie, now);
            movie->start_time = now;
            movie->clock_started = true;
            melee_vita_opening_audio_start(movie->audio);
            if (movie->frame_count > 1u) request_frame(movie, 1u, 1);
            melee_vita_log_info("FRONTEND movie first frame presented");
        }
        return MELEE_VITA_OPENING_MOVIE_PLAYING;
    }

    const uint64_t elapsed_ticks =
        (now - movie->start_time) * UINT64_C(60) / UINT64_C(1000000);
    const uint64_t total_ticks = opening_total_ticks(movie->frame_count);
    const uint32_t desired = frame_for_tick(elapsed_ticks, movie->frame_count);

    if (__atomic_load_n(&movie->ready, __ATOMIC_ACQUIRE) != 0) {
        const uint32_t ready_frame = __atomic_load_n(
            &movie->ready_frame, __ATOMIC_RELAXED);
        if (ready_frame + 1u < desired) {
            const int buffer = __atomic_load_n(
                &movie->ready_buffer, __ATOMIC_RELAXED);
            discard_ready(movie);
            request_frame(movie, desired, buffer);
        } else if (ready_frame <= desired) {
            present_ready(movie, now);
        }
    }

    if (__atomic_load_n(&movie->ready, __ATOMIC_ACQUIRE) == 0 &&
        __atomic_load_n(&movie->decode_state, __ATOMIC_ACQUIRE) == DECODE_IDLE) {
        uint32_t next = movie->current_frame + 1u;
        if (next < desired) next = desired;
        if (elapsed_ticks >= total_ticks) next = movie->frame_count - 1u;
        if (next < movie->frame_count && next > movie->current_frame)
            request_frame(movie, next, 1 - movie->current_buffer);
    }

    if (elapsed_ticks >= total_ticks &&
        movie->current_frame == movie->frame_count - 1u) {
        const uint64_t final_duration =
            (uint64_t) frame_ticks(movie->current_frame) *
            UINT64_C(1000000) / UINT64_C(60);
        if (now - movie->last_present_time >= final_duration) {
            melee_vita_log_info(
                "FRONTEND movie finished decoded=%u read_us=%llu "
                "bridge_us=%llu decode_us=%llu total_us=%llu cache=%u/%u "
                "bytes=%llu direct=%u warnings=%u",
                movie->decoded_frames,
                movie->decoded_frames != 0u
                    ? (unsigned long long) (movie->read_us /
                                              movie->decoded_frames)
                    : 0u,
                movie->decoded_frames != 0u
                    ? (unsigned long long) (movie->bridge_us /
                                              movie->decoded_frames)
                    : 0u,
                movie->decoded_frames != 0u
                    ? (unsigned long long) (movie->decode_us /
                                              movie->decoded_frames)
                    : 0u,
                movie->decoded_frames != 0u
                    ? (unsigned long long) ((movie->read_us +
                                             movie->bridge_us +
                                             movie->decode_us) /
                                            movie->decoded_frames)
                    : 0u,
                movie->read_cache_hits, movie->read_cache_refills,
                (unsigned long long) movie->read_cache_bytes,
                movie->direct_reads,
                movie->decode_warnings);
            stop_opening_audio(movie, "movie_finished");
            return MELEE_VITA_OPENING_MOVIE_FINISHED;
        }
    }
    return MELEE_VITA_OPENING_MOVIE_PLAYING;
}

void melee_vita_opening_movie_draw(
    const struct melee_vita_opening_movie* movie)
{
    vita2d_draw_rectangle(0.0f, 0.0f, 960.0f, 544.0f,
                          RGBA8(0, 0, 0, 255));
    if (movie == NULL || movie->current_buffer < 0) return;
    const float scale = 544.0f / (float) movie->decoded_height;
    const float width = (float) movie->decoded_width * scale;
    const float x = (960.0f - width) * 0.5f;
    vita2d_draw_texture_scale(movie->textures[movie->current_buffer], x, 0.0f,
                              scale, scale);
}

void melee_vita_opening_movie_free(struct melee_vita_opening_movie* movie)
{
    if (movie == NULL) return;
    stop_opening_audio(movie, "free");
    __atomic_store_n(&movie->running, 0, __ATOMIC_RELEASE);
    if (movie->thread >= 0) {
        sceKernelWaitThreadEnd(movie->thread, NULL, NULL);
        sceKernelDeleteThread(movie->thread);
    }
    if (movie->jpeg != NULL) tjDestroy(movie->jpeg);
    if (movie->textures[0] != NULL) vita2d_free_texture(movie->textures[0]);
    if (movie->textures[1] != NULL) vita2d_free_texture(movie->textures[1]);
    free(movie->standard_jpeg);
    free(movie->compressed);
    free(movie->read_cache);
    free(movie->frame_index);
    melee_vita_opening_audio_free(movie->audio);
    if (movie->disc != NULL) fclose(movie->disc);
    free(movie);
}

bool melee_vita_opening_movie_ready(
    const struct melee_vita_opening_movie* movie)
{
    return movie != NULL &&
           __atomic_load_n(&movie->fatal_error, __ATOMIC_ACQUIRE) == 0;
}
