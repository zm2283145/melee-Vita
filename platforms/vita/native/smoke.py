"""Run the triangle or static Battlefield probe in a disposable Windows Vita3K."""

import argparse
import hashlib
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import time
import zipfile


def read_battlefield(iso):
    with iso.open("rb") as disc:
        if iso.stat().st_size != 1459978240 or disc.read(8) != b"GALE01\x00\x02":
            raise ValueError("expected a full GALE01 Rev 2 ISO")
        disc.seek(0x424)
        offset, size = struct.unpack(">II", disc.read(8))
        if not 12 <= size <= 1024 * 1024:
            raise ValueError("invalid filesystem table size")
        disc.seek(offset)
        table = disc.read(size)
        count = int.from_bytes(table[8:12], "big")
        if len(table) != size or not 12 <= count * 12 < size:
            raise ValueError("invalid filesystem table")
        for entry in range(1, count):
            name, start, length = struct.unpack_from(">III", table, entry * 12)
            if name >> 24 or not table.startswith(b"GrNBa.dat\0", count * 12 + name):
                continue
            if length != 452171:
                raise ValueError("unexpected Battlefield archive length")
            disc.seek(start)
            archive = disc.read(length)
            if len(archive) != length:
                raise ValueError("truncated Battlefield archive")
            return archive
    raise ValueError("missing GrNBa.dat")


def check_frame(path, battlefield=False):
    if not path.is_file():
        return "missing display capture"
    frame = path.read_bytes()
    if len(frame) != 960 * 544 * 4:
        return f"unexpected capture size {len(frame)}"
    background = bytes((12, 18, 32, 255))
    if battlefield:
        # Stock 4221 SDL/Vulkan, 1x. No reference image or DAT is distributed.
        digest = hashlib.sha256(frame).hexdigest()
        if digest != "83749f07f4d7adcb61abaddb596cefbec926c0883e35d5438978522b0cb386af":
            return f"unexpected Battlefield frame {digest}"
        return None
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
    if args.iso:
        (data / "GrNBa.dat").write_bytes(read_battlefield(args.iso))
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
    target = "Battlefield" if args.iso else "pixels"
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
                    if status == 0 and lines == ["NATIVE START", f"NATIVE PASS {target}"]:
                        reason = check_frame(data / "MLNAT0001.rgba", bool(args.iso))
                        if reason is None:
                            print(f"NATIVE PASS {target}: full 960x544 frame")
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
    parser.add_argument("--iso", type=Path, help="GALE01 Rev 2 ISO for Battlefield")
    parser.add_argument("--timeout", type=int, default=20)
    with tempfile.TemporaryDirectory(prefix="native-vita-") as temp:
        raise SystemExit(run(parser.parse_args(), Path(temp)))
