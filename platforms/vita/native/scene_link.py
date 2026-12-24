"""Compile the pinned scene graph or a bounded test of its startup dependencies."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import tarfile
import tempfile


def build(repo, sdk, revision, output, test):
    output.mkdir(parents=True, exist_ok=True)
    graph = output / "scenes.o"
    unresolved = output / "unresolved.txt"
    for artifact in (graph, unresolved, output / "scenes.elf", output / "link.log",
                     output / "missing.txt", output / "native.elf", output / "native.vpk"):
        artifact.unlink(missing_ok=True)
    gcc, ld, nm = (sdk / "bin" / f"arm-vita-eabi-{tool}.exe" for tool in ("gcc", "ld", "nm"))
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        root = Path(tmp)
        snapshot = root / "source.tar"
        subprocess.run(["git", "-C", repo, "archive", "-o", snapshot, revision,
                        "src", "libs/dolphin/include", "libs/doldecomp/include",
                        "libs/dolphin/src/dolphin/os/OSArena.c",
                        "libs/dolphin/src/dolphin/os/OSAlloc.c",
                        "libs/dolphin/src/dolphin/os/OSAlarm.c",
                        "libs/dolphin/src/dolphin/db/db.c",
                        "libs/dolphin/src/dolphin/ar",
                        "libs/dolphin/src/dolphin/ax",
                        "libs/dolphin/src/dolphin/axfx",
                        "libs/dolphin/src/dolphin/gx/GXFrameBuf.c",
                        "libs/dolphin/src/dolphin/gx/GXFifo.c",
                        "libs/dolphin/src/dolphin/gx/GXLight.c",
                        "libs/dolphin/src/dolphin/gx/GXAttr.c",
                        "libs/dolphin/src/dolphin/gx/GXMisc.c",
                        "libs/dolphin/src/dolphin/gx/__gx.h",
                        "libs/dolphin/src/dolphin/vi/vi.c",
                        "libs/dolphin/src/dolphin/dvd",
                        "libs/dolphin/src/dolphin/pad/PadClamp.c"], check=True)
        with tarfile.open(snapshot) as archive:
            archive.extractall(root, filter="data")
        # GameCube bool is a four-byte int, including card status out-parameters.
        shutil.copyfile(root / "src/MSL/stdbool.h", root / "stdbool.h")
        # AXDriverAlloc takes size_t, which is unsigned int rather than unsigned
        # long on Vita. Keep the hook and its declaration type-compatible.
        ax = root / "libs/dolphin/include/dolphin/axfx.h"
        header = ax.read_bytes()
        hook = b"(*alloc_hook)(unsigned long)"
        if header.count(hook) != 1:
            raise ValueError("unexpected AXFXSetHooks declaration")
        fx = root / "libs/dolphin/src/dolphin/axfx"
        for path in (ax, fx / "axfx.c"):
            path.write_bytes(path.read_bytes().replace(b"unsigned long", b"size_t"))
        delay = fx / "delay.c"
        # Preserve the last call's return register explicitly on ARM.
        delay.write_bytes(delay.read_bytes().replace(b"    AXFXDelaySettings(delay);",
                                                    b"    return AXFXDelaySettings(delay);"))
        reverb = fx / "reverb_std.c"
        text = reverb.read_text(encoding="utf-8")
        start = text.index("asm static void HandleReverb(")
        end = text.index("static void ReverbSTDCallback(", start)
        reverb.write_text(text[:start] + '#include "reverb_std.h"\n' + text[end:], encoding="utf-8")
        os_header = root / "libs/dolphin/include/dolphin/os.h"
        header = os_header.read_bytes()
        cached = b"#define OS_BASE_CACHED (OS_CACHED_REGION_PREFIX << 16)"
        if header.count(cached) != 1:
            raise ValueError("unexpected MEM1 mapping")
        os_header.write_bytes(header.replace(cached, b"extern u8* vita_mem1;\n#define OS_BASE_CACHED ((u32) vita_mem1)"))
        # The drive command layer below DVDFastOpen uses Dolphin interrupts.
        dvd = (root / "libs/dolphin/src/dolphin/dvd/dvdfs.c").read_bytes()
        prefix, sep, _ = dvd.partition(b"BOOL DVDOpen(")
        if not sep or b"BOOL DVDFastOpen(" not in prefix:
            raise ValueError("unexpected DVDFS boundary")
        (root / "dvdfs.c").write_bytes(prefix)
        # Keep the original queue insertion, periodic alignment and cancellation;
        # the Gekko decrementer/exception handler is replaced by Vita polling.
        alarm = (root / "libs/dolphin/src/dolphin/os/OSAlarm.c").read_text(encoding="utf-8")
        queue = alarm[alarm.index("struct OSAlarmQueue {"):alarm.index("// functions")]
        operations = alarm[alarm.index("void OSCreateAlarm("):alarm.index(
            "static void DecrementerExceptionCallback(", alarm.index("void OSCreateAlarm("))]
        (root / "alarms.inc").write_text(queue + operations)
        vi = (root / "libs/dolphin/src/dolphin/vi/vi.c").read_text(encoding="utf-8")
        start = vi.index("VIRetraceCallback VISetPreRetraceCallback(")
        end = vi.index("\n}", vi.index("VIRetraceCallback VISetPostRetraceCallback(", start))
        (root / "retrace.inc").write_text(vi[start:end + 2], encoding="utf-8")
        modes = (root / "libs/dolphin/src/dolphin/gx/GXFrameBuf.c").read_text(encoding="utf-8")
        ntsc = modes[modes.index("GXRenderModeObj GXNtsc480IntDf ="):modes.index("GXRenderModeObj GXNtsc480Int =")]
        (root / "ntsc.c").write_text("#include <dolphin/gx.h>\n" + ntsc)
        gx = root / "libs/dolphin/src/dolphin/gx"
        fifo = (gx / "GXFifo.c").read_text(encoding="utf-8")
        light = (gx / "GXLight.c").read_text(encoding="utf-8")
        attr = (gx / "GXAttr.c").read_text(encoding="utf-8")
        misc = (gx / "GXMisc.c").read_text(encoding="utf-8")
        scalar = [fifo[fifo.index("void GXInitFifoBase("):fifo.index("void GXSetCPUFifo(")],
                  light[light.index("struct __GXLightObjInt_struct {"):light.index("void GXInitLightAttn(")]]
        for unit, name in ((light, "GXInitLightAttn"), (light, "GXInitLightPos"),
                           (light, "GXInitLightDir"), (light, "GXInitLightColor"),
                           (attr, "GXClearVtxDesc"), (misc, "GXSetMisc")):
            start = unit.index(f"void {name}(")
            scalar.append(unit[start:unit.index("\n}", start) + 2])
        (root / "gx_scalar.inc").write_text("\n".join(scalar), encoding="utf-8")
        native = Path(__file__).resolve().parent
        for name in ("startup.c", "crash.c", "gx_startup.c", "display_copy.c", "display_copy.h",
                     "audio_startup.c", "audio_startup.h", "ax_native.c", "reverb_std.h"):
            shutil.copyfile(native / name, root / name)
        ax_dir = root / "libs/dolphin/src/dolphin/ax"
        # Keep the AX scheduler and mailbox protocol, not the GameCube IRAM image.
        ax_out = ax_dir / "AXOut.c"
        text = ax_out.read_text(encoding="utf-8")
        upload = "    task.iram_mmem_addr = axDspSlave;\n    task.iram_length = axDspSlaveLength;"
        if text.count(upload) != 1:
            raise ValueError("unexpected AX DSP upload")
        ax_out.write_text('#include "audio_startup.h"\n' + text.replace(
            upload, "    vita_ax_bind(&task);"), encoding="utf-8")
        voices = ax_dir / "AXVPB.c"
        text = voices.read_text(encoding="utf-8")
        # The two packed gain/predictor writes in AXSetVoiceAddr target big-endian u16 pairs.
        for word in ("0x08000000", "0x01000000"):
            if text.count(f"*(dst) = {word};") != 1:
                raise ValueError("unexpected AX PCM gain")
            text = text.replace(f"*(dst) = {word};", f"*(dst) = {word} >> 16;")
        voices.write_text(text, encoding="utf-8")
        driver = root / "src/sysdolphin/baselib/axdriver.c"
        text = driver.read_text(encoding="utf-8").replace(
            "static void AXDriverCallback(void)", "static void AXDriverCallback(int tick)")
        driver.write_text(text, encoding="utf-8")
        devcom = root / "src/sysdolphin/baselib/devcom.c"
        text = devcom.read_text(encoding="utf-8")
        devcom.write_text(text.replace("static int HSD_DevCom_804C6330_bufs[",
                                       "static _Alignas(32) int HSD_DevCom_804C6330_bufs["),
                          encoding="utf-8")
        ar = (root / "libs/dolphin/src/dolphin/ar/ar.c").read_text(encoding="utf-8")
        # Match the declared ARQCallback ABI; the Dolphin ISR takes no payload.
        for name in ("__ar.h", "arq.c"):
            path = root / "libs/dolphin/src/dolphin/ar" / name
            text = path.read_text(encoding="utf-8")
            text, count = re.subn(r"void __ARQInterruptServiceRoutine\((?:void)?\)",
                                  "void __ARQInterruptServiceRoutine(ARQRequest* unused)", text)
            if count != 1:
                raise ValueError("unexpected ARQ interrupt declaration")
            path.write_text(text, encoding="utf-8")
        (root / "aram.inc").write_text(
            ar[ar.index("static u32 __AR_Size;"):ar.index("// functions")]
            + ar[ar.index("ARQCallback ARRegisterDMACallback("):ar.index("u32 ARGetDMAStatus(")]
            + ar[ar.index("u32 ARAlloc("):ar.index("u32 ARInit(")]
            + ar[ar.index("u32 ARGetBaseAddress("):ar.index("\n}", ar.index("u32 ARGetSize(")) + 2],
            encoding="utf-8")
        db = (root / "libs/dolphin/src/dolphin/db/db.c").read_text(encoding="utf-8")
        error = (root / "src/melee/db/dberror.c").read_text(encoding="utf-8")
        (root / "src/melee/db/dberror.c").write_text(
            error[:error.index("/* 228AB4 */")]
            + error[error.index("void db_ClearFPUExceptions("):error.index("\nstatic void fn_HSDPanicHandler(")],
            encoding="utf-8")
        debug = (root / "src/sysdolphin/baselib/debug.c").read_text(encoding="utf-8")
        # Keep the original registration loop, debugger query and HSD callbacks.
        # MSL stdout internals and PowerPC exception reporting are platform-specific.
        (root / "db.inc").write_text(
            db[db.index("BOOL DBIsDebuggerPresent("):db.index("void __DBExceptionDestinationAux(")],
            encoding="utf-8")
        (root / "crash.inc").write_text(
            error[error.index("void db_SetupCrashHandler("):]
            + debug[debug.index("void __assert("):].replace(
                "OSSaveContext(&HSD_Debug_804C2608.context);",
                "capture_arm(&HSD_Debug_804C2608.context, __builtin_return_address(0));"),
            encoding="utf-8")
        flags = ["-std=gnu11", "-Os", "-ffunction-sections", "-fdata-sections",
                 "-D__assert=HSD_VitaAssert",
                 "-Ilibs/dolphin/src/dolphin/dvd",
                 "-Ilibs/dolphin/src/dolphin/gx",
                 "-Ilibs/dolphin/src/dolphin/ax",
                 "-fno-short-enums", "-ffp-contract=off", "-I.", "-Isrc", "-Isrc/melee",
                 "-Isrc/sysdolphin", "-Ilibs/dolphin/include", "-Ilibs/doldecomp/include"]
        # These require the original DOL font tables and MSL FILE internals.
        # Leave the references unresolved, never supply empty atlases or callbacks.
        external = {root / "src/sysdolphin/baselib" / name for name in
                    ("debug.c", "hsd_3915.c", "sislib_font.c")}
        sources = sorted(path.relative_to(root) for pattern in (
            "src/melee/gm/*.c", "src/melee/mn/*.c", "src/melee/pl/*.c",
            "src/melee/lb/*.c", "src/sysdolphin/baselib/*.c",
            "libs/dolphin/src/dolphin/os/OSArena.c", "libs/dolphin/src/dolphin/os/OSAlloc.c",
        ) for path in root.glob(pattern) if path not in external)
        entry = root / "src/melee/gm/gmmain.c"
        main = entry.read_text(encoding="utf-8")
        if main.count("int main(void)") != 1:
            raise ValueError("unexpected original entry")
        if test:
            # Keep the ELF within the Windows vita-elf-create converter's limits.
            flags.append("-flto")
            prefix, boundary, _ = main.partition("    gmMainLib_8015FBA4();")
            if not boundary or prefix.count("int main(void)") != 1:
                raise ValueError("unexpected startup boundary")
            (root / "src/melee/gm/startup.inc").write_text(
                prefix.replace("int main(void)", "static void startup(void)") + "}\n", encoding="utf-8")
            source = driver.read_text(encoding="utf-8")
            # Only the bounded guest excludes the unported PowerPC effects.
            start = source.index("int AXDriverSetupAux(")
            end = source.index("s32 HSD_AudioGetAuxHeapSize(", start)
            setup, count = re.subn(
                r"    case AXDRIVER_AUX_(REVERB_HI|CHORUS):.*?        break;",
                r'    case AXDRIVER_AUX_\1:\n        OSPanic(__FILE__, __LINE__, "unsupported AXFX \1");',
                source[start:end], flags=re.S)
            if count != 4:
                raise ValueError("unexpected AXFX switch")
            driver.write_text(source[:start] + setup + source[end:] + """

int test_driver_ticks(void) { return AXDriver_804D778C; }

int test_audio_driver(void)
{
    HSD_SM* prev = NULL;
    HSD_SM* entry = AXDriver_804D7790;
    for (int i = 95; i >= 0; --i) {
        if (entry != &AXDriver_804C45A0[i] || entry->prev != prev ||
            (entry->flags & SMSTATE_MASK)) return -1;
        prev = entry;
        entry = entry->next;
    }
    return entry || (AXDriver_804D603C & 0xff00) != 0x4200 ? -1 : 0;
}
""", encoding="utf-8")
            synth = root / "src/sysdolphin/baselib/synth.c"
            with synth.open("a", encoding="utf-8") as unit:
                unit.write("""
int test_bank_bytes(void)
{
    return hsd_SynthSFXBankNum == 3 && hsd_SynthSFXBankHead[3] == hsd_SynthSFXBankAREnd
        ? hsd_SynthSFXBankAREnd - hsd_SynthSFXBankHead[0] : -1;
}
""")
            menu = (root / "src/melee/mn/mnmain.c").read_text(encoding="utf-8")
            request = menu.split('lbArchive_LoadSymbols(\n            "MnMaAll",', 1)[1].split("0);", 1)[0]
            roots = re.findall(r'"\w+"', request)
            if len(roots) != 83:
                raise ValueError("unexpected MnMaAll roots")
            (root / "menu-roots.inc").write_text(",\n".join(roots))
            shutil.copyfile(native / "boot_dependencies.c", root / "boot_dependencies.c")
            sources = [Path(name) for name in (
                "boot_dependencies.c", "src/melee/gm/gm_1A3F.c", "src/melee/gm/gmmain_lib.c",
                "src/melee/gm/gmopeningmode.c", "src/melee/lb/lbarchive.c", "src/melee/lb/lbaudio_ax.c",
                "src/sysdolphin/baselib/archive.c", "src/sysdolphin/baselib/initialize.c",
                "src/sysdolphin/baselib/hsd_393C.c",
                "src/sysdolphin/baselib/video.c", "src/sysdolphin/baselib/state.c",
                "src/sysdolphin/baselib/objalloc.c", "src/sysdolphin/baselib/synth.c",
                "libs/dolphin/src/dolphin/os/OSArena.c",
                "libs/dolphin/src/dolphin/os/OSAlloc.c")]
            sources.extend(Path("src/sysdolphin/baselib") / f"{name}.c" for name in (
                "aobj", "axdriver", "card", "controller", "devcom", "displayfunc", "fobj", "id",
                "list", "lobj", "memory", "mtx", "rumble", "sislib",
                "pobj", "random", "robj", "shadow", "tev"))
            sources.extend(Path("src/melee/lb") / f"{name}.c" for name in (
                "lb_0195", "lbarq", "lbcardgame", "lbcardnew", "lbdvd", "lbheap", "lbmemory", "lbsnap",
                "lbtime", "lbmthp"))
        else:
            entry.write_text(main.replace("int main(void)", "static int game_main(void)") + """
void vita_launch(int argc, char** argv);
int main(int argc, char** argv)
{
    vita_launch(argc, argv);
    return game_main();
}
""", encoding="utf-8")
            sources.append(Path("src/melee/db/dberror.c"))
        sources.extend(sorted(path.relative_to(root) for path in ax_dir.glob("AX*.c")))
        sources.extend((fx / name).relative_to(root) for name in ("axfx.c", "delay.c", "reverb_std.c"))
        sources.extend(map(Path, ("startup.c", "crash.c", "gx_startup.c", "display_copy.c", "ax_native.c",
                                  "audio_startup.c", "libs/dolphin/src/dolphin/ar/arq.c",
                                  "dvdfs.c", "ntsc.c", "src/melee/db/dbinit.c",
                                  "libs/dolphin/src/dolphin/pad/PadClamp.c")))

        def compile_unit(path):
            obj = path.with_suffix(".o")
            abi = ["-fno-strict-aliasing"] if path.parent.name == "ax" or path.name == "ax_native.c" else []
            result = subprocess.run([gcc, *flags, *abi, "-c", path, "-o", obj], cwd=root,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            return obj, result

        with ThreadPoolExecutor(max_workers=6) as pool:
            results = list(pool.map(compile_unit, sources))
        log = output / "compile.log"
        log.write_bytes(b"".join(result.stdout for _, result in results))
        failed = [obj for obj, result in results if result.returncode]
        if failed:
            raise SystemExit(f"{len(failed)}/{len(sources)} failed: {failed[:6]}; see {log}")
        objects = root / "objects.rsp"
        objects.write_text("".join(f"{obj.as_posix()}\n" for obj, _ in results))
        libs = ["-lm", "-lSceLibKernel_stub", "-lSceSysmem_stub", "-lSceProcessmgr_stub",
                "-lSceDisplay_stub", "-lSceCtrl_stub", "-lSceIofilemgr_stub", "-lSceGxm_stub",
                "-lSceAudio_stub", "-lSceAppMgr_stub"]
        link = [gcc, "-fno-short-enums", "-Wl,--gc-sections", "-Wl,-q",
                "-Wl,-z,max-page-size=4096", "-Wl,-z,nocopyreloc"]
        if test:
            with (output / "link.log").open("wb") as log:
                result = subprocess.run([*link, "-flto", "@objects.rsp", *libs, "-o", output / "native.elf"],
                                        cwd=root, stderr=log, stdout=log)
            if result.returncode:
                raise SystemExit(f"Boot dependency link failed. See {output / 'link.log'}")
            return
        subprocess.run([ld, "-r", "--gc-sections", "-u", "main", "@objects.rsp",
                        "-o", graph], cwd=root, check=True)
        symbols = subprocess.check_output([nm, "-u", graph], text=True).splitlines()
        unresolved.write_text("\n".join(symbols) + "\n")
        print(f"{revision}: {len(results)} ARM units; {len(symbols)} external symbols before SDK link")
        link_log = output / "link.log"
        with link_log.open("wb") as log:
            result = subprocess.run([*link, graph, *libs,
                                     "-o", output / "scenes.elf"], stderr=log, stdout=log)
        if result.returncode:
            missing = sorted(set(re.findall(r"undefined reference to `([^']+)'",
                                            link_log.read_text(errors="replace"))))
            (output / "missing.txt").write_text("\n".join(missing) + "\n")
            print(f"{len(missing)} distinct undefined references reported by the SDK linker")
            raise SystemExit(f"Original game not linked. See {link_log}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", type=Path)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("revision")
    parser.add_argument("output", type=Path)
    parser.add_argument("--boot-dependencies", action="store_true")
    args = parser.parse_args()
    build(args.repo.resolve(), args.sdk.resolve(), args.revision, args.output.resolve(),
          args.boot_dependencies)
