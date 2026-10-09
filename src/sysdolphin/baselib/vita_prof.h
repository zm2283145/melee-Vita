#ifndef SYSDOLPHIN_BASELIB_VITA_PROF_H
#define SYSDOLPHIN_BASELIB_VITA_PROF_H

/* Live-profiler zones for HSD display work on Vita.  The recorder only
 * exists in live-profiler builds; elsewhere the weak symbol is NULL and the
 * macros cost a single branch. */
#ifdef TARGET_VITA
#include <dolphin/types.h>
extern void melee_vita_profiler_record_duration(unsigned int zone,
                                                u64 elapsed_us)
    __attribute__((weak));
extern u64 sceKernelGetProcessTimeWide(void);
#define HSD_VPROF_ZONE_MOBJ 34u
#define HSD_VPROF_ZONE_POBJ_MTX 35u
#define HSD_VPROF_ZONE_POBJ_DRAW 36u
#define HSD_VPROF_ZONE_VTXDESC 37u
/* Render time per GObj classifier: zone base + (classifier & 31). */
#define HSD_VPROF_ZONE_CLASS_BASE 68u
#define HSD_VPROF_ZONE_TOBJ_SETUP 100u
#define HSD_VPROF_ZONE_TEV_SETUP 101u
#define HSD_VPROF_ZONE_PE_SETUP 102u
#define HSD_VPROF_ZONE_RENDER_POLL 103u
#define HSD_VPROF_BEGIN() \
    (melee_vita_profiler_record_duration != NULL \
         ? sceKernelGetProcessTimeWide() : 0u)
#define HSD_VPROF_END(zone, start) \
    do { \
        if (melee_vita_profiler_record_duration != NULL) \
            melee_vita_profiler_record_duration( \
                (zone), sceKernelGetProcessTimeWide() - (start)); \
    } while (0)
#else
#define HSD_VPROF_BEGIN() 0u
#define HSD_VPROF_END(zone, start) ((void) (start))
#endif

#endif
