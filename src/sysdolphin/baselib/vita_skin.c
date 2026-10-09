#include "vita_skin.h"

#ifdef MELEE_VITA_SKIN_JOBS

#include <float.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/threadmgr.h>

#include "displayfunc.h"
#include "dobj.h"
#include "gobj.h"
#include "jobj.h"
#include "list.h"
#include "mtx.h"
#include "pobj.h"
#include "vita_prof.h"

#include <dolphin/mtx.h>

#define SKIN_PLINK_FIGHTER 8
#define SKIN_MAX_JOBS 1536
#define SKIN_MAX_MTX 10
#define SKIN_HASH_SIZE 4096 /* power of two, > 2 * SKIN_MAX_JOBS */
#define SKIN_SPIN_LIMIT_US 30

#define SKIN_ZONE_PREPASS 52u
#define SKIN_ZONE_HITS 53u
#define SKIN_ZONE_MAIN 54u
#define SKIN_ZONE_FALLBACK 55u
#define SKIN_ZONE_WAIT 56u

enum {
    SKIN_PENDING = 0,
    SKIN_WORKER = 1,
    SKIN_MAIN = 2,
    SKIN_DONE = 3,
};

/* View phase of a job (vstate). */
enum {
    SKIN_VIEW_NONE = 0,   /* nobody has applied the frame's view yet */
    SKIN_VIEW_WORKER = 1, /* worker is computing pos/nrm */
    SKIN_VIEW_DONE = 2,   /* pos/nrm valid for job->view */
    SKIN_VIEW_MAIN = 3,   /* the draw computes them itself */
};

#define SKIN_ZONE_MISS_QUEUE 104u
#define SKIN_ZONE_MISS_DIRTY 105u
#define SKIN_ZONE_MISS_PLINK 106u /* + p_link (0..15) */
#define SKIN_ZONE_VIEW_WORKER 122u
#define SKIN_ZONE_VIEW_MAIN 123u

typedef struct SkinJob {
    HSD_PObj* pobj;
    HSD_JObj* owner;
    int state;
    int vstate;
    int count;
    Mtx view;
    Mtx w[SKIN_MAX_MTX];
    Mtx pos[SKIN_MAX_MTX];
    Mtx nrm[SKIN_MAX_MTX];
} SkinJob;

typedef struct SkinSlot {
    HSD_PObj* pobj;
    HSD_JObj* owner;
    u32 epoch;
    u32 job;
} SkinSlot;

/* Heap-allocated for the same reason as the GX submit ring. */
static SkinJob* s_jobs;
static SkinSlot s_hash[SKIN_HASH_SIZE];
static int s_job_count;
static u32 s_epoch;
static int s_frame_valid;

/* The frame's view matrix, published by the first skinned draw (the camera
 * is only set up once the scene starts drawing).  The worker then applies it
 * to every job the draws have not reached yet, working from the end of the
 * queue so it rarely meets the draws coming the other way.  Gameplay
 * cameras move every frame, so predicting last frame's view (the previous
 * scheme) almost never matched. */
static Mtx s_frame_view;

/* Meshes drawn in recent frames.  Fighters switch model
 * parts (normal/metal/low-poly sets) by hiding and showing DObjs while they
 * draw, so at prepass time a part about to be drawn can still be hidden.  A
 * hidden DObj is queued when one of its meshes was drawn in the last frames.  The table
 * is only compared against live pointers from the walk, never dereferenced. */
#define SKIN_MISS_SIZE 1024 /* power of two */
typedef struct SkinMiss {
    HSD_PObj* pobj;
    HSD_JObj* owner;
    u32 epoch;
} SkinMiss;
static SkinMiss s_missed[SKIN_MISS_SIZE];

static void skin_note_miss(HSD_PObj* pobj, HSD_JObj* owner)
{
    u32 h = (u32) (uintptr_t) pobj * 0x9E3779B1u ^
            (u32) (uintptr_t) owner * 0x85EBCA6Bu;
    int probe;
    SkinMiss* victim = NULL;
    h = (h ^ (h >> 15)) & (SKIN_MISS_SIZE - 1);
    for (probe = 0; probe < 8; probe++) {
        SkinMiss* m = &s_missed[(h + probe) & (SKIN_MISS_SIZE - 1)];
        if (m->pobj == pobj && m->owner == owner) {
            m->epoch = s_epoch;
            return;
        }
        if (victim == NULL || m->epoch < victim->epoch) victim = m;
    }
    victim->pobj = pobj;
    victim->owner = owner;
    victim->epoch = s_epoch;
}

static int skin_missed_recently(HSD_PObj* pobj, HSD_JObj* owner)
{
    u32 h = (u32) (uintptr_t) pobj * 0x9E3779B1u ^
            (u32) (uintptr_t) owner * 0x85EBCA6Bu;
    int probe;
    h = (h ^ (h >> 15)) & (SKIN_MISS_SIZE - 1);
    for (probe = 0; probe < 8; probe++) {
        const SkinMiss* m = &s_missed[(h + probe) & (SKIN_MISS_SIZE - 1)];
        if (m->pobj == pobj && m->owner == owner)
            return s_epoch - m->epoch <= 2u;
    }
    return 0;
}
static volatile int s_view_published;

static SceUID s_thread = -1;
static SceUID s_sema = -1;
static int s_thread_failed;
/* Idle protocol: the game thread bumps s_requests before each wake; the
 * worker records the request count it has fully handled. */
static volatile u32 s_requests;
static volatile u32 s_completed;
static volatile int s_abort;

static u32 s_stat_hits, s_stat_main, s_stat_fallback;
static u32 s_stat_view_hits, s_stat_view_worker, s_stat_view_main;
static u32 s_stat_miss_queue, s_stat_miss_dirty;
static u32 s_stat_miss_plink[16];
static u64 s_stat_wait_us;

static inline u32 skin_hash(const void* a, const void* b)
{
    u32 h = (u32) (uintptr_t) a * 0x9E3779B1u ^ (u32) (uintptr_t) b * 0x85EBCA6Bu;
    return (h ^ (h >> 15)) & (SKIN_HASH_SIZE - 1);
}

/* Same math as SetupEnvelopeModelMtx up to (but excluding) the view matrix.
 * Joint matrices must already be set up; nothing here writes shared state. */
static int skin_compute(HSD_PObj* pobj, HSD_JObj* owner, Mtx* out)
{
    Mtx rmtx;
    MtxPtr right = _HSD_mkEnvelopeModelNodeMtx(owner, rmtx);
    HSD_SList* list = pobj->u.envelope_list;
    int idx;

    for (idx = 0; idx < SKIN_MAX_MTX && list; idx++, list = list->next) {
        HSD_Envelope* envelope = list->data;
        Mtx mtx, tmp;
        MtxPtr mtxp;

        if (envelope->weight >= (1.0f - FLT_EPSILON)) {
            if (right) {
                MTXConcat(envelope->jobj->mtx, envelope->jobj->envelopemtx,
                          mtx);
                mtxp = mtx;
            } else {
                mtxp = envelope->jobj->mtx;
            }
        } else {
            memset(mtx, 0, sizeof(Mtx));
            while (envelope) {
                HSD_JObj* jp = envelope->jobj;
                MTXConcat(jp->mtx, jp->envelopemtx, tmp);
                HSD_MtxScaledAdd(tmp, mtx, mtx, envelope->weight);
                envelope = envelope->next;
            }
            mtxp = mtx;
        }
        if (right) {
            MTXConcat(mtxp, right, out[idx]);
        } else {
            MTXCopy(mtxp, out[idx]);
        }
    }
    return idx;
}

static void skin_apply_view(SkinJob* job, MtxPtr view)
{
    int m;
    MTXCopy(view, job->view);
    for (m = 0; m < job->count; m++) {
        MTXConcat(view, job->w[m], job->pos[m]);
        HSD_MtxInverseTranspose(job->pos[m], job->nrm[m]);
    }
}

static void skin_world_pass(int n)
{
    int i;
    for (i = 0; i < n; i++) {
        SkinJob* job = &s_jobs[i];
        int expected = SKIN_PENDING;
        if (__atomic_load_n(&s_abort, __ATOMIC_ACQUIRE)) {
            return;
        }
        if (!__atomic_compare_exchange_n(&job->state, &expected,
                                         SKIN_WORKER, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            continue;
        }
        job->count = skin_compute(job->pobj, job->owner, job->w);
        __atomic_store_n(&job->state, SKIN_DONE, __ATOMIC_RELEASE);
    }
}

static void skin_view_pass(int n)
{
    Mtx view;
    int i;
    MTXCopy(s_frame_view, view);
    for (i = n - 1; i >= 0; i--) {
        SkinJob* job = &s_jobs[i];
        int expected = SKIN_VIEW_NONE;
        if (__atomic_load_n(&s_abort, __ATOMIC_ACQUIRE)) {
            return;
        }
        if (__atomic_load_n(&job->state, __ATOMIC_ACQUIRE) != SKIN_DONE) {
            continue;
        }
        if (!__atomic_compare_exchange_n(&job->vstate, &expected,
                                         SKIN_VIEW_WORKER, false,
                                         __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        {
            continue;
        }
        skin_apply_view(job, view);
        __atomic_store_n(&job->vstate, SKIN_VIEW_DONE, __ATOMIC_RELEASE);
    }
}

static int skin_thread(SceSize args, void* argp)
{
    (void) args;
    (void) argp;
    for (;;) {
        u32 request;
        int n;
        if (sceKernelWaitSema(s_sema, 1, NULL) < 0) {
            break;
        }
        request = __atomic_load_n(&s_requests, __ATOMIC_ACQUIRE);
        n = s_job_count;
        skin_world_pass(n);
        if (__atomic_load_n(&s_view_published, __ATOMIC_ACQUIRE)) {
            skin_view_pass(n);
        }
        __atomic_store_n(&s_completed, request, __ATOMIC_RELEASE);
    }
    return sceKernelExitDeleteThread(0);
}

static int skin_ensure_thread(void)
{
    if (s_thread >= 0) {
        return 1;
    }
    if (s_thread_failed) {
        return 0;
    }
    s_jobs = malloc(sizeof(SkinJob) * SKIN_MAX_JOBS);
    if (s_jobs == NULL) {
        s_thread_failed = 1;
        return 0;
    }
    s_sema = sceKernelCreateSema("melee skin", 0, 0, 1, NULL);
    if (s_sema >= 0) {
        /* Below the audio output thread (0x10000100 - 20), core 2 only. */
        s_thread = sceKernelCreateThread("melee skin", skin_thread,
                                         0x10000100 - 10, 0x4000, 0,
                                         SCE_KERNEL_CPU_MASK_USER_2, NULL);
        if (s_thread >= 0 && sceKernelStartThread(s_thread, 0, NULL) < 0) {
            sceKernelDeleteThread(s_thread);
            s_thread = -1;
        }
    }
    if (s_thread < 0) {
        s_thread_failed = 1;
        return 0;
    }
    return 1;
}

static void skin_wake(void)
{
    __atomic_add_fetch(&s_requests, 1u, __ATOMIC_ACQ_REL);
    sceKernelSignalSema(s_sema, 1);
}

static void skin_wait_idle(void)
{
    const u32 target = __atomic_load_n(&s_requests, __ATOMIC_ACQUIRE);
    __atomic_store_n(&s_abort, 1, __ATOMIC_RELEASE);
    while (__atomic_load_n(&s_completed, __ATOMIC_ACQUIRE) != target) {
        /* The worker checks s_abort between jobs; each job is a few us. */
    }
}

static void skin_add_jobj(HSD_JObj* jobj)
{
    HSD_DObj* dobj;
    HSD_PObj* pobj;

    if (!union_type_dobj(jobj) || (jobj->flags & JOBJ_HIDDEN)) {
        return;
    }
    for (dobj = jobj->u.dobj; dobj; dobj = dobj->next) {
        const int hidden = (dobj->flags & DOBJ_HIDDEN) != 0;
        for (pobj = dobj->pobj; pobj; pobj = pobj->next) {
            SkinJob* job;
            u32 h;
            if (pobj_type(pobj) != POBJ_ENVELOPE ||
                pobj->u.envelope_list == NULL ||
                s_job_count >= SKIN_MAX_JOBS)
            {
                continue;
            }
            if (hidden && !skin_missed_recently(pobj, jobj)) {
                continue;
            }
            h = skin_hash(pobj, jobj);
            while (s_hash[h].epoch == s_epoch) {
                if (s_hash[h].pobj == pobj && s_hash[h].owner == jobj) {
                    break;
                }
                h = (h + 1) & (SKIN_HASH_SIZE - 1);
            }
            if (s_hash[h].epoch == s_epoch) {
                continue; /* already queued */
            }
            job = &s_jobs[s_job_count];
            job->pobj = pobj;
            job->owner = jobj;
            job->count = 0;
            job->state = SKIN_PENDING;
            job->vstate = SKIN_VIEW_NONE;
            s_hash[h].pobj = pobj;
            s_hash[h].owner = jobj;
            s_hash[h].job = (u32) s_job_count;
            s_hash[h].epoch = s_epoch;
            s_job_count++;
        }
    }
}

static void skin_walk(HSD_JObj* jobj)
{
    for (; jobj != NULL; jobj = jobj->next) {
        HSD_JObjSetupMatrix(jobj);
        skin_add_jobj(jobj);
        if (jobj->child != NULL) {
            skin_walk(jobj->child);
        }
    }
}

void melee_vita_skin_begin_frame(void)
{
    const u64 t0 = HSD_VPROF_BEGIN();
    HSD_GObj* gobj;

    skin_wait_idle();
    s_frame_valid = 0;
    s_view_published = 0;
    s_job_count = 0;
    if (++s_epoch == 0) {
        memset(s_hash, 0, sizeof(s_hash));
        memset(s_missed, 0, sizeof(s_missed));
        s_epoch = 1;
    }
    if (!skin_ensure_thread()) {
        return;
    }
    for (gobj = HSD_GObjPLinkHead[SKIN_PLINK_FIGHTER]; gobj != NULL;
         gobj = gobj->next)
    {
        if (gobj->hsd_obj != NULL) {
            skin_walk(gobj->hsd_obj);
        }
    }
    if (s_job_count > 0) {
        s_frame_valid = 1;
        __atomic_store_n(&s_abort, 0, __ATOMIC_RELEASE);
        skin_wake();
    }
    HSD_VPROF_END(SKIN_ZONE_PREPASS, t0);
}

void melee_vita_skin_end_frame(void)
{
    skin_wait_idle();
    s_frame_valid = 0;
    s_view_published = 0;
    if (melee_vita_profiler_record_duration != NULL) {
        u32 p;
        melee_vita_profiler_record_duration(SKIN_ZONE_HITS, s_stat_hits);
        melee_vita_profiler_record_duration(SKIN_ZONE_MAIN, s_stat_main);
        melee_vita_profiler_record_duration(SKIN_ZONE_FALLBACK,
                                            s_stat_fallback);
        melee_vita_profiler_record_duration(SKIN_ZONE_WAIT, s_stat_wait_us);
        melee_vita_profiler_record_duration(57u, s_stat_view_hits);
        melee_vita_profiler_record_duration(SKIN_ZONE_MISS_QUEUE,
                                            s_stat_miss_queue);
        melee_vita_profiler_record_duration(SKIN_ZONE_MISS_DIRTY,
                                            s_stat_miss_dirty);
        for (p = 0; p < 16u; p++) {
            if (s_stat_miss_plink[p] != 0u)
                melee_vita_profiler_record_duration(SKIN_ZONE_MISS_PLINK + p,
                                                    s_stat_miss_plink[p]);
        }
        melee_vita_profiler_record_duration(SKIN_ZONE_VIEW_WORKER,
                                            s_stat_view_worker);
        melee_vita_profiler_record_duration(SKIN_ZONE_VIEW_MAIN,
                                            s_stat_view_main);
    }
    s_stat_view_hits = s_stat_view_worker = s_stat_view_main = 0;
    s_stat_hits = s_stat_main = s_stat_fallback = 0;
    s_stat_miss_queue = s_stat_miss_dirty = 0;
    memset(s_stat_miss_plink, 0, sizeof(s_stat_miss_plink));
    s_stat_wait_us = 0;
}

static void skin_invalidate_frame(void)
{
    /* A joint changed after the prepass: stop the worker before anything
     * rewrites joint matrices it may be reading, and use the original path
     * for the rest of the frame. */
    skin_wait_idle();
    s_frame_valid = 0;
}

/* Waits (bounded) for a worker-owned state to leave `busy`. */
static int skin_spin_while(int* state, int busy)
{
    const u64 t0 = sceKernelGetProcessTimeWide();
    u64 now = t0;
    while (__atomic_load_n(state, __ATOMIC_ACQUIRE) == busy) {
        now = sceKernelGetProcessTimeWide();
        if (now - t0 > SKIN_SPIN_LIMIT_US) {
            s_stat_wait_us += now - t0;
            return 0;
        }
    }
    s_stat_wait_us += now - t0;
    return 1;
}

int melee_vita_skin_lookup(HSD_PObj* pobj, HSD_JObj* owner, MtxPtr vmtx,
                           MeleeVitaSkinResult* out, Mtx* scratch)
{
    SkinJob* job;
    HSD_SList* list;
    u32 h;
    int state, idx;

    out->pos = NULL;
    out->nrm = NULL;
    if (!s_frame_valid) {
        return 0;
    }
    h = skin_hash(pobj, owner);
    for (;;) {
        if (s_hash[h].epoch != s_epoch) {
            s_stat_fallback++;
            s_stat_miss_queue++;
            skin_note_miss(pobj, owner);
            if (HSD_GObj_804D7814 != NULL)
                s_stat_miss_plink[HSD_GObj_804D7814->p_link & 15u]++;
            return 0;
        }
        if (s_hash[h].pobj == pobj && s_hash[h].owner == owner) {
            break;
        }
        h = (h + 1) & (SKIN_HASH_SIZE - 1);
    }
    job = &s_jobs[s_hash[h].job];
    /* Keep hidden-at-prepass parts queued while they are being drawn. */
    skin_note_miss(pobj, owner);

    /* The original path would (re)build dirty joint matrices here. */
    if (HSD_JObjMtxIsDirty(owner)) {
        goto invalid;
    }
    for (idx = 0, list = pobj->u.envelope_list; idx < SKIN_MAX_MTX && list;
         idx++, list = list->next)
    {
        HSD_Envelope* envelope;
        for (envelope = list->data; envelope; envelope = envelope->next) {
            if (envelope->jobj == NULL ||
                HSD_JObjMtxIsDirty(envelope->jobj))
            {
                goto invalid;
            }
        }
    }

    /* First skinned draw of the frame: hand the camera to the worker. */
    if (!s_view_published) {
        MTXCopy(vmtx, s_frame_view);
        __atomic_store_n(&s_view_published, 1, __ATOMIC_RELEASE);
        skin_wake();
    }

    state = __atomic_load_n(&job->state, __ATOMIC_ACQUIRE);
    if (state == SKIN_PENDING) {
        int expected = SKIN_PENDING;
        if (__atomic_compare_exchange_n(&job->state, &expected, SKIN_MAIN,
                                        false, __ATOMIC_ACQ_REL,
                                        __ATOMIC_ACQUIRE))
        {
            /* World matrices only; the caller applies the view. */
            __atomic_store_n(&job->vstate, SKIN_VIEW_MAIN, __ATOMIC_RELEASE);
            job->count = skin_compute(pobj, owner, job->w);
            __atomic_store_n(&job->state, SKIN_DONE, __ATOMIC_RELEASE);
            s_stat_main++;
            s_stat_view_main++;
            out->count = job->count;
            out->world = (const Mtx*) job->w;
            return 1;
        }
        state = expected;
    }
    if (state == SKIN_WORKER && !skin_spin_while(&job->state, SKIN_WORKER)) {
        /* Worker was preempted mid-job; compute a private copy. */
        s_stat_main++;
        s_stat_view_main++;
        out->count = skin_compute(pobj, owner, scratch);
        out->world = (const Mtx*) scratch;
        return 1;
    }
    s_stat_hits++;
    out->count = job->count;
    out->world = (const Mtx*) job->w;

    /* View phase: take the worker's result, or claim the job so the worker
     * skips it and the caller applies the view itself. */
    {
        int vstate = __atomic_load_n(&job->vstate, __ATOMIC_ACQUIRE);
        if (vstate == SKIN_VIEW_NONE) {
            int expected = SKIN_VIEW_NONE;
            if (__atomic_compare_exchange_n(&job->vstate, &expected,
                                            SKIN_VIEW_MAIN, false,
                                            __ATOMIC_ACQ_REL,
                                            __ATOMIC_ACQUIRE))
            {
                s_stat_view_main++;
                return 1;
            }
            vstate = expected;
        }
        if (vstate == SKIN_VIEW_WORKER) {
            if (!skin_spin_while(&job->vstate, SKIN_VIEW_WORKER)) {
                s_stat_view_main++;
                return 1;
            }
            vstate = SKIN_VIEW_DONE;
        }
        if (vstate == SKIN_VIEW_DONE &&
            memcmp(job->view, vmtx, sizeof(Mtx)) == 0)
        {
            out->pos = (const Mtx*) job->pos;
            out->nrm = (const Mtx*) job->nrm;
            s_stat_view_hits++;
            s_stat_view_worker++;
        } else {
            s_stat_view_main++;
        }
    }
    return 1;

invalid:
    skin_invalidate_frame();
    s_stat_fallback++;
    s_stat_miss_dirty++;
    return 0;
}

#endif
