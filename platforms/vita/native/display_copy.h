#pragma once

#include <psp2/gxm.h>
#include <stdint.h>

void vita_efb_init(SceGxmContext* context);
void vita_vi_latch(void);
void vita_scanout_overlay(uint32_t* canvas, uint64_t now);
#ifdef TEST_DISPATCH
#include <psp2/kernel/processmgr.h>
struct FrameCosts {
    uint64_t draw, finish, copy, clear, scan, overlay, submit, wait, audio, output;
};
extern struct FrameCosts costs;
#ifdef DIRECT_NOTICE
struct TitleReturn {
    uint64_t start;
    unsigned drain, release, reads, bytes, read_us, archive, scanout;
    unsigned cached_reads, cached_images, archive_at, draw_at;
};
extern struct TitleReturn title_return;
extern unsigned menu_dvd_us;
#endif
#define MARK(name) uint64_t name = sceKernelGetProcessTimeWide()
#define CHARGE(field, start) (costs.field += sceKernelGetProcessTimeWide() - (start))
void test_presented(uint64_t now);
#else
#define MARK(name) ((void)0)
#define CHARGE(field, start) ((void)0)
#endif
