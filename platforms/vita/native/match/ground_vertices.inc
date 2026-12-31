static inline float32x4_t ground_row(const float* m, float32x4x3_t xyz)
{
    float32x4_t v = vmulq_n_f32(xyz.val[0], m[0]);
    v = vmlaq_n_f32(v, xyz.val[1], m[1]);
    v = vmlaq_n_f32(v, xyz.val[2], m[2]);
    return vaddq_f32(v, vdupq_n_f32(m[3]));
}

static bool neon_ground_vertices(const Batch* b, Mtx* matrices, unsigned count, const float* p,
                      void* out, vita2d_color_vertex* shade, vita2d_color_vertex* mist,
                      const float (*uv)[4])
{
    if (count != 1 || !b->box.valid || b->count < 4)
        return indexed_ground_vertices(b, matrices, count, p, out, shade, mist, uv);
    vita2d_texture_vertex* tex = b->texture ? out : NULL;
    vita2d_color_vertex* color = tex ? shade : out;
    bool visible = false;
    unsigned j = 0;
    for (; j + 4 <= b->count; j += 4) {
        unsigned k = b->first + j;
        float32x4x3_t xyz = vld3q_f32(positions[k]);
        float x[4], y[4], z[4], u[4], v[4];
        vst1q_f32(x, ground_row(matrices[0][0], xyz));
        vst1q_f32(y, ground_row(matrices[0][1], xyz));
        vst1q_f32(z, ground_row(matrices[0][2], xyz));
        if (tex) {
            float32x4x2_t st = vld2q_f32(coords[k]);
            if (uv) {
                for (unsigned a = 0; a < 2; ++a) {
                    float32x4_t t = vmulq_n_f32(st.val[0], uv[a][0]);
                    t = vmlaq_n_f32(t, st.val[1], uv[a][1]);
                    vst1q_f32(a ? v : u, vaddq_f32(t, vdupq_n_f32(uv[a][3])));
                }
            } else {
                vst1q_f32(u, st.val[0]);
                vst1q_f32(v, st.val[1]);
            }
        }
        for (unsigned a = 0; a < 4; ++a) {
            if (tex) tex[j+a] = (vita2d_texture_vertex){x[a], y[a], z[a], u[a], v[a]};
            if (color) color[j+a] = (vita2d_color_vertex){x[a], y[a], z[a],
                                                          b->vertex_color ? colors[k+a] : b->color};
            if (mist) visible |= fog_vertex(p, (Vec3){x[a], y[a], z[a]}, &mist[j+a]);
        }
    }
    if (j < b->count) {
        Batch tail = *b;
        tail.first += j;
        tail.count -= j;
        visible |= indexed_ground_vertices(&tail, matrices, count, p,
            tex ? (void*)(tex+j) : (void*)(color+j), shade ? shade+j : NULL, mist ? mist+j : NULL, uv);
    }
    return visible;
}

// Split only large rigid batches. The caller retains the pose, material and
// pool allocations until the worker finishes; only the caller submits to GXM.
static struct {
    SceUID thread, start, done;
    Batch batch;
    Mtx* matrices;
    const float* p;
    const float (*uv)[4];
    void* out;
    vita2d_color_vertex *shade, *mist;
    bool visible, stop;
} ground_work;

static int ground_worker(SceSize size, void* args)
{
    (void)size;
    (void)args;
    for (;;) {
        CHECK(sceKernelWaitSema(ground_work.start, 1, NULL) >= 0);
        if (ground_work.stop) return 0;
        ground_work.visible = neon_ground_vertices(&ground_work.batch, ground_work.matrices, 1, ground_work.p,
                                     ground_work.out, ground_work.shade, ground_work.mist, ground_work.uv);
        CHECK(sceKernelSignalSema(ground_work.done, 1) >= 0);
    }
}

static void release_ground_worker(void)
{
    if (!ground_work.thread) return;
    ground_work.stop = true;
    int ended;
    CHECK(sceKernelSignalSema(ground_work.start, 1) >= 0);
    CHECK(sceKernelWaitThreadEnd(ground_work.thread, &ended, NULL) >= 0 && !ended);
    CHECK(sceKernelDeleteThread(ground_work.thread) >= 0 && sceKernelDeleteSema(ground_work.start) >= 0 &&
          sceKernelDeleteSema(ground_work.done) >= 0);
    memset(&ground_work, 0, sizeof(ground_work));
}

enum { GroundSplitMinimum = 192 };
static bool parallel_ground_vertices(const Batch* b, Mtx* matrices, unsigned count, const float* p,
                        void* out, vita2d_color_vertex* shade, vita2d_color_vertex* mist,
                        const float (*uv)[4])
{
    if (count != 1 || !b->box.valid || b->count < GroundSplitMinimum)
        return neon_ground_vertices(b, matrices, count, p, out, shade, mist, uv);
    if (!ground_work.thread) {
        int mask = sceKernelGetCpuId() == 1 ? SCE_KERNEL_CPU_MASK_USER_2 : SCE_KERNEL_CPU_MASK_USER_1;
        ground_work.start = sceKernelCreateSema("Ground start", 0, 0, 1, NULL);
        ground_work.done = sceKernelCreateSema("Ground done", 0, 0, 1, NULL);
        ground_work.thread = sceKernelCreateThread("Ground vertices", ground_worker, 0x10000100,
                                                 0x10000, 0, mask, NULL);
        CHECK(ground_work.thread >= 0 && ground_work.start >= 0 && ground_work.done >= 0);
        CHECK(sceKernelStartThread(ground_work.thread, 0, NULL) >= 0);
    }
    unsigned n = (b->count / 2) & ~3u;
    ground_work.batch = *b;
    ground_work.batch.first += n;
    ground_work.batch.count -= n;
    ground_work.matrices = matrices;
    ground_work.p = p;
    ground_work.uv = uv;
    ground_work.out = (u8*)out + n * (b->texture ? sizeof(vita2d_texture_vertex) : sizeof(vita2d_color_vertex));
    ground_work.shade = shade ? shade + n : NULL;
    ground_work.mist = mist ? mist + n : NULL;
    CHECK(sceKernelSignalSema(ground_work.start, 1) >= 0);
    Batch head = *b;
    head.count = n;
    bool visible = neon_ground_vertices(&head, matrices, count, p, out, shade, mist, uv);
    CHECK(sceKernelWaitSema(ground_work.done, 1, NULL) >= 0);
    return visible || ground_work.visible;
}

#ifdef VITA_STADIUM_480_CHECK
#include <psp2/power.h>
#include <malloc.h>

// Replay the same immutable mesh arrays before the ground pass returns.
enum { BlueSamples = 41, BlueBytes = 1024 * 1024 };
struct BlueJob {
    Batch batch;
    Mtx matrices[10], uv;
    float p[16];
    unsigned count, offset, bytes, shade, mist;
    bool surface, visible, result;
};
static struct {
    unsigned tick, jobs, bytes, vertices, fogged, visible, packed, tails, split, mode;
    struct BlueJob job[256];
    HSD_Fog state;
    SceUID start, done;
    bool stop;
    int core;
    u8 reference[BlueBytes] __attribute__((aligned(64)));
    u8 output[BlueBytes] __attribute__((aligned(64)));
} *blue_replay;

static void blue_begin(unsigned tick)
{
    CHECK(!blue_replay);
    blue_replay = memalign(64, sizeof(*blue_replay));
    CHECK(blue_replay);
    memset(blue_replay, 0, sizeof(*blue_replay));
    blue_replay->tick = tick;
}

static void blue_record(const Batch* b, Mtx* matrices, unsigned count, const float* p,
                        const void* out, const void* shade, const void* mist,
                        const HSD_TObj* surface, bool visible)
{
    __typeof__(blue_replay) r = blue_replay;
    CHECK(r->jobs < COUNT(r->job) && count <= 10);
    struct BlueJob* q = &r->job[r->jobs++];
    q->batch = *b;
    q->count = count;
    memcpy(q->matrices, matrices, count * sizeof(Mtx));
    memcpy(q->p, p, sizeof(q->p));
    q->surface = surface != NULL;
    if (surface) memcpy(q->uv, surface->mtx, sizeof(Mtx));
    q->visible = visible;
    r->visible += visible;
    r->vertices += b->count;
    if (count == 1 && b->box.valid) {
        r->packed += b->count & ~3u;
        r->tails += b->count & 3;
    }
    unsigned bytes = b->count * (b->texture ? sizeof(vita2d_texture_vertex) : sizeof(vita2d_color_vertex));
    unsigned layer = b->count * sizeof(vita2d_color_vertex);
    q->offset = r->bytes;
    q->bytes = bytes + (shade ? layer : 0) + (mist ? layer : 0);
    r->bytes += (q->bytes + 63) & ~63u;
    CHECK(r->bytes <= BlueBytes);
    u8* dst = r->reference + q->offset;
    memcpy(dst, out, bytes);
    if (shade) {
        q->shade = bytes;
        memcpy(dst + bytes, shade, layer);
        bytes += layer;
    }
    if (mist) {
        if (!r->fogged) r->state = *fog;
        CHECK(r->state.start == fog->start && r->state.end == fog->end &&
              !memcmp(&r->state.color, &fog->color, sizeof(GXColor)));
        r->fogged += b->count;
        q->mist = bytes;
        memcpy(dst + bytes, mist, layer);
    }
}

static void blue_range(unsigned first, unsigned end)
{
    __typeof__(blue_replay) r = blue_replay;
    for (unsigned i = first; i < end; ++i) {
        struct BlueJob* q = &r->job[i];
        u8* dst = r->output + q->offset;
        q->result = (r->mode == 4 ? parallel_ground_vertices :
                     r->mode & 1 ? neon_ground_vertices : indexed_ground_vertices)(
            &q->batch, q->matrices, q->count, q->p, dst,
            q->shade ? (void*)(dst + q->shade) : NULL, q->mist ? (void*)(dst + q->mist) : NULL,
            q->surface ? q->uv : NULL);
    }
}

static int blue_worker(SceSize size, void* args)
{
    (void)size;
    (void)args;
    __typeof__(blue_replay) r = blue_replay;
    for (;;) {
        CHECK(sceKernelWaitSema(r->start, 1, NULL) >= 0);
        if (r->stop) return 0;
        r->core = sceKernelGetCpuId();
        blue_range(r->split, r->jobs);
        CHECK(sceKernelSignalSema(r->done, 1) >= 0);
    }
}

static int blue_compare(const void* a, const void* b)
{
    unsigned x = *(const unsigned*)a, y = *(const unsigned*)b;
    return (x > y) - (x < y);
}

static void blue_measure(void)
{
    __typeof__(blue_replay) r = blue_replay;
    CHECK(r->jobs > 1 && r->fogged && r->packed);
    unsigned half = 0;
    while (r->split + 1 < r->jobs && half < r->vertices / 2)
        half += r->job[r->split++].batch.count;
    HSD_Fog* saved = fog;
    fog = &r->state;
    int main_core = sceKernelGetCpuId();
    int mask = main_core == 1 ? SCE_KERNEL_CPU_MASK_USER_2 : SCE_KERNEL_CPU_MASK_USER_1;
    r->start = sceKernelCreateSema("Blue start", 0, 0, 1, NULL);
    r->done = sceKernelCreateSema("Blue done", 0, 0, 1, NULL);
    SceUID thread = sceKernelCreateThread("Blue replay", blue_worker, 0x10000100, 0x10000, 0, mask, NULL);
    CHECK(thread >= 0 && r->start >= 0 && r->done >= 0);
    CHECK(sceKernelStartThread(thread, 0, NULL) >= 0);
    unsigned times[5][BlueSamples], failures[5] = {0}, overlap = 0;
    for (int round = -4; round < BlueSamples; ++round) {
        for (unsigned k = 0; k < 5; ++k) {
            unsigned mode = (round + 5 + k) % 5;
            r->mode = mode;
            memset(r->output, 0xa5, r->bytes);
            uint64_t start = sceKernelGetProcessTimeWide();
            if (mode & 2) {
                CHECK(sceKernelSignalSema(r->start, 1) >= 0);
                blue_range(0, r->split);
                CHECK(sceKernelWaitSema(r->done, 1, NULL) >= 0);
            } else blue_range(0, r->jobs);
            unsigned elapsed = sceKernelGetProcessTimeWide() - start;
            if (round >= 0) times[mode][round] = elapsed;
            if ((mode & 2) && sceKernelGetCpuId() == r->core) ++overlap;
            for (unsigned i = 0; i < r->jobs; ++i) {
                struct BlueJob* q = &r->job[i];
                failures[mode] += q->visible != q->result ||
                    memcmp(r->reference + q->offset, r->output + q->offset, q->bytes) != 0;
            }
        }
    }
    r->stop = true;
    int ended;
    CHECK(sceKernelSignalSema(r->start, 1) >= 0);
    CHECK(sceKernelWaitThreadEnd(thread, &ended, NULL) >= 0 && !ended);
    CHECK(sceKernelDeleteThread(thread) >= 0 && sceKernelDeleteSema(r->start) >= 0 &&
          sceKernelDeleteSema(r->done) >= 0);
    fog = saved;
    char line[320];
    snprintf(line, sizeof(line), "BLUE tick=%u jobs=%u vertices=%u split=%u fog=%u visible=%u packed=%u tails=%u cores=%d,%d same=%u clocks=%d,%d,%d,%d",
             r->tick, r->jobs, r->vertices, half, r->fogged, r->visible, r->packed, r->tails,
             main_core, r->core, overlap, scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency(),
             scePowerGetBusClockFrequency(), scePowerGetGpuXbarClockFrequency());
    bench_note(line);
    for (unsigned m = 0; m < 5; ++m) {
        qsort(times[m], BlueSamples, sizeof(unsigned), blue_compare);
        snprintf(line, sizeof(line), "BLUE mode=%u n=%u median_us=%u p10=%u p90=%u bad_batches=%u",
                 m, BlueSamples, times[m][BlueSamples/2], times[m][4], times[m][36], failures[m]);
        bench_note(line);
    }
    free(r);
    blue_replay = NULL;
}
#endif
