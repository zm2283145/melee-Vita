#include <dolphin.h>
#include <dolphin/gx.h>
#include <dolphin/os.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/sysmem.h>
#include <stdint.h>
#include <string.h>
#include <__gx.h>
#include "gx_draw.h"
#include <gx_scalar.inc>
#include "display_copy.h"

static struct __GXData_struct registers;
struct __GXData_struct* gx = &registers;
_Static_assert(sizeof(registers) == 0x4f4, "GX register ABI");
_Static_assert(sizeof(struct __GXLightObjInt_struct) == sizeof(GXLightObj), "light ABI");

void GXSetProjection(f32 m[4][4], GXProjectionType type)
{
    if (type != GX_PERSPECTIVE && type != GX_ORTHOGRAPHIC)
        OSPanic(__FILE__, __LINE__, "unknown projection");
    int column = type == GX_ORTHOGRAPHIC ? 3 : 2;
    gx->projType = type;
    gx->projMtx[0] = m[0][0];
    gx->projMtx[1] = m[0][column];
    gx->projMtx[2] = m[1][1];
    gx->projMtx[3] = m[1][column];
    gx->projMtx[4] = m[2][2];
    gx->projMtx[5] = m[2][3];
}

// The XF light bank is CPU-side state until a shader consumes it. The first
// three words are reserved and the original upload writes zero, not stack data.
static struct __GXLightObjInt_struct lights[8];

void GXLoadLightObjImm(GXLightObj* obj, GXLightID light)
{
    unsigned mask = light;
    if (!obj || !mask || mask > GX_LIGHT7 || (mask & (mask - 1)))
        OSPanic(__FILE__, __LINE__, "invalid light slot");
    struct __GXLightObjInt_struct* slot = &lights[__builtin_ctz(mask)];
    memcpy(&slot->Color, &obj->dummy[3], sizeof(*slot) - sizeof(slot->reserved));
    gx->bpSent = 1;
}

int vita_gx_boot_state(void)
{
    for (unsigned i = 0; i < 8; ++i) {
        const struct __GXLightObjInt_struct* l = &lights[i];
        if (l->Color || l->a[0] != 1 || l->k[0] != 1 ||
            l->lpos[0] != 1 || l->ldir[0] != -1) return 0;
    }
    return gx->vNum == 8 && gx->vcdLo == 0x200 && !gx->vcdHi && (gx->dirtyState & 8);
}

static struct {
    union {
        GXFifoObj fifo;
        struct __GXFifoObj layout;
    };
    SceGxmContext* context;
    void* vdm;
    void* vertex;
    void* fragment_usse;
    u32 host[SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE / sizeof(u32)];
} gpu;

static void check(int status, const char* operation)
{
    if (status < 0) OSPanic(__FILE__, __LINE__, "%s: %08x", operation, status);
}

static void present(const void* frame)
{
    check(sceDisplaySetFrameBuf(frame, SCE_DISPLAY_SETBUF_NEXTFRAME), "display swap");
}

static void allocate(const char* name, SceSize size, void** base)
{
    SceUID id = sceKernelAllocMemBlock(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
                                        size, NULL);
    check(id, name);
    check(sceKernelGetMemBlockBase(id, base), name);
}

GXFifoObj* GXInit(void* base, u32 size)
{
    uintptr_t start = (uintptr_t) base;
    uintptr_t end = (uintptr_t) OSGetArenaLo();
    if (gpu.context || start < (uintptr_t) vita_mem1 || start > end ||
        size != end - start || size < SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE + 4096)
        OSPanic(__FILE__, __LINE__, "invalid GX command arena");

    SceGxmInitializeParams init = {
        .displayQueueMaxPendingCount = 2,
        .displayQueueCallback = present,
        .displayQueueCallbackDataSize = sizeof(SceDisplayFrameBuf),
        .parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE,
    };
    check(sceGxmInitialize(&init), "GXM initialization");
    // Map only complete pages inside the HSD allocation, never adjacent XFB/heap data.
    gpu.vdm = (void*) ((start + 4095) & ~4095u);
    SceSize vdm_size = (end & ~4095u) - (uintptr_t) gpu.vdm;
    check(sceGxmMapMemory(gpu.vdm, vdm_size, SCE_GXM_MEMORY_ATTRIB_READ), "VDM ring");
    SceSize vertex = SCE_GXM_DEFAULT_VERTEX_RING_BUFFER_SIZE;
    SceSize fragment = SCE_GXM_DEFAULT_FRAGMENT_RING_BUFFER_SIZE;
    SceSize usse = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
    allocate("GX rings", vertex + fragment, &gpu.vertex);
    check(sceGxmMapMemory(gpu.vertex, vertex + fragment, SCE_GXM_MEMORY_ATTRIB_READ),
          "vertex/fragment rings");
    allocate("GX USSE", usse, &gpu.fragment_usse);
    SceGxmContextParams params = {
        .hostMem = gpu.host, .hostMemSize = sizeof(gpu.host),
        .vdmRingBufferMem = gpu.vdm, .vdmRingBufferMemSize = vdm_size,
        .vertexRingBufferMem = gpu.vertex, .vertexRingBufferMemSize = vertex,
        .fragmentRingBufferMem = (u8*) gpu.vertex + vertex, .fragmentRingBufferMemSize = fragment,
        .fragmentUsseRingBufferMem = gpu.fragment_usse, .fragmentUsseRingBufferMemSize = usse,
    };
    check(sceGxmMapFragmentUsseMemory(gpu.fragment_usse, usse, &params.fragmentUsseRingBufferOffset),
          "fragment USSE");
    check(sceGxmCreateContext(&params, &gpu.context), "GXM context");
    if (!gpu.context) OSPanic(__FILE__, __LINE__, "missing GXM context");
    vita_efb_init(gpu.context);
    GXInitFifoBase(&gpu.fifo, base, size);
    gpu.layout.bind_cpu = gpu.layout.bind_gp = 1;
    return &gpu.fifo;
}
