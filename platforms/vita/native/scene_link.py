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
                     output / "missing.txt", output / "native.elf"):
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
                        "libs/dolphin/src/dolphin/gx/GXFrameBuf.c",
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
        ax.write_bytes(header.replace(hook, b"(*alloc_hook)(size_t)"))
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
        modes = (root / "libs/dolphin/src/dolphin/gx/GXFrameBuf.c").read_text(encoding="utf-8")
        ntsc = modes[modes.index("GXRenderModeObj GXNtsc480IntDf ="):modes.index("GXRenderModeObj GXNtsc480Int =")]
        (root / "ntsc.c").write_text("#include <dolphin/gx.h>\n" + ntsc)
        native = Path(__file__).resolve().parent
        shutil.copyfile(native / "startup.c", root / "startup.c")
        flags = ["-std=gnu11", "-Os", "-ffunction-sections", "-fdata-sections",
                 "-D__assert=HSD_VitaAssert",
                 "-Ilibs/dolphin/src/dolphin/dvd",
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
        if test:
            main = (root / "src/melee/gm/gmmain.c").read_text(encoding="utf-8")
            prefix, boundary, _ = main.partition("    db_SetupCrashHandler();")
            if not boundary or prefix.count("int main(void)") != 1:
                raise ValueError("unexpected startup boundary")
            (root / "src/melee/gm/startup.inc").write_text(
                prefix.replace("int main(void)", "static void startup(void)") + "}\n", encoding="utf-8")
            menu = (root / "src/melee/mn/mnmain.c").read_text(encoding="utf-8")
            request = menu.split('lbArchive_LoadSymbols(\n            "MnMaAll",', 1)[1].split("0);", 1)[0]
            roots = re.findall(r'"\w+"', request)
            if len(roots) != 83:
                raise ValueError("unexpected MnMaAll roots")
            (root / "menu-roots.inc").write_text(",\n".join(roots))
            shutil.copyfile(native / "boot_dependencies.c", root / "boot_dependencies.c")
            sources = [Path(name) for name in (
                "boot_dependencies.c", "src/melee/gm/gm_1A3F.c", "src/melee/gm/gmmain_lib.c",
                "src/melee/gm/gmopeningmode.c", "src/melee/lb/lbarchive.c",
                "src/sysdolphin/baselib/archive.c", "src/sysdolphin/baselib/initialize.c",
                "libs/dolphin/src/dolphin/os/OSArena.c",
                "libs/dolphin/src/dolphin/os/OSAlloc.c")]
        else:
            sources.append(Path("src/melee/db/dberror.c"))
        sources.extend(map(Path, ("startup.c", "dvdfs.c", "ntsc.c", "src/melee/db/dbinit.c",
                                  "libs/dolphin/src/dolphin/pad/PadClamp.c")))

        def compile_unit(path):
            obj = path.with_suffix(".o")
            result = subprocess.run([gcc, *flags, "-c", path, "-o", obj], cwd=root,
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
                "-lSceDisplay_stub", "-lSceCtrl_stub", "-lSceIofilemgr_stub"]
        link = [gcc, "-fno-short-enums", "-Wl,--gc-sections", "-Wl,-q",
                "-Wl,-z,max-page-size=4096", "-Wl,-z,nocopyreloc"]
        if test:
            with (output / "link.log").open("wb") as log:
                result = subprocess.run([*link, "@objects.rsp", *libs, "-o", output / "native.elf"],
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
