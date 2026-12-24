#include "display_copy.h"
#include <dolphin.h>
#include <dolphin/gx.h>
#include <dolphin/vi.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <stdint.h>
#include <string.h>

enum { Width = 640, Height = 480, Pitch = 960, Lines = 544, View = 724 };

static struct {
    SceGxmContext* context;
    SceGxmColorSurface color;
    SceGxmDepthStencilSurface depth;
    u32* z;
    GXColor clear;
    u32 clear_z;
    GXBool rgb, alpha, write_z;
    GXDrawDoneCallback done;
    u8 weights[3];
    u16 left, top, width, height, stride, lines;
    GXFBClamp clamp;
} efb;

static struct VideoState {
    GXRenderModeObj mode;
    const u8* xfb;
    BOOL black;
} pending, flushed;
static int latch, back;
static u32* display[2];

static void* memory(const char* name, unsigned bytes, int mapped)
{
    void* base;
    unsigned size = (bytes + 4095) & ~4095u;
    SceUID id = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                                       size, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0 ||
        (mapped && sceGxmMapMemory(base, size, SCE_GXM_MEMORY_ATTRIB_RW) < 0))
        OSPanic(__FILE__, __LINE__, "video memory: %s", name);
    memset(base, 0, size);
    return base;
}

void vita_efb_init(SceGxmContext* context)
{
    efb.context = context;
    void* color = memory("EFB color", Width * Height * 4, 1);
    efb.z = memory("EFB depth", Width * Height * 4, 1);
    if (sceGxmColorSurfaceInit(&efb.color, SCE_GXM_COLOR_FORMAT_A8B8G8R8,
            SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
            SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, Width, Height, Width, color) < 0 ||
        sceGxmDepthStencilSurfaceInit(&efb.depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
            SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, Width, efb.z, NULL) < 0)
        OSPanic(__FILE__, __LINE__, "GXM EFB surfaces");
    for (int i = 0; i < 2; ++i)
        display[i] = memory("VI scanout", Pitch * Lines * 4, 0);
    pending.mode = GXNtsc480IntDf;
    pending.black = TRUE;
}

void VIConfigure(GXRenderModeObj* mode)
{
    if (!mode || mode->viTVmode != VI_TVMODE_NTSC_INT || mode->fbWidth != Width ||
        mode->efbHeight != Height || mode->xfbHeight != Height || mode->aa ||
        mode->viWidth != Width || mode->viHeight != Height || mode->xFBmode != VI_XFBMODE_DF)
        OSPanic(__FILE__, __LINE__, "unsupported VI mode");
    pending.mode = *mode;
}

u32 VIGetTvFormat(void) { return pending.mode.viTVmode >> 2; }
u32 VIGetDTVStatus(void)
{
    // Report the emulated VI output path, not the panel's scanout format.
    if (!pending.mode.viWidth) OSPanic(__FILE__, __LINE__, "VI not configured");
    return pending.mode.viTVmode == VI_TVMODE_NTSC_PROG;
}
void VISetBlack(BOOL black) { pending.black = black; }
void VISetNextFrameBuffer(void* buffer) { pending.xfb = buffer; }

void VIFlush(void)
{
    flushed = pending;
    latch = 1;
}

static inline int clip(int c) { return c < 0 ? 0 : c > 255 ? 255 : c; }

// The GameCube XFB is packed Y0 Cb Y1 Cr, not a Vita RGBA buffer.
void vita_vi_latch(void)
{
    if (!latch) return;
    u32* dst = display[back];
    if (flushed.black) {
        memset(dst, 0, Pitch * Lines * 4);
    } else {
        if (!flushed.xfb) OSPanic(__FILE__, __LINE__, "VI missing XFB");
        for (int y = 0; y < Lines; ++y) {
            const u8* row = flushed.xfb + (y * Height / Lines) * Width * 2;
            u32* out = dst + y * Pitch + (Pitch - View) / 2;
            for (int x = 0; x < View; ++x) {
                int sx = x * Width / View;
                const u8* pair = row + (sx & ~1) * 2;
                int l = 298 * (pair[(sx & 1) * 2] - 16) + 128;
                int cb = pair[1] - 128, cr = pair[3] - 128;
                out[x] = 0xff000000u | clip((l + 409 * cr) >> 8) |
                    (clip((l - 100 * cb - 208 * cr) >> 8) << 8) |
                    (clip((l + 516 * cb) >> 8) << 16);
            }
        }
    }
    SceDisplayFrameBuf frame = { sizeof(frame), dst, Pitch,
        SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, Pitch, Lines };
    if (sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0)
        OSPanic(__FILE__, __LINE__, "VI scanout");
    back ^= 1;
    latch = 0;
}

void GXSetCopyFilter(GXBool aa, const u8 samples[12][2], GXBool vf, const u8 filter[7])
{
    if (aa) OSPanic(__FILE__, __LINE__, "AA copy unsupported");
    // At one sample per pixel the seven taps collapse to three scanlines.
    efb.weights[0] = vf ? filter[0] + filter[1] : 0;
    efb.weights[1] = vf ? filter[2] + filter[3] + filter[4] : 64;
    efb.weights[2] = vf ? filter[5] + filter[6] : 0;
}

void GXSetDispCopyGamma(GXGamma gamma)
{
    if (gamma != GX_GM_1_0) OSPanic(__FILE__, __LINE__, "unsupported copy gamma");
}

void GXSetColorUpdate(GXBool update) { efb.rgb = update; }
void GXSetAlphaUpdate(GXBool update) { efb.alpha = update; }
void GXSetCopyClamp(GXFBClamp clamp) { efb.clamp = clamp; }

void GXSetZMode(GXBool compare, GXCompare func, GXBool update)
{
    static const SceGxmDepthFunc modes[] = {
        SCE_GXM_DEPTH_FUNC_NEVER, SCE_GXM_DEPTH_FUNC_LESS, SCE_GXM_DEPTH_FUNC_EQUAL,
        SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER,
        SCE_GXM_DEPTH_FUNC_NOT_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL, SCE_GXM_DEPTH_FUNC_ALWAYS
    };
    if ((unsigned) func >= 8) OSPanic(__FILE__, __LINE__, "invalid depth comparison");
    SceGxmDepthFunc test = compare ? modes[func] : SCE_GXM_DEPTH_FUNC_ALWAYS;
    efb.write_z = compare && update;
    SceGxmDepthWriteMode write = efb.write_z ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthFunc(efb.context, test);
    sceGxmSetBackDepthFunc(efb.context, test);
    sceGxmSetFrontDepthWriteEnable(efb.context, write);
    sceGxmSetBackDepthWriteEnable(efb.context, write);
}

void GXSetCopyClear(GXColor color, u32 depth)
{
    efb.clear = color;
    efb.clear_z = depth & 0xffffff;
}

void GXSetDispCopySrc(u16 left, u16 top, u16 width, u16 height)
{
    if (!width || !height || (width & 1) || left + width > Width || top + height > Height)
        OSPanic(__FILE__, __LINE__, "invalid display copy rectangle");
    efb.left = left;
    efb.top = top;
    efb.width = width;
    efb.height = height;
}

u32 GXSetDispCopyYScale(f32 scale)
{
    if (scale != 1.0f) OSPanic(__FILE__, __LINE__, "unsupported display copy scale");
    return efb.height;
}

void GXSetDispCopyDst(u16 width, u16 lines)
{
    efb.stride = (width + 15u) & ~15u;
    efb.lines = lines;
}

static inline GXColor filtered(const GXColor* row, int above, int below)
{
    int a = efb.weights[0], b = efb.weights[1], c = efb.weights[2];
    return (GXColor) {
        clip((a * row[above].r + b * row->r + c * row[below].r) >> 6),
        clip((a * row[above].g + b * row->g + c * row[below].g) >> 6),
        clip((a * row[above].b + b * row->b + c * row[below].b) >> 6), 255
    };
}

void GXCopyDisp(void* dest, GXBool clear)
{
    if (!dest || !efb.width || efb.width > efb.stride || efb.lines != efb.height ||
        (clear && efb.write_z && (efb.width != Width || efb.height != Height)))
        OSPanic(__FILE__, __LINE__, "unsupported display copy");
    GXColor* pixels = sceGxmColorSurfaceGetData(&efb.color);
    if (!pixels) OSPanic(__FILE__, __LINE__, "missing EFB");
    for (int y = 0; y < efb.height; ++y) {
        GXColor* src = pixels + (efb.top + y) * Width + efb.left;
        u8* dst = (u8*) dest + y * efb.stride * 2;
        int above = !y && (!efb.top || (efb.clamp & GX_CLAMP_TOP)) ? 0 : -Width;
        int below = y + 1 == efb.height &&
            (efb.top + efb.height == Height || (efb.clamp & GX_CLAMP_BOTTOM)) ? 0 : Width;
        for (int x = 0; x < efb.width; x += 2, dst += 4) {
            GXColor p = filtered(src + x, above, below);
            GXColor q = filtered(src + x + 1, above, below);
            int r = p.r + q.r, g = p.g + q.g, b = p.b + q.b;
            dst[0] = 16 + ((66 * p.r + 129 * p.g + 25 * p.b + 128) >> 8);
            dst[1] = 128 + ((-38 * r - 74 * g + 112 * b + 256) >> 9);
            dst[2] = 16 + ((66 * q.r + 129 * q.g + 25 * q.b + 128) >> 8);
            dst[3] = 128 + ((112 * r - 94 * g - 18 * b + 256) >> 9);
        }
    }
    if (!clear) return;
    for (int y = 0; y < efb.height; ++y) {
        GXColor* row = pixels + (efb.top + y) * Width + efb.left;
        for (int x = 0; x < efb.width; ++x) {
            u8 alpha = efb.alpha ? efb.clear.a : row[x].a;
            if (efb.rgb) row[x] = efb.clear;
            row[x].a = alpha;
            if (efb.write_z) efb.z[y * Width + x] = efb.clear_z;
        }
    }
}

// Copies currently finish on the game thread. Publish CPU writes before HSD
// changes ownership of the XFB. GPU drawing will require a submission fence.
void GXPixModeSync(void) { __sync_synchronize(); }
void GXWaitDrawDone(void) { GXPixModeSync(); }

GXDrawDoneCallback GXSetDrawDoneCallback(GXDrawDoneCallback cb)
{
    GXDrawDoneCallback previous = efb.done;
    efb.done = cb;
    return previous;
}

void GXSetDrawDone(void)
{
    GXWaitDrawDone();
    if (efb.done) efb.done();
}
