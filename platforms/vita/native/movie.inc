// Rev 2 MvOpen has encoded matte outside source rows 19..462 inclusive.
enum { MovieTop = 19, MovieHeight = 444 };
static const float movie_scale = 544.0f / MovieHeight;
static const float movie_left = (960 - 640 * (544.0f / MovieHeight)) / 2;
unsigned mark_draws;
unsigned movie_draws;
static DVDFileInfo movie_file;
static unsigned packet_offset, packet_size;
static tjhandle decoder;
unsigned movie_packets;
static unsigned front_packet, displayed_packet;
static unsigned gallery_draws;
enum { MovieAhead = 3 };
struct MovieSlot {
    vita2d_texture* back;
    unsigned read, prepare, decode, upload, cpu;
    unsigned target, next, skipped;
};
static struct {
    struct MovieSlot slots[MovieAhead];
    SceUID thread, request, ready;
    unsigned count, depth, head, available, wanted;
    struct melee_vita_opening_jpeg_hw* hw;
    bool stop;
} movie;
static int movie_worker(SceSize size, void* args);

void notice_mark_load(HSD_ImageDesc* image)
{
    unsigned w = image->width, h = image->height;
    mark_texture = vita2d_create_empty_texture(w, h);
    CHECK(mark_texture && vita2d_texture_get_stride(mark_texture) == w * 4);
    unsigned* pixels = vita2d_texture_get_datap(mark_texture);
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x)
            pixels[y*w+x] = RGBA8(255,255,255,intensity(image->image_ptr, w, x, y));
    vita2d_texture_set_filters(mark_texture, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
}

void notice_mark(HSD_SObj* s)
{
    CHECK(mark_texture && s->x34 == 192 && s->x36 == 128 && !s->x18 && !s->x40);
    CHECK(ink(s->x38_u.x38_color) == 0xffffffff && ink(s->x3C_u.x3C_color) == 0xffffffff);
    // The secondary opening camera crops 28 source pixels from each side.
    const float x = movie_scale * 640 / 584;
    vita2d_draw_texture_scale(mark_texture, movie_left + (s->x10 - 28) * x, (s->x14 - MovieTop) * movie_scale,
                              s->x1C * x, s->x20 * movie_scale);
    ++mark_draws;
}

void notice_movie_load(int entry, void* header)
{
    u32 h[16];
    CHECK(entry >= 0 && DVDFastOpen(entry, &movie_file));
    CHECK(DVDReadPrio(&movie_file, h, sizeof(h), 0, 1) == sizeof(h));
    CHECK(!memcmp(h, "MTHP", 4));
    for (int i = 2; i < 16; ++i) h[i] = __builtin_bswap32(h[i]);
    CHECK(h[2] == 2 && h[6] == 30 && h[3] <= 65536);
#ifdef VITA_MATCH_STORAGE
#ifdef VITA_REGULAR_ENDING
    if (h[4] == 448 && h[5] == 336) {
        CHECK(!menu_active && !mark_texture && h[7] && h[7] <= 420);
    } else
#endif
    CHECK(!menu_active && h[4] == 640 && h[5] == 480 && h[7] == 3036);
#else
    CHECK((h[4] == 640 && h[5] == 480 && h[7] == (menu_active ? 3428 : 3036)) ||
          (menu_active == SharedMenu && h[4] == 448 && h[5] == 336 && h[7] == 50280));
#endif
    memcpy(header, h, sizeof(h));
    CHECK(h[8] == sizeof(h) && !movie_frame);
    packet_offset = h[8];
    packet_size = h[10];
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    decoder = tjInitDecompress();
    movie_frame = vita2d_create_empty_texture(h[4], h[5]);
    CHECK(decoder && movie_frame);
    vita2d_texture_set_filters(movie_frame, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    movie.depth = live_movie() ? MovieAhead : 1;
    for (unsigned i = 0; i < movie.depth; ++i) {
        vita2d_texture* back = vita2d_create_empty_texture(h[4], h[5]);
        CHECK(back);
        vita2d_texture_set_filters(back, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        movie.slots[i].back = back;
    }
    movie_packets = 0;
    gallery_draws = 0;
    front_packet = displayed_packet = 0;
    movie.count = h[7];
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
    movie_playing = manual_vs;
#endif
    movie.stop = false;
    movie.head = movie.available = movie.wanted = 0;
    movie.request = sceKernelCreateSema("Movie request", 0, movie.depth, movie.depth + 1, NULL);
    movie.ready = sceKernelCreateSema("Movie ready", 0, 0, movie.depth, NULL);
    movie.thread = sceKernelCreateThread("Movie JPEG", movie_worker, 0x10000100, 0x10000, 0, 0, NULL);
    CHECK(movie.request >= 0 && movie.ready >= 0 && movie.thread >= 0 &&
          !sceKernelStartThread(movie.thread, 0, NULL));
    notice_movie_next(0);
}

// Both MTH frames and the ending THP still omit JPEG entropy byte stuffing.
static unsigned restore_jpeg(const u8* source, unsigned size, u8* jpeg, unsigned capacity)
{
    CHECK(size >= 4 && size <= capacity / 2 && word(source) == 0xffd8);
    unsigned scan = 2;
    for (;;) {
        CHECK(scan + 4 <= size && source[scan] == 0xff);
        unsigned marker = source[scan + 1], length = word(source + scan + 2);
        CHECK(marker != 0xdd && length >= 2 && length <= size - scan - 2);
        scan += 2 + length;
        if (marker == 0xda) break;
    }
    while (size >= scan + 2 && word(source + size - 2) != 0xffd9) --size;
    CHECK(size > scan + 2);
    unsigned n = scan;
    memcpy(jpeg, source, n);
    for (unsigned i = scan; i < size - 2; ++i) {
        jpeg[n++] = source[i];
        if (source[i] == 0xff) jpeg[n++] = 0;
    }
    jpeg[n++] = 0xff;
    jpeg[n++] = 0xd9;
    return n;
}

static void decode_packet(struct MovieSlot* slot)
{
    static u8 packet[65536], jpeg[2 * sizeof(packet)];
    uint64_t before = sceKernelGetProcessTimeWide();
    slot->skipped = slot->target - slot->next;
    while (slot->next < slot->target) {
        CHECK(packet_offset <= movie_file.length && packet_size >= 12 &&
              packet_size <= sizeof(packet) && packet_size <= movie_file.length - packet_offset);
        CHECK(DVDReadPrio(&movie_file, packet, 4, packet_offset, 1) == 4);
        packet_offset += packet_size;
        packet_size = word(packet) << 16 | word(packet + 2);
        ++slot->next;
    }
    ++slot->next;
    unsigned size = packet_size;
    CHECK(packet_offset <= movie_file.length && size >= 12 &&
          size <= sizeof(packet) && size <= movie_file.length - packet_offset);
    CHECK(DVDReadPrio(&movie_file, packet, size, packet_offset, 1) == (long)size);
    uint64_t read = sceKernelGetProcessTimeWide();
    slot->read = read - before;
    packet_offset += size;
    packet_size = word(packet) << 16 | word(packet + 2);
    unsigned n = restore_jpeg(packet + 4, size - 4, jpeg, sizeof(jpeg));
    int w, height, sampling, color;
    CHECK(decoder && !tjDecompressHeader3(decoder, jpeg, n, &w, &height, &sampling, &color));
    CHECK(w == vita2d_texture_get_width(slot->back) && height == vita2d_texture_get_height(slot->back));
    // Keep JPEG's scanline writes in cached memory, then stream the complete frame to GXM.
    static u8 pixels[640 * 480 * 4] __attribute__((aligned(64)));
    uint64_t prepared = sceKernelGetProcessTimeWide();
    slot->prepare = prepared - read;
    if (live_movie()) {
        slot->cpu = sceKernelGetCpuId();
        struct melee_vita_opening_jpeg_hw_error error;
        if (!slot->target) {
            movie.hw = melee_vita_opening_jpeg_hw_create(jpeg, n, sizeof(jpeg), false, NULL, &error);
            if (!movie.hw) opening_codec(error.stage, error.code);
        }
        if (movie.hw) {
            struct melee_vita_opening_jpeg_hw_timing timing;
            if (melee_vita_opening_jpeg_hw_decode(movie.hw, jpeg, n, slot->back, &timing, &error)) {
                if (!slot->target) opening_codec(0, 0);
                slot->prepare += timing.copy_us;
                slot->decode = timing.decode_us;
                slot->upload = timing.csc_us;
                return;
            }
            opening_codec(error.stage, error.code);
            melee_vita_opening_jpeg_hw_destroy(movie.hw);
            movie.hw = NULL;
        }
    }
    CHECK(!tjDecompress2(decoder, jpeg, n, pixels, w, w * 4, height, TJPF_RGBA, TJFLAG_STOPONWARNING));
    uint64_t decoded = sceKernelGetProcessTimeWide();
    CHECK(vita2d_texture_get_stride(slot->back) == w * 4);
    memcpy(vita2d_texture_get_datap(slot->back), pixels, w * height * 4);
    slot->decode = decoded - prepared;
    slot->upload = sceKernelGetProcessTimeWide() - decoded;
}

static int movie_worker(SceSize size, void* args)
{
    unsigned next = 0;
    for (unsigned tail = 0; next < movie.count; tail = (tail + 1) % movie.depth) {
        CHECK(!sceKernelWaitSema(movie.request, 1, NULL));
        if (__atomic_load_n(&movie.stop, __ATOMIC_ACQUIRE)) break;
        struct MovieSlot* slot = &movie.slots[tail];
        unsigned wanted = __atomic_load_n(&movie.wanted, __ATOMIC_ACQUIRE);
        slot->next = next;
        slot->target = wanted > next ? wanted : next;
        decode_packet(slot);
        next = slot->next;
        __atomic_add_fetch(&movie.available, 1, __ATOMIC_RELEASE);
        CHECK(!sceKernelSignalSema(movie.ready, 1));
    }
    return 0;
}

static void consume_movie(void)
{
    uint64_t before = sceKernelGetProcessTimeWide();
    CHECK(!sceKernelWaitSema(movie.ready, 1, NULL));
    __atomic_sub_fetch(&movie.available, 1, __ATOMIC_ACQUIRE);
    struct MovieSlot* slot = &movie.slots[movie.head];
    CHECK(slot->target < movie_packets);
    opening_times.wait += sceKernelGetProcessTimeWide() - before;
    opening_times.read += slot->read;
    opening_times.prepare += slot->prepare;
    opening_times.decode += slot->decode;
    opening_times.upload += slot->upload;
    opening_times.cpu = slot->cpu;
    ++opening_times.packets;
    opening_times.skipped += slot->skipped;
    if (front_packet != displayed_packet) ++opening_times.superseded;
    front_packet = slot->target + 1;
    // The previous presentation has fenced GXM. Only the game advances the front buffer.
    vita2d_texture* old = movie_frame;
    movie_frame = slot->back;
    slot->back = old;
    movie.head = (movie.head + 1) % movie.depth;
    CHECK(!sceKernelSignalSema(movie.request, 1));
}

static void live_movie_update(void)
{
    if (!movie_frame || !movie_packets) return;
    __atomic_store_n(&movie.wanted, movie_packets - 1, __ATOMIC_RELEASE);
    unsigned ready = __atomic_load_n(&movie.available, __ATOMIC_ACQUIRE);
    while (ready-- && movie.slots[movie.head].target < movie_packets) consume_movie();
}

void notice_movie_next(unsigned index)
{
    CHECK(index == movie_packets && index < movie.count);
    ++movie_packets;
    if (live_movie() && index) return;
    consume_movie();
}

static void close_title(void)
{
    retire_frame();
    vita2d_free_texture(mark_texture);
    title_release();
    mark_texture = NULL;
}

void notice_movie_close(void)
{
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    // Start can leave a prefetched packet in flight.
    __atomic_store_n(&movie.stop, true, __ATOMIC_RELEASE);
    int status;
    CHECK(!sceKernelSignalSema(movie.request, 1) &&
          !sceKernelWaitThreadEnd(movie.thread, &status, NULL) && !status &&
          !sceKernelDeleteThread(movie.thread) && !sceKernelDeleteSema(movie.request) &&
          !sceKernelDeleteSema(movie.ready));
    retire_frame();
    vita2d_wait_rendering_done();
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
    if (movie.hw) melee_vita_opening_jpeg_hw_destroy(movie.hw);
    movie.hw = NULL;
    CHECK(DVDClose(&movie_file) && !tjDestroy(decoder));
    for (unsigned i = 0; i < movie.depth; ++i) vita2d_free_texture(movie.slots[i].back);
    vita2d_free_texture(movie_frame);
#ifdef VITA_MATCH_STORAGE
    if (mark_texture) close_title();
#else
    if (!menu_active) close_title();
    else archives_closed(movie.count, displayed_packet, gallery_draws);
#endif
    movie_frame = NULL;
#if defined(MANUAL_VS_HARDWARE) && !defined(VITA_MIX_WORKER)
    finish_movie_audio();
#ifdef VITA_REGULAR_ENDING
    AUDIO_PUMP();
#endif
#endif
}

void notice_movie(HSD_SObj* s)
{
    CHECK(s && !s->next && (s->x40 & 0x10));
    if (s->x40 & 1) return;
    CHECK(movie_frame && s->x40 == 0x10 && !s->x18);
    // Only the dim backdrop crops active pixels.
    sceGxmSetFrontDepthFunc(vita2d_get_context(), SCE_GXM_DEPTH_FUNC_ALWAYS);
#ifdef VITA_REGULAR_ENDING
    if (vita2d_texture_get_width(movie_frame) == 448) {
        const float scale = 544.0f / 480;
        vita2d_draw_texture_scale(movie_frame, 480 + (s->x10 - 320) * scale,
                                  s->x14 * scale, scale, scale);
        displayed_packet = front_packet;
        return;
    }
#endif
    if (menu_active == SharedMenu) {
        const float scale = 544.0f / 480;
        vita2d_draw_texture_scale(movie_frame, 480 + (s->x10 - 320) * scale,
                                  s->x14 * scale, scale, scale);
        ++gallery_draws;
        displayed_packet = front_packet;
        return;
    }
    if (s->x10 == 0 && s->x14 == 0 && s->x1C == 1 && s->x20 == 1) {
        // The opaque movie covers the center. Keep one pixel of overlap at each edge.
        float width = (movie_left + 1) / 1.5f;
        for (int i = 0; i < 2; ++i) {
            float x = i ? 640 - width : 0;
            vita2d_draw_texture_tint_part_scale(movie_frame, x*1.5f, -88, x, 0, width, 480,
                                               1.5f, 1.5f, RGBA8(80,80,80,255));
        }
    } else {
        vita2d_draw_texture_tint_scale(movie_frame, 0, -88, 1.5f, 1.5f, RGBA8(80,80,80,255));
    }
    vita2d_draw_texture_part_scale(movie_frame, movie_left + s->x10 * movie_scale, s->x14 * movie_scale,
                                   0, MovieTop, 640, MovieHeight, s->x1C * movie_scale, s->x20 * movie_scale);
    ++movie_draws;
    if (displayed_packet == front_packet) ++opening_times.repeated;
    else ++opening_times.unique;
    displayed_packet = front_packet;
}
