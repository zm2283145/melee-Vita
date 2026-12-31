"""Run the linked Vita DAT loader on local GALE01 Rev 2 effects (pyelftools, unicorn).

Usage: python effect_archive_test.py <manual-vs native.elf> <GALE01.iso>
"""
import struct
import sys

from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE
from unicorn.arm_const import (UC_ARM_REG_FPEXC, UC_ARM_REG_LR, UC_ARM_REG_PC,
                               UC_ARM_REG_R0, UC_ARM_REG_SP)

ARCHIVE = 0x1000000
FILE = ARCHIVE + 0x1000
DATA = FILE + 32

# GALE01 efAsync_DatEntries, in runtime index order (not filesystem order).
RUNTIME = dict(zip([*range(22), 31, 32, 33, 34, 36, 37, 38, 39, 41, 46, 47, 48, 49],
                   """CoData MrData SsData FxData CaData KbData LkData PkData DkData
                   YsData NsData PrData KpData MtData IcData PeData MsData ZdData
                   LgData GnData KbMs KbZd MnData KbMr KbFx KbSs KbPk KbLg KbCa
                   KbDk KbKp KbIc KbGn KbFe FeData""".split(), strict=True))
EXPECTED = {f"Ef{name}.dat": index for index, name in RUNTIME.items()}
COPY_NAMES = "Mr Fx Ca Dk Kp Lk Sk Ns Pe Pp Pk Ss Ys Pr Mt Lg Ms Zd Cl Dr Fc Pc Gw Gn Fe".split()
COPIES = {f"PlKbCp{name}.dat" for name in COPY_NAMES}
COSTUMES = {f"PlKb{color}Cp{kind}.dat" for color in ("Nr", "Ye", "Bu", "Re", "Gr", "Wh")
            for kind in ("Dk", "Fc", "Mt", "Pr")} | {"PlKbNrCpGw.dat"}
COSTUME_FILES = {name.encode() for name in COSTUMES}
FIGHTERS = [f"Pl{k}.dat" for k in
            "Mr Fx Ca Dk Kb Kp Lk Sk Ns Pe Pp Nn Pk Ss Ys Pr Mt Lg Ms Zd Cl Dr Fc Pc Gw Gn Fe Mh Ch Bo Gl Gk Sb".split()]
FIGHTER_FILES = {name.encode() for name in FIGHTERS} | {b"PlCo.dat"}
# Original fighter article slots. None is a non-article entry in the same table.
ORIGINALS = {
    "Mr": (48, None, 83), "Dr": (None, 49, None, 84), "Kb": (50, 51, 52, 53),
    "Fx": (54, 74, 56), "Fc": (55, 75, None, 57), "Lk": (58, 60, 62, 64, 76),
    "Cl": (59, 61, 63, 65, 77, 123), "Ns": (*range(66, 74), 78, 101, 102),
    "Sk": (79, 80, 85, 97), "Pk": (81, 89, 90), "Pc": (82, 91, 92),
    "Ys": (86, 88, 87), "Ss": (93, 94, 95, 96), "Pe": (98, 99, 103, 104, 111),
    "Kp": (100,), "Lg": (105,), "Pp": (106, 107, 113), "Zd": (108, 109),
    "Mt": (110, 112), "Gw": (*range(114, 123), 124), "Mh": (125, 126),
    "Ch": (127, 128, 129),
}
# Offset to the first Article* and the copied item kinds, in archive order.
ARTICLES = {
    "Mr": (12, 130), "Dr": (12, 131), "Lg": (12, 132), "Pp": (12, 133),
    "Pe": (12, 134, 135), "Fx": (12, 136, 138), "Fc": (24, 137, 139),
    "Lk": (12, 140, 142), "Cl": (12, 141, 143), "Mt": (24, 144),
    "Ns": (12, 145, 146), "Pk": (12, 147, 148), "Pc": (12, 149, 150),
    "Ss": (12, 151), "Sk": (12, 152, 153), "Kp": (12, 154),
    "Gw": (32, 155, 156), "Ys": (32, 157),
}
# Article state arrays have no count field. Indexed by item kind, starting at 130.
COPY_STATES = (1, 6, 1, 1, 2, 1, 2, 2, 9, 9, 1, 1, 6, 6, 10, 3, 1, 2, 1, 2, 1, 9, 5, 1, 1, 2, 0, 0)


def word(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def archives(iso):
    iso.seek(0x424)
    start, size = struct.unpack(">II", iso.read(8))
    iso.seek(start)
    fst = iso.read(size)
    count = word(fst, 8)
    for offset in range(12, count * 12, 12):
        index, pos, length = struct.unpack_from(">III", fst, offset)
        if index >> 24:
            continue
        start = count * 12 + index
        name = fst[start:fst.index(b"\0", start)]
        if name in COSTUME_FILES or name in FIGHTER_FILES or (
                name.startswith((b"Ef", b"PlKbCp")) and name.endswith(b".dat")):
            iso.seek(pos)
            yield name.decode(), iso.read(length)


class Loader:
    def __init__(self, elf):
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        cpu.reg_write(UC_ARM_REG_FPEXC, 1 << 30)
        cpu.mem_map(ARCHIVE, 0x800000)
        for segment in elf.iter_segments(type="PT_LOAD"):
            base = segment["p_vaddr"]
            cpu.mem_map(base, (segment["p_memsz"] + 4095) & ~4095)
            cpu.mem_write(base, segment.data())
        self.symbols = {s.name.split(".")[0]: s["st_value"]
                        for s in elf.get_section_by_name(".symtab").iter_symbols() if s["st_value"]}
        for name in ("OSPanic", "HSD_VitaAssert"):
            addr = self.symbols[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, self.panic, begin=addr, end=addr)
        for name in ("sceClibMemset", "sceClibMemcpy", "sceClibMemmove", "calloc", "malloc", "free",
                     "DVDConvertPathToEntrynum", "DVDFastOpen", "DVDReadPrio", "demo_texture"):
            addr = self.symbols[name] & ~1
            cpu.hook_add(UC_HOOK_CODE, self.runtime, name, begin=addr, end=addr)

    def runtime(self, cpu, address, size, name):
        dst, src, n = (cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(3))
        if name == "demo_texture":
            # No GPU in Unicorn. Check the upload descriptor before returning.
            assert DATA <= dst < DATA + self.data_size
            image, = struct.unpack("<I", cpu.mem_read(dst + 76, 4))
            assert DATA <= image < DATA + self.data_size
            assert all(struct.unpack("<HH", cpu.mem_read(image + 4, 4)))
        elif name == "DVDConvertPathToEntrynum":
            assert self.string(dst) == "/EfSsData.dat"
            cpu.reg_write(UC_ARM_REG_R0, 1)
        elif name == "DVDFastOpen":
            assert dst == 1
            cpu.reg_write(UC_ARM_REG_R0, 1)
        elif name == "DVDReadPrio":
            offset = cpu.reg_read(UC_ARM_REG_R0 + 3)
            assert offset + n <= len(self.samus)
            cpu.mem_write(src, self.samus[offset:offset+n])
            cpu.reg_write(UC_ARM_REG_R0, n)
        elif name in ("calloc", "malloc"):
            n = dst * src if name == "calloc" else dst
            dst = self.heap
            self.heap += (n + 31) & ~31
            assert self.heap < ARCHIVE + 0x700000
            cpu.mem_write(dst, bytes(n))
            cpu.reg_write(UC_ARM_REG_R0, dst)
        elif name != "free":
            cpu.mem_write(dst, bytes([src & 255]) * n if name == "sceClibMemset"
                          else bytes(cpu.mem_read(src, n)))
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def string(self, address):
        return self.cpu.mem_read(address, 64).split(b"\0", 1)[0].decode()

    def inventory(self, files):
        table = self.symbols["efAsync_DatEntries"]
        for index in range(51):
            path, symbol = struct.unpack("<II", self.cpu.mem_read(table + 12 * index, 8))
            if index not in RUNTIME:
                assert not path and not symbol, index
                continue
            name = self.string(path)
            assert EXPECTED[name] == index
            raw = files[name]
            pos = 32 + word(raw, 4) + word(raw, 8) * 4
            strings = pos + 8 * (word(raw, 12) + word(raw, 16))
            assert raw[strings + word(raw, pos + 4):].split(b"\0", 1)[0].decode() == self.string(symbol)
        for symbol, expected in (
            ("ftData_UnkBytePerCharacter", [1, 3, 4, 8, 5, 12, 6, 17, 10, 15, 14, 14, 7, 2, 9,
                                           11, 13, 18, 16, 17, 6, 1, 3, 7, 255, 19, 49, 255, 255, 255, 255, 12, 255]),
            ("ftKb_Init_803CB46C", [32, 33, 38, 39, 255, 41, 35, 21, 42, 45, 46, 46, 36, 34, 40,
                                    43, 44, 37, 20, 21, 35, 32, 33, 36, 255, 47, 48] + [255] * 6),
        ):
            kinds = list(self.cpu.mem_read(self.symbols[symbol], 33))
            print(symbol, kinds)
            assert kinds == expected, symbol
        table = self.symbols["ftKb_Init_803CA9D0"]
        paths = struct.unpack("<66I", self.cpu.mem_read(table, 264))[::2]
        assert {self.string(p) for p in paths if p} == COPIES
        table = self.symbols["ftKb_Init_803CB3E8"]
        costumes = set()
        for row in struct.unpack("<33I", self.cpu.mem_read(table, 132)):
            if row:
                for path, joint, anim in struct.iter_unpack("<III", self.cpu.mem_read(row, 72)):
                    name = self.string(path)
                    costumes.add(name)
                    raw = files[name]
                    pos = 32 + word(raw, 4) + word(raw, 8) * 4
                    assert (word(raw, 12), word(raw, 16)) == (2, 0)
                    for i, symbol in enumerate((joint, anim)):
                        start = pos + 16 + word(raw, pos + 8*i + 4)
                        assert raw[start:].split(b"\0", 1)[0].decode() == self.string(symbol)
        assert costumes == COSTUMES

    def panic(self, cpu, address, size, context):
        line = cpu.reg_read(UC_ARM_REG_R0 + 1)
        msg = cpu.mem_read(cpu.reg_read(UC_ARM_REG_R0 + 2), 128).split(b"\0")[0]
        raise ValueError(f"{line}: {msg.decode()}")

    def call(self, name, *args):
        cpu = self.cpu
        stack = ARCHIVE + 0x7ffff0
        cpu.reg_write(UC_ARM_REG_SP, stack)
        cpu.reg_write(UC_ARM_REG_LR, ARCHIVE + 0x801)
        for i, arg in enumerate(args[:4]):
            cpu.reg_write(UC_ARM_REG_R0 + i, arg)
        if len(args) > 4:
            cpu.mem_write(stack, struct.pack(f"<{len(args)-4}I", *args[4:]))
        cpu.emu_start(self.symbols[name] | 1, ARCHIVE + 0x800, count=20000000)
        if cpu.reg_read(UC_ARM_REG_PC) != ARCHIVE + 0x800:
            raise ValueError("loader did not return")

    def load(self, raw):
        self.heap = ARCHIVE + 0x400000
        self.data_size = word(raw, 4)
        self.cpu.mem_write(ARCHIVE, bytes(0x44))
        self.cpu.mem_write(FILE, raw)
        self.call("lbArchive_InitializeDAT", ARCHIVE, FILE, len(raw))
        return self.cpu.mem_read(DATA, word(raw, 4))


def check_final_cutter(loader):
    # Execute the actual up-B dispatcher, stopping at the effect constructors.
    cpu = loader.cpu
    obj = ARCHIVE + 0x500000
    fighter, parts, trans, hand = (obj + i * 0x1000 for i in range(1, 5))
    for pos, target in ((obj + 44, fighter), (fighter + 0x5e8, parts),
                        (parts + 16, trans), (parts + 44*16, hand)):
        cpu.mem_write(pos, struct.pack("<I", target))
    effects = [obj + 0x5000 + i*64 for i in range(3)]
    calls = []

    def attach(cpu, address, size, name):
        result = effects[len(calls)]
        calls.append((name, *(cpu.reg_read(UC_ARM_REG_R0 + i) for i in range(3))))
        cpu.mem_write(result, bytes(44))
        cpu.reg_write(UC_ARM_REG_R0, result)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    hooks = []
    try:
        for name in ("efLib_Create_AttachChild", "efLib_Create_Attach"):
            addr = loader.symbols[name] & ~1
            hooks.append(cpu.hook_add(UC_HOOK_CODE, attach, name, begin=addr, end=addr))
        loader.call("efSync_Spawn", 0x494, obj)
    finally:
        for hook in hooks:
            cpu.hook_del(hook)
    assert calls == [("efLib_Create_AttachChild", 5000, obj, hand),
                     ("efLib_Create_Attach", 5001, obj, hand),
                     ("efLib_Create_Attach", 5002, obj, trans)]
    for i, effect in enumerate(effects):
        following, update, owner, lifetime = struct.unpack("<I12xII12xH", cpu.mem_read(effect, 38))
        assert following == (effects[i+1] if i < 2 else 0)
        assert update == loader.symbols["efLib_Cb_SetRotYAndTransition"]
        assert owner == (fighter if i else 0) and lifetime == 65
    print("Final Cutter: attached 5000-5002, separate from landing beam item 50")


def check_fighters(loader, files):
    cpu = loader.cpu
    raw = files["PlCo.dat"]
    base = ARCHIVE + 0x300000
    loader.heap = ARCHIVE + 0x400000
    cpu.mem_write(base, raw)
    loader.call("lbArchive_InitializeDAT", base - 0x1000, base, len(raw))
    common = base + 32 + word(raw, 32 + word(raw, 4) + 4*word(raw, 8))
    cpu.mem_write(loader.symbols["ftPartsTable"], bytes(cpu.mem_read(common + 16, 4)))
    for kind, name in enumerate(FIGHTERS):
        def entry(table):
            return struct.unpack("<II", cpu.mem_read(loader.symbols[table] + 8*kind, 8))

        path, symbol = entry("ftData_803C1F40")
        assert loader.string(path) == name
        raw = files[name]
        public = 32 + word(raw, 4) + 4*word(raw, 8)
        strings = public + 8*(word(raw, 12) + word(raw, 16))
        assert raw[strings + word(raw, public + 4):].split(b"\0", 1)[0].decode() == loader.string(symbol)
        root = word(raw, public)
        loader.load(raw)
        count = entry("ftData_Table_Unk0")[1]
        costumes = entry("CostumeListsForeachCharacter")[1]
        loader.call("vita_fighter_data", ARCHIVE, DATA + root, count, costumes, kind)
        items = ORIGINALS.get(name[2:4], ())
        if items:
            check(loader, raw, None, fighter_items=items)
        print("fighter", kind, name, *[item for item in items if item is not None])
        loader.call("release_vs_archive", ARCHIVE)


def check(loader, raw, bank, copy_name=None, fighter_items=None):
    src = raw[32:]
    size, count = struct.unpack_from(">II", raw, 4)
    data = loader.cpu.mem_read(DATA, size) if fighter_items else loader.load(raw)
    refs = {word(src, size + i * 4) for i in range(count)}
    if not fighter_items:
        for ref in refs:
            assert struct.unpack_from("<I", data, ref)[0] == DATA + word(src, ref), hex(ref)
    root = word(src, size + count * 4)

    def fields(pos, fmt):
        assert 0 <= pos <= size - struct.calcsize(">" + fmt)
        assert struct.unpack_from("<" + fmt, data, pos) == struct.unpack_from(">" + fmt, src, pos), hex(pos)

    def ptr(pos):
        if pos in refs:
            assert struct.unpack_from("<I", data, pos)[0] == DATA + word(src, pos), hex(pos)
            return word(src, pos)
        return None

    def chain(pos, step=0):
        while pos is not None:
            yield pos
            pos = ptr(pos + step)

    def tree(pos, child=0):
        for node in chain(pos, child + 4):
            yield node
            yield from tree(ptr(node + child), child)

    def animation(anim):
        if anim is None:
            return
        fields(anim, "2I")
        for track in chain(ptr(anim + 8)):
            fields(track + 4, "2I4B")
            start = ptr(track + 16)
            end = start + word(src, track + 4)
            assert end <= size and data[start:end] == src[start:end]

    def image(pos):
        fields(pos + 4, "2H4I")

    def palette(pos):
        if pos is not None:
            fields(pos + 4, "2IH")

    def materials(start):
        for node in tree(start):
            for mat in chain(ptr(node + 8)):
                animation(ptr(mat + 4))
                for texanim in chain(ptr(mat + 8)):
                    fields(texanim + 4, "I")
                    fields(texanim + 20, "2H")
                    animation(ptr(texanim + 8))
                    for j, inspect in enumerate((image, palette)):
                        length = struct.unpack_from(">H", src, texanim + 20 + 2*j)[0]
                        for i in range(length):
                            inspect(ptr(ptr(texanim + 12 + 4*j) + 4*i))

    def copy_model(start):
        joints = list(tree(start, 8))
        for joint in joints:
            fields(joint + 4, "I")
            fields(joint + 20, "9I")
            if joint + 56 in refs:
                fields(ptr(joint + 56), "12I")
            for draw in chain(ptr(joint + 16), 4):
                mat = ptr(draw + 8)
                fields(mat + 4, "I")
                fields(ptr(mat + 12) + 12, "2I")
                for poly in chain(ptr(draw + 12), 4):
                    fields(poly + 12, "2H")
                    vertex = ptr(poly + 8)
                    while True:
                        fields(vertex, "4I2BH")
                        if word(src, vertex) == 255:
                            break
                        vertex += 24
                for layer in chain(ptr(mat + 8), 4):
                    fields(layer + 8, "13I")
                    fields(layer + 64, "3I")
                    image(ptr(layer + 76))
                    palette(ptr(layer + 80))
                    if layer + 84 in refs:
                        lod = ptr(layer + 84)
                        fields(lod, "2I")
                        fields(lod + 12, "I")
        return len(joints)

    if fighter_items:
        def segment(pos, joints):
            assert copy_model(pos) == joints
            loader.call("vita_live_archive", DATA + pos)
            assert loader.cpu.reg_read(UC_ARM_REG_R0) == ARCHIVE

        table = ptr(root + 72)
        for slot, item in enumerate(fighter_items):
            if item is None:
                continue
            article = ptr(table + 4*slot)
            fields(ptr(article) + 4, "32I")
            model = ptr(article + 16)
            fields(model + 4, "2I")
            joint = ptr(model)
            if joint is not None:
                entry = loader.symbols["rigid_articles"] + 8*item
                assert struct.unpack("<2I", loader.cpu.mem_read(entry, 8)) == (ARCHIVE, DATA + joint), item
                copy_model(joint)
            attr = ptr(article + 4)
            if item in (62, 63):
                fields(attr, "21I")
                for offset in (84, 88, 92):
                    segment(ptr(attr + offset), 1)
            elif item == 102:
                fields(attr, "20I")
                assert ptr(attr + 80) == joint
                segment(joint, 1)
                segment(ptr(attr + 84), 2)
                materials(ptr(attr + 88))
            elif item == 96:
                fields(attr, "25I")
                for offset in range(100, 116, 4):
                    segment(ptr(attr + offset), 2)
                for offset in range(116, 176, 12):
                    for node in tree(ptr(ptr(attr + offset))):
                        fields(node + 16, "I")
                        animation(ptr(node + 8))
                    if offset < 152:
                        materials(ptr(ptr(attr + offset + 4)))
            elif item == 113:
                fields(attr, "9I")
                assert ptr(attr + 36) == ptr(attr + 40)
                segment(ptr(attr + 36), 1)
            elif item == 97:
                fields(attr, "25I")
                assert ptr(attr + 100) == ptr(attr + 104) == joint
                segment(joint, 1)
        return

    if copy_name in COSTUMES:
        joints = copy_model(root)
        anim = word(src, size + count * 4 + 8)
        assert joints == len(list(tree(anim)))
        materials(anim)
        return joints

    if copy_name:
        parts = copy_name in ("Dk", "Fc", "Gw", "Mt", "Pr")
        desc = root if parts else root + 4
        fields(desc, "I")
        rows = [ptr(ptr(desc + 4) + 4*i) for i in range(4)]
        if parts:
            fields(root + 8, "I")
            fields(ptr(ptr(root + 12)), f"{word(src, root + 8)}H")
            fields(root + 16, "I")
        if copy_name == "Gw":
            rows.append(ptr(root + 24))
            colors = ptr(root + 28)
            fields(colors, "I")
            assert data[colors+4:colors+12] == src[colors+4:colors+12]
        for row in rows:
            if row is None:
                continue
            fields(row, "I")
            for i in range(word(src, row)):
                group = ptr(row + 4) + 8*i
                fields(group, "I")
                if word(src, group):
                    start = ptr(group + 4)
                    end = start + word(src, group)
                    assert data[start:end] == src[start:end]
        dynamics = {"Cl": 20, "Lk": 20, "Pc": 20, "Pk": 20, "Sk": 20, "Fe": 16,
                    "Ms": 16, "Kp": 16, "Zd": 12, "Mt": 28, "Pr": 24}
        if copy_name in dynamics:
            dyn = ptr(root + dynamics[copy_name])
            fields(dyn, "I")
            for i in range(word(src, dyn)):
                bone = ptr(dyn + 4) + 24*i
                fields(bone, "I")
                fields(bone + 8, "4I")
                fields(ptr(bone + 4), f"{15 * word(src, bone + 8)}I")
        roots = [ptr(root + 20 if parts else root)]
        if copy_name in ("Ms", "Fe", "Pp", "Ys"):
            roots.append(ptr(root + (16 if copy_name == "Pp" else 12)))
        if copy_name == "Ys":
            for i in range(4):
                for node in tree(ptr(root + 16 + 4*i)):
                    fields(node + 16, "I")
                    animation(ptr(node + 8))
        for model in roots:
            copy_model(model)
        start, *items = ARTICLES.get(copy_name, (0,))
        for i, item in enumerate(items):
            article = ptr(root + start + i * 4)
            common = ptr(article)
            fields(common + 4, "32I")
            a, b = src[common:common+2]
            assert data[common] == (a >> 7) | ((a & 0x78) >> 2) | ((a & 7) << 5)
            assert data[common+1] == ((b >> 6) | ((b & 32) >> 3) | ((b & 16) >> 1) |
                                      ((b & 8) << 1) | ((b & 6) << 4) | ((b & 1) << 7))
            hurt = ptr(article + 8)
            if hurt is not None:
                fields(hurt, "I")
                fields(ptr(hurt + 4), f"{word(src, hurt) * 8}I")
            states = ptr(article + 12)
            n = COPY_STATES[item - 130]
            assert (states is not None) == bool(n)
            for state in range(n):
                pos = states + 16 * state
                for node in tree(ptr(pos)):
                    fields(node + 16, "I")
                    animation(ptr(node + 8))
                materials(ptr(pos + 4))
                for node in tree(ptr(pos + 8)):
                    for draw in chain(ptr(node + 8)):
                        for shape in chain(ptr(draw + 4)):
                            animation(ptr(shape + 4))
            model = ptr(article + 16)
            fields(model + 4, "2I")
            if model in refs:
                joint = ptr(model)
                copy_model(joint)
                entry = loader.symbols["rigid_articles"] + 8 * item
                assert struct.unpack("<2I", loader.cpu.mem_read(entry, 8)) == (ARCHIVE, DATA + joint), item
        return len(items)

    cmd, tex = ptr(root), ptr(root + 4)
    if cmd is not None:
        commands = word(src, cmd + 8)
        assert word(src, cmd) == (0x42 << 16) | bank
        fields(cmd, f"2H{commands + 2}I")
        starts = [cmd + delta for i in range(commands) if (delta := word(src, cmd + 12 + 4*i))]
        for pos, end in zip(starts, starts[1:] + [tex]):
            fields(pos, "4H13I")
            assert data[pos+60:end] == src[pos+60:end], hex(pos)
        groups = word(src, tex)
        fields(tex, f"{groups + 1}I")
        texture_slots = {}
        for i in range(groups):
            group = tex + word(src, tex + 4 + i * 4)
            fields(group, "5I2H")
            n, fmt, _, _, _, palettes, single = struct.unpack_from(">5I2H", src, group)
            extra = (1 if single else palettes or n) if fmt in (8, 9) else 0
            fields(group + 24, f"{n}I")
            if bank == 34 and not i:
                assert n == extra == 1 and fmt == 9
                delta = struct.unpack_from("<I", data, group + 28)[0]
                address = (DATA + tex + delta) & 0xffffffff
                source = loader.samus
                original = 32 + word(source, 36)
                first = original + word(source, original + 4)
                pixels = original + word(source, first + 24)
                lut = original + word(source, first + 28)
                copy = tex + word(src, group + 24)
                assert data[copy:copy+4096] == source[pixels:pixels+4096]
                assert loader.cpu.mem_read(address, 512) == source[lut:lut+512]
            elif extra:
                fields(group + 24 + 4 * n, f"{extra}I")
            for j in range(n + extra):
                slot = group + 24 + 4*j
                texture_slots[slot] = (address if bank == 34 and not i and j == n
                                       else DATA + tex + word(src, slot))
        loader.call("psInitDataBankLocate", DATA + cmd, DATA + tex, 0)
        for pos in starts:
            kind, = struct.unpack("<I", loader.cpu.mem_read(DATA + pos + 8, 4))
            assert kind == (word(src, pos + 8) & 0xf1ffffff) | 0x08000000, hex(pos)
        for base, start, length in ((cmd, 12, commands), (tex, 4, groups)):
            for i in range(length):
                slot = base + start + i * 4
                delta = word(src, slot)
                actual, = struct.unpack("<I", loader.cpu.mem_read(DATA + slot, 4))
                assert actual == (DATA + base + delta if delta else 0), hex(slot)
        for slot, expected in texture_slots.items():
            actual, = struct.unpack("<I", loader.cpu.mem_read(DATA + slot, 4))
            assert actual == expected, hex(slot)
    else:
        assert tex is None and bank in (6, 8, 10, 15, 20, 21, 33, 39, 48)

    offset = root + 8
    while offset + 4 in refs:
        fields(offset, "I")
        index = (offset - root - 8) // 20
        weighted = {(3, 3): 0, (3, 5): 1, (33, 0): 2}.get((bank, index))
        if weighted is not None:
            slot = loader.symbols["weighted_effects"] + 4 * weighted
            actual, = struct.unpack("<I", loader.cpu.mem_read(slot, 4))
            assert actual == DATA + ptr(offset + 4), (bank, index)
        for joint in tree(ptr(offset + 4), 8):
            fields(joint + 4, "I")
            fields(joint + 20, "9I")
            if joint + 56 in refs:
                fields(ptr(joint + 56), "12I")
            if word(src, joint + 4) & 0x4000:
                path = ptr(joint + 16)
                fields(path + 2, "HI")
                fields(path + 12, "I")
                kind, _, n = struct.unpack_from(">BBH", src, path)
                points = 3 * (n - 1) + 1 if kind == 1 else n + (2 if kind else 0)
                fields(ptr(path + 8), f"{points * 3}I")
                fields(ptr(path + 16), f"{n}I")
                if kind:
                    fields(ptr(path + 20), f"{(n - 1) * 5}I")
                continue
            for draw in chain(ptr(joint + 16), 4):
                mat = ptr(draw + 8)
                fields(mat + 4, "I")
                fields(ptr(mat + 12) + 12, "2I")
                for layer in chain(ptr(mat + 8), 4):
                    fields(layer + 8, "13I")
                    fields(layer + 64, "3I")
                    image(ptr(layer + 76))
                    palette(ptr(layer + 80))
                for poly in chain(ptr(draw + 12), 4):
                    fields(poly + 12, "2H")
                    if word(src, poly + 12) & 0x30000000 == 0x20000000:
                        slot = ptr(poly + 20)
                        while slot in refs:
                            envelope = ptr(slot)
                            while envelope in refs:
                                fields(envelope + 4, "I")
                                envelope += 8
                            slot += 4
                    vertex = ptr(poly + 8)
                    while True:
                        fields(vertex, "4I2BH")
                        if word(src, vertex) == 255:
                            break
                        vertex += 24
        for node in tree(ptr(offset + 8)):
            fields(node + 16, "I")
            animation(ptr(node + 8))
        materials(ptr(offset + 12))
        for node in tree(ptr(offset + 16)):
            for shape in chain(ptr(node + 8)):
                assert ptr(shape + 4) is None, "unexpected shape key stream"
        offset += 20
    return (offset - root - 8) // 20


if __name__ == "__main__":
    if not __debug__:
        sys.exit("Run with Python assertions enabled")
    with open(sys.argv[1], "rb") as binary, open(sys.argv[2], "rb") as disc:
        loader = Loader(ELFFile(binary))
        failures = 0
        files = dict(archives(disc))
        required = EXPECTED.keys() | COPIES | COSTUMES | set(FIGHTERS) | {"PlCo.dat"}
        missing = required - files.keys()
        if missing:
            sys.exit(f"Missing runtime archives: {sorted(missing)}")
        # The disc also contains EfKbPc, but Pichu uses Pikachu's bank 36.
        # Its embedded index 48 is assigned to Roy in the runtime table.
        unexpected = files.keys() - required - {"EfKbPc.dat"}
        if unexpected:
            sys.exit(f"Unclassified archives: {sorted(unexpected)}")
        loader.samus = files["EfSsData.dat"]
        assert sorted(i for row in ORIGINALS.values() for i in row if i is not None) == list(range(48, 130))
        assert sorted(i for row in ARTICLES.values() for i in row[1:]) == list(range(130, 158))
        loader.inventory(files)
        check_final_cutter(loader)
        check_fighters(loader, files)
        for name in [*EXPECTED, *sorted(COPIES), *sorted(COSTUMES)]:
            try:
                bank = EXPECTED.get(name)
                copy = name[6:8] if name in COPIES else name if name in COSTUMES else None
                print(bank if bank is not None else "copy", name, check(loader, files[name], bank, copy))
            except (ValueError, AssertionError) as error:
                print(name, "FAIL", error)
                failures += 1
        if not failures:
            raw = bytearray(files["EfKbSs.dat"])
            tex = 32 + word(raw, 36)
            first = tex + word(raw, tex + 4)
            raw[tex + word(raw, first + 24)] ^= 1
            try:
                loader.load(bytes(raw))
            except ValueError as error:
                if "Samus particle palette" not in str(error):
                    raise
            else:
                sys.exit("Accepted mismatched Samus texture for palette repair")
            print(f"PASS: {len(FIGHTERS)} fighters, 82 original and 28 copied articles, "
                  f"{len(EXPECTED)} banks, {len(COPIES)} copies, {len(COSTUMES)} costumes; "
                  "mismatched Samus texture rejected")
        sys.exit(bool(failures))
