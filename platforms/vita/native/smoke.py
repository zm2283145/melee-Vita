"""Run only the native fixture in a disposable Windows Vita3K installation."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import time
import zipfile


def check_frame(path):
    if not path.is_file():
        return "missing display capture"
    frame = path.read_bytes()
    if len(frame) != 960 * 544 * 4:
        return f"unexpected capture size {len(frame)}"
    background = bytes((12, 18, 32, 255))
    ink = bytes((32, 208, 176, 255))
    for y in range(544):
        row = background * 960
        if 72 <= y < 372:
            # At pixel centers the two slopes widen by one pixel per side.
            radius = y - 72
            row = (background * (479 - radius) + ink * (2 * radius + 1)
                   + background * (480 - radius))
        if frame[y * 3840:(y + 1) * 3840] != row:
            return f"unexpected pixels in row {y}"
    return None


def run(args, root):
    for file in [args.emulator / "Vita3K.exe", *args.emulator.glob("*.dll")]:
        shutil.copy2(file, root)
    for name in ("plugins", "shaders-builtin", "translations"):
        shutil.copytree(args.emulator / name, root / name)

    profile = root / "portable" / "fs"
    data = profile / "ux0" / "data"
    data.mkdir(parents=True)
    app = profile / "ux0" / "app" / "MLNAT0001"
    with zipfile.ZipFile(args.vpk) as package:
        for member in ("eboot.bin", "sce_sys/param.sfo"):
            package.extract(member, app)
    user = profile / "ux0" / "user" / "00"
    user.mkdir(parents=True)
    (user / "user.xml").write_text('<user id="00" name="Probe"/>')
    config = profile.parent / "config.yml"
    config.write_text(
        "initial-setup: true\nshow-welcome: false\n"
        "disable-surface-sync: false\nasync-pipeline-compilation: false\n"
        "check-for-updates-mode: 0\ndiscord-rich-presence: false\n"
        "user-id: '00'\nuser-auto-connect: true\n",
        encoding="utf-8",
    )
    env = os.environ.copy()
    for var in ("APPDATA", "LOCALAPPDATA", "USERPROFILE", "TEMP", "TMP"):
        env[var] = str(root)
    command = [
        str(root / "Vita3K.exe"), "--frontend", "sdl",
        "-B", "Vulkan", "-r", "MLNAT0001",
    ]
    marker = data / "MLNAT0001.txt"
    deadline = time.monotonic() + args.timeout
    with subprocess.Popen(command, cwd=root, env=env) as process:
        try:
            while True:
                status = process.poll()
                lines = marker.read_text().splitlines() if marker.exists() else []
                if any(line.startswith("NATIVE FAIL") for line in lines):
                    reason = "guest"
                    break
                if status is not None:
                    if status == 0 and lines == ["NATIVE START", "NATIVE PASS pixels"]:
                        reason = check_frame(data / "MLNAT0001.rgba")
                        if reason is None:
                            print("NATIVE PASS pixels: full 960x544 triangle frame")
                            return 0
                        break
                    reason = f"exit {status}"
                    break
                if time.monotonic() >= deadline:
                    reason = "timeout"
                    break
                time.sleep(0.1)
        finally:
            if process.poll() is None:
                process.kill()
            process.wait()
    for log in root.rglob("*.log"):
        print("\n".join(log.read_text(errors="replace").splitlines()[-15:]))
    print("NATIVE FAIL", reason, lines)
    return 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("emulator", type=Path)
    parser.add_argument("vpk", type=Path)
    parser.add_argument("--timeout", type=int, default=20)
    with tempfile.TemporaryDirectory(prefix="native-vita-") as temp:
        raise SystemExit(run(parser.parse_args(), Path(temp)))
