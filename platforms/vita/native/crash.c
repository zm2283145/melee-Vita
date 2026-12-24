#include <dolphin/db.h>
#include <dolphin/os/OSError.h>
#include <sysdolphin/baselib/debug.h>
#include <sysdolphin/baselib/hsd_393C.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static ReportCallback reportCallback;
static PanicCallback panicCallback;
static struct { OSContext context; } HSD_Debug_804C2608;
// db_SetupCrashHandler registers index 15 as well as the 15 SDK slots.
static OSErrorHandler handlers[16];
static FILE* output;

void db_ClearFPUExceptions(void)
{
    // ARM FPSCR cumulative exceptions (IDC and IXC through IOC), not control bits.
    unsigned fpscr;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(fpscr));
    fpscr &= ~0x9fu;
    __asm__ volatile("vmsr fpscr, %0" : : "r"(fpscr) : "memory");
}

static int write_report(void* stream, const char* text, int size)
{
    if (reportCallback) reportCallback((const unsigned char*) text, size);
    return fwrite(text, 1, size, stream);
}

void HSD_LogInit(void)
{
    if (output) return;
    output = funopen(stdout, NULL, write_report, NULL, NULL);
    if (!output || setvbuf(output, NULL, _IONBF, 0))
        OSPanic(__FILE__, __LINE__, "HSD stdout hook");
    stdout = output;
}

void OSReport(char* format, ...)
{
    va_list args;
    va_start(args, format);
    vfprintf(stdout, format, args);
    va_end(args);
}

// Diagnostic snapshot only. Never unwind ARM memory as a PowerPC back chain.
static void capture_arm(OSContext* ctx, void* caller)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->lr = (u32) caller;
    __asm__ volatile("mov %0, sp" : "=r"(ctx->gpr[13]));
}

static void fn_HSDPanicHandler(OSContext* ctx, ...)
{
    OSReport("HSD panic: ARM lr=%08x sp=%08x\n", ctx->lr, ctx->gpr[13]);
}

static void fn_OSErrorHandler(u16 error, OSContext* ctx, ...)
{
    OSPanic(__FILE__, __LINE__, "OS error %u ARM lr=%08x sp=%08x",
            error, ctx->lr, ctx->gpr[13]);
}

// Newlib delivers explicit software signals, not Vita kernel fault contexts.
static void software_error(int sig)
{
    OSContext ctx;
    capture_arm(&ctx, __builtin_return_address(0));
    OSError code = sig == SIGSEGV ? OS_ERROR_DSI : OS_ERROR_PROGRAM;
    if (!handlers[code]) OSPanic(__FILE__, __LINE__, "unhandled signal %d", sig);
    handlers[code](code, &ctx, 0, 0);
}

OSErrorHandler OSSetErrorHandler(OSError code, OSErrorHandler handler)
{
    if (code >= 16) OSPanic(__FILE__, __LINE__, "invalid error %u", code);
    OSErrorHandler old = handlers[code];
    if (code == OS_ERROR_DSI || code == OS_ERROR_PROGRAM) {
        int sig = code == OS_ERROR_DSI ? SIGSEGV : SIGILL;
        if (signal(sig, handler ? software_error : SIG_DFL) == SIG_ERR)
            OSPanic(__FILE__, __LINE__, "signal registration %d", sig);
    }
    handlers[code] = handler;
    return old;
}

#include <crash.inc>
