"""Run native stage and fighter probes in a disposable Windows Vita3K."""

import argparse
import hashlib
import os
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import zipfile
import zlib


def read_archive(iso, filename, expected_size):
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
            if name >> 24 or not table.startswith(filename.encode() + b"\0", count * 12 + name):
                continue
            if length != expected_size:
                raise ValueError(f"unexpected {filename} length")
            disc.seek(start)
            archive = disc.read(length)
            if len(archive) != length:
                raise ValueError(f"truncated {filename}")
            return archive
    raise ValueError(f"missing {filename}")


def check_frame(path, battlefield=False, textured=0, tick=0):
    if not path.is_file():
        return "missing display capture"
    frame = path.read_bytes()
    if len(frame) != 960 * 544 * 4:
        return f"unexpected capture size {len(frame)}"
    background = bytes((12, 18, 32, 255))
    if battlefield:
        # Stock 4221 SDL/Vulkan, 1x. No reference image or DAT is distributed.
        digest = hashlib.sha256(frame).hexdigest()
        if textured:
            # C8/RGB565 underside samples independently interpolated from
            # the top platform's UVs, plus I4 dots and the CMPR rim.
            samples = (
                (403, 61, (110, 86, 155)), (416, 61, (88, 76, 111)),
                (433, 61, (107, 83, 152)), (510, 61, (116, 104, 142)),
                (400, 53, (162, 218, 218) if textured >= 2 else (218, 218, 218)),
                (430, 53, (4, 6, 4) if textured >= 2 else (6, 6, 6)),
                (450, 47, (224, 193, 14)),
            )
            for dx, dy in ((0, 0), (-194, 136), (194, 136)):
                for x, y, expected in samples:
                    offset = ((y + dy) * 960 + x + dx) * 4
                    actual = frame[offset:offset + 3]
                    if any(abs(a - b) > 1 for a, b in zip(actual, expected)):
                        return f"material mismatch at ({x + dx}, {y + dy}): {actual.hex()}"
            if textured >= 2:
                offset = (360 * 960 + 618) * 4
                if frame[offset:offset + 3] != bytes((193, 151, 234)):
                    return "main platform reflection mismatch"
            if textured == 5:
                # Tail, crest, torso and foot within the independently projected
                # bind silhouette, plus untouched sky and platform below the foot.
                for x, y, rgb in (
                    (400, 282, (115, 101, 57)), (525, 180, (179, 55, 24)),
                    (480, 220, (84, 69, 35)), (480, 310, (94, 80, 36)),
                    (480, 150, (17, 20, 29)), (480, 320, (0, 0, 0)),
                    (486, 201, (15, 15, 15)), (503, 204, (22, 23, 22)),
                ):
                    offset = (y * 960 + x) * 4
                    if frame[offset:offset + 3] != bytes(rgb):
                        return f"Giga Bowser placement mismatch at ({x}, {y})"
            if textured == 6:
                # Shell spikes rise and fall while the near foot stays planted.
                top = next((y for y in range(180, 240)
                            if frame[(y * 960 + 470) * 4:(y * 960 + 470) * 4 + 3]
                            != bytes((17, 20, 29))), None)
                if top != {0: 204, 50: 209, 100: 206, 150: 210, 199: 205}[tick]:
                    return f"Wait1 shell height mismatch: {top}"
                foot = (311 * 960 + 450) * 4
                if frame[foot] < 180 or frame[foot + 1] < 180:
                    return "Wait1 foot missing from platform"
            if textured == 3:
                sky = {
                    0: ((14, 19, 26), (16, 20, 28)),
                    100: ((17, 20, 29), (17, 20, 29)),
                    200: ((14, 19, 29), (17, 20, 29)),
                    300: ((17, 20, 29), (16, 20, 29)),
                }
                corner, edge = sky[tick]
                for x, y, rgb in ((16, 16, corner), (341, 0, edge), (480, 272, (17, 20, 29))):
                    offset = (y * 960 + x) * 4
                    if frame[offset:offset + 3] != bytes(rgb):
                        return f"sky mismatch at ({x}, {y})"
            digests = {
                (1, 0): "59df7dd1c35e483fe9a88ddb5e83e006b080ba4f5b0044b38d746130aaefc263",
                (2, 0): "97ef79554050c94c916af4d9a50b8f2c3086ada3568b54f16c226df063dd9972",
                (3, 0): "aeacfeee7df7465bd5b7191f35479d65c3349f19ea0d4557e1340af6d3195af0",
                (3, 100): "8b19b4cbfbff59f6b2433f0f31a1a8be28f72946371a5069ecf9e149e899a500",
                (3, 200): "96eb704b69cd8f7a74b2b037c53a206a1fa5769f10b41d4baa53a32334cf55a7",
                (3, 300): "68e6f387bb8633d03ec80da778d194ab5a404cf1622a703105320d791744a4c6",
                (5, 0): "3a608ff0ac2b53a09dec2a31936f214d62e6bf65b80f809e6e4e7381248e5d94",
                (6, 0): "618c987cc24e8142352bb5051011c54d97754ded358d8ff7f82c125d50f5bf08",
                (6, 50): "24798c802ebf1229a6d91b902f19c946ddd9aa281d9562ffbb2da932c8fb02a6",
                (6, 100): "459a02896f9ceb5bbd280412fd1a7beeeac864460c9a6a4f7467306759c172cb",
                (6, 150): "9e597b3465f2d3619e9b2653ea0828b9ce75dfdeaa8f39c07fe5d219b9d741f8",
                (6, 199): "f47c74e128656bfcb559a1c986a93062b6276beb91640ca33931e8ae12332374",
            }
            if digest != digests[textured, tick]:
                return f"unexpected textured frame {digest}"
            return None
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


def check_animation(data, idle=False):
    ticks = (0, 50, 100, 150, 199, 200) if idle else (0, 100, 200, 300, 400)
    for tick in ticks:
        reason = check_frame(data / f"MLNAT0001-{tick}.rgba", True,
                             6 if idle else 3, tick % ticks[-1])
        if reason:
            return f"tick {tick}: {reason}"
    return None


def check_walk(data):
    # The crest moves to the leading side of the body on a turn. Allow idle
    # motion at rest and at the two floor endpoints (screen x = 138, 822).
    checkpoints = (
        (2, 560, "02a4dcd71e1905d2fe356f1ee05e7ebeea5ae583f770134b87d91cc44758dbe6"),
        (7, 565, "e288200f9dc3a8f96a57b6e346bb4222981cb74840f2cc2f28aad6769ffc9e08"),
        (45, 655, "7c739282904dfb6d0ca14b9e90891f9ad3e48f80ca316f896ce29e568bb8dedc"),
        (65, 620, "880602188a3f35c574cfdb99a0658d0d0a2597ccec224ac5f8231de3c0c83e35"),
        (95, 620, "abeba396365159031857cd48ee49e8fdaf99307fbb5f8be2e8896a27a9a507a6"),
        (140, 391, "0a64f13035ee82aa44cb300fc750427280a61fc62d3bc8dbb5fc23d06f62d56a"),
        (330, 84, "7cf9a417935f9a2084a816715ced97b368965541be7f9f0083ad56052bea39fa"),
        (360, 84, "21dbf5ccd6fa898661d8dea33e3c5155352307d9172e35326d1aa3fcb9fb2eb2"),
        (700, 876, "3a68f597717599b9fcdce90f6b3340e67d17b6dc3873e5942863595083be30d5"),
    )
    reason = check_frame(data / "MLNAT0001-0.rgba", True, 6)
    if reason:
        return f"tick 0: {reason}"
    for tick, x, digest in checkpoints:
        path = data / f"MLNAT0001-{tick}.rgba"
        if not path.is_file() or path.stat().st_size != 960 * 544 * 4:
            return f"tick {tick}: missing or malformed walk frame"
        frame = path.read_bytes()
        crest = sum(frame[i] > 130 and frame[i + 1] < 95 and frame[i + 2] < 60
                    for y in range(200, 265)
                    for i in range((960 * y + x - 20) * 4, (960 * y + x + 20) * 4, 4))
        if crest < 100:
            return f"tick {tick}: expected crest near x={x}"
        if hashlib.sha256(frame).hexdigest() != digest:
            return f"tick {tick}: unexpected walk frame"
    return check_jumps(data)


def check_jumps(data):
    phases = (
        ("miss and recover", (723, 758, 769),
         "776d89810d612d48b067e0e1d30136fcf4d136af68008be3888880a2cb83ecf3"),
        ("jump and resume walking", (780, 786, 787, 794, 803, 816, 824, 860, 905),
         "c990a44acc471923a06cb2a54481a25aba43bbcc991a3f6716329845e4fbe72d"),
        ("land on side platform and walk off", (935, 950, 973, 979, 1010, 1053, 1080),
         "6b8f9ac04d444bbc36b3c3e0b872afc6a482186c35f05c83994422067a8a688a"),
        ("backward short hop", (1100, 1101, 1113, 1125),
         "71489d6f7cd6fc761a2e0e86c9fb191188eccc37de3d03a757483ba7186df74d"),
        ("climb to top", (1160, 1180, 1195, 1224, 1255, 1278, 1284, 1315),
         "41aef1ea2736fce5a82bc619c39b6c0fa6a121e735a58eff0ec96c5d5fc76b02"),
        ("normal, early and timed down", (1339, 1340, 1345, 1359, 1390, 1397, 1414, 1415,
                                          1420, 1434, 1465, 1472, 1489, 1490, 1495, 1505, 1540),
         "1499090f4366ba377d093abf911f3c60e882e757b0dde6787bc62956073e6f5e"),
        ("double jump, blocked third press and recharge",
         (1547, 1563, 1564, 1579, 1581, 1586, 1650, 1657, 1673, 1674, 1689, 1696, 1760),
         "f5a3e3671d94fee61baa8cc7dc87399956c0e55a1ae5f23b7ab8e645dbe3d5b8"),
        ("backward aerial jump to left platform", (1767, 1783, 1784, 1799, 1836, 1850),
         "82d336fe66cf600b5392566bdfdf35157af59c74f0ca3b925e2cfbc559bf974f"),
    )
    # Track the teal shell, not the crest: the upper platform occludes the
    # crest at the apex of the center jump.
    shell_y = {786: 256, 787: 219, 794: 130, 803: 90, 816: 165, 824: 263,
               979: 127, 1080: 256, 1113: 209, 1315: 76}
    # Above y=38 the camera follows the fighter. Measure travel using the
    # top platform's underside (4 pixels per unit), not the stationary camera target.
    offsets = {
        1339: 269, 1340: 268, 1345: 247, 1359: 120,
        1414: 269, 1415: 268, 1420: 247, 1434: 120,
        1489: 269, 1490: 259, 1495: 211, 1505: 120,
        1563: 269, 1564: 285, 1579: 402, 1586: 379,
        1673: 269, 1674: 285, 1689: 402, 1696: 379,
        1799: 402, 1836: 96, 1850: 0,
    }
    for phase, ticks, expected in phases:
        digest = hashlib.sha256()
        for tick in ticks:
            path = data / f"MLNAT0001-{tick}.rgba"
            if not path.is_file() or path.stat().st_size != 960 * 544 * 4:
                return f"tick {tick}: missing or malformed jump frame"
            frame = path.read_bytes()
            digest.update(frame)
            if tick in offsets:
                i = ((61 + offsets[tick]) * 960 + 403) * 4
                if frame[i:i + 4] != bytes((110, 86, 155, 255)):
                    return f"tick {tick}: wrong platform height during {phase}"
            if tick in shell_y:
                rows = [i // (960 * 4) for i in range(0, 325 * 960 * 4, 4)
                        if frame[i] < 15 and frame[i + 1] > 80 and
                        40 < frame[i + 2] < 135 and frame[i + 1] > frame[i + 2]]
                if len(rows) < 400 or abs(sum(rows) / len(rows) - shell_y[tick]) > 2:
                    return f"tick {tick}: wrong shell height during {phase}"
        if digest.hexdigest() != expected:
            return f"unexpected jump frames: {phase}"
    return None


def check_jab(data):
    digest = hashlib.sha256()
    for tick in (0, 1, 7, 8, 9, 11, 12, 25, 26, 30, 31, 32, 39, 52, 53, 57,
                 58, 65, 66, 68, 69, 83, 90):
        path = data / f"MLNAT0001-{tick}.rgba"
        if not path.is_file() or path.stat().st_size != 960 * 544 * 4:
            return f"tick {tick}: missing or malformed jab frame"
        frame = path.read_bytes()
        digest.update(frame)
        # The extended hand crosses the +/-22 unit target on frame 8.
        if tick in (9, 66):
            for x in (375, 559):
                pixels = sum(frame[i] > 50 and frame[i + 1] > 40 and frame[i + 2] < 125
                             for y in range(260, 285)
                             for i in range((960 * y + x) * 4, (960 * y + x + 26) * 4, 4))
                if (pixels > 250) != ((tick == 9) == (x == 559)):
                    return f"tick {tick}: wrong jab reach or facing at x={x}"
    if digest.hexdigest() != "a736c69d72b522aba0c665666fd7a998d3fb2775ed5627e634b20ac4f6e73eaf":
        return "unexpected jab, recovery or walk frames"
    return None


def check_match(data):
    paths = sorted(data.glob("MLNAT0001-*.rgba"), key=lambda p: int(p.stem.split("-")[1]))
    if len(paths) != 9:
        return "missing match checkpoints"
    # Read the guest HUD's actual digit pixels, independent of the match-state checks.
    digits = {(14, 17, 19, 21, 25, 17, 14): 0, (4, 12, 4, 4, 4, 4, 14): 1,
              (14, 17, 1, 2, 4, 8, 31): 2, (30, 1, 1, 14, 1, 1, 30): 3,
              (31, 16, 16, 30, 1, 1, 30): 5, (0,) * 7: 0}
    expected = [(0, 0, 3), (0, 5, 3), (0, 5, 3), (0, 10, 3), (5, 10, 3),
                (5, 10, 3), (0, 10, 2), (0, 10, 0), (0, 0, 3)]
    for path, (p1, p2, lives) in zip(paths, expected):
        frame = path.read_bytes()
        if len(frame) != 960 * 544 * 4:
            return f"bad match capture: {path.name}"
        for x, ink, damage, stocks in ((112, bytes((255, 128, 100)), p1, lives),
                                       (672, bytes((90, 200, 255)), p2, 3)):
            def digit(col):
                rows = []
                for y in range(496, 510, 2):
                    base = 4 * (y * 960 + x + col * 12)
                    rows.append(sum(16 >> n for n in range(5)
                                    if frame[base+8*n:base+8*n+3] == ink))
                return digits.get(tuple(rows), -100)
            if 10 * digit(4) + digit(5) != damage or digit(11) != stocks:
                return f"wrong damage or stocks: {path.name} at x={x}"
        if path == paths[0] or path == paths[-1]:
            for x in (416, 544):
                shell = sum(frame[i] < 15 and frame[i+1] > 80 and 40 < frame[i+2] < 135
                            for y in range(190, 300)
                            for i in range(4*(960*y+x-60), 4*(960*y+x+60), 4))
                if shell < 100:
                    return f"missing fighter near {x}: {path.name}"
    return None


def check_overlay(path):
    if not path.is_file() or path.stat().st_size != 960 * 544 * 4:
        return "missing or malformed interactive capture"
    frame = path.read_bytes()
    accent = bytes((73, 225, 197, 255))
    white = bytes((245, 248, 255, 255))
    for x, width, ink, label in ((36, 34, accent, "FPS"), (70, 84, white, "rate"),
                                 (166, 24, accent, "MS"), (194, 84, white, "duration")):
        pixels = sum(frame[(y * 960 + x) * 4:(y * 960 + x + width) * 4].count(ink)
                     for y in range(22, 36))
        if pixels < 80:
            return f"missing overlay {label}"
    return None


def check_card_frame(frame):
    if len(frame) != 960 * 544 * 4:
        return "incomplete card scanout"

    def count(x, y, w, h, match):
        return sum(match(*frame[i:i+3]) for row in range(y, y + h)
                   for i in range(4 * (960 * row + x), 4 * (960 * row + x + w), 4))

    def gold(r, g, b):
        return r > 170 and g > 125 and b < 100

    if count(208, 148, 87, 76, gold) < 2000:
        return "missing warning icon"
    for y, w, minimum in ((171, 393, 2000), (200, 394, 2000), (228, 264, 1250)):
        if count(302, y, w, 27, lambda r, g, b: min(r, g, b) > 185) < minimum:
            return f"missing SIS message line at y={y}"
    if count(300, 276, 165, 55, gold) < 3000 or count(496, 276, 164, 55, gold) > 100:
        return "wrong initial selection"
    if count(496, 276, 164, 55, lambda r, g, b: 74 < r < 136 and abs(r-g) < 10 and abs(r-b) < 10) < 2700:
        return "missing No button"
    if count(230, 129, 502, 230, lambda r, g, b: b > 130 and b > r + 38) < 5500:
        return "missing message window"
    return None


def check_lottery_idle(frame):
    if len(frame) != 960 * 544 * 4:
        return "incomplete Lottery scanout"

    def pixels(x, y, w, h):
        return (frame[i:i+3] for row in range(y, y+h)
                for i in range(4 * (960 * row + x), 4 * (960 * row + x + w), 4))

    def gold(region):
        return sum(r > 110 and r > g > 70 and b < 75 for r, g, b in region)

    if gold(pixels(640, 285, 36, 39)) < 400:
        return "missing gold Lottery coin"
    if sum(min(rgb) > 150 for rgb in pixels(336, 343, 130, 62)) < 500:
        return "missing opaque Lottery pedestal"
    # Stay inside each reel, away from the dark dividers and the bet outline.
    for i, x in enumerate((704, 735, 766), 1):
        reel = list(pixels(x, 294, 20, 22))
        if sum(max(rgb) < 90 for rgb in reel) < 40 or sum(min(rgb) > 150 for rgb in reel) < 40:
            return f"missing Lottery reel digit {i}"
    for i, x in enumerate((622, 660), 1):
        if gold(pixels(x, 196, 38, 40)) < 50:
            return f"missing Lottery bet digit {i}"
    return None


def check_menu_frame(frame, state):
    # Sample inside the plates, clear of the text, edges and cursor glow.
    def patch(x, y):
        return [sum(frame[4 * (960 * row + col) + c] for row in range(y, y + 8)
                    for col in range(x, x + 8)) // 64 for c in range(3)]

    if state in ("special", "single-button", "lightning", "slomo"):
        for row, y in enumerate((117, 151, 185, 219, 254, 289, 324, 359, 394, 431), 1):
            # Count label or highlight ink, excluding the gold plate borders.
            ink = sum(frame[i] > 130 and frame[i+1] > 90 and frame[i+2] < 100
                      for line in range(y - 8, y + 9)
                      for i in range(4 * (960 * line + 280), 4 * (960 * line + 430), 4))
            if ink < 150:
                return f"missing Special Melee row {row}"
        return None
    if state.startswith("main-"):
        state = "main"
    if state not in ("main", "selected"):
        return None
    # Right half of Regular Match / Special Melee, where a missing alpha
    # endpoint made the last word disappear during the preview scan.
    top = 202 if state == "main" else 254
    ink = sum(min(frame[i], frame[i + 1]) > 115 for y in range(top, top + 19)
              for i in range(4 * (960 * y + 717), 4 * (960 * y + 764), 4))
    if ink < 100:
        return "missing right-hand preview text"
    one, vs = patch(279, 160), patch(228, 216)
    selected, idle = (one, vs) if state == "main" else (vs, one)
    if selected[0] < 220 or selected[1] < 160 or selected[2] > 45:
        return "missing selected menu plate"
    if max(idle) > 65:
        return "idle menu plate lost its dark interior"
    r, g, b = patch(665, 181)
    if state == "main" and min(g, b) < r + 10:
        return "missing teal preview panel"
    return None


def check_css_frame(frame, phase):
    def red(x, y):
        return frame[4 * (960 * y + x)]

    # A closed shutter covers the name tray and has dark dots along its foot.
    for port in range(4):
        dx = 159 * port
        if port == 0 and phase != "closed":
            if red(195, 375) < 70 and phase == "cleared":
                return "missing empty human slot"
            continue
        if red(236 + dx, 459) < 70 or red(228 + dx, 497) - red(241 + dx, 497) < 6:
            return f"exposed player tray under P{port + 1} N/A shutter"
    ink = sum(min(frame[i], frame[i + 1]) > 160 for y in range(449, 465)
              for i in range(4 * (960 * y + 191), 4 * (960 * y + 292), 4))
    if (ink > 60) != (phase in ("hover", "selected")):
        return f"unexpected fighter label in {phase} slot"
    return None


def save_scanout(path, frame):
    if len(frame) != 960 * 544 * 4:
        raise ValueError(f"Incomplete scanout for {path.name}: {len(frame)} bytes")
    # Display alpha is unused. Encode RGB so the pillarboxes remain opaque.
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    rows = bytearray()
    for start in range(0, len(frame), 960 * 4):
        row = bytearray(frame[start:start+960*4])
        del row[3::4]
        rows.append(0)
        rows.extend(row)
    path.write_bytes(b"\x89PNG\r\n\x1a\n" +
                     chunk(b"IHDR", struct.pack(">II5B", 960, 544, 8, 2, 0, 0, 0)) +
                     chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))


def stage_boot_disc(iso, data):
    for name, size, digest in (
        ("LbRb.dat", 1045, "b4d2241deb42f29ffda94dc421641cd58afe290dc49740fcaf5cd7d4c4ce7936"),
        ("NtMsgWin.dat", 11887, "591b35bad75b7b852a4a4bb4187a8476f0538b8f13ed3431d5b3493cad535cdd"),
        ("SdMsgBox.usd", 2876, "d0932b41a12b73197d0333f1c1fc3f6134469ef7439221fac68d8943b561cf04"),
        ("LbMcGame.usd", 20158, "8d4607f6c1eaa7161572bd9d8692526a14f5b93bc4aa728b5e92063c582abfcc"),
        ("NtMemAc.usd", 4159, "b6497007b31440bb69152fabea66694e5f8c0c5e0656fc82c10eeabb2984bb9c"),
        ("GmTtAll.usd", 276257, "d9e385cc09fc8783334f897eed2a1bbf241ce6c2c439af9b4cb1f95ba5d24851"),
        ("MnMaAll.usd", 2155311, "6f0e758044170a5110d0602a1a6ff1d1f6599606e02d36fb7732c78800dcdb26"),
        ("GmEvent.dat", 10820, "701e5498d886af770d3a7b7ff6c4d95954236349ff8a58f8d0f5ca6329d77aeb"),
        ("TyDatai.usd", 19347, "7e0eaf267000c2734d1ef47e718c923995dfb6cf8ab32ec4e4babc0a84fcca11"),
        ("TyDataf.dat", 25112, "78abb05e845ccd22855d74edfaeff6d78b8139ff06946fa011085209d43ab7c9"),
        ("TyMnFigp.usd", 222593, "2ce520de3b11451b3635b65aa769b00c4c14f89481deea58c4aac20b84761d46"),
        ("TyStand.dat", 84069, "324c392bf12fa238676e242e581e6f55f901fe4dc8ef456e69b1d1a3b23729a8"),
        ("TyLight.dat", 37745, "17eae4a663733f1686774bb9b30773e21d65631917051a6589c3e7bd18c2084c"),
        ("SdMenu.usd", 87557, "a5990aa3caa1644c96ad7b1443ac543924959ca4d19eaa18e84ad34c0b9c4589"),
        ("SdToy.dat", 37096, "b85848efe459c9f4a6fa2eafbdcb0fbc562d0b9843ac9b378ace9faa37ed3cf4"),
        ("SdToy.usd", 9866, "36d556204539d68c7f805815425d25f383cc8b7694d06edd6ac60ecb9f2f6aba"),
        ("LbRf.dat", 86, "e8c275128fd0ff3c16f29e672b6df014eefc286c842950e86771175795df5ba8"),
        ("PdPm.dat", 453, "240fc477461bcc20707be84c9cf82a465ed03cd080c6781cd5de6288102d94ea"),
        ("EfCoData.dat", 1334111, "996d78e2c0f4f550f968e2bd8f5e0d18fb8a7525f7e1cb7849a0c836bd7691c0"),
        ("EfMnData.dat", 1665, "7abf74e11ebe6e898356da9e8201a5d2762f5921e06917d3f3853b1db4509982"),
    ):
        archive = read_archive(iso, name, size)
        if hashlib.sha256(archive).hexdigest() != digest:
            raise ValueError(f"unexpected Rev 2 archive: {name}")
    shutil.copyfile(iso, data / "GALE01.iso")


def run(args, root):
    for file in [args.emulator / "Vita3K.exe", *args.emulator.glob("*.dll")]:
        shutil.copy2(file, root)
    for name in ("plugins", "shaders-builtin", "translations"):
        shutil.copytree(args.emulator / name, root / name)

    profile = root / "portable" / "fs"
    data = profile / "ux0" / "data"
    data.mkdir(parents=True)
    (data / "MLNAT0001.duration").write_bytes(bytes([args.interactive]))
    if args.jab:
        (data / "MLNAT0001.replay").write_bytes(b"J")
    elif args.replay:
        (data / "MLNAT0001.replay").touch()
    if args.boot_dependencies:
        stage_boot_disc(args.iso, data)
    elif args.iso:
        (data / "GrNBa.dat").write_bytes(read_archive(args.iso, "GrNBa.dat", 452171))
    if args.match:
        (data / "PlCo.dat").write_bytes(read_archive(args.iso, "PlCo.dat", 149101))
    if args.giga_bowser or args.giga_idle or args.giga_walk:
        for filename, size in (("PlGk.dat", 197037), ("PlGkNr.dat", 515320)):
            (data / filename).write_bytes(read_archive(args.iso, filename, size))
    if args.giga_idle or args.giga_walk:
        animations = read_archive(args.iso, "PlGkAJ.dat", 1588576)
        # Wait1 is the first standalone DAT in the pinned animation bank.
        size = int.from_bytes(animations[:4], "big")
        if size != 10984:
            raise ValueError("unexpected Giga Bowser Wait1 length")
        (data / "PlGkWait1.dat").write_bytes(animations[:size])
        if args.giga_walk:
            if args.match:
                (data / "PlGkDamageN1.dat").write_bytes(animations[958336:958336 + 5563])
            for clip, offset, size in (
                ("WalkSlow", 31392, 7443), ("WalkMiddle", 38848, 6925),
                ("WalkFast", 45792, 6759), ("JumpB", 118208, 5536),
                ("JumpAerialB", 98432, 9982), ("JumpAerialF", 108416, 9786),
                ("FallAerial", 144672, 4429),
                ("JumpF", 123744, 6236), ("Fall", 172640, 4383),
                ("Landing", 177024, 7274), ("Squat", 200384, 6176),
                ("Attack11", 278240, 8567),
            ):
                (data / f"PlGk{clip}.dat").write_bytes(animations[offset:offset + size])
    mode = (8 if args.match else 7 if args.giga_walk else 6 if args.giga_idle else 5 if args.giga_bowser else
            4 if args.animated else 3 if args.background else
            2 if args.reflections else int(args.textured))
    if mode:
        (data / "MLNAT0001.textured").write_bytes(bytes([mode]))
    classic = args.card_route == "classic-smoke"
    if classic and args.classic_images:
        (data / "classic-images").write_bytes(bytes([args.classic_images_from]))
    if classic and args.classic_extended:
        (data / "classic-extended").write_bytes(bytes([args.classic_fox, args.classic_round]))
    title = "MLVSM0001" if classic else "MLNAT0001"
    app = profile / "ux0" / "app" / title
    with zipfile.ZipFile(args.vpk) as package:
        if sorted(f.filename for f in package.infolist() if not f.is_dir()) != ["eboot.bin", "sce_sys/param.sfo"]:
            raise ValueError("expected executable and SFO only")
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
        "-B", "Vulkan", "-r", title,
    ]
    card = data / ("MLNAT0001-test" if args.card_route == "manual" else title + "-card")
    if args.card_route == "live-load" or classic:
        (data / "melee").mkdir()
        (data / "GALE01.iso").rename(data / "melee" / "GALE01.iso")
    menu_routes = ("menu", "menu-live", "menu-css", "manual", "archives", "classic-smoke", *TROPHY_PROFILES)
    if args.card_route not in ("opening", "demo", "demo-full", *menu_routes, "live-load", "restart"):
        return launch(args, root, data, command, env, mode, args.card_route)
    if args.card_route != "restart":
        saved = args.trophy_card or Path(__file__).resolve().parents[3] / "build-vita" / "native" / "opening-card"
        if not os.path.lexists(saved):
            if args.trophy_card or classic:
                raise ValueError(f"missing trophy card snapshot: {saved}")
            if launch(args, root, data, command, env, mode, "seed"):
                return 1
            saved.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.TemporaryDirectory(dir=saved.parent) as staging:
                snapshot = shutil.copytree(card, Path(staging) / "card")
                snapshot.rename(saved)
            print("Initialized isolated opening save")
        else:
            if (saved.is_symlink() or saved.is_junction() or not saved.is_dir()
                    or {p.name for p in saved.iterdir()} != {"game.bin", "game.dir"}
                    or any(p.is_symlink() or not p.is_file() for p in saved.iterdir())):
                raise ValueError(f"invalid isolated opening save; left unchanged: {saved}")
            shutil.copytree(saved, card)
        routes = ({"opening": "load", "live-load": "live"}.get(args.card_route, args.card_route),)
    else:
        if launch(args, root, data, command, env, mode, "seed"):
            return 1
        routes = ("load", "corrupt")
    for route in routes:
        if route == "corrupt":
            payload = card / "game.bin"
            payload.write_bytes(bytes(payload.stat().st_size))
        before = {p.name: p.read_bytes() for p in card.iterdir()}
        if route != "corrupt":
            print("Opening save SHA-256:", hashlib.sha256(before["game.bin"]).hexdigest())
        if launch(args, root, data, command, env, mode, route):
            return 1
        after = {p.name: p.read_bytes() for p in card.iterdir()}
        if route in menu_routes or args.live_menu:
            # mnMain_Scene_OnEnter marks power time dirty. Only the disposable
            # copy may be updated by the original autosave.
            if before != {p.name: p.read_bytes() for p in saved.iterdir()}:
                raise ValueError("menu changed the retained opening save")
            if {k: len(v) for k, v in after.items()} != {k: len(v) for k, v in before.items()}:
                raise ValueError("menu autosave changed the card layout")
        elif before != after:
            raise ValueError(f"{route} changed the original save")
    if args.card_route == "restart":
        print("NATIVE PASS restart: restored 37 time matches, damaged file preserved")
    return 0


def title_probe_complete(lines):
    rows = [re.fullmatch(r"TITLE PROBE groups=(\d+) passes=(\d+) submit_us=(\d+) wait_us=(\d+) total_us=(\d+)", line)
            for line in lines if line.startswith("TITLE PROBE ")]
    if len(rows) != 7 or not all(rows):
        return False
    groups, passes, submit, wait, total = zip(*(map(int, row.groups()) for row in rows))
    full, clear, foreground, sky, rays, background, repeat = passes
    return (groups == (7, 0, 1, 2, 4, 6, 7) and clear == 0 and min(foreground, sky, rays) > 0
            and f"TITLE TARGET background={background} reduced={background} reduced_rays={rays}" in lines
            and full == repeat == foreground + background and background == sky + rays
            and all(a + b == c > 0 for a, b, c in zip(submit, wait, total)))


def launch(args, root, data, command, env, mode, route):
    marker = data / ("MLVSM0001.txt" if route == "classic-smoke" else "MLNAT0001.txt")
    marker.unlink(missing_ok=True)
    if args.boot_dispatch and route != "classic-smoke":
        image_id = {"yes": 7, "no": 19, "error": 8}[route] if args.card_images else 0
        if args.movie_image and route != "seed":
            image_id = 20 + MOVIE_IMAGES.index(args.movie_image)
        if args.menu_image and route == "menu":
            image_id = 25 + MENU_IMAGES.index(args.menu_image)
        if route == "menu-css" and args.css_image:
            image_id = 37 if args.css_image == "portraits" else 36
        if route == "lottery-draw" and args.lottery_images:
            image_id = 40
        request = bytes([CARD_ROUTES.index(route), image_id, args.cpu3])
        if route == "menu-css":
            request += bytes([CSS_MODES.index(args.css_mode), 2 if args.css_stress else args.css_watch])
        elif route == "live":
            request += bytes([args.title_probe | (args.live_start << 1) | (args.live_menu << 2)])
        (data / "MLNAT0001.route").write_bytes(request)
    target = ("Battlefield" if args.iso else "pixels", "textured", "reflections",
              "background", "animated", "giga-bowser", "giga-idle", "giga-walk", "match")[mode]
    if args.jab:
        target = "jab"
    if args.boot_dependencies:
        target = "boot-dispatch" if args.boot_dispatch else "boot-dependencies"
    deadline = time.monotonic() + args.timeout
    with subprocess.Popen(command, cwd=root, env=env) as process:
        try:
            while True:
                status = process.poll()
                lines = marker.read_text().splitlines() if marker.exists() else []
                if any(line.startswith("NATIVE FAIL") for line in lines):
                    reason = "guest"
                    break
                if route == "classic-smoke" and args.classic_entrances and "ux0:data/classic-381-884.rgba" in lines:
                    if "CLASSIC boss crossed half HP" not in lines:
                        reason = "missing Crazy Hand trigger"
                        break
                    print(*(line for line in lines if line.startswith("CLASSIC")), sep="\n")
                    return 0
                if route == "classic-smoke" and args.classic_extended and "NATIVE PASS Classic ending and menu return" in lines:
                    required = ("CLASSIC probe mode=3 page=381", "CLASSIC boss crossed half HP",
                                "CLASSIC attack Crazy Hand", "CLASSIC attack Master Hand",
                                "CLASSIC probe mode=3 page=581", "MANUAL VS released",
                                *(f"CLASSIC probe mode=21 page={page}" for page in range(600, 604)),
                                "CLASSIC page=603 frames=", "CLASSIC probe mode=1 page=")
                    events = iter(lines)
                    if not all(any(line.startswith(item) for line in events) for item in required):
                        reason = "incomplete Classic ending"
                        break
                    print(*(line for line in lines if line.startswith(("CLASSIC", "MANUAL", "NATIVE PASS"))), sep="\n")
                    return 0
                if route == "classic-smoke" and not args.classic_extended and "NATIVE PASS Classic team battle and menu return" in lines:
                    required = ("CLASSIC probe mode=1 page=101", "CLASSIC probe mode=1 page=106",
                                "CLASSIC probe mode=3 page=200", "CLASSIC probe mode=3 page=400",
                                "CLASSIC first match", "VS countdown started", "CLASSIC probe CPU below blast zone",
                                "CLASSIC probe mode=3 page=501", "MANUAL VS released",
                                "CLASSIC probe mode=3 page=408", "CLASSIC doubles",
                                "VS countdown started", "CLASSIC probe team battle 240 frames",
                                "MANUAL VS released", "CLASSIC probe mode=1 page=106")
                    events = iter(lines)
                    if not all(item in events for item in required):
                        reason = "incomplete Classic route"
                        break
                    print(*(line for line in lines if line.startswith(("CLASSIC", "MANUAL", "NATIVE PASS"))), sep="\n")
                    return 0
                if route == "manual" and status is None and "LIVE title 600 presentations" in lines:
                    if ("MANUAL natural opening" not in lines or "LOAD result=0 time_matches=37" not in lines
                            or "LIVE title natural" not in lines or "LIVE title skip" in lines
                            or any("opening Start" in line for line in lines)):
                        reason = "manual opening did not reach the title naturally"
                        break
                    print(*lines, sep="\n")
                    print("NATIVE PASS manual opening waiting for Start")
                    return 0
                if route == "menu-live" and status is None and "LIVE title 600 presentations" in lines:
                    if ("CSS live interactive" not in lines or "LOAD result=0 time_matches=37" not in lines
                            or "LIVE opening Start" not in lines or "LIVE title skip" not in lines
                            or not any(line.startswith("LIVE codec=") for line in lines)
                            or not any(re.search(r"^TITLE CPU .* pipelined=[1-9]\d*", line) for line in lines)):
                        reason = "incomplete interactive CSS title"
                        break
                    print(*lines, sep="\n")
                    print("NATIVE PASS interactive CSS title waiting for Start")
                    return 0
                if route == "live" and (status is not None if args.live_menu else
                                        status is None and "LIVE title 600 presentations" in lines):
                    if "LIVE title 600 presentations" not in lines:
                        reason = "incomplete live title hold"
                        break
                    if args.title_probe and not title_probe_complete(lines):
                        reason = "incomplete title probe"
                        break
                    if args.card_route == "live-load" and (
                        "LOAD result=0 time_matches=37" not in lines or
                        ("LIVE title skip" if args.live_start else "LIVE title natural") not in lines or
                        (args.live_start and "LIVE opening Start" not in lines) or
                        not any(line.startswith("LIVE codec=") for line in lines) or
                        any(line.startswith("CARD decision=5 ") for line in lines)
                    ):
                        reason = "live save or opening route"
                        break
                    if not args.live_menu:
                        print(*lines, sep="\n")
                        return 0
                    if lines.count("LIVE main menu") != 2:
                        reason = "missing repeated live menu visit"
                        break
                    batches = [line for line in lines if line.startswith("LIVE deferred ")]
                    pairs = [dict(re.findall(r"(\w+)=(\d+)", line)) for line in lines
                             if line.startswith("MENU AB ")]
                    if (len(batches) != 2 or any(not re.fullmatch(r"LIVE deferred bytes=[1-9]\d* lost=0", line)
                                                 for line in batches)
                            or [(r["ram"], r["to_main"]) for r in pairs] !=
                               [("0", "0"), ("0", "1"), ("1", "0"), ("1", "1")]
                            or any(int(r["frames"]) != 120 or not 0 < int(r["peak"]) <= int(r["us"]) for r in pairs)):
                        reason = "incomplete Main/1P logging comparison"
                        break
                    reason = None
                    retained = None
                    for visit in (1, 2):
                        def samples(label):
                            return [dict(re.findall(r"(\w+)=(\d+)", line)) for line in lines
                                    if line.startswith(f"TITLE {label} visit={visit} ")]
                        exits, first, recovery = samples("RETURN"), samples("FIRST"), samples("RECOVERY")
                        if (len(exits) != 1 or int(exits[0]["exit_us"]) <= 0
                                or exits[0].get("cached_reads") != "1" or exits[0]["reads"] != "1"
                                or int(exits[0].get("cached_images", 0)) <= 0
                                or (retained is not None and exits[0]["cached_images"] != retained)
                                or not 0 < int(exits[0]["archive_at_us"]) + int(exits[0]["archive_us"])
                                <= int(exits[0]["draw_at_us"]) < int(exits[0]["exit_us"])
                                or int(exits[0]["scanout_us"]) > int(exits[0]["exit_us"])
                                or len(first) != 1 or int(first[0]["background"]) == 0
                                or first[0]["background"] != first[0]["reduced"]
                                or not recovery or int(recovery[-1]["elapsed_us"]) < 3000000
                                or any(int(r["frames"]) < 1 or int(r["partial"]) or r["deferred"] != "1"
                                       or int(r["peak_write_us"]) for r in recovery)
                                or sum(int(r["us"]) for r in recovery) != int(recovery[-1]["elapsed_us"])):
                            reason = f"invalid title recovery visit {visit}"
                            break
                        retained = exits[0]["cached_images"]
                    if reason:
                        break
                    if not any(re.search(r"\bpipelined=[1-9]\d* gpu_wait_us=\d+", row)
                               for row in lines if row.startswith("TITLE CPU ")):
                        reason = "no pipelined title frames"
                        break
                    windows = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines if row.startswith("MENU LIVE ")]
                    peaks = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines if row.startswith("MENU PEAK ")]
                    pre = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines if row.startswith("MENU PRE ")]
                    pcm = [row for row in lines if row.startswith("MENU PCM ")]
                    if (not windows or len(windows) != len(pcm) or len(windows) != len(peaks)
                            or len(pre) != len(peaks)
                            or any(sum(int(q[k]) for k in ("post", "events", "input", "service")) != int(p["before_ticks"])
                                   or int(q["output"]) > int(q["audio"]) or int(q["audio"]) > int(p["audio"])
                                   or int(q["summary"]) != (w["visit"] == "1" and p["frame"] == "2641")
                                   for q, p, w in zip(pre, peaks, windows))
                            or any(sum(int(p[k]) for k in ("before_ticks", "update", "draw", "finish", "swap"))
                                   != int(w["peak"]) for p, w in zip(peaks, windows))
                            or not any(int(row["background"]) > 0 and row["background"] == row["reduced"]
                                       for row in windows if row["kind"] == "0" and row["mixed"] == "0")
                            or sum(row["mixed"] == "1" and row["deferred"] == "1" for row in windows) != 12
                            or any(not {"prev_write_us", "log_wait_us", "gpu_wait_us", "pipelined", "peak_write_us"} <= row.keys()
                                   or int(row["peak_write_us"]) > min(int(row["peak"]), int(row["prev_write_us"]))
                                   or int(row["audio_us"]) >= 2**32
                                   or row["pipelined"] != row["frames"]
                                   or int(row["gpu_wait_us"]) + int(row["backdrop_wait_us"]) > int(row["finish"])
                                   for row in windows)
                            or not any(re.match(r"MENU PCM blocks=[1-9]\d* .*peak=[1-9]", row) for row in pcm)):
                        reason = "invalid menu rendering or PCM diagnostics"
                        break
                if status is not None:
                    if route == "classic-smoke":
                        reason = f"Classic exited before its pass marker (status {status})"
                        break
                    if route != "capture":
                        reason = None
                        print(*lines, sep="\n")
                        files = list((data / ("MLNAT0001-test" if route == "manual" else "MLNAT0001-card")).iterdir())
                        expected = ("NATIVE PASS card image" if args.card_images else
                                    "NATIVE PASS GM_OPENING_MV GS_MOVIE_OPENING MvOpen title")
                        if route == "corrupt":
                            expected = "NATIVE PASS corrupt warning"
                        if route in ("demo", "demo-full"):
                            expected = "NATIVE PASS demo first stage object"
                        if route == "menu" or (route == "live" and args.live_menu):
                            expected = "NATIVE PASS menu image" if image_id else "NATIVE PASS menu navigation"
                        if route in ("menu-css", "archives"):
                            expected = "NATIVE PASS character select return"
                        if route == "archives":
                            clips = [re.fullmatch(r"ARCHIVES packets=(\d+) requested=(\d+) displayed=(\d+) draws=(\d+)", line)
                                     for line in lines if line.startswith("ARCHIVES ")]
                            if (len(clips) != 2 or not all(clips) or [m[1] for m in clips] != ["50280", "3428"]
                                    or any(not 1 < int(m[3]) <= int(m[2]) < int(m[1]) or int(m[4]) < 2 for m in clips)):
                                reason = "Archives playback or skip"
                                break
                        if route == "lottery-draw":
                            if not image_id:
                                audio = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                         if row.startswith("LOTTERY PCM ")]
                                if len(audio) != 2 or any(int(r["blocks"]) <= int(r["silent"]) for r in audio):
                                    raise ValueError("missing active Lottery PCM")
                            prizes = [m[1] for row in lines if (m := re.match(r"LOTTERY prize=(\d+) ", row))]
                            if len(prizes) != 1 or (image_id and prizes != ["114"]):
                                raise ValueError("missing or unexpected Lottery prize ID")
                            expected = "NATIVE PASS Lottery images" if image_id else "NATIVE PASS Lottery draw"
                        elif route in TROPHY_PROFILES:
                            expected = "NATIVE PASS trophy profile and submenu"
                        if args.movie_image and image_id:
                            expected = "NATIVE PASS movie image"
                        if (status or not lines or lines[-1] != expected
                                or (route in ("no", "error") and files)
                                or (route in ("yes", "seed") and (
                                    {p.name for p in files} != {"game.bin", "game.dir"} or
                                    len(set((data / "MLNAT0001-card" / "game.bin").read_bytes())) < 2))):
                            reason = "card route or file outcome"
                            break
                        if not image_id:
                            if route == "menu-css":
                                live = [dict(re.findall(r"(\w+)=(\w+)", row))
                                        for row in lines if row.startswith("CSS LIVE ")]
                                entries = [r for r in live if "entry_us" in r]
                                returns = [r for r in live if "return_us" in r]
                                samples = [r for r in live if r.get("scene") == "css"]
                                if (len(entries) != 1 or len(returns) != 1 or not samples
                                        or entries[0]["mode"] != returns[0]["mode"]
                                        or not int(entries[0]["entry_us"]) or not int(returns[0]["return_us"])
                                        or int(returns[0]["back_ticks"]) <= 30
                                        or any(int(r["us"]) < 1000000 or not int(r["intervals"])
                                               or int(r["fps_x100"]) != int(r["intervals"]) * 100000000 // int(r["us"])
                                               for r in samples)):
                                    raise ValueError("invalid CSS live timing")
                            if route == "lottery-draw":
                                for phase, count in (("idle", 120), ("draw", 300)):
                                    timing = re.search(
                                        rf"^LOTTERY intervals={count} us=(\d+) worst_us=(\d+) coins=(\d+) owned=(\d+)$",
                                        "\n".join(lines), re.M)
                                    if not timing or not 0 < int(timing[2]) <= int(timing[1]):
                                        raise ValueError(f"missing Lottery {phase} timing")
                                    if timing.group(3, 4) != (("999", "0") if phase == "idle" else ("998", "1")):
                                        raise ValueError(f"unexpected Lottery {phase} balance or ownership")
                                    ms = int(timing[1]) / (1000 * count)
                                    print(f"Lottery {phase}: {1000/ms:.2f} FPS {ms:.2f} ms, "
                                          f"worst {int(timing[2])/1000:.2f} ms")
                            if route == "menu-css" and args.css_watch:
                                costs = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                         if row.startswith("CSS COST ")]
                                windows = [r for r in live if "scene" in r]
                                pcm = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                       if row.startswith("CSS PCM ")]
                                frames = [dict(re.findall(r"(\w+)=(\w+)", row)) for row in lines
                                          if row.startswith("CSS FRAME ")]
                                splits = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                          if row.startswith("CSS SPLIT ")]
                                batches = [row for row in lines if row.startswith("LIVE deferred ")]
                                if (len(pcm) != len(windows) or not any(int(r["blocks"]) for r in pcm)
                                        or len(frames) != len(splits)
                                        or not any(f["from"] == "hover" and f["to"] == "selected"
                                                   and int(s["sound"]) for f, s in zip(frames, splits))
                                        or any(sum(int(s[k]) for k in ("before", "update", "draw", "finish", "swap"))
                                               != int(f["us"]) or int(s["output"]) > int(s["audio"])
                                               for f, s in zip(frames, splits))
                                        or not 0 < len(batches) < len(windows)
                                        or any(not r.endswith(" lost=0") for r in batches)):
                                    raise ValueError("invalid CSS frame, audio or batch diagnostics")
                                if ("CSS live watch" not in lines or "LIVE title skip" not in lines
                                        or not {"empty", "hover", "selected"} <= {r["state"] for r in samples}
                                        or len(costs) != len(windows)
                                        or any(c["pipelined"] != w["intervals"] or
                                               (w["scene"] == "css" and int(c["backdrop_wait_us"]))
                                               for c, w in zip(costs, windows))):
                                    raise ValueError("incomplete live CSS pipeline or preview states")
                                worker = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                          if row.startswith("CSS RETURN ")]
                                if len(worker) != 1 or not all(int(worker[0][k]) for k in ("reads", "bytes", "worker_us")):
                                    raise ValueError("missing CSS background reads")
                                io = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                      if row.startswith("CSS IO ")]
                                entry = [dict(re.findall(r"(\w+)=(\d+)", row)) for row in lines
                                         if row.startswith("CSS ENTRY ")]
                                if (len(entry) != 1 or int(entry[0]["cache_bytes"]) != 5126752
                                        or int(entry[0]["upload"]) > int(entries[0]["entry_us"])
                                        or any(int(s["reads"]) > 1 and int(f["us"]) < 33333
                                               for f, s in zip(frames, splits))):
                                    raise ValueError("unexpected CSS prefetch or completion pacing")
                                if (len(io) != 1 or int(io[0]["menu_cache_bytes"]) != 2155328
                                        or not 0 < int(io[0]["relay_reads"]) < int(worker[0]["reads"])
                                        or not 0 < int(io[0]["relay_bytes"]) < int(worker[0]["bytes"])):
                                    raise ValueError("missing CSS relay or menu cache reads")
                                phases = ("empty", "enter", "hover", "selected", "leave", "cleared")
                                if args.css_stress:
                                    changes = [f["to"] for f in frames if f["from"] != f["to"]]
                                    if (changes != ["hover", "selected", "hover", "selected", "hover"]
                                            or int(worker[0]["worker_us"]) < 4000000
                                            or not 0 < int(worker[0]["drain_us"]) <= int(returns[0]["return_us"])):
                                        raise ValueError("missing pending CSS reselect and exit")
                                    phases = phases[:3]
                                for phase in phases:
                                    sample = re.search(rf"^CSS {phase} intervals=(\d+) us=(\d+) worst_us=(\d+) "
                                                       r".* icon=(\d+) held=(\d+) hidden=(\d+)$", "\n".join(lines), re.M)
                                    if not sample or not all(map(int, sample.groups()[:3])):
                                        raise ValueError(f"missing CSS {phase} timing")
                                    preview = phase in ("enter", "hover", "selected")
                                    if ((int(sample[4]) < 25) != preview or int(sample[6]) != (0 if preview else 3)
                                            or int(sample[5]) != int(phase in ("enter", "hover"))):
                                        raise ValueError(f"unexpected CSS {phase} portrait state")
                                    print(f"{phase}: {1_000_000 * int(sample[1]) / int(sample[2]):.2f} FPS, "
                                          f"worst {int(sample[3])/1000:.2f} ms")
                            if route == "menu" or (route == "live" and args.live_menu):
                                for phase, count in (("warmup", 59), ("idle", 240), ("navigation", 1260), ("transition", 1080)):
                                    sample = re.search(rf"^MENU {phase} intervals={count} us=(\d+) worst_us=(\d+) over20=(\d+) "
                                                       r"frame=(\d+) slow30_us=(\d+) upload_us=\d+$",
                                                       "\n".join(lines), re.M)
                                    if not sample or not int(sample[1]) or not int(sample[5]):
                                        raise ValueError(f"missing menu {phase} timing")
                                    ms = int(sample[1]) / (count * 1000)
                                    print(f"{phase}: {1000/ms:.2f} FPS {ms:.2f} ms, worst {int(sample[2])/1000:.2f} ms"
                                          f" at frame {sample[4]}, 30-frame low {30_000_000/int(sample[5]):.2f} FPS")
                            return 0
                        if route == "lottery-draw":
                            for i in range(40, 44):
                                image = data / f"card-{i}-0.rgba"
                                reason = check_overlay(image)
                                if not reason and i == 40:
                                    reason = check_lottery_idle(image.read_bytes())
                                if reason:
                                    break
                            if reason:
                                break
                            return 0
                        image = data / f"card-{image_id}-0.rgba"
                        if args.movie_image and image.is_file():
                            save_scanout(args.vpk.with_name(f"opening-{args.movie_image}.png"), image.read_bytes())
                        reason = check_overlay(image)
                        if reason:
                            break
                        if args.movie_image == "video":
                            pixels = image.read_bytes()
                            if any(not any(pixels[i:i + 3]) for i in
                                   (0, 959 * 4, 543 * 960 * 4, len(pixels) - 4)):
                                reason = "empty opening backdrop corner"
                                break
                        if args.movie_image == "title":
                            pixels = image.read_bytes()
                            if any(max(pixels[i:i + 3]) > 64 for i in
                                   (0, 959 * 4, 543 * 960 * 4, len(pixels) - 4)):
                                reason = "title bands do not cover the display corners"
                                break
                            if sum(min(pixels[i:i+3]) > 200 for y in range(430, 481)
                                   for i in range((y*960+180)*4, (y*960+780)*4, 4)) < 1500:
                                reason = "missing bright title credits"
                                break
                            if sum(pixels[i+1] > 200 for y in range(262, 312)
                                   for i in range((y*960+365)*4, (y*960+595)*4, 4)) < 2000:
                                reason = "dim title wordmark"
                                break
                        if args.css_image == "portraits":
                            for i, phase in enumerate(("closed", "hover", "selected", "cleared"), 37):
                                image = data / f"card-{i}-0.rgba"
                                reason = check_overlay(image)
                                if reason:
                                    break
                                pixels = image.read_bytes()
                                save_scanout(args.vpk.with_name(f"vs-css-{phase}.png"), pixels)
                                reason = check_css_frame(pixels, phase)
                                if reason:
                                    break
                            if reason:
                                break
                        elif args.css_image:
                            save_scanout(args.vpk.with_name(f"{args.css_mode}-css.png"), image.read_bytes())
                        elif args.menu_image:
                            pixels = image.read_bytes()
                            save_scanout(args.vpk.with_name(f"menu-{args.menu_image}.png"), pixels)
                            reason = check_menu_frame(pixels, args.menu_image)
                            if reason:
                                break
                        elif not args.movie_image:
                            save_scanout(args.vpk.with_name(f"card-{args.card_route}.png"), image.read_bytes())
                        return 0
                    if args.match and args.interactive and len(lines) == 3 and lines[1].startswith("MATCH "):
                        print(lines.pop(1))
                    expected = ["NATIVE START"]
                    if args.boot_dispatch:
                        timing = re.fullmatch(r"CARD presents=272 intervals=240 us=(\d+) max_us=(\d+) over20=(\d+) ticks=(\d+)",
                                              lines[1] if len(lines) > 1 else "")
                        if not timing or not int(timing[1]) or int(timing[4]) < 272:
                            reason = "missing card presentation timing"
                            break
                        ms = int(timing[1]) / 240000
                        print(lines.pop(1), f"{1000/ms:.2f} FPS {ms:.2f} ms")
                        if len(lines) < 2 or not re.fullmatch(
                                r"PROFILE us/frame draw=\d+ finish=\d+ copy=\d+ clear=\d+ scan=\d+ overlay=\d+ submit=\d+ wait=\d+ audio=\d+ output=\d+ blocks=[1-9]\d*", lines[1]):
                            reason = "missing presentation profile"
                            break
                        print(lines.pop(1))
                        renderer = "HSD XFB" if args.reference_display else "GXM DObj SIS"
                        expected.append("NATIVE GM 25 initializers GM_BOOT GS_MEMCARD NoFile decision 5 " + renderer)
                    elif args.boot_dependencies:
                        timing = re.fullmatch(r"NATIVE AX PCM16 reverb delay 80 callbacks in (\d+) us",
                                              lines[1] if len(lines) > 1 else "")
                        if not timing or not 300000 <= int(timing[1]) <= 800000:
                            reason = "AX callback timing"
                            break
                        print(lines.pop(1))
                        expected.extend(["NATIVE PRE-DISPATCH defaults card roundtrip 5 SSM 348 sounds 4035 SEM pointers",
                                         "NATIVE STARTUP HSD XFB AX PAD LB card GM SIS",
                                         "NATIVE ARCHIVES ready"])
                    if status == 0 and lines == [*expected, f"NATIVE PASS {target}"]:
                        if args.boot_dependencies:
                            card = data / "MLNAT0001-card"
                            if not card.is_dir() or any(card.iterdir()) or (data / "melee").exists():
                                reason = "card isolation"
                                break
                            if args.boot_dispatch:
                                frame = (data / "card.rgba").read_bytes()
                                reason = check_card_frame(frame) or check_overlay(data / "card.rgba")
                                if reason:
                                    break
                                capture = args.vpk.with_name("card.png")
                                save_scanout(capture, frame)
                                print("NATIVE PASS boot-dispatch:", expected[-1], capture)
                                return 0
                            print("NATIVE PASS boot-dependencies: HSD components, XFB copy and swap, "
                                  "ARAM transfers, three banks, 96 AX driver entries, AX stereo output, "
                                  "pad queue, card roundtrip, GM defaults, SIS heap, 5 SSM payloads, "
                                  "SEM, startup through db_ClearFPUExceptions, "
                                  "isolated bootOnLoad (both branches), "
                                  "5 archives, 87 roots; no scene dispatch or rendering")
                            return 0
                        if args.interactive:
                            reason = check_overlay(data / "MLNAT0001.rgba")
                        elif args.match:
                            reason = check_match(data)
                        elif args.jab:
                            reason = check_jab(data)
                        elif args.giga_walk:
                            reason = check_walk(data)
                        elif args.giga_idle or args.animated:
                            reason = check_animation(data, args.giga_idle)
                        else:
                            reason = check_frame(data / "MLNAT0001.rgba", bool(args.iso), mode)
                        if reason is None:
                            detail = ("interactive FPS/MS overlay" if args.interactive else
                                      "combat, three KOs, two rebirths, winner and restart" if args.match else
                                      "23 jab checkpoints, 3 swings, 4 targets" if args.jab else
                                      "77 movement checkpoints" if args.giga_walk else
                                      "6 frames, ticks 0-200" if args.giga_idle else
                                      "5 frames, ticks 0-400" if args.animated else "full 960x544 frame")
                            print(f"NATIVE PASS {target}: {detail}")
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
            if route == "classic-smoke" and args.classic_images:
                captures = Path(tempfile.mkdtemp(prefix="classic-", dir=args.vpk.parent))
                print("Classic captures:", captures)
                for frame in data.glob("classic-*.rgba"):
                    if frame.stat().st_size != 960 * 544 * 4:
                        print(f"Incomplete Classic capture: {frame.name}", file=sys.stderr)
                        continue
                    save_scanout(captures / (frame.stem + ".png"), frame.read_bytes())
            if route == "lottery-draw" and args.lottery_images:
                captures = Path(tempfile.mkdtemp(prefix="lottery-", dir=args.vpk.parent))
                print("Lottery captures:", captures)
                for i, phase in enumerate(("idle", "coin", "lever", "reveal"), 40):
                    frame = data / f"card-{i}-0.rgba"
                    if frame.is_file() and frame.stat().st_size == 960 * 544 * 4:
                        save_scanout(captures / f"{phase}.png", frame.read_bytes())
    for log in root.rglob("*.log"):
        messages = log.read_text(errors="replace").splitlines()
        for index, message in enumerate(messages):
            if "ArmDynarmicCallback::Memory" in message and "Invalid" in message:
                print("\n".join(messages[max(0, index - 4):index + 14]))
                break
        else:
            print("\n".join(messages[-15:]))
    print("NATIVE FAIL", reason, lines)
    return 1


TROPHY_PROFILES = ("trophy-full", "trophy-coins", "lottery-draw")
CARD_ROUTES = ("capture", "yes", "no", "live", "error", "seed", "load", "corrupt", "demo", "demo-full",
               "menu", "menu-live", "menu-css", *TROPHY_PROFILES, "manual", "archives")
MENU_IMAGES = ("main", "selected", "vs", "special-preview", "special", "single-button", "lightning", "slomo",
               "main-80", "main-100", "main-120")
CSS_MODES = ("vs", "stamina", "sudden-death", "giant", "tiny", "invisible", "fixed-camera",
             "single-button", "lightning", "slomo", "training", "target-test", "home-run",
             "10-man", "100-man", "3-minute", "15-minute", "endless", "cruel",
             "classic", "adventure", "all-star", "event", "camera-mode")
MOVIE_IMAGES = ("video", "mark", "model", "slide", "title")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("emulator", type=Path)
    parser.add_argument("vpk", type=Path)
    parser.add_argument("--iso", type=Path, help="GALE01 Rev 2 ISO")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--boot-dispatch", action="store_true", help="test connected cold boot dispatch")
    modes.add_argument("--boot-dependencies", action="store_true",
                       help="test original boot callback and HSD archives, not a playable boot")
    modes.add_argument("--textured", action="store_true", help="map Battlefield materials")
    modes.add_argument("--reflections", action="store_true", help="include secondary layers")
    modes.add_argument("--background", action="store_true", help="include reflections and sky")
    modes.add_argument("--animated", action="store_true", help="play the first sky rotation loop")
    modes.add_argument("--giga-bowser", action="store_true", help="draw Giga Bowser in bind pose")
    modes.add_argument("--giga-idle", action="store_true", help="play Giga Bowser's Wait1 clip")
    modes.add_argument("--giga-walk", action="store_true", help="control Giga Bowser or test walking and jumping")
    modes.add_argument("--jab", action="store_true", help="replay Giga Bowser's grounded jab")
    modes.add_argument("--match", action="store_true", help="play a two-fighter stock match")
    parser.add_argument("--replay", action="store_true", help="show movement test inputs with the timing panel")
    parser.add_argument("--reference-display", action="store_true", help="expect the separate XFB reference build")
    parser.add_argument("--pixel-test", action="store_true", help="disable the panel for exact diagnostic captures")
    parser.add_argument("--interactive", type=int, nargs="?", const=30, metavar="SECONDS",
                        help="show guest FPS and frame time for 1-255 seconds (default 30)")
    parser.add_argument("--timeout", type=int)
    parser.add_argument("--card-route", choices=(*CARD_ROUTES[:5], "restart", "opening", "live-load", "classic-smoke", *CARD_ROUTES[8:]),
                        help="direct dispatch defaults to opening with a reusable isolated test save")
    parser.add_argument("--card-images", action="store_true", help="separate untimed Yes/No/error capture run")
    parser.add_argument("--classic-images", action="store_true", help="untimed Classic framebuffer captures")
    parser.add_argument("--classic-entrances", action="store_true", help="stop round 11 captures after Crazy Hand's flyby")
    parser.add_argument("--classic-images-from", type=int, choices=range(1, 13), default=1,
                        help="first Classic stage to capture (12 for ending only), without skipping gameplay")
    parser.add_argument("--classic-extended", action="store_true", help="win doubles and continue into Classic bonus stages")
    parser.add_argument("--classic-fox", action="store_true",
                        help="select Fox for the extended Classic route")
    parser.add_argument("--classic-round", type=int, choices=range(1, 12), default=1,
                        help="start at this Classic round using the in-game debug selector")
    parser.add_argument("--movie-image", choices=MOVIE_IMAGES, help="untimed opening capture")
    parser.add_argument("--menu-image", choices=MENU_IMAGES, help="untimed menu capture")
    parser.add_argument("--lottery-images", action="store_true")
    parser.add_argument("--trophy-card", type=Path, help="copy an existing test card for the trophy-coins probe")
    parser.add_argument("--css-image", nargs="?", const="cursor", choices=("cursor", "portraits"),
                        help="capture cursor movement or the VS portrait sequence")
    parser.add_argument("--css-mode", choices=CSS_MODES, default="vs")
    parser.add_argument("--css-watch", action="store_true", help="time 30 seconds of VS portrait changes")
    parser.add_argument("--css-stress", action="store_true", help="clear, reselect and exit during a delayed ISO read")
    parser.add_argument("--cpu3", action="store_true", help="request CPU3 for the native PCM worker if available")
    parser.add_argument("--title-probe", action="store_true", help="time offscreen held-title layer subsets")
    parser.add_argument("--live-start", action="store_true", help="test Start after 60 movie draws on live-load")
    parser.add_argument("--live-menu", action="store_true", help="test Start after 600 title presentations and navigate menus")
    args = parser.parse_args()
    args.boot_dependencies |= args.boot_dispatch
    if args.classic_images and args.card_route != "classic-smoke":
        parser.error("--classic-images requires --card-route classic-smoke")
    if args.classic_images_from == 12 and not args.classic_extended:
        parser.error("ending captures require --classic-extended")
    if args.classic_entrances and not (args.classic_images and args.classic_extended and
                                      args.classic_round == 11 and args.classic_images_from <= 11):
        parser.error("--classic-entrances requires --classic-images --classic-extended --classic-round 11")
    if args.classic_images_from != 1 and not args.classic_images:
        parser.error("--classic-images-from requires --classic-images")
    if args.classic_extended and args.card_route != "classic-smoke":
        parser.error("--classic-extended requires --card-route classic-smoke")
    if args.classic_fox and not args.classic_extended:
        parser.error("--classic-fox requires --classic-extended")
    if args.classic_round != 1 and not args.classic_extended:
        parser.error("--classic-round requires --classic-extended")
    if args.title_probe and args.card_route not in ("live", "live-load"):
        parser.error("--title-probe requires live or live-load")
    if (args.live_start or args.live_menu) and args.card_route != "live-load":
        parser.error("--live-start and --live-menu require live-load")
    if args.card_route is None:
        args.card_route = "opening" if args.boot_dispatch and not args.reference_display else "capture"
    if args.movie_image and (args.card_route not in ("opening", "yes") or args.card_images):
        parser.error("--movie-image requires opening or yes without --card-images")
    if args.menu_image and args.card_route != "menu":
        parser.error("--menu-image requires --card-route menu")
    if args.lottery_images and (args.card_route != "lottery-draw" or args.cpu3):
        parser.error("--lottery-images requires --card-route lottery-draw without --cpu3")
    if args.trophy_card and args.card_route != "trophy-coins":
        parser.error("--trophy-card requires --card-route trophy-coins")
    if (args.css_image or args.css_mode != "vs") and args.card_route != "menu-css":
        parser.error("CSS options require --card-route menu-css")
    if args.css_image == "portraits" and args.css_mode != "vs":
        parser.error("portrait captures require VS Melee")
    if args.css_stress:
        args.css_watch = True
    if args.css_watch and (args.card_route != "menu-css" or args.css_mode != "vs" or args.css_image):
        parser.error("--css-watch requires capture-free VS character select")
    if args.cpu3 and (args.card_route == "capture" or args.card_images or args.movie_image or args.menu_image or args.css_image):
        parser.error("--cpu3 requires a live or timed card route")
    if args.card_images and args.card_route not in ("yes", "no", "error"):
        parser.error("--card-images requires a scripted card route")
    if args.card_route != "capture" and (not args.boot_dispatch or args.reference_display):
        parser.error("--card-route requires direct --boot-dispatch")
    if args.reference_display and not args.boot_dispatch:
        parser.error("--reference-display requires --boot-dispatch")
    if args.pixel_test and (args.boot_dependencies or args.interactive is not None or args.replay):
        parser.error("--pixel-test is for non-interactive diagnostics only")
    if args.boot_dependencies and (not args.iso or args.interactive is not None or args.replay):
        parser.error("boot tests require --iso and are not interactive")
    args.giga_walk |= args.jab or args.match
    if args.interactive is not None and not 1 <= args.interactive <= 255:
        parser.error("--interactive requires 1-255 seconds")
    args.interactive = 0 if args.pixel_test or args.boot_dependencies else args.interactive or 5
    if args.replay and not (args.giga_walk and args.interactive):
        parser.error("--replay requires --giga-walk, --jab or --match with --interactive")
    if args.timeout is None:
        args.timeout = 210 if args.live_menu else 150 if args.boot_dispatch else args.interactive + 20 if args.interactive else (
            180 if args.animated or args.giga_idle or args.giga_walk else 20)
    if (args.textured or args.reflections or args.background or args.animated
            or args.giga_bowser or args.giga_idle or args.giga_walk) and not args.iso:
        parser.error("Battlefield material modes require --iso")
    with tempfile.TemporaryDirectory(prefix="native-vita-") as temp:
        raise SystemExit(run(args, Path(temp)))
