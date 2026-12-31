"""Compile the pinned scene graph or a bounded test of its startup dependencies."""

import argparse
import os
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile

VITA = Path(__file__).resolve().parents[2]


def register_concat(body):
    # Delay all stores so either input can be the output without a scratch
    # matrix. Keep the pinned scalar expressions, including the zero adds.
    prefix = body[:body.index("    Mtx mTmp;")]
    checks = body[body.index("    ASSERTMSGLINE"):body.index("    if (ab == a || ab == b)")]
    calculations = body[body.index("    m[0][0] ="):body.index("    if (m == mTmp)")]
    stores = []
    for i in range(3):
        for j in range(4):
            lhs = f"m[{i}][{j}] ="
            if calculations.count(lhs) != 1:
                raise ValueError(f"unexpected C_MTXConcat output: {lhs}")
            calculations = calculations.replace(lhs, f"const f32 m{i}{j} =")
            stores.append(f"    ab[{i}][{j}] = m{i}{j};")
    return prefix + checks + calculations + "\n".join(stores) + "\n}"


def scalar_math(root, stadium_concat=False):
    mtx = root / "libs/dolphin/src/dolphin/mtx"
    parts = ["#include <dolphin.h>\n#include <math.h>\n#include <dolphin/mtx.h>"]
    transform = (mtx.parent / "gx/GXTransform.c").read_text(encoding="utf-8")
    start = transform.index("void GXProject(")
    parts.append(transform[start:transform.index("\n}", start) + 2])
    for unit, names in (
            ("mtx", "Identity Copy Concat Inverse InvXpose Transpose RotTrig RotAxisRad Scale Quat LookAt"),
            ("mtxvec", "MultVec MultVecSR"),
            ("vec", "Add Subtract Scale Normalize SquareMag Mag DotProduct CrossProduct")):
        source = (mtx / (unit + ".c")).read_text(encoding="utf-8")
        for name in names.split():
            symbol = ("C_VEC" if unit == "vec" else "C_MTX") + name
            body = re.search(rf"^(?:void|f32|u32) {symbol}\(.*?^}}", source, re.M | re.S)
            if not body:
                raise ValueError(symbol)
            parts.append(register_concat(body[0]) if stadium_concat and symbol == "C_MTXConcat" else body[0])
            if name != "LookAt":
                parts.append(f'extern __typeof__({symbol}) PS{symbol[2:]} __attribute__((alias("{symbol}")));')
        if unit == "mtx":
            start = source.index("void MTXLightPerspective(")
            parts.append(source[start:source.index("\n}", start) + 2])
            parts.append(source[source.index("void MTXRotRad("):source.index("void PSMTXRotTrig(")])
    parts.append("""
void PSMTXTrans(Mtx m, f32 x, f32 y, f32 z)
{
    PSMTXIdentity(m);
    m[0][3] = x;
    m[1][3] = y;
    m[2][3] = z;
}
""")
    (root / "scalar_math.c").write_text("\n".join(parts), encoding="utf-8")


def demo_preload_sources(root, stock_link=False):
    # Keep the original indices for the eight demo picks and the Home-Run
    # and Multi-Man character-select preloads. Never substitute a stage.
    gr = root / "src/melee/gr"
    ground = (gr / "ground.c").read_text(encoding="utf-8")
    start = ground.index("static StageData* stage_datas[111]")
    table = ground[start:ground.index("};", start) + 2]
    stages = ("grcastle", "grkongo", "grgreatbay", "grzebes", "grstory",
              "grizumi", "grcorneria", "grpstadium")
    if stock_link:
        stages = tuple(p.stem for p in sorted(gr.glob("*.c")) if p.stem != "ground"
                       and re.search(r"StageData \w+_StageData = \{", p.read_text(encoding="utf-8")))
    names = {"Ground_StageData": 0} if stock_link else {}
    for unit in stages:
        path = gr / f"{unit}.c"
        source = path.read_text(encoding="utf-8")
        match = re.search(r"StageData (\w+_StageData) = \{(.*?)\};", source, re.S)
        if not match or "&" + match[1] not in table:
            raise ValueError(f"missing stage descriptor: {unit}")
        fields = [field.strip() for field in match[2].split(",")]
        # The bounded demo needs only the first objects; gameplay keeps all rows.
        callbacks = re.search(rf"StageCallbacks {fields[1]}\[.*?\] = \{{(.*?)\n\}};", source, re.S)
        if not callbacks:
            raise ValueError(f"missing stage callbacks: {unit}")
        rows = re.findall(r"\{([^{}]*)\}", callbacks[1])
        flags = []
        for row in rows:
            values = re.sub(r"/\*.*?\*/|//[^\n]*", "", row, flags=re.S).strip().rstrip(",").split(",")
            flags.append(values[4].strip() if len(values) == 5 else "0")
        names[match[1]] = len(flags)
        if stock_link:
            if unit in ("grizumi", "grpstadium"):
                source = re.sub(r"GXGetTexBufferSize\((\w+), (\w+), 4, (?:0|'\\0'), 0\)",
                                r"(((\1 + 3) & ~3) * ((\2 + 3) & ~3) * 2)", source)
                path.write_text(source, encoding="utf-8")
            continue
        joints = (f".joints = {fields[11]}, .joint_count = {fields[12]},"
                  if unit in ("grcastle", "grgreatbay", "grpstadium", "grzebes") else "")
        source = (source[:match.start(2)] + f"""
    .grkind = {fields[0]}, .callbacks = {fields[1]}, .data1 = {fields[2]}, .on_init = {fields[3]},
    .on_touch_line = {fields[8]}, .on_check_shadow_render = {fields[9]},
    {joints}
""" + source[match.end(2):])
        # Keep the original creation order and complete callback rows for
        # loaded objects. Later objects still supply light selectors.
        init = source.index(f"void {fields[3]}(void)\n{{")
        end = source.index("\n}", init)
        first = re.search(r"\n    (gr\w+)\((\d+)\);", source[init:end])
        if not first:
            raise ValueError(f"missing first stage object: {unit}")
        loaded = {int(first[2])}
        stop = init + first.end()
        if unit == "grcastle":
            second = f"\n    {first[1]}(4);"
            if not source.startswith(second, stop):
                raise ValueError("unexpected Castle object order")
            loaded.add(4)
            loaded.update((5, 6, 7, 17, 18, 19, 20))
            stop += len(second)
        # Stadium lacks marker 0x94; let Ground select its original fallback.
        bounds = ""
        if unit != "grcorneria":
            if unit != "grpstadium":
                bounds += "\n    Ground_801C39C0();"
            bounds += "\n    Ground_801C3BB4();"
        if unit == "grpstadium":
            bounds += source[source.index("\n    mpLib_80057BC0(1);", stop):end]
        source = source[:stop] + bounds + source[end:]
        selectors = ",\n".join("    {" + rows[i] + "}" if i in loaded
                                else f"    {{ .x10.flags = {flag} }}" for i, flag in enumerate(flags))
        source = source.replace(callbacks[1], "\n" + selectors)
        # RGB565 allocations use complete 4x4 tiles.
        source = re.sub(r"GXGetTexBufferSize\((\w+), (\w+), 4, (?:0|'\\0'), 0\)",
                        r"(((\1 + 3) & ~3) * ((\2 + 3) & ~3) * 2)", source)
        path.write_text(source, encoding="utf-8")
    if stock_link and set(re.findall(r"&(\w+)", table)) != names.keys():
        raise ValueError("incomplete stage factory table")
    limits = re.sub(r"&(\w+)", lambda m: str(names.get(m[1], 0)), table)
    limits = limits.replace("StageData* stage_datas", "const u8 selector_counts").replace("NULL", "0")
    ground = ground.replace(table, limits + "\n" + re.sub(
        r"&(\w+)", lambda m: m[0] if m[1] in names else "NULL", table))
    ground = ground.replace("    if (stage_datas[arg0] == NULL) {\n        return;",
                            '    if ((unsigned)arg0 >= ARRAY_SIZE(stage_datas) || !stage_datas[arg0]) {\n'
                            '        OSPanic(__FILE__, __LINE__, "unlinked demo ground %d", arg0);')
    # Ground_801C28CC fills 35 weights starting at xA0, not a lone scalar.
    header = gr / "types.h"
    layout = header.read_text(encoding="utf-8")
    weights = "    s32 xA0;\n    u8 xA4_pad[0x12C - 0xA4];"
    if layout.count(weights) != 1 or ground.count("&stage_info.xA0") != 2:
        raise ValueError("unexpected stage weight layout")
    header.write_text(layout.replace(weights, "    s32 item_weights[35];"), encoding="utf-8")
    ground = ground.replace("&stage_info.xA0", "stage_info.item_weights")
    # PPC numbers bitfields from the high bit. Override entries are raw bytes.
    for field, mask in zip("abc", ("0x80", "0x40", "0x20")):
        ground = ground.replace(f"= arr[i].{field};", f"= (((u8*)&arr[i])[4] & {mask}) != 0;")
    (gr / "ground.c").write_text(ground, encoding="utf-8")
    fighters = [p.relative_to(root) for p in sorted((root / "src/melee/ft/kinds").rglob("*.c"))
                if "_Init_DatFilename[" in p.read_text(encoding="utf-8")]
    if stock_link:
        fighters.append(Path("src/melee/gr/grfzerocar.c"))
    return fighters + [Path("src/melee/gr") / f"{unit}.c" for unit in stages] + [Path("src/melee") / name for name in (
        "gr/ground.c", "gr/grdatfiles.c", "gr/grbigblue.c",
        "it/item.c", "it/iteffect.c", "it/it_3F14.c", "it/itspawn.c", "it/it_26B1.c",
        "gr/grdynamicattr.c", "gr/grmaterial.c", "gr/grdisplay.c", "gr/granime.c",
        "mp/mpisland.c", "lb/lbanim.c", "lb/lbcommand.c", "lb/lb_0219.c", "lb/lbshadow.c", "lb/lbvector.c",
        "gr/grinishie1.c", "gr/grvenom.c", "gr/grlib.c", "gr/grrcruise.c", "gr/gricemt.c",
        "gr/grhomerun.c", "gr/grkinokoroute.c",
        "mp/mplib.c", "ft/ftcpuattack.c",
        "ft/ftcmdscript.c", "ft/ft_3C61.c", "ft/ft_0892.c", "ft/kinds/ftCommon/ftCo_09F7.c",
        "ft/kinds/ftCommon/ftpickupitem.c", "it/ithitbox.c", "lb/lbcollision.c",
        "lb/lb_00CE.c", "pl/pltrick.c", "pl/plbonuslib.c", "gm/gm_17DB.c",
        "gm/gm_17E4.c", "gm/gm_17EB.c", "gm/gm_18A1.c", "ft/kinds/ftFox/ftfoxappeals.c",
        "pl/player.c", "pl/plstale.c", "pl/plbonus.c", "pl/plattack.c", "pl/pl_040D.c", "gm/gm_16A2.c",
        "ft/ftdata.c", "ft/fighter.c", "ft/ftCo_800C7CA0.c", "ft/ft_0C8C.c",
        "ft/kinds/ftCommon/ftCo_09F4.c", "ft/kinds/ftKirby/ftkirby.c",
        "ft/ftchangeparam.c", "ft/ftcommon.c", "ft/ftmotionstates.c", "ft/ft_081B.c",
        "ft/ftparts.c", "ft/ftanim.c", "ft/ftwalkcommon.c",
        "ft/ft_0C88.c", "ft/ft_0DF0.c", "ft/ft_084E.c", "ft/kinds/ftCommon/ftCo_Fall.c",
        "ft/kinds/ftCommon/ftCo_Bury.c", "ft/kinds/ftCommon/ftCo_Turn.c",
        "ft/kinds/ftCommon/ftCo_Dash.c", "ft/kinds/ftCommon/ftCo_KneeBend.c",
        "ft/kinds/ftCommon/ftCo_Jump.c",
        "ef/efasync.c", "lb/lbrefract.c", "lb/lb_00F9.c",
        "ef/efdata.c", "ef/eflib.c", "mp/mpcoll.c", "ft/ftdevice.c",
        "cm/camera.c", "ft/ftlib.c", "ft/ft_0877.c", "ft/kinds/ftCommon/ftCo_0A01.c")]


def bound_dispatch(root, direct, stock_link=False, classic=False, classic_smoke=False, one_player=False):
    gm = root / "src/melee/gm"
    if stock_link:
        # Compile the full port's dispatcher and update loop against the native HSD ABI.
        for unit in ("gm_1A3F.c", "gmscene.c"):
            shutil.copyfile(VITA.parents[1] / "src/melee/gm" / unit, gm / unit)
    # Only the test ELF slices off references beyond its stopping point.
    # Keep every kind in order, every initializer and the entire boot row.
    registry = gm / "gmscdata.c"
    text = registry.read_text(encoding="utf-8")
    start = text.index("static GameMode modes[]")
    rows = re.compile(r"    \{\n((?:        \w+,\n)+)    \},")
    css_modes = {
        "GM_VS": "gmvsmode", "GM_STAMINA_VS": "gmstamina",
        "GM_SUPER_SUDDEN_DEATH_VS": "gmsupersudden", "GM_GIANT_VS": "gmgiant",
        "GM_TINY_VS": "gmtiny", "GM_INVISIBLE_VS": "gminvisible",
        "GM_CAMERA_VS": "gmfixedcamera", "GM_SINGLE_BUTTON_VS": "gmsinglebutton",
        "GM_LIGHTNING_VS": "gmlightning", "GM_SLOMO_VS": "gmslomo",
        "GM_TRAINING": "gmtrainingmode", "GM_TARGET_TEST": "gmmultiman",
        "GM_HOME_RUN_CONTEST": "gmhomerun",
        "GM_10MAN_VS": "gmmultiman", "GM_100MAN_VS": "gmmultiman",
        "GM_3MIN_VS": "gmmultiman", "GM_15MIN_VS": "gmmultiman",
        "GM_ENDLESS_VS": "gmmultiman", "GM_CRUEL_VS": "gmmultiman",
        "GM_CLASSIC": "gmclassic", "GM_ADVENTURE": "gmadventure", "GM_ALLSTAR": "gmallstar",
    }
    if one_player:
        css_modes["GM_EVENT"] = "gmevent"
    direct_modes = ("GM_OPENING_MV", "GM_TITLE", "GM_MENU", *css_modes)
    if one_player:
        direct_modes += ("GM_ADVENTURE_GOVER", "GM_ALLSTAR_GOVER")
    if classic_smoke or one_player:
        direct_modes += ("GM_CLASSIC_GOVER", "GM_CHALLENGER_APPROACH")
    vs_modes = {mode for mode in css_modes if mode == "GM_VS" or mode.endswith("_VS")
                and css_modes[mode] != "gmmultiman"} if stock_link else {"GM_VS"}

    def project(match):
        fields = re.findall(r"(\w+),", match[1])
        if len(fields) == 6:
            if fields[1] == "GM_BOOT" or (direct and fields[1] in direct_modes):
                return match[0]
            return "    { %s, %s, .on_init = %s }," % (fields[0], fields[1], fields[4])
        if len(fields) != 5:
            raise ValueError(fields)
        if direct and fields[0] in ("GS_MOVIE_OPENING", "GS_TITLE", "GS_MENU", "GS_CSS", "GS_SSS"):
            return match[0]
        if classic and fields[0] == "GS_INTRO_EASY":
            return match[0]
        if one_player and (fields[0].startswith("GS_CUTSCENE_") or
                           fields[0] in ("GS_INTRO_NORMAL", "GS_GAMEOVER", "GS_COMING_SOON")):
            return match[0]
        if (classic_smoke or one_player) and fields[0] in ("GS_REGEND_TOYFALL", "GS_STAFFROLL",
                                           "GS_MOVIE_END", "GS_REGEND_CONGRATS",
                                           "GS_APPROACH", "GS_PRIZE_INTERFACE"):
            return match[0]
        if stock_link and fields[0] in ("GS_SUDDEN_DEATH", "GS_RESULTS", "GS_TRAINING"):
            return match[0]
        if direct and fields[0] == "GS_VS":
            if stock_link:
                return match[0]
            return "    { GS_VS, .on_enter = %s }," % fields[2]
        if fields[0] == "GS_MEMCARD":
            if direct:
                return match[0]
            return "    { GS_MEMCARD, .on_frame = %s, .on_enter = %s }," % (fields[1], fields[2])
        return "    { %s }," % fields[0]

    scenes, ns = rows.subn(project, text[:start])
    modes, nm = rows.subn(project, text[start:])
    if (nm != 46 or ns != 45 or "gm_Mode_Boot_States" not in modes or
            "gm_Scene_MemCard_OnEnter" not in scenes):
        raise ValueError(f"unexpected registry layout: {nm} modes, {ns} scenes")
    registry.write_text(scenes + modes, encoding="utf-8")
    dispatch = gm / "gm_1A3F.c"
    text = dispatch.read_text(encoding="utf-8")
    start = text.index("    gm_801A4D34(scene->on_frame, info);")
    end = text.index("\n}", start)
    if direct:
        for name in dict.fromkeys(css_modes.values()):
            path = gm / f"{name}.c"
            table = path.read_text(encoding="utf-8")
            starts = [m for m in re.finditer(r"GameModeState (gm_Mode_\w+_States)\[\] = \{", table)
                      if m[1] in modes]
            if len(starts) != list(css_modes.values()).count(name):
                raise ValueError(f"unexpected state tables in {name}")
            for match in reversed(starts):
                table_end = table.index("\n};", match.end())
                states = table[match.end():table_end]
                if one_player and name in ("gmadventure", "gmallstar", "gmevent"):
                    if "GS_CSS," not in states or "GS_VS," not in states:
                        raise ValueError(f"incomplete one-player state table in {name}")
                    continue
                # Regular matches set their initial state to 0x70, the last
                # row in those tables. Preserve that ID and its callbacks.
                css = [row for row in re.findall(r"^    \{\n.*?^    \},", states, re.M | re.S)
                       if "GS_CSS," in row]
                if len(css) != 1:
                    raise ValueError(f"unexpected CSS state in {name}")
                if classic and name == "gmclassic":
                    rows = re.findall(r"^    \{\n.*?^    \},", states, re.M | re.S)
                    if (len(rows) < 4 or "112," not in css[0] or any(
                            not row.startswith(f"    {{\n        {state},") or
                            ("gmClassic_801B3B40," not in row or "GS_VS," not in row
                             if state & 1 else "GS_INTRO_EASY," not in row)
                            for state, row in zip((0, 1, 8, 9), rows))):
                        raise ValueError("unexpected Classic opening states")
                    if classic_smoke or one_player:
                        rounds = rows[:22]
                        if len(rounds) != 22 or any(
                                not row.startswith(f"    {{\n        {8 * (i // 2) + i % 2},") or
                                ("GS_VS," if i % 2 else "GS_INTRO_EASY,") not in row
                                for i, row in enumerate(rounds)):
                            raise ValueError("unexpected Classic round table")
                        css = [*rounds, *css]
                    else:
                        css = [*rows[:3], rows[3].replace("gmClassic_801B3B40,", "gmClassic_801B3F18,"), *css]
                if stock_link and name in ("gmhomerun", "gmmultiman"):
                    if re.findall(r"\bGS_\w+,", states) != ["GS_CSS,", "GS_VS,"]:
                        raise ValueError(f"unexpected Stadium states in {name}")
                    continue
                if stock_link and name == "gmtrainingmode":
                    if re.findall(r"\bGS_\w+,", states) != ["GS_CSS,", "GS_SSS,", "GS_TRAINING,"]:
                        raise ValueError("unexpected training states")
                    continue
                if name in {css_modes[mode] for mode in vs_modes}:
                    rows = re.findall(r"^    \{\n.*?^    \},", states, re.M | re.S)
                    scenes = ["GS_CSS", "GS_SSS", "GS_VS"]
                    if stock_link and name != "gmstamina":
                        scenes.extend(("GS_SUDDEN_DEATH", "GS_RESULTS"))
                    # Stop before the challenger sequence, which has a second VS row.
                    css = rows[:len(scenes)]
                    if len(css) != len(scenes) or any(f"{kind}," not in row for kind, row in zip(scenes, css)):
                        raise ValueError(f"unexpected match states in {name}")
                    if not stock_link:
                        css[-1] = css[-1].replace("        onExitVs,", "        NULL,")
                table = table[:match.end()] + "\n" + "\n".join(css) + "\n    { -1 }," + table[table_end:]
            table = table.replace("extern UNK_T gmClassic_80470708[];", "extern CSSData gmClassic_80470708;")
            if name == "gmclassic":
                if classic:
                    table = table.replace("void gm_Mode_Classic_OnLoad(void)\n{", """void gm_Mode_Classic_OnLoad(void)
{
#ifdef VITA_CLASSIC_SMOKE
    *HSD_RandSeedPtr = 1;
#endif""")
                    table = table.replace("extern UNK_T gmClassic_8047086C;", "extern MatchExitInfo gmClassic_8047086C;")
                    table += """
#ifdef VITA_REGULAR_ENDING
#include <melee/pl/player.h>
void classic_next_opponents(unsigned round)
{
    extern char* ftData_803C23E4[Ft_Kind_Max];
    extern void classic_prefetch(const char*, const char*);
    if (round >= 10) return;
    gm_803DDEC8Struct* next = &gmClassic_803DDEC8.x00[round + 1];
    if (!next->xC || (next->x1 & 0x80)) return;
    const char* names[2] = {0};
    for (unsigned i = 0; i < 2; ++i) {
        unsigned kind = next->xC->x2.x02[i];
        if (kind >= ChKind_Max) continue;
        int fighter = Player_800325C8(kind, false);
        if ((unsigned) fighter < Ft_Kind_Max) names[i] = ftData_803C23E4[fighter];
    }
    classic_prefetch(names[0], names[1]);
}
#endif
"""
                    if classic_smoke:
                        table = table.replace("    gm_801B06B0(css, 0xB,", """    extern unsigned classic_round;
    temp_r31->x5 = classic_round - 1;
#ifdef VITA_CLASSIC_BENCHMARK
    temp_r31->cpu_level = 2;
#else
    if (temp_r31->x5 == 10) temp_r31->cpu_level = 2;
#endif
    gm_801B06B0(css, 0xB,""")
                    table = table.replace("extern UNK_T gmClassic_80472AF8;", "extern StartMeleeData gmClassic_80472AF8;")
                    # Round one has no previous result. The original reads the
                    # unused last byte of the preceding intro buffer.
                    table = table.replace("temp_r28 = gm_804908A0[idx_val];",
                                          "temp_r28 = idx_val >= 0 ? gm_804908A0[idx_val] : 0;")
                    # Losing a bonus is not a game over. Let the original exit
                    # handler account for the score and choose the next round.
                    begin = table.index("    if (exit_result != 0) {", table.index("void gmClassic_801B3B40("))
                    history_end = table.index("    if (gm_8017D7AC(", begin)
                    table = table[:begin] + """    bool victory = mei->match_end.outcome == OUTCOME_TEAM_ELIMINATION ||
        mei->match_end.outcome == OUTCOME_UNK_1P_HORDE_BATTLE_VICTORY;
#ifdef VITA_CLASSIC_SMOKE
    extern int classic_hand_phase(void);
    if (id == 81 && mei->match_end.outcome == OUTCOME_TERMINATED && classic_hand_phase() == 7)
        victory = true;
#endif
    if (entry->x1 != 0x80 && (!victory ||
         !mei->match_end.player_standings[0].stocks)) {
        gmClassic_801B3F18(arg0);
        return;
    }
    if (idx >= 0) gm_804908A0[idx] = exit_result != 0 ? 2 : 1;

""" + table[history_end:]
                # The original linker places the matchup data directly
                # after the complete state table. Use its symbol on ARM.
                table = table.replace("scene_data->matchups.", "gmClassic_803DDEC8.")
                table = table.replace("u8 gm_804908A0[112];", "")
                table = table.replace("gmClassicIntroData gmClassicIntroDataBuffer;",
                                      "static gmClassicRuntimeData gmClassicIntroDataBuffer;\n"
                                      "#define gm_804908A0 ((u8*) &gmClassicIntroDataBuffer.state)")
            path.write_text(table, encoding="utf-8")
        opening = gm / "gmopeningmode.c"
        table = opening.read_text(encoding="utf-8")
        third = table.index("    {\n        2,", table.index("GameModeState gm_Mode_Opening_States[]"))
        table = table[:third] + table[table.index("    { -1 },", third):]
        pick = table.index("        gm_801BF634(c, j);")
        table = table[:pick] + """        extern int demo_replay, demo_stage_override, demo_stock;
        if (demo_stock) {
            static const u8 roster[] = { CKind_Captain, CKind_Link, CKind_Koopa, CKind_Ness };
            j = roster[c];
        } else if (demo_replay) {
            static const u8 bay[] = { CKind_Donkey, CKind_Fox, CKind_Koopa, CKind_Link };
            static const u8 stadium[] = { CKind_Captain, CKind_Koopa, CKind_Link, CKind_Ness };
            j = demo_stage_override == St_Kind_GreatBay ? bay[c] : stadium[c];
        }
""" + table[pick:]
        select = table.index("    gm_801BF684(gm_801641CC((u8) count));")
        table = table[:select] + """    extern int demo_stage_override;
    if (demo_stage_override) {
        gm_801BF684(demo_stage_override);
    } else {
        gm_801BF684(gm_801641CC((u8) count));
        gm_GetRandomHistory()->stage_usage[count] += 1;
    }
""" + table[table.index("    gm_801BF6A8(HSD_Randi(4));", select):]
        opening.write_text('#include <melee/gr/forward.h>\n' + table, encoding="utf-8")
        movie = root / "src/melee/lb/lbmthp.c"
        cleanup = movie.read_text(encoding="utf-8")
        busy = cleanup.index("        MoviePlayer.unk_70 = 0;", cleanup.index("void lbMthp_8001F800(void)\n{"))
        movie.write_text(cleanup[:busy] + '        notice_movie_close();\n'
                         + cleanup[cleanup.index("        MoviePlayer.power = 0;", busy):], encoding="utf-8")
        start = text.index("    if (gmMainLib_8046B0F0.resetting) {", text.index("    lbMthp_8001F800();", start))
        text = text[:start] + """    if (gmMainLib_8046B0F0.resetting)
        OSPanic(__FILE__, __LINE__, "unexpected reset");
""" + text[end:]
        entry = gm / "gmopening.c"
        source = entry.read_text(encoding="utf-8")
        start = source.index("    gmTitle_801A1AC0();", source.index("void gm_Scene_Opening_OnEnter("))
        stop = source.index("\n}", start)
        frame = source.index("    if (lbLang_IsSettingUS()", stop)
        model = source.index("    if ((gm_804D67D8 != NULL)", frame)
        preload = source.index("    if (lbMthp_8001F604()", model)
        entry.write_text('#include "notice.h"\nstatic HSD_Archive* opening_title;\n' +
                         source[:start] + "    opening_title = " + source[start:stop].lstrip() + """
    HSD_SObj* sprite = temp_r3_3->hsd_obj;
    if (!sprite || sprite->gobj != temp_r3_3 || sprite->x34 != 640 ||
        sprite->x36 != 480 || sprite->x40 != 0x10)
        OSPanic(__FILE__, __LINE__, "opening sprite");
""" + source[stop:model] + """
    if (!manual_vs && gm_804D67EC == 0x3B6) {
        if (!gm_804D67D8 || !gm_804D67D8->hsd_obj || gm_804D67D4)
            OSPanic(__FILE__, __LINE__, "opening model pose");
        extern void test_title_pose(HSD_JObj*);
        test_title_pose(gm_804D67D8->hsd_obj);
    }
""" + source[model:preload] + """
    if (!manual_vs && lbMthp_8001F604() && !gm_804D67DC && gm_804D67D0) {
        extern void test_opening(HSD_Archive*);
        test_opening(opening_title);
    }
""" + source[preload:].replace("if (gm_804D67D0 && (gm_804D67EC == gm_804D67E4))",
                               "if (!manual_vs && gm_804D67D0 && (gm_804D67EC == gm_804D67E4))")
                      .replace("if (lbMthp_8001F604() != 0 &&", "if (!manual_vs && lbMthp_8001F604() != 0 &&")
                      .replace("        gm_PreloadTitleDemo();", """        gm_PreloadTitleDemo();
        extern void test_demo_preload(void);
        test_demo_preload();"""), encoding="utf-8")
        text = text.replace("    gm_801A4D34(scene->on_frame, info);", """    gm_801A4D34(scene->on_frame, info);
    extern int card_route;
    extern void test_scene(GameMode*, GameModeState*, GameScene*) __attribute__((noreturn));
    if (!card_route) test_scene(mode, state, scene);""")
    else:
        text = text[:start] + """    gm_801A4D34(scene->on_frame, info);
    extern void test_scene(GameMode*, GameModeState*, GameScene*) __attribute__((noreturn));
    test_scene(mode, state, scene);
""" + text[end:]
    text = text.replace("    mode = findMode(mode_kind);", """
    if (mode_kind != GM_BOOT) OSPanic(__FILE__, __LINE__, "unlinked game mode %d", mode_kind);
    mode = findMode(mode_kind);""")
    if direct:
        allowed = " && ".join(f"mode_kind != {mode}" for mode in direct_modes)
        text = text.replace("mode_kind != GM_BOOT)", f"mode_kind != GM_BOOT && {allowed})")
        # A truncated state table would otherwise silently wrap back to CSS.
        linked_modes = vs_modes | {mode for mode, unit in css_modes.items()
                                   if stock_link and unit in ("gmtrainingmode", "gmhomerun", "gmmultiman")}
        if classic:
            linked_modes.add("GM_CLASSIC")
        if one_player:
            linked_modes.update(("GM_ADVENTURE", "GM_ALLSTAR", "GM_EVENT"))
        unsupported = " && ".join(f"gm_GetCurrentGameMode() != {mode}" for mode in sorted(linked_modes))
        text = text.replace("            state->on_exit(state);", f"""            state->on_exit(state);
            if (state->info.scene_kind == GS_CSS && {unsupported} && !sm->pending_mode_change)
                OSPanic(__FILE__, __LINE__, "unlinked scene after character select");""")
    text = text.replace("            modes[i].on_init();", """            modes[i].on_init();
            extern unsigned test_init_count;
            ++test_init_count;""")
    if stock_link:
        text = '#include "notice.h"\n' + text.replace("    if (!gmMainLib_8046B0F0.resetting) {\n#if defined(TARGET_VITA)", """    if ((kind == GS_VS || kind == GS_SUDDEN_DEATH || kind == GS_TRAINING) && manual_vs) {
        extern void manual_vs_release(void);
        manual_vs_release();
    }
    if (!gmMainLib_8046B0F0.resetting) {
#if defined(TARGET_VITA)""")
        text = text.replace("    gm_801A4B88(info);", """    gm_801A4B88(info);
    int kind = info->scene_kind;
#ifdef VITA_TRACE_MATCH
    if (kind == GS_RESULTS && manual_vs) {
        extern void trace_results(void*);
        trace_results(info->enter_data);
    }
#endif
    if (kind == GS_RESULTS && !manual_vs) {
        extern void test_vs_results(void*) __attribute__((noreturn));
        test_vs_results(info->enter_data);
    }""")
    dispatch.write_text(text, encoding="utf-8")
    scene = gm / "gmscene.c"
    text = scene.read_text(encoding="utf-8")
    if stock_link:
        text = text.replace("    lb_8001CF18();", "    lbCardGame_InitScene();")
        # Drop only the legacy GX submission and its profiling; leave all update ticks intact.
        first = text.index("        GXInvalidateVtxCache();")
        after = text.index("        if (temp_r25->unk_4 != -2U)", first)
        text = text[:first] + """        GXInvalidateVtxCache();
        HSD_GObj_80390FC0();
        HSD_VICopyXFBAsync(HSD_RP_SCREEN);
""" + text[after:]
        text = text[:text.index("#ifdef TARGET_VITA", text.index("        HSD_PerfInitStat();", first))] + "    HSD_VIWaitXFBFlush();\n}\n"
    if not stock_link:
        start = text.index("    }\n    HSD_VIWaitXFBFlush();", text.index("void gm_801A4D34("))
        text = text[:start] + """        if (temp_r25->unk_0 != temp_r25->unk_8 || !temp_r25->unk_4)
            OSPanic(__FILE__, __LINE__, "unexpected frame counters");
        if (temp_r25->unk_4 == 272) {
            extern int test_ticks;
            test_ticks = temp_r25->unk_0;
            break;
        }
""" + text[start:]
        text = text.replace("    lbCardGame_InitScene();", """    lbCardGame_InitScene();
    extern void check_card_model(int);
    check_card_model(0);""")
    for call in ("gm_801A4970(&temp_r25->unk_10.db_input);", "db_CheckScreenshot();", "OSCheckActiveThreads();"):
        text = text.replace(call, 'OSPanic(__FILE__, __LINE__, "unexpected debug tick");')
    if stock_link:
        text = text.replace("    gm_80479D58.unk_C = 0;", """    gm_80479D58.unk_C = 0;
    extern bool test_vs_controller(void (*)(void));
    if ((info->scene_kind == GS_VS || info->scene_kind == GS_SUDDEN_DEATH || info->scene_kind == GS_TRAINING) &&
        !test_vs_controller(on_frame)) {
        if (!gm_80479D58.unk_C) OSPanic(__FILE__, __LINE__, "VS scene did not exit");
        return;
    }""")
    scene.write_text(text, encoding="utf-8")
    screenshot = root / "src/melee/db/dbscreenshot.c"
    text = screenshot.read_text(encoding="utf-8")
    start = text.index("        HSD_VIWaitXFBFlush();", text.index("void db_TakeScreenshotIfPending("))
    screenshot.write_text(text[:start] + '        OSPanic(__FILE__, __LINE__, "unexpected USB screenshot");\n' +
                          text[start:], encoding="utf-8")
    card = gm / "gmscmemcard.c"
    text = card.read_text(encoding="utf-8")
    if direct:
        # Keep the LB queue and its completion checks, yielding between polls
        # instead of spinning in lb_8001BC18 while Vita storage is busy.
        queue = root / "src/melee/lb/lbcardnew.c"
        tasks = queue.read_text(encoding="utf-8")
        begin = tasks.index("    if (result == LbCardResult_Busy)", tasks.index("int lb_8001BC18("))
        tasks = tasks[:begin] + tasks[tasks.index("    return result;", begin):]
        tasks = tasks.replace("        CARDUnmount(_p(chan));", """        int closed = CARDUnmount(_p(chan));
        if (closed != CARD_RESULT_READY && result == LbCardResult_Ready)
            result = convertSdkResult(closed);""")
        queue.write_text(tasks, encoding="utf-8")
        text = text.replace("""    case 6:
        if (!gm_801AF0D4()) {
            if (!lb_8001C8BC()) {""", """    case 6: {
        static int creating;
        if (creating || !gm_801AF0D4()) {
            extern void test_save_time(int, int);
            if (!creating) test_save_time(0, 0);
            int result = creating ? lbCardNew_CompleteNextTask() : lb_8001C8BC();
            creating = result == LbCardResult_Busy;
            if (creating) break;
            test_save_time(1, result);
            if (!result) {""")
        text = text.replace("    case 7:\n        if (!gm_801AF0D4()", "    }\n    case 7:\n        if (!gm_801AF0D4()")
        text = text.replace("    switch (enter_data.decision) {", """    extern void test_decision(int, int);
    test_decision(enter_data.decision, enter_data.unk1C);
    switch (enter_data.decision) {""")
    start = text.index("        if (HSD_PadCopyStatus->trigger", text.index("void gm_Scene_MemCard_OnFrame"))
    text = text[:start] + '        OSPanic(__FILE__, __LINE__, "unexpected card debug input");\n' + text[start:]
    result = "        gmMainLib_8015FA34(temp_r29);"
    if text.count(result) != 1:
        raise ValueError("card result check")
    check = ("        extern void test_load_result(int);\n        test_load_result(temp_r29);" if direct else
             """        if (temp_r29 != LbCardResult_NoFile)
            OSPanic(__FILE__, __LINE__, "unexpected card result %d", temp_r29);""")
    card.write_text(text.replace(result, result + "\n" + check), encoding="utf-8")
    with card.open("a", encoding="utf-8") as unit:
        unit.write("""
int test_card_update(void)
{
    return !enter_data.unk0.chan && enter_data.decision == tickDecision_5 &&
           enter_data.unk8.mode_id == GM_OPENING_MV && !gm_804D6870 && gm_804D6872 == 6;
}
""")
    game = root / "src/melee/lb/lbcardgame.c"
    # LB copies a complete fixed-width card directory field on create.
    game.write_text(game.read_text(encoding="utf-8").replace(
        "char filename[] =", "char filename[CARD_FILENAME_MAX] ="), encoding="utf-8")
    with game.open("a", encoding="utf-8") as unit:
        unit.write("""
int test_card_archives(void)
{
    return state.enable && state.icon_data && state.scene_data && state.jobj_translate_idx == 0;
}
""")
    for name, guard in (("hsd_392C", "        head = hsd_804D789C + 1;"),
                        ("hsd_3933", "        type = base[hsd_804D78B8].x0;")):
        path = root / f"src/sysdolphin/baselib/{name}.c"
        text = path.read_text(encoding="utf-8")
        start = text.index(guard)
        path.write_text(text[:start] + '        OSPanic(__FILE__, __LINE__, "unexpected host packet");\n' +
                        text[start:], encoding="utf-8")
    dvd = root / "src/melee/lb/lbdvd.c"
    text = dvd.read_text(encoding="utf-8")
    guards = []
    if direct:
        text += "\nconst PreloadCache* test_demo_cache(void) { return &preloadCache; }\n"
    else:
        guards.extend(("Stage_802251B4", "Player_80031CB0", "Player_80031D2C", "efAsync_OnLoad", "grDatFiles_801C5FC0"))
    for name in guards:
        text, n = re.subn(rf"\b{name}\([^;]*\);",
                          f'OSPanic(__FILE__, __LINE__, "unexpected cold preload: {name}");', text)
        if not n:
            raise ValueError(name)
    dvd.write_text(text, encoding="utf-8")
    path = root / "src/melee/if/textdraw.c"
    text = path.read_text(encoding="utf-8")
    path.write_text(text.replace("DevText_Draw(text);",
        'OSPanic(__FILE__, __LINE__, "unexpected debug text");'), encoding="utf-8")


def stock_sources(root):
    """Dependencies of the original fighter and item callback tables."""
    melee = Path("src/melee")
    for folder in ("it", "it/kinds", "ft", "ft/kinds/ftCommon", "ft/kinds/ftCaptain", "ft/kinds/ftLink",
                   "ft/kinds/ftMario", "ft/kinds/ftKoopa", "ft/kinds/ftMewtwo",
                   "ft/kinds/ftSamus", "ft/kinds/ftDonkey", "ft/kinds/ftDrMario", "ft/kinds/ftYoshi",
                   "ft/kinds/ftFox", "ft/kinds/ftFalco", "ft/kinds/ftPikachu", "ft/kinds/ftPichu",
                   "ft/kinds/ftCLink", "ft/kinds/ftMars", "ft/kinds/ftEmblem",
                   "ft/kinds/ftGanon", "ft/kinds/ftLuigi", "ft/kinds/ftGameWatch", "ft/kinds/ftNess",
                   "ft/kinds/ftKirby", "ft/kinds/ftPurin", "ft/kinds/ftPeach", "ft/kinds/ftZelda",
                   "ft/kinds/ftSeak", "ft/kinds/ftPopo", "ft/kinds/ftNana",
                   "ft/kinds/ftMasterHand", "ft/kinds/ftCrazyHand"):
        for path in sorted((root / melee / folder).glob("*.c")):
            yield path.relative_to(root)
    for folder, units in (
        ("db", "dbanim dbsound"), ("ef", "efalt efsync"),
        ("gm", "gm_180A gm_1879 gmresult gmresultplayer gm_1798 gm_17AD gm_17BA gmpause gmregclear"),
        ("gr", "grfigureget groldkongo grzakogenerator"),
        ("if", "if_2F6E if_2F72 if_2FD9 ifall ifcoget ifhazard ifmagnify ifnametag ifstatus ifstock iftime"),
        ("lb", "lb_0146 lb_020A lbgx lbbgflash"), ("sfx", "crowdsfx crowdsfx_1 sfx_unk"),
    ):
        for unit in units.split():
            yield melee / folder / f"{unit}.c"


def stock_callbacks(ft, adapt):
    gm = ft.parent / "gm"
    lb = ft.parent / "lb"
    # gmMainLib_8015D450 indexes all 25 target records before xB0.
    types = gm / "types.h"
    text = types.read_text(encoding="utf-8")
    records = "    s32 x4C[4];\n    u8 padding_x4C[0xB0 - 0x4C - 4 * 4];"
    if text.count(records) != 1:
        raise ValueError("unexpected target record layout")
    types.write_text(text.replace(records, "    s32 x4C[SELKIND_COUNT];"), encoding="utf-8")
    # Only the backdrop blur uses a GX framebuffer copy. Keep the original
    # clear controller, score animation, camera, input and exit state intact.
    adapt(gm / "gmregclear.c", [
        ("            p[8] = val;", """#if defined(VITA_CLASSIC_SMOKE) && !defined(VITA_CLASSIC_BENCHMARK)
            extern void classic_award(int, int, int);
            classic_award(i, idx, val);
#endif
            p[8] = val;"""),
        ("    state->xCC = arg1;", """    state->xCC = arg1;
#ifdef VITA_CLASSIC_SMOKE
    extern void classic_score(int, int, int, int, int, int);
    classic_score(state->xFC, state->xD0, state->xDC, state->xE8,
                  special_score, state->xF0);
#endif"""),
        ("s32 fn_801803FC(void* arg0)", """static void clear_draw(HSD_GObj* gobj, intptr_t pass)
{
    extern void stock_clear_draw(HSD_Archive*, HSD_GObj*, intptr_t);
    stock_clear_draw(lbl_80472D28.x48, gobj, pass);
}

s32 fn_801803FC(void* arg0)"""),
        ("GObj_SetupGXLink(gobj, HSD_GObj_JObjCallback, 0xBU, 0U);",
         "GObj_SetupGXLink(gobj, clear_draw, 0xBU, 0U);"),
        ("    lb_800121FC(&state->x30, 0x280, 0x1E0, GX_TF_RGB5A3, 0);",
         "    if (gm_GetStartMeleeRules()->x1_1 && coins != 0)",
         '    OSReport("GmRegClr: native backdrop blur unavailable\\n");\n\n')])
    # The original linker placed each record directly after its mode state.
    # GCC can reorder those objects, and a cast cannot extend their storage.
    homerun = gm / "gm_180A.c"
    text = homerun.read_text(encoding="utf-8")
    start = text.index("/// ::lbl_80472E48 followed by")
    end = text.index("void fn_80180C60(", start)
    layout = text[start:end]
    text = text[:start] + text[end:]
    objects = "static struct lbl_80472E48_t lbl_80472E48;\nstatic s32 lbl_80472EC8[4];"
    pointer = "(lbl_80472E48_with_ec8*) &lbl_80472E48"
    if text.count(objects) != 1 or text.count(pointer) != 3:
        raise ValueError("unexpected home run state")
    text = text.replace(objects, layout + "static lbl_80472E48_with_ec8 homerun;")
    text = text.replace(pointer, "&homerun").replace("lbl_80472E48.", "homerun.x0.")
    homerun.write_text(text.replace("lbl_80472EC8[0]", "homerun.x80[0]"), encoding="utf-8")
    adapt(gm / "gm_181A.c", [
        ("    /* 0x6BC */ RegClearRecordState record[0];", "typedef struct {\n    /* 0x00 */ u32 scores",
         """    RegClearRecordState record[1];
} lbl_80472ED8_t;
ASSERT_SIZE(lbl_80472ED8_t, 0x6D0);
typedef lbl_80472ED8_t RegClearRecordOverlay;

"""),
        ("RegClearRecordState lbl_80473594;", "#define lbl_80473594 (lbl_80472ED8.record[0])"),
        ("/// @todo Original addresses these fields relative to", "static inline u16 gm_80182578_GetTimeFromData",
         """void gm_80182554(int arg0, int arg1)
{
    RegClearRecordState* s = &lbl_80473594;
    s->xC = arg0;
    s->x8 = arg1;
    s->x0 = 0;
    s->x4 = 0;
    s->x2 = 0;
}

""")])
    adapt(gm / "gm_1884.c", [
        ("    data = M2C_BITWISE(u8*, gmTraining_ItemTable);\n", ""),
        ("    u8* data;\n", ""),
        ("(s32) * (s16*) &data[2]", "gmTraining_ItemTable[0].text_id")])
    adapt(ft / "ftdemo.c", [
        # The two retail loaders are identical; only the first converts native costume data.
        ("        if (!alloc_info->xC.b0) {\n            ftData_80085820(fp->kind, fp->costume_id);",
         "        Fighter_UnkUpdateCostumeJoint_800686E4(gobj);",
         "        ftData_80085820(fp->kind, fp->costume_id);\n"),
        ("    GObj_SetupGXLink(gobj, ftDrawCommon_80080E18, 5, 0);", "")])
    adapt(gm / "gmresult.c", [
        ("    un_802FF1B4();", "    menu_active = ResultsPanel;\n    un_802FF1B4();"),
        ("0x817C817C, 0x817C0000", "0x7C817C81, 0x00007C81"),
        ("u32 lbl_804D3FA0 = 0x817C0000;", "u32 lbl_804D3FA0 = 0x00007C81;"),
        ("u32 lbl_804D3FA4 = 0x817B0000;", "u32 lbl_804D3FA4 = 0x00007B81;"),
        ("0x817C8146, 0x817C0000", "0x46817C81, 0x00007C81"),
        ("        lbVector_WorldToScreen(lbl_8046DBE8.cobj,", "\n    }\n}",
         """        lb_8000B1CC(lbl_8046DBE8.player_data[0].jobjs[13], NULL, &sp18);
        notice_text_clip(lbl_8046DBE8.cobj, lbl_8046DBE8.player_data[0].stats_position, sp18);""")])
    adapt(gm / "gmresultplayer.c", [
        ("    for (; *i < 6; (*i)++) {", "    for (; *i < 4; (*i)++) {")])
    # Adjacent PowerPC globals are independent objects in the ARM link.
    camera = gm / "gm_1798.c"
    text = camera.read_text(encoding="utf-8")
    text = text.replace("    ResultsDisplayLayout* disp = (ResultsDisplayLayout*) &lbl_8046E1B0;\n", "")
    text = text.replace("disp->state.", "lbl_8046E3AC.").replace("disp->gobjs", "lbl_8046E38C")
    text = text.replace("disp->jobjs", "lbl_8046E39C").replace("disp->player_img", "lbl_8046E1B0.player_img")
    text = text.replace("    CameraKindData* data = (CameraKindData*) gmResultPlayerColors;\n", "")
    text = text.replace("&data->cobj_desc", "(HSD_CObjDesc*) &gmResultCameraDesc")
    text = text.replace("data->slot_off", "gmResultCharacterData.slot_off")
    text = text.replace(" *h / 2) * 2, 0, 0);", " *h / 2) * 2);")
    text = text.replace(" *h / 2) * 2), 0, 0);", " *h / 2) * 2));")
    for name, field in (("x_off", "x0[vi]"), ("y_off", "x0[4 + vi]"), ("z_scale", "x20[vi]")):
        text = text.replace(f"data->kind[kind_data].{name}[vi]", f"gmResultCharacterScaleData[kind_data].{field}")
    # Preserve packed signed halfword order in the original dimensions and offsets.
    text = re.sub(r"\*\(U32Pair\*\) (lbl_8046E3AC\.\w+) = (lbl_804D3F\w+);",
                  r"for (i = 0; i < 4; ++i) \1[i] = (i < 2 ? \2.lo : \2.hi) >> (i % 2 ? 0 : 16);", text)
    text = re.sub(r"(lbl_8046E3AC\.\w+\[i\]) = \(\(PackedS16x4\*\) (\w+)\)\[i\];",
                  r"for (int j = 0; j < 4; ++j) \1.h[j] = \2[i * 2 + j / 2] >> (j % 2 ? 0 : 16);", text)
    for slot in range(4):
        text = text.replace("        Camera_800313E0(gobj, 0);",
                            f"        results_winner(cobj, {slot});", 1)
    camera.write_text(text, encoding="utf-8")
    # The decomp declares the ftLib wrapper void. ARM LTO drops its result,
    # leaving the winner's portrait waiting on a nonzero fighter pointer.
    adapt(camera, [
        ("#include <melee/ft/ftdemo.h>", "#include <melee/ft/ftdemo.h>\n#include <melee/ft/ftanim.h>"),
        ("extern s32 ftLib_IsFramesRemaining(HSD_GObj*);", ""),
        ("ftLib_IsFramesRemaining(Player_GetEntity(arg2))", "ftAnim_IsFramesRemaining(Player_GetEntity(arg2))"),
        ("    HSD_SetEraseColor(color.r, color.g, color.b, color.a);", "    results_background(color);"),
        ("HSD_ImageDescCopyFromEFB(&imgs[slot], 0x140", "results_capture(slot, &imgs[slot], 0x140"),
        ("HSD_ImageDescCopyFromEFB(&imgs[slot], *x", "results_capture(slot, &imgs[slot], *x"),
        ("            HSD_CObjEraseScreen(cobj, 1, 0, 0);", "            fn_80179990_copy_efb_at(", ""),
        ("            HSD_CObjEraseScreen(cobj, 1, 1, 1);", "            HSD_CObjEndCurrent();", ""),
        ("                    HSD_CObjEraseScreen(cobj, 1, 0, 0);", "                    fn_80179990_copy_efb_at(", ""),
        ("                    HSD_CObjEraseScreen(cobj, 1, 1, 1);", "                    HSD_CObjEndCurrent();", ""),
        ("    GObj_SetupGXLinkMax(gobj, callbacks.funcs[arg0], 0);",
         "    gobj->render_cb = callbacks.funcs[arg0];"),
        ("        fn_8017A078(arg0);\n    }", "        fn_8017A078(arg0);\n    }\n    return gobj;"),
        ("    lb_800121FC(&imgs[slot], *w, *h, 5, 0);",
         "    imgs[slot] = (HSD_ImageDesc){ .width = *w, .height = *h, .format = GX_TF_RGB5A3 };"),
        ("    lbl_8046E1B0.shared_img.image_ptr = NULL;", "    lbl_8046E3AC.match_end =", "")])
    adapt(gm / "gm_1601.c", [
        ("    for (i = 0; i < 6; i++) {\n        if (arg1->team_standings[i].active != 0) {",
         "    for (i = 0; i < GM_MAX_TEAMS; i++) {\n        if (arg1->team_standings[i].active != 0) {")])
    adapt(lb / "lbdvd.c", [
        ("static inline void releaseEntry(PreloadEntry* entry)", """const char* vita_preload_symbol(void* ptr)
{
    for (unsigned i = 0; i < ARRAY_SIZE(preloadCache.entries); ++i) {
        PreloadEntry* entry = &preloadCache.entries[i];
        if (entry->load_state != 2 || !entry->archive || (entry->type != 2 && entry->type != 3))
            continue;
        HSD_Archive* a = entry->archive->addr;
        if ((uintptr_t)ptr - (uintptr_t)a->data < a->header.data_size && a->header.nb_public)
            return a->symbols + a->public_info[0].symbol;
    }
    return "not preloaded";
}

extern void release_vs_archive(HSD_Archive*);
static inline void releaseEntry(PreloadEntry* entry)"""),
        ("        lbHeap_80015CA8(entry->heap, entry->archive->addr);", """        release_vs_archive(entry->archive->addr);
        lbHeap_80015CA8(entry->heap, entry->archive->addr);"""),
        ("                if (preloadCache.entries[j].archive != NULL) {",
         "            } else if (cleanup_entry->state == 4)",
         "                releaseEntry(cleanup_entry);\n")])
    adapt(lb / "lbarchive.c", [
        ("    lbHeap_80015CA8(0, archive);", """    extern void release_vs_archive(HSD_Archive*);
    release_vs_archive(archive);
    lbHeap_80015CA8(0, archive);""")])
    # The built-in pad has no motor. Do not enqueue unconverted LbRb commands.
    adapt(lb / "lb_013B.c", [
        ("    HSD_PadRumbleAdd(arg0,", """#ifdef MANUAL_VS_HARDWARE
    return;
#endif
    HSD_PadRumbleAdd(arg0,""")])
    # Direct GXM draws the disc pause model, not a second GX display callback.
    adapt(gm / "gmpause.c", [
        ("void fn_801A0E34(HSD_GObj* arg0)", '#include "pause_buttons.h"\n\nvoid fn_801A0E34(HSD_GObj* arg0)'),
        ("    HSD_JObjAnimAll(lbl_80479B10.background);", "    HSD_JObjAnimAll(lbl_80479B10.background);\n    pause_buttons();"),
        ("    HSD_JObjAnimAll(jobj);", "    HSD_JObjAnimAll(jobj);\n    pause_buttons();"),
        ("    gobj = GObj_Create(0xEU, 2U, 0U);", "    jobj = HSD_JObjLoadJoint",
         """    if (!lbl_804D6700 || !scene) OSPanic(__FILE__, __LINE__, "missing GmPause scene");
"""),
        ("    HSD_GObjObject_80390A70(gobj,", "    gm_8016895C(", ""),
        ("    HSD_GObj_SetupProc(gobj, fn_801A0E34, 0U);", """    lbl_80479B10.slot = 99;
}

HSD_JObj* vita_pause_pose(HSD_Archive** archive)
{
    *archive = lbl_804D6700;
    fn_801A0E34(NULL);
    return lbl_80479B10.background;
}

void vita_pause_release(void)
{
    HSD_JObjUnref(lbl_80479B10.background);
    lbArchive_80016EFC(lbl_804D6700);
    lbl_804D6700 = NULL;
    lbl_80479B10 = (struct PauseData){0};""")])
    adapt(gm / "gmvs.c", [
        # The built-in pad also controls pause when every active slot is a CPU.
        ("            pauser = gm_DefaultVSGetPauser();", """            if (manual_vs) {
                pauser = (gm_GetButtonsTriggered(0) & PAD_BUTTON_START) ? 0 : -1;
            } else {
                pauser = gm_DefaultVSGetPauser();
            }"""),
        ("        no_contest_buttons = tmp_btns;", """        no_contest_buttons = manual_vs
            ? PAD_TRIGGER_L | PAD_TRIGGER_R | PAD_BUTTON_START : tmp_btns;"""),
        ("                gm_801A0FEC(pauser, var_r4);",
         "                if (manual_vs) gm_801A0FEC(pauser, var_r4);"),
        ("        gm_801A10FC(i);", "        if (manual_vs) gm_801A10FC(i);"),
        ("    gm_801A10FC(slot);", "    if (manual_vs) gm_801A10FC(slot);"),
        ("    ifStatus_802F665C(tmp->rules.x0_3);",
         "    if (manual_vs) ifStatus_802F665C(tmp->rules.x0_3);"),
        ("    ifAll_802F390C();", """    extern void native_match_interface(void);
    native_match_interface();""")])
    adapt(gm / "gm_17C0.c", [
        ("void fn_8017C0C8(void)\n{", """#ifdef VITA_CLASSIC_SMOKE
int classic_hand_phase(void) { return lbl_804706C0.x0; }
#endif
void fn_8017C0C8(void)
{""")])
    adapt(gm / "gmstaffroll.c", [
        ("void gm_Scene_StaffRoll_OnEnter(void* unused)", """#ifdef VITA_CLASSIC_SMOKE
int classic_staff_frame(void) { return gm_804D6814; }
#endif
void gm_Scene_StaffRoll_OnEnter(void* unused)"""),
        ("    efLib_Init();", "    menu_active = ResultsPanel;\n    efLib_Init();"),
        ("GObj_SetupGXLink(gobj, HSD_GObj_JObjCallback, 3, 0);",
         "GObj_SetupGXLink(gobj, results_effect, 3, 0);"),
        ("GObj_SetupGXLink(final_gobj, HSD_GObj_JObjCallback, gx_link, 0);",
         "GObj_SetupGXLink(final_gobj, classic_staff_draw, gx_link, 0);"),
        ("        HSD_SetEraseColor(gm_804D6838->color.r,", "        HSD_GObj_80390ED0(gobj, 7);",
         "        classic_staff_clear(gm_804D6838->color);\n"),
        ("        HSD_FogSet(NULL);", "        notice_fog(cobj, NULL);\n        classic_staff_text(cobj);"),
        ("            gobj = gobj->next_gx;\n        }\n        HSD_CObjEndCurrent();",
         "            gobj = gobj->next_gx;\n        }\n        classic_staff_text(NULL);\n        HSD_CObjEndCurrent();")])
    # The first camera feeds the GX history texture, not the screen. Keep
    # the fighter as a constraint target; the second camera draws the trophy.
    adapt(gm / "gmregtyfall.c", [
        ("    gm_804D6740 = 0x1E;", """    menu_active = ClassicPanel;
    gm_804D6740 = 0x1E;"""),
        ("        gm_804D6780 = 1;", "        HSD_CObjEndCurrent();", ""),
        ("        Camera_800313E0(gobj, 1);", "        HSD_CObjEndCurrent();", ""),
        ("    for (i = 0; i < 2; i++) {\n        gm_804808F8.x0[i][0].image_ptr", "\n}", ""),
        ("    for (i = 0; i < 2; i++) {\n        gm_80480964.x0[i][0].image_ptr", "\n}", ""),
        ("        HSD_Free(gm_80480964.x0[0][0].image_ptr);", "        gm_801A7B00();", ""),
        ("    initImages();", "")])
    for name in ("gmregtyfall", "gm_1A7A", "gmregenddisp"):
        path = gm / f"{name}.c"
        text = path.read_text(encoding="utf-8")
        if name != "gmregtyfall":
            text = '#include "notice.h"\n' + text
        path.write_text(text.replace("GObj_SetupGXLink(gobj, HSD_GObj_JObjCallback, 0xB, 0);",
                                     "GObj_SetupGXLink(gobj, results_effect, 0xB, 0);"),
                        encoding="utf-8")
    adapt(gm / "gmapproach.c", [
        ("    gm_801ADB04();", "    menu_active = ClassicPanel;\n    gm_801ADB04();"),
        ("GObj_SetupGXLink(gobj, HSD_GObj_JObjCallback, 0xB, 0);",
         "GObj_SetupGXLink(gobj, results_effect, 0xB, 0);")])
    adapt(gm.parent / "if/ifprize.c", [
        ("    setArchive();", "    menu_active = ClassicPanel;\n    setArchive();")])
    adapt(gm / "gm_1A9B.c", [
        ("    lbMthp8001FAA0(thpfile, 0x230, 0x1A0);", "\n    switch (gm_GetCurrentGameMode())",
         "    menu_active = ResultsPanel;\n    classic_still_load(thpfile);"),
        ("lbMthp8001F928,", "classic_still_draw,")])
    adapt(ft.parent / "lb/lbspdisplay.c", [
        ("        size_t buffer_size = GXGetTexBufferSize(\n"
         "            image_desc->width, image_desc->height, image_desc->format, 0, 0);",
         """        if (format != GX_TF_RGB565)
            OSPanic(__FILE__, __LINE__, "unsupported display capture format");
        size_t buffer_size = ((width + 3) & ~3) * ((height + 3) & ~3) * sizeof(u16);""")])
    adapt(ft.parent / "lb/lbbgflash.c", [
        ("void fn_8001FEC4(HSD_GObj* gobj, intptr_t code)\n{", "\n}",
         """void fn_8001FEC4(HSD_GObj* gobj, intptr_t code)
{
    BgFlashData* data = &lbl_80433658;
    if (data->state.active) return;
    if (menu_active != ResultsPanel || data->state.mode == 3 || data->state.mode == 4)
        OSPanic(__FILE__, __LINE__, "unlinked background flash draw");
    results_fade(data->xC);""")])
    # GCC can discard the AbsorbDesc stores when the collision reader uses ShieldDesc.
    guard = ft / "kinds/ftCommon/ftCo_Guard.c"
    text = guard.read_text(encoding="utf-8")
    if text.count("(ShieldDesc*)") != 5:
        raise ValueError("unexpected guard collision descriptors")
    text = text.replace("AbsorbDesc", "ShieldDesc").replace("(ShieldDesc*) ", "")
    for field, native in (("x0_bone_id", "bone"), ("x4_offset", "pos"), ("x10_size", "radius")):
        for op in (".", "->"):
            text = text.replace("absorb" + op + field, "absorb" + op + native)
    guard.write_text(text, encoding="utf-8")
    # Subaction words stay in disc order; HSD relocates only pointer operands.
    # Command_04 indexes past x8.ptr[1] and aliases a pointer as u32 on
    # PowerPC. Use the actual loop stack so ARM optimizations retain repeats.
    adapt(ft.parent / "lb/lbcommand.c", [
        ("    u32* ptr = (u32*) info;", "    NEXT_CMD(info);", """    unsigned top = info->loop_count;
    u32 remaining = (u32) info->event_return[top - 1] - 1;
    info->event_return[top - 1] = (union CmdUnion*) remaining;
    if (remaining) {
        info->x8.u = info->event_return[top - 2];
        return;
    }
""")])
    adapt(ft.parent / "lb/types.h", [
        ("union ColorOverlay_x8_t {", "#pragma scalar_storage_order big-endian\nunion ColorOverlay_x8_t {"),
        ("struct ColorOverlay {", "#pragma scalar_storage_order default\nstruct ColorOverlay {"),
        ("struct Command_00 {", "#pragma scalar_storage_order big-endian\nstruct Command_00 {"),
        ("union CmdUnion {", """union CmdUnion {
    u16 item_effect[2];
    s16 item_effect_vector[2];"""),
        ("struct CommandInfo {", "#pragma scalar_storage_order default\n"
         '_Static_assert(sizeof(union CmdUnion) == 4, "subaction word");\nstruct CommandInfo {')])
    # Packed animation and motion words must agree with their nested byte views.
    # In particular, Wait bit 23 enables Nana's delayed partner input.
    records = ("struct gmScriptEventDefault", "union Fighter_x594", "struct Fighter_x594_x0",
               "struct Fighter_x594_x0_x596_bits", "struct Fighter_x594_x0_1",
               "union MotionState_x8", "struct MotionState_x8_x0", "struct MotionState_x8_x0_x1",
               "union Struct2070", "struct Struct2070_x0")
    adapt(ft / "types.h", [
        (record + " {", record.replace(" ", ' __attribute__((scalar_storage_order("big-endian"))) ') + " {")
        for record in records])
    # Assign the numeric motion flags, not the little-endian bytes of the argument.
    adapt(ft / "ft_0892.c", [
        ("val = *(union Struct2070*) &arg1;", "val.x2070_int = arg1;")])
    adapt(ft.parent / "pl/pltrick.c", [
        (f"{dst} = *(union Struct2070*) &{src};", f"{dst}.x2070_int = {src};")
        for dst, src in (("prev_union", "prev2070_int"), ("ev", "x18d4_int"), ("ev", "arg1"))])
    # The matching build addresses the adjacent stack temporary via sp1C.
    adapt(ft / "ft_0899.c", [
        ("((volatile f32*) &sp1C)[-1] =", "line_len_sqrt ="),
        ("line_len = ((volatile f32*) &sp1C)[-1];", "line_len = line_len_sqrt;")])

    fighters = {0: ("Mario", "ftMr"), 1: ("Fox", "ftFx"), 2: ("Captain", "ftCa"), 3: ("Donkey", "ftDk"),
                4: ("Kirby", "ftKb"), 5: ("Koopa", "ftKp"), 6: ("Link", "ftLk"), 7: ("Seak", "ftSk"),
                8: ("Ness", "ftNs"), 9: ("Peach", "ftPe"), 10: ("Popo", "ftPp"), 11: ("Nana", "ftNn"),
                12: ("Pikachu", "ftPk"), 13: ("Samus", "ftSs"), 14: ("Yoshi", "ftYs"),
                15: ("Purin", "ftPr"), 16: ("Mewtwo", "ftMt"), 17: ("Luigi", "ftLg"),
                18: ("Mars", "ftMs"), 19: ("Zelda", "ftZd"),
                20: ("CLink", "ftCl"), 21: ("DrMario", "ftDr"), 22: ("Falco", "ftFc"),
                23: ("Pichu", "ftPc"), 24: ("GameWatch", "ftGw"), 25: ("Ganon", "ftGn"),
                26: ("Emblem", "ftFe"), 27: ("MasterH", "ftMh"), 28: ("CrezyH", "ftCh"),
                29: ("Boy", "ftBo"), 30: ("Girl", "ftGl"), 32: ("Sandbag", "ftSb")}

    def roster(match):
        entries = [v.strip() for v in match[2].rstrip().removesuffix(",").split(",")]
        if len(entries) != 33 or not all(re.fullmatch(r"\w+", v) for v in entries):
            raise ValueError(f"unexpected fighter registry: {match[1]}")
        rows = [f"    [Ft_Kind_{kind}] = {entries[i]}," for i, (kind, _) in fighters.items()]
        return "\n".join([match[1], *rows, "};"])

    path = ft / "ftdata.c"
    registry = (r"^((?:Event|HSD_GObjEvent|MotionState\*|Fighter_\w+Event|Fighter_MotionFileStringGetter)"
                r" \w+\[Ft_Kind_Max\] = \{)(.*?)^\};")
    text = re.sub(registry, roster, path.read_text(encoding="utf-8"), flags=re.M | re.S)
    for kind, prefix in fighters.values():
        # Wireframes use only common actions and have no private motion table.
        motions = "NULL" if kind in ("Boy", "Girl") else f"{prefix}_Init_MotionStateTable"
        if (f"[Ft_Kind_{kind}] = {motions}," not in text or
                f"[Ft_Kind_{kind}] = {prefix}_Init_OnLoad," not in text):
            raise ValueError(f"unexpected {kind} index")
    path.write_text(text, encoding="utf-8")

    it = ft.parent / "it"
    # Native rendering replaces GX submission, not the camera-dependent trophy selection.
    adapt(it / "kinds/itcoin.c", [
        ("void it_802F13B4(Item_GObj* gobj, intptr_t arg1)",
         "void vita_coin_visibility(Item_GObj* gobj)"),
        ("    it_8026EECC(gobj, arg1);", """}

void it_802F13B4(Item_GObj* gobj, intptr_t arg1)
{
    vita_coin_visibility(gobj);
    it_8026EECC(gobj, arg1);""")])
    spawn = "    case 0x4D0:\n        if (arg5 == 1) {\n            efSync_Spawn(ef_id, item_gobj, &sp68);"
    adapt(it / "iteffect.c", [(spawn, spawn + """
            extern void test_pill_burst(Item_GObj*, Vec3*);
            if (ef_id == 0x41C) test_pill_burst(item_gobj, &sp68);""")])
    tick = "    hsd_8039EE24(PTCL_SKIP_LINKNO_1 | PTCL_SKIP_LINKNO_2);"
    adapt(ft.parent / "ef/eflib.c", [(tick, tick + """
    extern void test_particle_tick(void);
    test_particle_tick();""")])
    # Item scripts share the fighter command word layout, not native halfwords.
    # Item effects use a ten-bit bone index and signed vector pairs. Raw
    # halfword casts bypass CmdUnion's disc byte order on ARM.
    adapt(it / "itanimlist.c", [
        ("    arg2 = ((u16*) cmd->x8.u)[0];", "    arg2 = cmd->x8.u->item_effect[0];"),
        ("    arg6 = (f32) ((u16*) cmd->x8.u)[1];", "    arg6 = cmd->x8.u->item_effect[1];"),
        ("    ef_id = ((u16*) cmd->x8.u)[0];", "    ef_id = cmd->x8.u->item_effect[0];"),
        *[(f"{field} = 0.003906f * ((s16*) cmd->x8.u)[{i % 2}];",
           f"{field} = 0.003906f * cmd->x8.u->item_effect_vector[{i % 2}];")
          for i, field in enumerate(("sp20.x", "sp20.y", "sp20.z", "sp14.x", "sp14.y", "sp14.z"))],
        ("    u32 val = ((u16*) cmd->x8.u)[1] & 0x1FFF;",
         "    u32 val = cmd->x8.u->set_hitbox_damage.value & 0x1FFF;"),
        ("    itAnimlistCmdUnk* ptr =", "    u32 arg1;",
         "    s32 opcode = cmd->x8.u->sound_effect_0.behavior;\n"),
        ("    cmd->x8.u = (union CmdUnion*) (ptr + 1);", "    ++cmd->x8.u;"),
        ("        arg1 = *(u32*) cmd->x8.u;", "        arg1 = cmd->x8.u->sound_effect_1.sfx_id;")])
    hit = "bool itSamusChargeshot_Logic108_DmgDealt(Item_GObj* arg0)\n{"
    adapt(it / "kinds/itsamuschargeshot.c", [(hit, hit + """
    extern void test_charge_hit(Item_GObj*);
    test_charge_hit(arg0);""")])
    adapt(it / "item.c", [
        ("    if (spawnItem->kind < It_Kind_Section_Common_Extended_End) {\n"
         "        // Common or item-related items\n        GObj_SetupGXLink",
         "    user_data = HSD_ObjAlloc(&item_alloc_data);", "")])
    # GXM owns submission. Keep the fighter's process list and class loaders.
    adapt(ft / "fighter.c", [
        ("    GObj_SetupGXLink(gobj, &ftDrawCommon_80080E18, 5U, 0U);", ""),
        ("                SET_STICKS(fp->input.lstick[0].x, fp->input.lstick[0].y,\n"
         "                           ftCo_GetCpuLStickX(fp), ftCo_GetCpuLStickY(fp));",
         """                extern void test_vs_special_input(Fighter*);
                test_vs_special_input(fp);
                SET_STICKS(fp->input.lstick[0].x, fp->input.lstick[0].y,
                           ftCo_GetCpuLStickX(fp), ftCo_GetCpuLStickY(fp));"""),
        ("                fp->input.held_buttons[0] = ftCo_GetCpuButtons(fp);", """                fp->input.held_buttons[0] = ftCo_GetCpuButtons(fp);
                extern int shield_input;
                if (shield_input) {
                    fp->input.lstick[0].x = fp->input.lstick[0].y = 0;
                    fp->input.cstick[0].x = fp->input.cstick[0].y = 0;
                    fp->input.triggers[0] = fp->player_idx == 0 && shield_input < 3 ? 1 : 0;
                    fp->input.held_buttons[0] = 0;
                }"""),
        ("                pl_8003E058(fp->x19BC_shieldDamageTaken3, fp->x221F_b6,",
         """                extern void shield_attack_break(Fighter*);
                shield_attack_break(fp);
                pl_8003E058(fp->x19BC_shieldDamageTaken3, fp->x221F_b6,"""),
        ("            if (bool3) {\n                ftCo_80098B20(gobj);", """            if (bool3) {
                extern void shield_impact(Fighter*);
                extern int shield_input;
                if (shield_input) shield_impact(fp);
                ftCo_80098B20(gobj);""")])
    adapt(ft / "ftparts.c", [("    HSD_POBJ_INFO(&ftPObj)->setup_mtx = ftParts_PObjSetupMtx;", "")])
    adapt(ft / "ftmaterial.c", [("    ftMObj.setup = (HSD_MObjSetupFunc) (Event) ftMaterial_800BF2B8;", "")])
    adapt(it / "itmaterial.c", [("    it_mobj.setup = (it_MObjSetupFunc) fn_80277D8C;", "")])


def direct_notice(root, main, stock_link=False, hardware=False, one_player=False):
    """Keep the original scheduler, camera traversal, Z lists and SIS layout."""
    base = root / "src/sysdolphin/baselib"
    gm = root / "src/melee/gm"

    def section(text, first, after, replacement):
        start = text.index(first)
        return text[:start] + replacement + text[text.index(after, start):]

    def adapt(path, edits):
        text = path.read_text(encoding="utf-8")
        for edit in edits:
            if len(edit) == 3:
                text = section(text, *edit)
            else:
                if text.count(edit[0]) != 1:
                    raise ValueError((path, edit[0]))
                text = text.replace(*edit)
        path.write_text('#include "notice.h"\n' + text, encoding="utf-8")

    main = section(main, "    HSD_SetInitParameter(HSD_INIT_XFB", "    HSD_SetInitParameter(HSD_INIT_HEAP", "")
    main = section(main, "    HSD_AllocateXFB(", "    *HSD_RandSeedPtr", "    HSD_InitComponent();\n")
    main = section(main, "    HSD_VISetUserPostRetraceCallback", "    lbMemory_8001564C",
                   "    VISetPostRetraceCallback(&gmMain_8015FDA0);\n")
    # The handheld has no selectable component-video cable or fog state.
    adapt(gm / "gm_1A3F.c", [("VIGetDTVStatus() != 0", "NoticeDisplayModes > 1")])
    adapt(gm / "gmcameramode.c", [("GXGetTexBufferSize(640, 480, 4, 0, 0)", "640 * 480 * sizeof(u16)")])
    if stock_link:
        match_hud(root, adapt)
    # Moving stages may not have registered their spawn joints yet.
    adapt(gm / "gmvs.c", [
        ("    fn_8016DCC0(arg0);", """    extern void demo_rules(StartMeleeData*);
    demo_rules(arg0);
    fn_8016DCC0(arg0);"""),
        ("    Player_80036DA4();", """    Player_80036DA4();
    extern bool test_demo_spawn_ready(void);
    if (!manual_vs && !test_demo_spawn_ready()) return;"""),
        ("                Player_80031AD0(i);", """                if (!manual_vs) {
                    extern void test_demo_spawn(int, int);
                    test_demo_spawn(i, controller.state.fighters[i].spawn_point);
                }
                Player_80031AD0(i);"""),
        ("    fn_8016E2BC();", """    fn_8016E2BC();
#ifdef STOCK_CALLBACKS
    if (!manual_vs) {
    sfx_setupCrowdSFX();
    lbBgFlash_Init(0xFF);
    extern bool test_vs_handoff(void);
    if (test_vs_handoff()) {
        extern void native_match_interface(void);
        native_match_interface();
        return;
    }
#endif
    extern void test_demo_entry(StartMeleeData*) __attribute__((noreturn));
    test_demo_entry(arg0);
#ifdef STOCK_CALLBACKS
    }
#endif""")])
    ft = root / "src/melee/ft"
    # Rev 2 gm_80168B34 keeps ckind in r3 on the default path before adding 30 * costume.
    adapt(gm / "gm_1601.c", [
        ("    int base;\n    if (ckind == CKind_GKoops)", "    int base = ckind;\n    if (ckind == CKind_GKoops)")])
    if stock_link:
        stock_callbacks(ft, adapt)
        # Explicit fallthrough results from the full port (fe6d8ef6).
        adapt(root / "src/melee/gr/grcorneria.c", [
            ("        HSD_GObjGXLink_80390908(new_gobj, 3, 0);\n    }\n}",
             "        HSD_GObjGXLink_80390908(new_gobj, 3, 0);\n    }\n    return NULL;\n}")])
        adapt(root / "src/melee/gr/gricemt.c", [
            # Use the same detached-model conversion and registration as the car loaders.
            ("        void* jobj_desc;\n", ""),
            ("        UnkArchiveStruct* archive;\n\n        archive = grDatFiles_GetArchive();\n"
             "        jobj_desc = archive->unk4->unk8[7].joint;", ""),
            ("            block_jobj = HSD_JObjLoadJoint(jobj_desc);",
             "            block_jobj = Ground_801C13D0(7, 0);"),
            ("        HSD_JObjAddTranslationY(jobj2, y);\n    }\n}",
             "        HSD_JObjAddTranslationY(jobj2, y);\n    }\n    return y;\n}")])
    else:
        demo_poses(ft, adapt, section)
    adapt(ft / "ftcmdscript.c", [
        ("    data->command_duration--;", """    extern unsigned demo_script_ticks[4];
    if (fp->player_idx < 4) ++demo_script_ticks[fp->player_idx];
    data->command_duration--;""")])
    direct_assets(root, base, gm, adapt, stock_link, hardware, one_player)
    return main


def demo_poses(ft, adapt, section):
    # Keep clip IDs and flags without pulling in item and presentation callbacks.
    states = ft / "ftmotionstates.c"
    text = states.read_text(encoding="utf-8")
    start = text.index("MotionState ftData_MotionStateList[ftCo_MS_Count] = {")
    rows = []
    for name in ("Fall", "Landing", "Wait", "WalkSlow", "WalkMiddle", "WalkFast",
                 "Turn", "Dash", "KneeBend", "JumpF", "JumpB"):
        offset = text.index(f"        // ftCo_MS_{name} = ", start)
        fields = text[offset:text.index("    },", offset)].splitlines()[1:]
        callback = "Walk" if name.startswith("Walk") else "Jump" if name.startswith("Jump") else name
        if len(fields) != 8 or fields[5].strip() != f"ftCo_{callback}_Phys,":
            raise ValueError(f"unexpected {name} motion state")
        rows.extend([f"    [ftCo_MS_{name}] = {{", *fields[:3]])
        if callback in ("Fall", "Turn", "Dash", "KneeBend", "Jump"):
            rows.append(f"        .phys_cb = ftCo_{callback}_Phys,")
        rows.append("    },")
    text = text[:start] + section(text[start:], "\n    {", "\n};", "\n" + "\n".join(rows))
    states.write_text(text, encoding="utf-8")
    # Route only these movement entries to the guest's interpolation skeleton.
    common = ft / "kinds/ftCommon"
    def pose(motion, after="\n}"):
        return (f"    Fighter_ChangeMotionState(gobj, {motion},", after,
                "    extern void bind_demo_pose(Fighter*, FtMotionId);\n"
                f"    bind_demo_pose(GET_FIGHTER(gobj), {motion});")

    adapt(common / "ftCo_Turn.c", [
        pose("msid"), pose("ftCo_MS_Turn"),
        ("    if (fp->mv.co.turn.just_turned) {", "    fn_800C9C2C(gobj);", "")])
    adapt(common / "ftCo_Dash.c", [
        pose("ftCo_MS_Dash", "\n    fp->active_timer.lstick.x"),
        ("        ft_PlaySFX(fp, 0x118, 0x7F, 0x40);",
         '        OSPanic(__FILE__, __LINE__, "unlinked dash modifier");')])
    adapt(common / "ftCo_KneeBend.c", [pose("ftCo_MS_KneeBend")])
    adapt(common / "ftCo_Jump.c", [
        pose("msid", "\n    ftCo_800CB110(gobj, true, 1.0F);"),
        ("    ftCo_800CB110(gobj, true, 1.0F);", "    ftCo_800CB110(gobj, false, 1.0F);"),
        ("    if (arg1) {\n        ft_800881D8(", "\n}",
         '    if (arg1) OSPanic(__FILE__, __LINE__, "unlinked jump sound");')])
    # Floor scans need collision history, not the bone-backed collision box.
    adapt(ft / "ft_081B.c", [
        ("    coll->x34_flags.b1234 = 1;\n    bones = fp->parts;", "\n}",
         "    coll->x34_flags.b1234 = 1;")])
    adapt(ft / "kinds/ftCommon/ftCo_0A01.c", [
        ("            ftPp_SpecialLw_Enter(fp->gobj);",
         '            OSPanic(__FILE__, __LINE__, "unlinked partner special");')])
    # Load the interpolation skeleton without the display model or effects.
    # Do not queue draws or unload resources that were never constructed.
    adapt(ft / "fighter.c", [
        ("    GObj_SetupGXLink(gobj, &ftDrawCommon_80080E18, 5U, 0U);", ""),
        ("    fp->x20_actionStateList = ftData_CharacterStateTables[fp->kind];",
         "    fp->x20_actionStateList = NULL;"),
        ("    efAsync_LoadSync(ftData_UnkBytePerCharacter[fp->kind]);", ""),
        ("    Fighter_UnkUpdateCostumeJoint_800686E4(gobj);",
         "    fp->x108_costume_joint = CostumeListsForeachCharacter[fp->kind].costume_list[fp->costume_id].joint;"),
        ("    ftParts_SetupParts(gobj);", "\n}",
         "    ftAnim_8006FE48(gobj);\n    return gobj;"),
        ("    int kind = fp->kind;\n\n    if (ftData_OnUserDataRemove[kind])",
         "    HSD_JObjRemoveAll(fp->x8AC_animSkeleton);", ""),
        ("    HSD_JObjUnref(fp->x2184);", ""),
        ("    HSD_LObjRemoveAll(fp->x588);", ""),
        ("    HSD_ObjFree(&fighter_x2040_alloc_data, fp->x203C.data);", ""),
        ("        if (!fp->x2219_b5) {\n            if (fp->x1980) {",
         "            if (fp->input_cb) {", "        if (!fp->x2219_b5) {\n"),
        ("        if (fp->x2222_b6 && !fp->x2222_b7) {",
         "            // fp@r31.position@0xB0.xyz += selfVel + pAtkShieldKB",
         """        if (fp->x2222_b6 && !fp->x2222_b7)
            OSPanic(__FILE__, __LINE__, "unexpected animation displacement");
        {
"""),
        ("        // accumulate wind hazards into the windOffset vector", "\n}",
         "    }")])


def match_hud(root, adapt):
    interface = root / "src/melee/if"
    # Keep the original layout, camera and HUD processes. The interface archive
    # has already been loaded by native_match_interface.
    adapt(interface / "ifall.c", [
        ("    loadScene(&scene);",
         '    lbArchive_LoadSections(*ifAll_GetArchive(), &scene, "ScInfDmg_scene_data", 0);')])
    adapt(interface / "ifmagnify.c", [
        ("            HSD_SetEraseColor(result.r", "            HSD_CObjEndCurrent();",
         """            extern void stock_magnify(int, HSD_CObj*, HSD_GObj*, HSD_ImageDesc*, GXColor);
            stock_magnify(i, cobj, fighter_gobj, player->idesc, result);
"""),
        ("        player->idesc->image_ptr = HSD_MemAlloc(", "        child->u.dobj->next->mobj->tobj->imagedesc",
         "        // Native magnifier targets are keyed by the per-player descriptor.\n")])
    adapt(interface / "ifcoget.c", [
        ("void un_802FEFAC(void)", """static void coin_draw(HSD_GObj* gobj, intptr_t pass)
{
    extern void stock_coin_draw(HSD_Archive*, HSD_GObj*, intptr_t);
    if (menu_active) HSD_GObj_JObjCallback(gobj, pass);
    else stock_coin_draw(un_804D6DA0, gobj, pass);
}

void un_802FEFAC(void)"""),
        ("GObj_SetupGXLink(gobj_ui, HSD_GObj_JObjCallback,", "GObj_SetupGXLink(gobj_ui, coin_draw,")])
    for name in ("ifstatus", "ifstock", "if_2F72", "if_2F6E", "if_2FD9", "iftime",
                 "ifnametag", "ifmagnify", "ifhazard"):
        path = interface / f"{name}.c"
        text = path.read_text(encoding="utf-8")
        if "HSD_GObj_JObjCallback" not in text:
            raise ValueError(f"missing HUD submission: {name}")
        text = text.replace("HSD_GObj_JObjCallback", "stock_hud_draw")
        path.write_text('#include "notice.h"\nextern void stock_hud_draw(HSD_GObj*, intptr_t);\n' +
                        text, encoding="utf-8")
    adapt(interface / "if_2F72.c", [
        ("                lbAudioAx_800237A8(entry->x24, 127, 64);",
         """#ifdef VITA_CLASSIC_SMOKE
                extern void classic_failure(int, int);
                int voice = lbAudioAx_800237A8(entry->x24, 127, 64);
                if (entry->x24 == 0x148) classic_failure((int) frame, voice);
#else
                lbAudioAx_800237A8(entry->x24, 127, 64);
#endif"""),
        ("    if (!status->players[slot].flags.hide_all_digits) {",
         """    if (slot < 0) {
        for (slot = 0; slot < 6 && scinfstc_models.slots[slot].gobj2 != gobj; ++slot) {}
        if (slot == 6) OSPanic(__FILE__, __LINE__, "unowned score popup");
    }
    if (!status->players[slot].flags.hide_all_digits) {""")])
    adapt(interface / "iftime.c", [
        ("            x->match_timer = NULL;", "            x->match_timer = NULL;\n            return;")])


def venom_tables(path, adapt):
    # MWCC placed several independent tables after grVe_803E5348. Vita LTO
    # moves the zeroed group array to BSS and reorders the remaining data.
    adapt(path, [
        ("    grVe_Data* base = &grVe_803E5348;", "    gobj = Ground_GetStageGObj(gobj_id);",
         "    StageCallbacks* callbacks = &grVe_StageCallbacks[gobj_id];\n\n"),
        ("base[base[gp->u.venom.xC8 + 14] + 170]",
         "grVe_803E5530[48 + grVe_803E5380[gp->u.venom.xC8]]"),
        ("base[base[gp->u.venom.xC8 + 11] + 0x7A]",
         "grVe_803E5530[grVe_803E5348.arwing.arwing_type[gp->u.venom.xC8]]"),
        ("/// @todo VenomSpawnData", "void grVenom_802052E0(",
         """static Vec3 venom_spawn_offset(int slot)
{
    Vec3 offset;
    int type = grVe_803E5348.arwing.arwing_type[slot];
    HSD_ASSERT(0, type >= 0 && type < 12);
    __builtin_memcpy(&offset, &grVe_803E5530[12 + 3 * type], sizeof(offset));
    return offset;
}

"""),
        ("    u8* new_var2;", "    if (gobj != NULL) {",
         "    Vec3 jobj_pos;\n    Ground* gp;\n    HSD_JObj* jobj;\n\n"),
        ("        new_var = spawn_table;", "        pos->x = jobj_pos.x",
         "        Vec3 offset = venom_spawn_offset(gp->u.venom.xC8);\n"),
        ("                    VenomSpawnData* spawn_data =\n                        (VenomSpawnData*)",
         "                    sp94.x = sp64.x",
         "                    Vec3 offset = venom_spawn_offset(other_gp->u.venom.xC8);\n"),
        ("                        VenomSpawnData* spawn_data =\n                            (VenomSpawnData*)",
         "                        sp94.x = sp50.x",
         "                        Vec3 offset = venom_spawn_offset(far_other_gp->u.venom.xC8);\n"),
        ("typedef struct grVe_AnimData {", "static inline s32 getFireKind(", ""),
        ("base[GET_GROUND(gobj)->u.venom.xC8 + 14]", "grVe_803E5380[GET_GROUND(gobj)->u.venom.xC8]"),
        ("entry[14] == 4", "grVe_803E5380[gp->u.venom.xC8] == 4"),
        ("                        grVe_AnimData* anim_data =", "                        grAnime_801C8098(gobj, anim_id,",
         """                        s32 idx0 = grVe_803E5380[gp->u.venom.xC8];
                        s32 anim_arg = grVe_803E5644[gp->u.venom.xF4 * 2 + fire_kind];
                        s32 anim_id = grVe_803E56A0[idx0];
"""),
    ])
    text = path.read_text(encoding="utf-8")
    for old, new, count in (
        ("spawn_data->", "offset.", 9),
        ("base[gp->u.venom.xC8 + 14]", "grVe_803E5380[gp->u.venom.xC8]", 3),
        ("base[idx0 + 0xD6]", "grVe_803E56A0[idx0]", 3),
    ):
        if text.count(old) != count:
            raise ValueError((path, old))
        text = text.replace(old, new)
    path.write_text(text, encoding="utf-8")


def ground_submission(root, adapt):
    gr = root / "src/melee/gr"
    venom_tables(gr / "grvenom.c", adapt)
    adapt(gr / "grcastle.c", [
        ("        GXColor color1 = { 0xFF, 0xFF, 0xFF, 0xFE };",
         "        for (i = 0; i < 12; i++) {",
         "        extern void stock_castle_strip(DynamicsDesc*);\n"),
        ("                lb_800117F4(&gp->u.castle3.dynamics[i], &color1, &color2, 999,\n                            renderpass);",
         "                stock_castle_strip(&gp->u.castle3.dynamics[i]);")])
    # GXM consumes the live material and Ground overlay at draw time.
    adapt(gr / "grmaterial.c", [
        ("    grMaterial_803E0A20.setup = fn_801C8EF8;", "    grMaterial_803E0A20.setup = hsdMObj.setup;"),
        ("static inline void grMaterial_SetTExpReg(", "void grMaterial_801C92C0(",
         """bool stock_ground_overlay(HSD_MObj* mobj)
{
    return HSD_MOBJ_METHOD(mobj) == (HSD_MObjInfo*) &grMaterial_803E0A20;
}

"""),
        ("/* 1C8EF8 */ static void fn_801C8EF8(HSD_MObj* mobj, u32 rendermode);", "")])
    adapt(gr / "grpura.c", [
        ("    if (dobj != NULL) {\n        HSD_MObjCompileTev(dobj->mobj);",
         "    if (dobj != NULL) {\n        notice_material(dobj->mobj);"),
        ("        HSD_MObjCompileTev(dobj->mobj);", "        notice_material(dobj->mobj);")])
    adapt(gr / "grhomerun.c", [
        ("        HSD_FogSet(NULL);", "        notice_fog(target_cam_cobj, NULL);")])
    adapt(gr / "grizumi.c", [
        # scene(true) draws fighters directly with the reflected projection.
        ("        ftDrawCommon_80081140();", ""),
        ("        ftDrawCommon_80081118();", ""),
        ("    HSD_StateSetPointSize(18, 0);\n    grDisplay_801C5DB0(gobj, renderpass);",
         """    extern void stock_ground_draw(HSD_GObj*, unsigned);
    stock_ground_draw(gobj, 18);"""),
        ("            HSD_SetEraseColor(0xFF, 0xFF, 0xFF, 1);", "            HSD_CObjEndCurrent();",
         """            extern void stock_reflection(HSD_CObj*, HSD_ImageDesc*);
            stock_reflection(cobj, refl->image);
"""),
        ("        lb_800122C8(refl->image, 0, 0, 1);", "")])
    adapt(gr / "grpstadium.c", [
        # The big-endian packed offset is stored in the final byte of each preset.
        ("    vertical_offset = colors.entries[player_num].packed;",
         "    vertical_offset = colors.entries[player_num].color.a;"),
        ("            grAnime_801C65B0(gp->u.stadium.xD0);", """#ifdef STOCK_CALLBACKS
            extern void stock_release_stadium_form(UnkArchiveStruct*);
            if (gp->u.stadium.xD0) stock_release_stadium_form(gp->u.stadium.xD0);
#endif
            grAnime_801C65B0(gp->u.stadium.xD0);"""),
        ('        HSD_ArchiveGetPublicAs(u8*, archive->unk0, "SIS_GrPStadiumData");',
         '''        HSD_ArchiveGetPublicAs(u8*, archive->unk0, "SIS_GrPStadiumData");
    extern void notice_font(unsigned, HSD_Archive*, const u8*);
    notice_font(1, archive->unk0, HSD_SisLib_804D1124[1][0]);'''),
        ("    HSD_MObjCompileTev(mobj);", "    notice_material(mobj);"),
        ("    if (HSD_CObjSetCurrent(cobj) != 0) {\n        HSD_SetEraseColor(0, 0, 0, 1);",
         "    vision_gobj = Ground_GetMapGObj(PsType_Display);",
         """    extern void stock_stadium_text(HSD_GObj*, HSD_ImageDesc*);
    stock_stadium_text(gobj, &wrapper->desc);
"""),
        ("        lb_800122C8(&copy->desc, 0, 36, 0);",
         """        extern void stock_stadium_scene(HSD_ImageDesc*, u16, u16);
        stock_stadium_scene(&copy->desc, 0, 36);"""),
        ("        lb_800122C8(&new_var->desc, new_var->x1A, new_var->x1C, 0);",
         """        extern void stock_stadium_scene(HSD_ImageDesc*, u16, u16);
        stock_stadium_scene(&new_var->desc, new_var->x1A, new_var->x1C);""")])
    adapt(gr / "grdisplay.c", [
        ("                HSD_JObjDisp(jobj, vmtx, flags, rendermode);",
         """                extern void stock_ground_joint(HSD_JObj*);
                stock_ground_joint(jobj);"""),
        ("void grDisplay_801C5DB0(HSD_GObj* gobj, intptr_t code)\n{", "\n}",
         """void grDisplay_801C5DB0(HSD_GObj* gobj, intptr_t code)
{
    Ground* gp = GET_GROUND(gobj);
    extern void stock_ground_draw(HSD_GObj*, unsigned);
    if (gp->x10_flags.b5) {
        grDisplay_801C5B90(GET_JOBJ(gobj), NULL, 7, 0);
        return;
    }
    for (HSD_GObj* fighter = HSD_GObjPLinkHead[HSD_GOBJ_PLINK_FIGHTER]; fighter; fighter = fighter->next) {
        LbShadow* shadow = ftLib_GetShadow(fighter);
        if (shadow) {
            shadow->x0_b4 = 0;
            lbShadow_8000EEE0(fighter);
        }
    }
    stock_ground_draw(gobj, 0);""")])


def direct_assets(root, base, gm, adapt, stock_link, hardware, one_player):
    if one_player:
        # The native material pass computes reflection vectors from the live lights.
        adapt(base / "displayfunc.c", [
            ("    if (!(rendermode & RENDER_SHADOW)) {\n        if (jobj->flags & JOBJ_SPECULAR)",
             "    HSD_PObjClearMtxMark(NULL, 0);", "")])
        adapt(gm.parent / "gr/stage.c", [
            ("    return stage_id_map[stkind].grkind;",
             """    if ((unsigned)stkind >= ARRAY_SIZE(stage_id_map))
        OSPanic(__FILE__, __LINE__, "invalid stage ID %d", stkind);
    return stage_id_map[stkind].grkind;""")])
        adapt(gm / "gm_1879.c", [
            ("    GXSetZMode(0, GX_NEVER, 0);", "\n}",
             "    results_effect(gobj, arg1);"),
            ("    gm_80187F48_OnEnter_inline(arg0);",
             "    menu_active = ResultsPanel;\n    gm_80187F48_OnEnter_inline(arg0);")])
        adapt(gm.parent / "cm/camera.c", [
            ("        HSD_SetEraseColor(game_camera.background_color.r,\n"
             "                          game_camera.background_color.g,\n"
             "                          game_camera.background_color.b, 1);\n"
             "        HSD_CObjEraseScreen(cobj, 1, 0, 0);",
             "        classic_staff_clear(game_camera.background_color);"),
            ("        prio8 = gxlink_prio8();\n        prio1 = gxlink_prio1();",
             "        HSD_CObjEndCurrent();",
             "        adventure_ground(cobj);\n        notice_fog(cobj, NULL);\n")])
        vi = gm.parent / "vi"
        for path in [gm / "gm_19EF.c", *sorted(vi.glob("*.c"))]:
            source = path.read_text(encoding="utf-8")
            source = source.replace("HSD_GObj_JObjCallback", "results_effect")
            # Native ground shadows are projected directly, without the GX shadow map.
            source = source.replace("    lbShadow_8000F38C(0);", "")
            path.write_text('#include "notice.h"\n' + source, encoding="utf-8")
        for name, color in (("vi.h", "*erase_color"), ("vi0601.c", "erase_colors_vi0601"),
                            ("vi0801.c", "un_804D6FBC")):
            adapt(vi / name, [
                ("        HSD_SetEraseColor(", "        HSD_CObjEraseScreen(", f"        classic_staff_clear({color});\n"),
                ("        HSD_CObjEraseScreen(", "\n", "")])
    adapt(root / "src/melee/ft/kinds/ftCommon/ftCo_09F4.c", [
        ("    HSD_LObj_803668EC(gobj->hsd_obj);", "\n}",
         "    notice_lights(HSD_CObjGetCurrent(), gobj->hsd_obj);")])
    # The original reset relies on adjacent MWCC data and BSS symbols.
    adapt(root / "src/melee/ft/ftdata.c", [
        ("    ftData_UnkCountStruct* unk0 =", "    int i;",
         """    ftData_UnkCountStruct* unk0 = ftData_Table_Unk0;
    ftData_UnkCountStruct* pairs = ftData_UnkIntPairs;
"""),
        ("    /// @todo Bitfields seem off\n    ((ft_8045993C_t*) &list[Ft_Kind_Max])", "\n}",
         """    ft_8045993C[i].pad_x0 = 0;
    ft_8045993C[i].x6_b0 = 0;
    ft_8045993C[i].x6_b1_b2 = 0;"""),
        ("        lbArchive_80017040(NULL, ftData_803C1F40[kind].a, &gFtDataList[kind],",
         """        HSD_Archive* archive;
        extern void vita_fighter_data(HSD_Archive*, ftData*, int, int, int);
        lbArchive_80017040(&archive, ftData_803C1F40[kind].a, &gFtDataList[kind],"""),
        ("                           ftData_803C1F40[kind].b, 0);",
         """                           ftData_803C1F40[kind].b, 0);
        vita_fighter_data(archive, gFtDataList[kind], ftData_Table_Unk0[kind].count,
                          CostumeListsForeachCharacter[kind].numCostumes, kind);"""),
        ("        }\n    }\n}\n\nvoid ftData_800858E4(",
         """        }
        extern void vita_costume_skeleton(UnkCostumeStruct*, int);
        vita_costume_skeleton(temp_r5, kind);
    }
}

void ftData_800858E4("""),
        ("                if (temp_r0 > 0x8000) {",
         """                if (temp_r0 > sp10 || (u32) temp_r27->xC[i].x4 > sp10 - temp_r0)
                    OSPanic(__FILE__, __LINE__, "fighter motion extent: %d/%d", kind, i);
                if (temp_r0 > 0x8000) {""")])
    # Both motion buffers parse raw archives. Relocated fighter copies already
    # contain native track headers and must not be swapped a second time.
    for archive, buffer, tree in (("sp14", "fp->x59C", "fp->x590"),
                                  ("sp10", "arg0->x5A0", "arg0->x598")):
        parse = f"                    temp_ret_2 =\n                        HSD_ArchiveParse(&{archive}, {buffer}->x0, temp_r3->x8);"
        lookup = f"                    HSD_ArchiveGetPublicAs(FigaTree, &{archive}, temp_r3->x0);"
        adapt(root / "src/melee/ft/ftdata.c", [
            (parse, f"""                    extern void vita_prepare_archive(u32*, size_t);
                    vita_prepare_archive((u32*){buffer}->x0, temp_r3->x8);
{parse}"""),
            (lookup, f"""{lookup}
                extern void vita_motion_tree(HSD_Archive*, FigaTree*);
                if (!temp_r3_3 || temp_r3->x14 != temp_r3_3->x5A4)
                    vita_motion_tree(&{archive}, {tree});""")])
    # Dynamic Castle objects use the native pose tree, not a second copy of
    # the display descriptors converted in place by HSD_JObjLoadJoint.
    if stock_link:
        adapt(root / "src/melee/gr/grcastle.c", [
            ("val = ((s8*) &tbl)[gp->u.castle.xC8];", "val = ((s8*) &tbl)[gp->u.castle.xC8 ^ 1];")])
    else:
        adapt(root / "src/melee/gr/grcastle.c", [
        ("    gobj = Ground_GetStageGObj(gobj_id);",
         """    extern HSD_GObj* demo_castle_object(int);
    gobj = gobj_id >= 5 ? demo_castle_object(gobj_id) : Ground_GetStageGObj(gobj_id);"""),
        ("    Ground_801C10B8(gobj, grCastle_801CD9B4);", "    grCastle_801CD9B4(gobj);"),
        ("val = ((s8*) &tbl)[gp->u.castle.xC8];", "val = ((s8*) &tbl)[gp->u.castle.xC8 ^ 1];"),
        # Only joint tracks carry keys on the three switches.
        ("        grAnime_801C86D4(gp->map_id, gobj, 0);",
         "        HSD_JObjReqAnimAll(jobj, 0);\n        HSD_JObjAnimAll(jobj);"),
        ("        grAnime_801C8138((HSD_GObj*) gobj, gp->map_id, 0);\n        Ground_801C5440(gp, 0, 0x53027U);",
         "        Camera_RequestQuake(QuakeKind_Small, NULL);",
         "        HSD_JObjReqAnimAll(jobj, 0);\n"),
        ("        Camera_RequestQuake(QuakeKind_Small, NULL);\n        /* fallthrough */\n    }\n    case 5: {",
         "        /* fallthrough */\n    }\n    case 5: {"),
        ("        if (grAnime_801C83D0((HSD_GObj*) gobj, 0, 7) != 0) {",
         """        HSD_JObjAnimAll(jobj);
        if (HSD_AObjGetFlags(jobj->child->child->aobj) & AOBJ_NO_ANIM) {"""),
        # No yaku hitbox items or item drops in the items-off demo. The
        # contact probe calls the switch's damage callback directly.
        ("                gp->u.castle11.xD8 = (u32) grMaterial_801C8CFC(",
         "                gp->u.castle8.plat[0].state = yakumono_param->x54;", ""),
        ("        if (gp->u.castle11.xD8 != 0) {\n            grMaterial_801C8CDC(",
         "        ((Ground*) (gp->u.castle7.xD0)->user_data)->u.castle5.xC4 = 1;", ""),
        ("            for (i = 0; i < 5; i++) {\n                if (gp->u.castle10.x10C[i] != 0)",
         "        }\n        grCastle_801D02B8(gobj);", ""),
        ("                            if (eff_a != NULL &&\n                                !(HSD_JObjGetFlags(eff_a) & 0x10))",
         "                        }\n                        HSD_JObjSetScaleY(target, newScale);", ""),
        ("                        it_8026F7C8(&pos, &vel, 1);", ""),
        ("    gp->u.castle7.xC4 = 4;\n    if (ftLib_IsFighter(gobj)) {",
         "\n}", "    gp->u.castle7.xC4 = 4;")])
    adapt(root / "src/melee/gr/ground.c", [
        # Detached stage models (including Brinstar's bubbles) bypass Ground_GetStageGObj.
        ("        HSD_Joint* joint;\n        if (depth == 0) {", """        HSD_Joint* joint;
#ifdef STOCK_CALLBACKS
        extern void vita_stage_model(UnkArchiveStruct*, int);
        extern void stock_ground_mesh(UnkArchiveStruct*, int, HSD_Joint*);
        vita_stage_model(archive, arg0);
        stock_ground_mesh(archive, arg0, archive->unk4->unk8[arg0].joint);
#endif
        if (depth == 0) {"""),
        ("        temp_r23 = HSD_JObjLoadJoint(temp_r24);", """        extern void vita_stage_model(UnkArchiveStruct*, int);
#ifdef STOCK_CALLBACKS
        extern void stock_ground_mesh(UnkArchiveStruct*, int, HSD_Joint*);
        vita_stage_model(archive, map_id);
        stock_ground_mesh(archive, map_id, temp_r24);
#else
        extern void demo_background(UnkArchiveStruct*, int);
        if (stage_info.grkind == Gr_Kind_Castle && map_id == 4)
            demo_background(archive, map_id);
        vita_stage_model(archive, map_id);
#endif
        temp_r23 = HSD_JObjLoadJoint(temp_r24);"""),
        ("        if (stage_datas[stageinfo->grkind]", "        HSD_GObjObject_80390A70(gobj, HSD_GObj_JObjKind, new_var);",
         """        if ((stage_datas[stageinfo->grkind]->callbacks[map_id].x10.flags & 0x20000000u) &&
            archive->unk4->unk8[map_id].x10)
            OSPanic(__FILE__, __LINE__, "unconverted stage camera");
"""),
        ("phi_r29->x10.x0.flags_b1 == 1", "phi_r29->x10.flags & 0x40000000u"),
        ("callbacks->x10.x0.flags_b0 == 1", "callbacks->x10.flags & 0x80000000u"),
        ("    HSD_LObj_803668EC(gobj->hsd_obj);", "\n}",
         "    notice_lights(HSD_CObjGetCurrent(), gobj->hsd_obj);"),
        ("        HSD_FogSet(gobj->hsd_obj);", "        notice_fog(HSD_CObjGetCurrent(), gobj->hsd_obj);"),
        ("    Ground_801C1E94();", """    extern void vita_stage_environment(UnkArchiveStruct*, StageCallbacks*);
    if (grDatFiles_GetArchive()->unk4->unkC > selector_counts[pair->grkind])
        OSPanic(__FILE__, __LINE__, "stage selector count");
    // Dummy uses a static empty map with (void*) -1 in place of an archive.
    if (pair->stkind != St_Kind_Dummy)
        vita_stage_environment(grDatFiles_GetArchive(), stage_data->callbacks);
#ifdef STOCK_CALLBACKS
    if (pair->grkind == Gr_Kind_Izumi) {
        extern void stock_ground_mesh(UnkArchiveStruct*, int, HSD_Joint*);
        UnkArchiveStruct* map = grDatFiles_GetArchive();
        stock_ground_mesh(map, -1, HSD_ArchiveGetPublicAddress(map->unk0, "GrdIzumiStar_TopN_joint"));
    }
#endif
    Ground_801C1E94();""")])
    if stock_link:
        ground_submission(root, adapt)
    else:
        adapt(root / "src/melee/gr/grdisplay.c", [
        ("HSD_FogSet(0);", "notice_fog(HSD_CObjGetCurrent(), NULL);"),
        ("HSD_FogSet(GET_FOG(foggobj));", "notice_fog(HSD_CObjGetCurrent(), GET_FOG(foggobj));"),
        ("            HSD_StateInvalidate(-1);", "            notice_flush_text();")])
    if not stock_link:
        # The preload-only test ends before the first scheduled item tick.
        adapt(root / "src/melee/it/itspawn.c", [
            ("    RandomItemSpawner* alloc = &it_804A0E30;\n    it_8026C88C_inline(alloc);",
             '    OSPanic(__FILE__, __LINE__, "unexpected item tick");')])
    adapt(root / "src/melee/ef/efasync.c", [
        # Rev 2 reads the first color into tev0, then the second into konst.
        ("            efLib_SetTevKonstColor(jobj_2, 0, va_arg(vlist, u32),\n"
         "                                   va_arg(vlist, u32));",
         "            tev0 = va_arg(vlist, u32);\n"
         "            konst = va_arg(vlist, u32);\n"
         "            efLib_SetTevKonstColor(jobj_2, 0, konst, tev0);"),
        ("    lbArchive_InitializeDAT(archive, data, length);", """    if (index != 0 && index != 31
#ifdef STOCK_CALLBACKS
        && !(index >= 1 && index <= 21) && !(index >= 32 && index <= 34)
        && !(index >= 36 && index <= 39) && index != 41 && !(index >= 46 && index <= 49)
#endif
    )
        OSPanic(__FILE__, __LINE__, "unconverted fighter effects: %d", index);
    lbArchive_InitializeDAT(archive, data, length);""")])
    effects = root / "src/melee/ef/eflib.c"
    source = effects.read_text(encoding="utf-8")
    excluded = []
    if stock_link:
        source = source.replace("    HSD_StateSetColorUpdate(1);\n    if (gobj->gx_link == 7)",
                                "    if (gobj->gx_link == 7)")
        source = source.replace("psDispParticles(", "camera_particles(")
        source = source.replace("GObj_SetupGXLink(effect->gobj, HSD_GObj_JObjCallback, 7, 1);",
                                "GObj_SetupGXLink(effect->gobj, menu_active == ResultsPanel ? results_effect : HSD_GObj_JObjCallback, 7, 1);")
    else:
        excluded.extend(("render_callback", "particles_proc_aux", "Cb_SPtcl", "Cb_DPtcl"))
    for callback in excluded:
        start = source.index("\n{", source.rindex(f"\nvoid efLib_{callback}(")) + 2
        guard = f'\n    OSPanic(__FILE__, __LINE__, "unlinked effect {callback}");'
        source = source[:start] + guard + source[source.index("\n}", start):]
    effects.write_text(source, encoding="utf-8")
    # Particle bytecode stores floats high byte first, unlike FObj key streams.
    adapt(base / "particle.c", [
        ("    psFormGroupArray[bank] = *texBank;", """#ifdef VITA_REGULAR_ENDING
    extern void vita_reset_particle_images(void);
    vita_reset_particle_images();
#endif
    psFormGroupArray[bank] = *texBank;"""),
        # Retail BSS adjacency does not survive the ARM link. Use the same
        # list and allocator as psGenerateParticle0 when retiring a generator.
        ("    ParticleData* data = (ParticleData*) psPointJObj;", ""),
        ("head = &data->particle[gen->linkNo];", "head = &hsd_804D0908[gen->linkNo];"),
        ("if (data->jobj[jidx] != NULL)", "if (psPointJObj[jidx] != NULL)"),
        ("HSD_JObjUnref(data->jobj[jidx]);", "HSD_JObjUnref(psPointJObj[jidx]);"),
        ("data->jobj[jidx] = NULL;", "psPointJObj[jidx] = NULL;"),
        ("HSD_ObjFree(&data->alloc_data, prt);", "HSD_ObjFree(&hsd_804D0F60.alloc_data, prt);"),
        ("    ((ParticleFloatBytes*) &hsd_804D78D0)->bytes[0]", "    *stream = p;",
         """    hsd_804D78D0 = ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
    p += 4;
""")])
    display = (base / "psdisp.c").read_text(encoding="utf-8")
    colors = display.index("static void getColorPrimEnv(HSD_Particle* pp,")
    with (base / "particle.c").open("a", encoding="utf-8") as unit:
        if stock_link:
            bucket_end = display.index("} psdisp_ParticleSortBucket;")
            unit.write("\n" + display[display.rindex("typedef struct {", 0, bucket_end):display.index("\n", bucket_end)])
            for declaration in ("static u8 HSD_PSDisp_8040C360[", "static HSD_Particle* particle_list["):
                start = display.index(declaration)
                unit.write("\n" + display[start:display.index("\n", start)])
            unit.write("\n")
            unit.write(display[display.index("HSD_Particle* particleSort("):display.index("static inline HSD_Particle* psDispSubPoint(")])
        unit.write("\n" + display[colors:display.index("static void getColorMatAmb(", colors)].replace(
            "static void getColorPrimEnv", "void vita_particle_colors"))
    adapt(root / "src/melee/lb/lbrefract.c", [
        ("void lbRefract_8002247C(HSD_CObj* cobj)", """const u8* vita_refract_map(unsigned phase)
{
    if (!refract_data || phase >= refract_data->x0 || !lbl_804336D0.imagedesc)
        OSPanic(__FILE__, __LINE__, "refraction phase %u", phase);
    return lbl_804336D0.imagedesc[phase].image_ptr;
}

void lbRefract_8002247C(HSD_CObj* cobj)"""),
        ("    struct lbRefract_DataLayout* data =", "    size_t i;", ""),
        ("data->imagedesc0;", "imagedesc0;"),
        ("GXGetTexBufferSize(image_width, image_height, GX_TF_RGB565, 0, 0)",
         "image_width * image_height * sizeof(u16)"),
        ("GXGetTexBufferSize(32, 32, GX_TF_IA8, 0, 0)", "32 * 32 * sizeof(u16)"),
        ("GXGetTexBufferSize(width, height, format, 0, 0)",
         "((width + 3) & ~3) * ((height + 3) & ~3) * (format == GX_TF_RGBA8 ? 4 : 2)"),
        ("        lbRefract_8002219C(&cb, buf, GX_TF_IA8, 32, 32);",
         """        if (!buf || lbRefract_8002219C(&cb, buf, GX_TF_IA8, 32, 32))
            OSPanic(__FILE__, __LINE__, "refraction texture");"""),
        ("        lbl_804336D0.imagedesc[(s32) i].height = 32;", """        lbl_804336D0.imagedesc[(s32) i].height = 32;
        if (!lbl_804336D0.tobj_list[i] || !lbl_804336D0.tobj_list[i]->next)
            OSPanic(__FILE__, __LINE__, "refraction texture chain");""")])
    adapt(root / "src/melee/db/dbinit.c", [
        ("        fn_SetupCpuHandicapInfo();", "\n    }",
         '        OSPanic(__FILE__, __LINE__, "debug VS setup");'),
        ("    if (ftLib_IsMasterHandPresent() || ftLib_IsCrazyHandPresent()) {", "\n}",
         '    OSPanic(__FILE__, __LINE__, "debug VS tick");')])
    if not stock_link:
        adapt(root / "src/melee/cm/camera.c", [
            ("    if (cm_803BCB18.callback[game_camera.mode]) {", "\n}",
             '    OSPanic(__FILE__, __LINE__, "VS camera tick before match initialization");')])
    adapt(root / "src/melee/cm/camera.c", [
        # ARM links the callback table and writable camera descriptor separately.
        ("    struct CameraStaticData* data = (struct CameraStaticData*) &cm_803BCB18;",
         "    const HSD_CameraDescPerspective* desc = &cm_803BCB64;"),
        ("data->desc.aspect", "desc->aspect"),
        ("data->desc.viewport.xmax - data->desc.viewport.xmin",
         "desc->viewport.xmax - desc->viewport.xmin"),
        ("data->desc.viewport.ymax - data->desc.viewport.ymin",
         "desc->viewport.ymax - desc->viewport.ymin"),
        ("    s64 prio8_a;", "\n}",
         '    OSPanic(__FILE__, __LINE__, "VS camera draw before match initialization");')])
    menu = root / "src/melee/mn/mnmain.c"
    # These leaves leave the shared panel/cursor scene for separate screens.
    leaves = re.findall(r"^ +((?:mn[A-Z]\w+|mn_80231714)\(.*\);)$",
                        menu.read_text(encoding="utf-8"), re.M)
    if len(leaves) != 18:
        raise ValueError(f"unexpected menu leaves: {leaves}")
    adapt(menu, [
        # mn_8022A5D0 writes one cursor per option, not one per cursor part.
        ("    HSD_JObj* spA0[7];", "    HSD_JObj* spA0[ARRAY_SIZE(mn_803EAE68)];"),
        *((call, f'OSPanic(__FILE__, __LINE__, "unlinked screen {call.split("(")[0]}");')
          for call in leaves if not call.startswith(("mnHyaku_", "mn_80231714"))
          and not (one_player and call.startswith("mnEvent_"))),
        ("    mf->buttons = buttons;\n    if (buttons & MenuInput_Confirm) {",
         """    mf->buttons = buttons;
    if (manual_vs && (buttons & MenuInput_Confirm) &&
        mf->hovered_selection != SEL_MAIN_VS && mf->hovered_selection != SEL_MAIN_1P) {
        sfxBack();
        return;
    }
    if (buttons & MenuInput_Confirm) {"""),
        ("        gm_801677E8(mn_8022C7CC_inline());\n        switch (mn_804A04F0.hovered_selection) {\n        case SEL_1P_REG:",
         """        if (manual_vs && mn_804A04F0.hovered_selection != SEL_1P_TRAINING
#ifdef VITA_CLASSIC_FIRST_MATCH
            && mn_804A04F0.hovered_selection != SEL_1P_REG
#ifdef VITA_ONE_PLAYER
            && mn_804A04F0.hovered_selection != SEL_1P_EVENT
            && mn_804A04F0.hovered_selection != SEL_1P_STADIUM
#endif
#endif
        ) {
            mn_804A04F0.entering_menu = 0;
            sfxBack();
            return;
        }
        gm_801677E8(mn_8022C7CC_inline());
        switch (mn_804A04F0.hovered_selection) {
        case SEL_1P_REG:"""),
        ("        switch ((RegMatchMenuSelection)\n                    mn_804A04F0.hovered_selection) { /* irregular */",
         """#ifndef VITA_ONE_PLAYER
        if (manual_vs && mn_804A04F0.hovered_selection != SEL_REG_CLASSIC) {
            mn_804A04F0.entering_menu = 0;
            sfxBack();
            return;
        }
#endif
        switch ((RegMatchMenuSelection) mn_804A04F0.hovered_selection) {"""),
        ("        switch (mn_804A04F0.hovered_selection) {\n        case SEL_VS_MELEE:",
         """        if (manual_vs && mn_804A04F0.hovered_selection != SEL_VS_MELEE &&
            mn_804A04F0.hovered_selection != SEL_VS_RULES) {
            mn_804A04F0.entering_menu = 0;
            sfxBack();
            return;
        }
        switch (mn_804A04F0.hovered_selection) {
        case SEL_VS_MELEE:"""),
        ("    HSD_FogSet(gobj->hsd_obj);", "    notice_fog(HSD_CObjGetCurrent(), gobj->hsd_obj);"),
        ("        HSD_SetEraseColor(fog->color.r,", "        HSD_GObj_80390ED0(gobj, 7);",
         "        notice_clear(fog->color);\n")])
    # Multi-Man stores the selected row on its own menu object.
    adapt(root / "src/melee/mn/mnhyaku.c", [
        ("void gm_801677E8(void);", "void gm_801677E8(s8);"),
        ("mn_802295AC();\n        gm_801677E8();", "gm_801677E8(mn_802295AC());"),
        ("void mnHyaku_8024C68C(HSD_GObj* arg0)", """unsigned test_multiman_cursor(void)
{
    return GET_MENU(mnHyaku_804D6C58)->cursor;
}

void mnHyaku_8024C68C(HSD_GObj* arg0)""")])
    # The SIS encoder consumes Shift-JIS pairs, not UTF-8 source bytes.
    for names in (gm / "gm_1601.c", gm / "gm_17BA.c", gm / "gmregclear.c", root / "src/melee/mn/mnevent.c"):
        subprocess.run([sys.executable, VITA / "sjis_literals.py",
                        names, names], check=True)
    sis = base / "hsd_3A64.c"
    source = sis.read_text(encoding="utf-8")
    formatter = "vsnprintf((char*) buffer, -1, fmt, args);"
    if source.count(formatter) != 2:
        raise ValueError("unexpected SIS formatters")
    sis.write_text(source.replace(formatter, """int length = vsnprintf((char*) buffer, sizeof(buffer), fmt, args);
        if (length < 0 || length >= (int) sizeof(buffer))
            OSPanic(__FILE__, __LINE__, "SIS text format");"""), encoding="utf-8")
    adapt(root / "src/melee/mn/mncharsel.c", [
        ("                if (IsNameListFull() == 0) {", """                if (manual_vs) {
                    sfxBack();
                    return;
                }
                if (IsNameListFull() == 0) {"""),
        ("            if (new_timer > 0x1E) {", """            if (new_timer > 0x1E) {
                extern unsigned test_css_back_ticks;
                test_css_back_ticks = new_timer;"""),
        ("void mnCharSel_Scene_OnFrame(void)\n{", """float test_css_cursor_x(void)
{
    if (!mnCharSel_804A0BC0[0]) OSPanic(__FILE__, __LINE__, "missing player one cursor");
    return mnCharSel_804A0BC0[0]->xC;
}

float test_css_cursor_y(void) { return mnCharSel_804A0BC0[0]->x10; }

void test_css_cpu(int port, float* x, float* y, unsigned* level, unsigned* grabbed, unsigned* fighter)
{
    CSSDoor* door = &mnCharSel_803F0DFC.doors[port];
    HSD_JObj* slider;
    Vec3 position;
    lb_80011E24(mnCharSel_804D6CC0, &slider, gmMainLib_GetGameRules()->handicap ?
                door->cpuslider2_joint : door->cpuslider_joint, -1);
    lb_8000B1CC(slider, NULL, &position);
    *x = position.x - 2.9f;
    *y = position.y + 1.7f;
    *level = mnCharSel_804D6CB0->vs.start.players[port].cpu_level;
    *grabbed = door->is_hold_cpu_slider;
    *fighter = mnCharSel_804D6CB0->vs.start.players[port].ckind;
}

void test_css_token(int port, float* x, float* y)
{
    *x = mnCharSel_804A0BD0[port]->x8 - 3.8f;
    *y = mnCharSel_804A0BD0[port]->xC + 2.6f;
}

void test_css_slot(int port, unsigned* kind, unsigned* icon, unsigned* held,
                   unsigned* hidden)
{
    CSSDoor* door = &mnCharSel_803F0DFC.doors[port];
    HSD_JObj *portrait, *emblem;
    lb_80011E24(mnCharSel_804D6CC0, &portrait, door->costume_joint, -1);
    lb_80011E24(mnCharSel_804D6CC0, &emblem, door->emblem_joint, -1);
    *kind = door->p_kind;
    *icon = door->sel_icon;
    *held = mnCharSel_804A0BD0[port]->x5;
    *hidden = !!(portrait->flags & JOBJ_HIDDEN) | (!!(emblem->flags & JOBJ_HIDDEN) << 1);
}

void mnCharSel_Scene_OnFrame(void)
{"""),
        ("        mnNameNew_EnterFromMnCharSel(mnCharSel_804D6CD4, mnCharSel_804D6CF9);",
         '        OSPanic(__FILE__, __LINE__, "unlinked CSS name entry");'),
        ("    HSD_FogSet(GET_FOG(gobj));", "    notice_fog(HSD_CObjGetCurrent(), GET_FOG(gobj));")])
    mn = root / "src/melee/mn"
    adapt(mn / "mnstagesel.c", [
        ("    HSD_FogSet(gobj->hsd_obj);", "    notice_fog(HSD_CObjGetCurrent(), gobj->hsd_obj);"),
        ("void fn_8025A310(HSD_GObj* gobj)", """static Vec3 test_stage_position;

int test_stage_target(int kind, float* dx, float* dy, Vec3* cursor)
{
    *cursor = test_stage_position;
    for (int i = 0; i < 30; ++i) {
        if (mnStageSel_803F06D0[i].stkind == kind && mnStageSel_803F06D0[i].x8 >= 2) {
            Vec3 target;
            lb_8000B1CC(mnStageSel_803F06D0[i].x0, NULL, &target);
            *dx = target.x - test_stage_position.x;
            *dy = target.y - test_stage_position.y;
            // Use the same open rectangle as fn_8025A310. The last hovered
            // index can persist in the gaps between icons.
            if (*dx > -mnStageSel_803F06D0[i].xC && *dx < mnStageSel_803F06D0[i].xC) *dx = 0;
            if (*dy > -mnStageSel_803F06D0[i].x10 && *dy < mnStageSel_803F06D0[i].x10) *dy = 0;
            return !*dx && !*dy && mnStageSel_804D6CAE == i;
        }
    }
    OSPanic(__FILE__, __LINE__, "stage unavailable");
}

void fn_8025A310(HSD_GObj* gobj)"""),
        ("    lb_8000B1CC(jobj, NULL, &sp1C);",
         "    lb_8000B1CC(jobj, NULL, &sp1C);\n    test_stage_position = sp1C;")])
    for name in ("mnmainrule", "mn_22EC"):
        path = mn / f"{name}.c"
        source = path.read_text(encoding="utf-8")
        if source.count("gm_80190EA4();") != (2 if name == "mnmainrule" else 1):
            raise ValueError("unexpected tournament return")
        path.write_text(source.replace("gm_80190EA4();",
                        'OSPanic(__FILE__, __LINE__, "unlinked tournament return");'), encoding="utf-8")
    adapt(gm / "gmtitle.c", [
        ("    gm_SetupTitleDemo();", "    if (!manual_vs) gm_SetupTitleDemo();"),
        ("    if (frame_count > 600) {", "    if (!manual_vs && frame_count > 600) {"),
        ("    gm_PreloadTitleDemo();", """    if (!manual_vs) {
        gm_PreloadTitleDemo();
        extern void test_demo_preload(void);
        test_demo_preload();
    }"""),
        ("        HSD_SisLib_803A611C(", "\n    }",
         '        OSPanic(__FILE__, __LINE__, "debug title timestamp");'),
        ("        HSD_SetEraseColor(erase_color.r,", "        HSD_CObjEndCurrent();",
         "        notice_clear(erase_color);\n")])
    adapt(base / "shadow.c", [
        ("GXGetTexBufferSize(width, height, GX_TF_I4, GX_FALSE, 0)",
         "((width + 7) / 8) * ((height + 7) / 8) * 32")])
    adapt(base / "fog.c", [
        ("            GXGetViewportv(v);\n            fog->type", '            OSPanic(__FILE__, __LINE__, "missing fog descriptor");\n            fog->type'),
        ("            GXGetViewportv(v);\n            adj->width", '            OSPanic(__FILE__, __LINE__, "missing fog adjustment");\n            adj->width')])
    adapt(base / "hsd_3910.c", [
        ("    HSD_LObj_803668EC(gobj->hsd_obj);", "\n}",
         "    notice_lights(HSD_CObjGetCurrent(), gobj->hsd_obj);"),
        ("    HSD_FogSet(gobj->hsd_obj);", "    notice_fog(HSD_CObjGetCurrent(), gobj->hsd_obj);")])
    if hardware:
        intro = gm / "gm_1832.c"
        source = intro.read_text(encoding="utf-8")
        adapt(intro, [("void fn_801852FC(", "void fn_8018564C(", """bool classic_overlay;

static void classic_overlay_camera(HSD_GObj* gobj, intptr_t pass)
{
    classic_overlay = true;
    HSD_GObj_803910D8(gobj, pass);
    classic_overlay = false;
}

void classic_prepare(void)
{
    int team = lbl_8047368C.model_scale_kind == 4;
    if (lbl_804735A8.x0 || lbl_8047368C.model_scale_kind == 3) return;
    classic_pose(team ? 1 + lbl_804735E8.xE0 : lbl_8047368C.xEF + lbl_8047368C.xF0);
    if (team && !lbl_804735E8.xE1) {
        HSD_CObj* camera = GET_COBJ(lbl_804D65F0);
        if (!HSD_CObjSetCurrent(camera)) OSPanic(__FILE__, __LINE__, "Classic capture camera");
        for (int i = 0; i < lbl_804735E8.xE0; ++i) {
            Player_800366DC(i + 1, 1);
            classic_capture(camera, i + 1, &lbl_804735E8.x40[i]);
            Player_800366DC(i + 1, 0);
        }
        HSD_CObjEndCurrent();
        lbl_804735E8.xE1 = 1;
    }
}

""")])
        source = intro.read_text(encoding="utf-8")
        source = source.replace("        Camera_800313E0(gobj, 1);",
                                "        classic_draw(GET_COBJ(gobj), lbl_8047368C.model_scale_kind == 4);")
        source = source.replace("(*img_idx)[0x90]", "lbl_804735E8.xD0[k]").replace(
            "img_idx[0x90]", "lbl_804735E8.xD0[i]")
        source = source.replace("    u8* img_idx;\n", "").replace("        img_idx = (u8*) lbl_804735E8.x40;\n", "")
        source = source.replace("i++, img_idx++", "i++").replace("(*img_idx)++, k++", "k++")
        source = source.replace("    img_idx = lbl_804735E8.xD0 - 0x90;\n", "").replace(
            "u8** img_idx, ", "").replace("count_ptr, &img_idx, &i", "count_ptr, &i")
        intro.write_text(source, encoding="utf-8")
        adapt(intro, [
            ("void fn_801859C8(HSD_GObj* gobj)", """#ifdef VITA_CLASSIC_SMOKE
unsigned classic_tile_updates;
#endif
void fn_801859C8(HSD_GObj* gobj)"""),
            ("    HSD_SObj* sobj = gobj->hsd_obj;\n\n    while (sobj != NULL) {", """    HSD_SObj* sobj = gobj->hsd_obj;
#ifdef VITA_CLASSIC_SMOKE
    if (sobj) ++classic_tile_updates;
#endif
    while (sobj != NULL) {"""),
            ("void fn_8018504C(void)", """#ifdef VITA_CLASSIC_SMOKE
unsigned classic_route_frame(void)
{
    return lbl_804735A8.x3A + (lbl_804735A8.x3C << 8);
}
#endif
void fn_8018504C(void)"""),
            ("    gobj->gxlink_prios = 0x801;", """    gobj->gxlink_prios = 0x801;
    // Replay the original foreground after the portraits and team sprites.
    HSD_GObj* overlay = GObj_Create(0x13, 0x14, 0);
    HSD_GObjObject_80390A70(overlay, HSD_GObj_CameraKind,
                            HSD_CObjLoadDesc(lbl_804D65FC->cameras[0].desc));
    GObj_SetupGXLinkMax(overlay, classic_overlay_camera, 12);
    overlay->gxlink_prios = 0x801;"""),
            ("        img->image_ptr = NULL;", "        img++;", """        *img = (HSD_ImageDesc){ .width = 380, .height = 400, .format = GX_TF_RGB5A3 };
        lbl_804735E8.x88[*i] = (HSD_ImageDesc){ .width = 380, .height = 400, .format = GX_TF_Z24X8 };
"""),
            ("    fn_80185408(0xFC8000, 0.0F, 480.0F, 200.0F, 640.0F);\n", ""),
            ("    GObj_SetupGXLinkMax(gobj3, (GObj_RenderFunc) (Event) fn_801852FC, 0);", ""),
            ("            num_cols = (s32) fn_801855BC(total_tiles);", "            num_cols = 3;"),
            ("    fn_80186634(arg0_);", "    menu_active = ClassicPanel;\n    fn_80186634(arg0_);"),
        ])
    adapt(base / "sobjlib.c", [
        ("    if (tlut != NULL) {\n        GXInitTlutObj(&sobj->x70_tlutobj", "    sobj->x0 = NULL;",
         """    if (tlut || (use_secondary && (menu_active != ClassicPanel || !image2 ||
        image2->format != GX_TF_Z24X8 || image->format != GX_TF_RGB5A3)) ||
        (image->image_ptr && image->format != GX_TF_I4) ||
        !image->width || !image->height)
        OSPanic(__FILE__, __LINE__, "unsupported opening sprite");
"""),
        ("    sobj->x0 = NULL;", "    sobj->x0 = use_secondary ? image : NULL;"),
        ("    HSD_SObjLib_803A4A68(sobj);", """#ifdef VITA_CLASSIC_FIRST_MATCH
        if (menu_active == ClassicPanel) classic_tile(sobj);
        else
#endif
        notice_mark(sobj);"""),
        ("GXGetTexObjWidth(&sobj->x50_texobj)", "image->width"),
        ("GXGetTexObjHeight(&sobj->x50_texobj)", "image->height"),
        ("    Mtx viewmtx;\n\n    if (HSD_CObjSetCurrent(GET_COBJ(gobj))) {", "        HSD_GObj_80390ED0(gobj, 1);",
         "    if (HSD_CObjSetCurrent(GET_COBJ(gobj))) {\n"),
        ("    HSD_StateInvalidate(-1);\n    HSD_StateSetZMode(1, 3, 1);\n}\n\nvoid HSD_SObjLib_803A55DC",
         "}\n\nvoid HSD_SObjLib_803A55DC")])
    adapt(root / "src/melee/lb/lbmthp.c", [
        ("        fn_8001F06C(lbMthp_GetDecoder(streamPlayer));",
         """        if ((frame == 1250 && streamPlayer->unk_80 != 2500) ||
            (frame == 1644 && streamPlayer->unk_80 != 2894))
            OSPanic(__FILE__, __LINE__, "opening cadence boundary");
        notice_movie_next(frame);
        streamPlayer->unk_78 = frame;"""),
        ("    intr = OSDisableInterrupts();\n    MoviePlayer.unk_90",
         """    if (MoviePlayer.unk_94 != -1) fn_8001F2A4(NULL, NULL);
    MoviePlayer.unk_94 = 0;
    intr = OSDisableInterrupts();
    MoviePlayer.unk_90"""),
        ("    THPInit();\n    data->file_entrynum", "    data->file_entrynum"),
        ("    lbFile_800161C4(data->file_entrynum, 0, (uintptr_t) data, 0x40, 0x21, 1);",
         "    notice_movie_load(data->file_entrynum, data);"),
        ("    memoryRequired = fn_8001EBF0(&MoviePlayer);", "\n}",
         """    // The native JPEG path replaces fn_8001ECF4, including its per-stream reset.
    MoviePlayer.unk_78 = MoviePlayer.unk_7C = 0;
    MoviePlayer.unk_80 = MoviePlayer.unk_84 = 0;
    MoviePlayer.unk_88 = MoviePlayer.unk_90 = 0;
    MoviePlayer.unk_94 = -1;
    MoviePlayer.unk_68 = 0;
    MoviePlayer.unk_144 = 0;
    MoviePlayer.unk_148 = 1;"""),
        ("    fn_8001EF5C(streamPlayer);\n    if (streamPlayer->unk_148", "\n}",
         "    if (streamPlayer->unk_148) notice_movie(gobj->hsd_obj);")])
    adapt(root / "src/melee/if/textdraw.c", [("        HSD_FogSet(NULL);", "")])
    adapt(root / "src/melee/lb/lb_0195.c", [
        ("        VISetBlack(1);\n        VIFlush();", "        notice_black();"),
        ("    if (lb_804329F0.x48 != 0) {", "    lb_804329F0.x48 = 1;",
         "    vita_input_schedule(lb_804329F0.x40, fn_800195FC);\n"),
        ("        OSCancelAlarm(&lb_804329F0.alarm);", "        vita_input_schedule(0, NULL);")])
    if hardware:
        css = root / "src/melee/mn/mncharsel.c"
        source = css.read_text(encoding="utf-8")
        if source.count("gm_80168C5C(") != 3:
            raise ValueError("unexpected CSS character announcements")
        css.write_text(source.replace("gm_80168C5C(", "css_pick = true; gm_80168C5C("), encoding="utf-8")
        adapt(css, [
            ("static HSD_Archive* mnCharSel_804D6CD0;",
             "static HSD_Archive* mnCharSel_804D6CD0;\nstatic bool css_token_held(int port);"),
            ("}* mnCharSel_804A0BD0[4];", """}* mnCharSel_804A0BD0[4];
static bool css_token_held(int port)
{
    return mnCharSel_804A0BD0[port] && mnCharSel_804A0BD0[port]->x5;
}"""),
            ("            mnCharSel_803F0DFC.doors[arg0].sel_icon_prev = new_icon;",
             """            if (new_icon < 0x19 && css_token_held(arg0))
                css_hover = true;
            mnCharSel_803F0DFC.doors[arg0].sel_icon_prev = new_icon;"""),
            ("        lbDvd_80018254();", """        unsigned preload_start = manual_proc_time();
        lbDvd_80018254();
        css_preload_us += manual_proc_time() - preload_start;""")])
        adapt(base / "gobj.c", [
            ("    HSD_GObj_804D783C += 1;", """    extern int manual_proc_begin(void);
    extern unsigned manual_proc_time(void);
    extern void manual_proc_end(unsigned, unsigned);
    int sample_procs = manual_proc_begin();
    HSD_GObj_804D783C += 1;"""),
            ("                    proc->on_invoke(proc->gobj);", """#ifdef VITA_STADIUM_BENCHMARK
                    extern unsigned benchmark_proc;
                    __atomic_store_n(&benchmark_proc, (unsigned)proc->on_invoke, __ATOMIC_RELAXED);
#endif
                    if (sample_procs) {
                        unsigned link = gobj->p_link;
                        unsigned start = manual_proc_time();
                        proc->on_invoke(proc->gobj);
                        manual_proc_end(link, start);
#ifdef VITA_STADIUM_PROFILE
                    } else if (benchmark_item_link(gobj->p_link)) {
                        unsigned start = manual_proc_time();
                        proc->on_invoke(proc->gobj);
                        manual_times.item_update_us += manual_proc_time() - start;
                        ++manual_times.item_calls;
#endif
                    } else {
                        proc->on_invoke(proc->gobj);
                    }
#ifdef VITA_STADIUM_BENCHMARK
                    __atomic_store_n(&benchmark_proc, 0, __ATOMIC_RELAXED);
#endif""")])
    adapt(base / "initialize.c", [
        ("    HSD_OSInit();", "    HSD_DVDInit();", "    HSD_OSInit();\n    notice_init();\n")])
    adapt(gm / "gmscene.c", [
        ("        GXInvalidateVtxCache();", "        HSD_GObj_80390FC0();", "        notice_begin();\n"),
        ("        HSD_VICopyXFBAsync(HSD_RP_SCREEN);", "        notice_present();"),
        ("    HSD_VIWaitXFBFlush();", "    notice_finish();")])
    if not stock_link:
        adapt(gm / "gmscene.c", [
            ("temp_r25->unk_4 == 272", "!card_route && temp_r25->unk_4 == NOTICE_END_FRAME")])
    if stock_link:
        adapt(gm / "gmscene.c", [
            ("        for (i = 0; i < pad_queue_count; i++) {", """#ifdef MANUAL_VS_HARDWARE
        manual_update_begin(temp_r25->unk_0);
#endif
#ifdef VITA_CLASSIC_SMOKE
        // Keep capture stalls from advancing past the scripted input or route frame.
        extern bool classic_single_step;
        if (classic_single_step && pad_queue_count > 1) {
            HSD_PadFlushQueue(HSD_PAD_FLUSH_QUEUE_LEAVE1);
            pad_queue_count = 1;
        }
#endif
        for (i = 0; i < pad_queue_count; i++) {
#if defined(VITA_STADIUM_480_CHECK) && defined(VITA_STADIUM_FAST)
            extern bool capture_tick_ready(void);
            if (i && info->scene_kind == GS_VS && capture_tick_ready()) break;
#endif
#ifdef VITA_STADIUM_BENCHMARK
            extern void benchmark_update_tick(unsigned);
            benchmark_update_tick(temp_r25->unk_0);
#endif"""),
            ("            HSD_GObj_RunProcs();", """#if defined(VITA_STADIUM_PROFILE) || defined(VITA_ADVENTURE_BENCHMARK)
            unsigned dispatch_start = manual_proc_time();
#endif
            HSD_GObj_RunProcs();
#ifdef VITA_STADIUM_MOTION
            benchmark_motion_tick(temp_r25->unk_0 + 1);
#endif
#ifdef VITA_STADIUM_PROFILE
            manual_times.run_us += manual_proc_time() - dispatch_start;
#elif defined(VITA_ADVENTURE_BENCHMARK)
            extern unsigned trophy_dispatch_us;
            trophy_dispatch_us += manual_proc_time() - dispatch_start;
#endif"""),
            ("        if (!traced_render) {", """#ifdef MANUAL_VS_HARDWARE
        manual_update_end(temp_r25->unk_0);
#endif
        if (!traced_render) {"""),
            ("        notice_begin();", "        if (temp_r25->unk_4 != -2U)", """        if (info->scene_kind == GS_VS || info->scene_kind == GS_SUDDEN_DEATH || info->scene_kind == GS_TRAINING) {
            extern void test_vs_present(unsigned, unsigned);
            test_vs_present(temp_r25->unk_0, temp_r25->unk_4);
        } else {
            if (info->scene_kind == GS_RESULTS) results_prepare();
#ifdef VITA_CLASSIC_FIRST_MATCH
            if (info->scene_kind == GS_INTRO_EASY) classic_prepare();
#endif
            notice_begin();
            HSD_GObj_80390FC0();
            HSD_Init_803755A8();
            HSD_PerfSetDrawTime();
            notice_present();
        }
        // The removed GX submission also set the one-shot render log latch.
        traced_render = 1;
#ifdef MANUAL_VS_HARDWARE
        manual_present_end();
#endif
""")])
    adapt(base / "cobj.c", [
        ("    HSD_RenderPass render_pass;\n    bool result;", "    Mtx44 p;"),
        ("    render_pass = HSD_GetCurrentRenderPass();", "\n}",
         """    _HSD_ZListClear();
    current = cobj;
    makeProjectionMtx(cobj, p);
    notice_camera(p);
    HSD_CObjSetupViewingMtx(cobj);
    return true;""")])
    adapt(base / "dobj.c", [
        ("    HSD_PObj* p;\n\n    HSD_MObjSetCurrent", "\n}", "    notice_draw_object(dobj, vmtx, pmtx);")])
    adapt(base / "pobj.c", [
        ("    HSD_POBJ_INFO(&hsdPObj)->disp =", "    HSD_POBJ_INFO(&hsdPObj)->load =", ""),
        ("    if (shape_set->vertex_desc->comp_type == GX_F32) {\n        memcpy(dst, src_base, sizeof(f32[3]));",
         """    if (shape_set->vertex_desc->comp_type == GX_F32) {
        for (int k = 0; k < 3; ++k) {
            u32 bits;
            memcpy(&bits, (u8*) src_base + k * 4, 4);
            bits = __builtin_bswap32(bits);
            memcpy(&dst[k], &bits, 4);
        }"""),
        ("    interpretShapeAnimDisplayList(pobj, vertex_buffer, normal_buffer);\n}",
         """}

void menu_shape_buffers(HSD_PObj* pobj, f32 (**positions)[3], f32 (**normals)[3])
{
    drawShapeAnim(pobj);
    *positions = vertex_buffer;
    *normals = normal_buffer;
}""")])
    adapt(base / "mobj.c", [
        ("        HSD_MObjCompileTev(mobj);", "        notice_material(mobj);"),
        ("    HSD_MOBJ_INFO(&hsdMObj)->setup =", "    HSD_MOBJ_INFO(&hsdMObj)->load =", ""),
        ("    HSD_MOBJ_INFO(&hsdMObj)->make_texp =", "\n}", "")])
    # The Quaternion-to-Vec3 cast lets ARM LTO discard all three angle stores.
    adapt(base / "tobj.c", [
        ("    Quaternion rot;", "    Vec3 rot;"),
        ("    HSD_MkRotationMtx(m, (Vec3*) &rot);", "    HSD_MkRotationMtx(m, &rot);"),
        ("    HSD_TOBJ_INFO(&hsdTObj)->make_texp = TObjMakeTExp;", "")])
    adapt(base / "sislib.c", [
        ("        HSD_SisLib_804D1124[font_idx] = sis;",
         "        HSD_SisLib_804D1124[font_idx] = sis;\n"
         "        if (sis) notice_font(font_idx, tmp, sis[0]);")])
    adapt(base / "hsd_3A76.c", [
        ("        if (gobj != NULL) {\n            if (text->x4C", "        // first quad",
         """        if (!gobj) OSPanic(__FILE__, __LINE__, "unsupported non-scene SIS text");
        HSD_CObjGetViewingMtx(HSD_CObjGetCurrent(), m);
        if (text->render_callback) text->render_callback(gobj);
"""),
        ("            GXSetTevAlphaIn(", "        if (text->x4E != 0)",
         """            notice_background(m, text->bg_color, min_x, -min_y, max_x, -max_y, text->pos_z);
        }
"""),
        ("                                        if (glyph_idx < 0x4000U) {\n                                            GXInitTexObj",
         "                                glyph_draw_done:",
         """                                        unsigned atlas_slot = glyph_idx < 0x4000U ? tex_offset :
                                            notice_external_glyph(text->font_idx, tex_offset);
                                        notice_glyph(m, text->active_color, atlas_slot, glyph_x, -quad_top,
                                            quad_right, -quad_bottom, text->pos_z, uv_left, uv_top, uv_right, uv_bottom);
                                    }
"""),
        ("            HSD_StateInvalidate(-1);", "            notice_flush_text();")])


def trace_capture_release(path):
    code = path.read_text(encoding="utf-8")
    anchor = "    ftCommon_8007D5D4(fp4);"
    if code.count(anchor) != 1:
        raise ValueError("unexpected throw release")
    hook = """    extern void benchmark_capture_release(Fighter*, Fighter*, float, int);
    benchmark_capture_release(fp2, fp4, vec.y, arg);
"""
    path.write_text(code.replace(anchor, hook + anchor), encoding="utf-8")
    path = path.with_name("ftCo_CapturePulled.c")
    code = path.read_text(encoding="utf-8")
    save = "HSD_JObjGetTranslation(jobj, &fp->x2174);"
    if code.count(save) != 2:
        raise ValueError("unexpected capture translation saves")
    for function, initial in (("ftCo_800DB368", 1), ("ftCo_800DB500", 0)):
        start = code.index(f"void {function}(")
        pos = code.index(save, start, code.index("\n}", start)) + len(save)
        code = code[:pos] + f"""
        extern void benchmark_capture_save(Fighter*, int);
        benchmark_capture_save(fp, {initial});""" + code[pos:]
    path.write_text(code, encoding="utf-8")


def trace_floor_snap(path):
    code = path.read_text(encoding="utf-8")
    # Capture the values already returned by lb_8000B1CC, without evaluating
    # the skeleton a second time or dirtying any joint matrices.
    edits = [
        ("        bottom_y = top_y = vec.y - pos_y;", "        joint_y[0] = vec.y;"),
        *((f"        EXPAND_ECB_FOR(coll->ecb_source.x4.x0.x10C_joint[{i}]);",
           f"        joint_y[{i}] = vec.y;") for i in range(1, 6)),
        ("    coll->desired_ecb.bottom.y = bottom_y;\n    coll->desired_ecb.right.x = right_x;",
         "    benchmark_ecb_load(coll, flags, joint_y);"),
        ("        mpCollInterpolateECB(coll, 1.0F / (steps - step));",
         """        extern void benchmark_ecb_step(CollData*, int, int, int);
        benchmark_ecb_step(coll, step, steps, !!(coll->x130_flags & CollData_X130_Locked));"""),
    ]
    start = code.index("void mpColl_LoadECB_JObj(")
    end = code.index("\n}", start)
    body = code[start:end].replace("    Vec3 vec;", """    Vec3 vec;
    float joint_y[6];
    extern void benchmark_ecb_load(CollData*, unsigned, const float*);""")
    code = code[:start] + body + code[end:]
    for point, trace in edits:
        if code.count(point) != 1:
            raise ValueError(f"unexpected ECB trace point: {point}")
        code = code.replace(point, point + "\n" + trace)
    anchor = "    if (ignore_bottom) {"
    start = code.index("bool mpColl_80044838_Floor(")
    end = code.index("\n}", start)
    if code.count(anchor, start, end) != 1:
        raise ValueError("unexpected floor snap calculation")
    hook = """    extern void benchmark_floor_snap(CollData*, int, int);
    benchmark_floor_snap(coll, ignore_bottom, coll->x38 != mpColl_804D64AC);
"""
    pos = code.index(anchor, start)
    path.write_text(code[:pos] + hook + code[pos:], encoding="utf-8")


def cache_srt_angles(path):
    code = path.read_text(encoding="utf-8")
    calls = "\n".join(f"    f32 {fn}{axis} = {fn}f(vec2->{axis.lower()});"
                      for axis in "XYZ" for fn in ("sin", "cos"))
    if code.count(calls) != 1:
        raise ValueError("unexpected HSD_MtxSRT angle setup")
    replacement = "    f32 sinX, cosX, sinY, cosY, sinZ, cosZ;\n" + "\n".join(
        f"    benchmark_angle(vec2->{axis.lower()}, &sin{axis}, &cos{axis});" for axis in "XYZ")
    path.write_text('#include "notice.h"\n' + code.replace(calls, replacement), encoding="utf-8")


def build(repo, sdk, revision, output, test, dispatch=False, reference=False, stock_link=False, hardware=False, debug_frame_dump=False, trace_match=False, stadium_burst=False, stadium_benchmark=False, stadium_cloak=None, stadium_profile=False, stadium_motion=False, stadium_angles=False, stadium_concat=False, stadium_hot=False, stadium_cpu=False, stadium_prep=None, stadium_480=False, menu_handoff=None, stadium_480_check=False, stadium_fast=None):
    if menu_handoff and (not hardware or stadium_benchmark or trace_match or output.name != f"menu-{menu_handoff}"):
        raise ValueError("Menu handoff requires isolated untraced manual output")
    if stadium_cloak and not stadium_benchmark:
        raise ValueError("Cloak test requires the Stadium benchmark")
    benchmark_dir = f"stadium-cloak-{stadium_cloak}" if stadium_cloak else "stadium-benchmark"
    if stadium_profile:
        if not stadium_benchmark or stadium_cloak:
            raise ValueError("Profiling requires the normal Stadium benchmark")
        benchmark_dir = "stadium-profile"
    if stadium_motion:
        if not stadium_benchmark or stadium_cloak or stadium_profile:
            raise ValueError("Motion tracing requires the normal Stadium benchmark")
        benchmark_dir = "stadium-motion"
    if stadium_angles:
        if not stadium_benchmark or stadium_cloak or stadium_profile or stadium_motion:
            raise ValueError("Angle caching requires the normal Stadium benchmark")
        benchmark_dir = "stadium-angles"
    if stadium_concat:
        if not stadium_benchmark or stadium_cloak or stadium_profile or stadium_motion or stadium_angles:
            raise ValueError("Matrix concatenation requires the normal Stadium benchmark")
        benchmark_dir = "stadium-concat"
    if stadium_hot:
        if not stadium_benchmark or stadium_cloak or stadium_profile or stadium_motion or stadium_angles or stadium_concat:
            raise ValueError("Hot CPU units require the normal Stadium benchmark")
        benchmark_dir = "stadium-hot"
    if stadium_cpu:
        if not stadium_benchmark or stadium_cloak or stadium_profile or stadium_motion or stadium_angles or stadium_concat or stadium_hot:
            raise ValueError("CPU sampling requires the normal Stadium benchmark")
        benchmark_dir = "stadium-cpu"
    if stadium_480_check:
        if stadium_480:
            raise ValueError("Choose either timing or readback")
        stadium_480 = True
    if stadium_fast:
        if stadium_480:
            raise ValueError("Select either the fast trial or the 480p trial")
        stadium_480 = True
        stadium_480_check = stadium_fast.endswith("-check")
    if stadium_prep or stadium_480:
        if (not stadium_benchmark or stadium_cloak or stadium_profile or stadium_motion or stadium_angles
                or stadium_concat or stadium_hot or stadium_cpu or (stadium_prep and stadium_480)):
            raise ValueError("Select one isolated hot Stadium trial")
        stadium_hot = True
        benchmark_dir = "stadium-480" if stadium_480 else f"stadium-prep-{stadium_prep}"
        if stadium_480_check:
            benchmark_dir += "-check"
        if stadium_fast:
            benchmark_dir = f"stadium-fast-{stadium_fast}"
    if stadium_benchmark and (not hardware or trace_match or output.name != benchmark_dir):
        raise ValueError("Stadium benchmark requires isolated untraced hardware output")
    if stadium_burst and not (hardware and trace_match and "stadium-burst" in output.parts):
        raise ValueError("Stadium burst requires an isolated stadium-burst manual trace build")
    if debug_frame_dump and (hardware or not test):
        raise ValueError("Frame dumps require an isolated diagnostic target")
    direct = dispatch and not reference
    manual_stages = hardware and not (stadium_benchmark or trace_match or menu_handoff)
    classic_benchmark = manual_stages and output.name == "classic-benchmark"
    classic_smoke = manual_stages and (output.name == "classic-smoke" or classic_benchmark)
    one_player = manual_stages and not classic_smoke
    trophy_visual = one_player and output.name == "trophy-visual"
    adventure_benchmark = trophy_visual or (one_player and output.name == "adventure-benchmark")
    output.mkdir(parents=True, exist_ok=True)
    graph = output / "scenes.o"
    unresolved = output / "unresolved.txt"
    for artifact in (graph, unresolved, output / "scenes.elf", output / "link.log", output / "callbacks.map",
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
                        "libs/dolphin/src/dolphin/os/OSTime.c",
                        "libs/dolphin/src/dolphin/card/CARDStat.c",
                        "libs/dolphin/src/dolphin/db/db.c",
                        "libs/dolphin/src/dolphin/ar",
                        "libs/dolphin/src/dolphin/ax",
                        "libs/dolphin/src/dolphin/axfx",
                        "libs/dolphin/src/dolphin/mtx",
                        "libs/dolphin/src/dolphin/gx/GXFrameBuf.c",
                        "libs/dolphin/src/dolphin/gx/GXFifo.c",
                        "libs/dolphin/src/dolphin/gx/GXLight.c",
                        "libs/dolphin/src/dolphin/gx/GXAttr.c",
                        "libs/dolphin/src/dolphin/gx/GXMisc.c",
                        "libs/dolphin/src/dolphin/gx/GXTexture.c",
                        "libs/dolphin/src/dolphin/gx/GXTransform.c",
                        "libs/dolphin/src/dolphin/gx/GXTev.c",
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
        if hardware:
            # Fighter preload resolves the common files and every selected slot
            # again on each token change. Index root files once, in disc order.
            anchor = b"s32 DVDConvertPathToEntrynum(const char* pathPtr)"
            scan = b"        for (i = dirLookAt + 1; i < nextDir(dirLookAt);"
            if prefix.count(anchor) != 1 or prefix.count(scan) != 1:
                raise ValueError("unexpected DVDFS lookup")
            prefix = prefix.replace(anchor, b"""static u32 root_files[4096];

static unsigned file_hash(const char* name)
{
    unsigned hash = 0;
    while (*name) hash = hash * 31 + tolower((unsigned char)*name++);
    return hash % 4096;
}

void vita_index_disc(void)
{
    for (u32 i = 1; i < MaxEntryNum; i = entryIsDir(i) ? nextDir(i) : i + 1) {
        unsigned slot = file_hash(FstStringStart + stringOff(i));
        unsigned probes = 0;
        while (root_files[slot]) {
            if (++probes == 4096) return;
            slot = (slot + 1) % 4096;
        }
        root_files[slot] = i;
    }
}

""" + anchor).replace(scan, b"""        if (!dirLookAt && !isDir) {
            unsigned slot = file_hash(ptr);
            for (unsigned n = 0; n < 4096 && root_files[slot]; ++n) {
                i = root_files[slot];
                if (isSame(ptr, FstStringStart + stringOff(i))) return (s32)i;
                slot = (slot + 1) % 4096;
            }
        }
""" + scan)
        (root / "dvdfs.c").write_bytes(prefix)
        # The read-only ISO has no tray. Expose its two live states to the
        # compiler so physical drive error rendering isn't pulled into boot.
        dvd_header = root / "libs/dolphin/include/dolphin/dvd.h"
        text = dvd_header.read_text(encoding="utf-8")
        dvd_header.write_text(text.replace("long DVDGetDriveStatus();", """
BOOL vita_dvd_pending(void);
static inline long DVDGetDriveStatus(void) { return vita_dvd_pending() ? 1 : 0; }
"""), encoding="utf-8")
        # Keep the original queue insertion, periodic alignment and cancellation;
        # the Gekko decrementer/exception handler is replaced by Vita polling.
        alarm = (root / "libs/dolphin/src/dolphin/os/OSAlarm.c").read_text(encoding="utf-8")
        queue = alarm[alarm.index("struct OSAlarmQueue {"):alarm.index("// functions")]
        operations = alarm[alarm.index("void OSCreateAlarm("):alarm.index(
            "static void DecrementerExceptionCallback(", alarm.index("void OSCreateAlarm("))]
        (root / "alarms.inc").write_text(queue + operations)
        clock = (root / "libs/dolphin/src/dolphin/os/OSTime.c").read_text(encoding="utf-8")
        (root / "calendar.c").write_text(
            "#include <dolphin.h>\n#include <dolphin/os/OSTime.h>\n" +
            clock[clock.index("static int YearDays"):clock.index("asm long long OSGetTime")] +
            clock[clock.index("static int IsLeapYear"):], encoding="utf-8")
        status = (root / "libs/dolphin/src/dolphin/card/CARDStat.c").read_text(encoding="utf-8")
        (root / "icon.inc").write_text(status[status.index("static void UpdateIconOffsets"):
                                             status.index("s32 CARDGetStatus")], encoding="utf-8")
        vi = (root / "libs/dolphin/src/dolphin/vi/vi.c").read_text(encoding="utf-8")
        start = vi.index("VIRetraceCallback VISetPreRetraceCallback(")
        end = vi.index("\n}", vi.index("VIRetraceCallback VISetPostRetraceCallback(", start))
        (root / "retrace.inc").write_text(vi[start:end + 2], encoding="utf-8")
        modes = (root / "libs/dolphin/src/dolphin/gx/GXFrameBuf.c").read_text(encoding="utf-8")
        ntsc = "".join(modes[modes.index(f"GXRenderModeObj GXNtsc480{name} ="):
                             modes.index(f"GXRenderModeObj GXNtsc480{end} =")]
                       for name, end in (("IntDf", "IntAa"), ("Prog", "ProgAa")))
        (root / "ntsc.c").write_text("#include <dolphin/gx.h>\n" + ntsc)
        gx = root / "libs/dolphin/src/dolphin/gx"
        fifo = (gx / "GXFifo.c").read_text(encoding="utf-8")
        light = (gx / "GXLight.c").read_text(encoding="utf-8")
        attr = (gx / "GXAttr.c").read_text(encoding="utf-8")
        misc = (gx / "GXMisc.c").read_text(encoding="utf-8")
        scalar = [fifo[fifo.index("void GXInitFifoBase("):fifo.index("void GXSetCPUFifo(")],
                  light[light.index("struct __GXLightObjInt_struct {"):light.index("void GXInitLightAttn(")]]
        tev = (gx / "GXTev.c").read_text(encoding="utf-8")
        for unit, name in ((tev, "GXSetTevOp"), (light, "GXInitLightAttn"), (light, "GXInitLightPos"),
                           (light, "GXInitLightDir"), (light, "GXInitLightColor"),
                           (attr, "GXClearVtxDesc"), (misc, "GXSetMisc")):
            start = unit.index(f"void {name}(")
            body = unit[start:unit.index("\n}", start) + 2]
            if name == "GXClearVtxDesc":
                body = body.replace("gx->vcdLo = 0;", "vita_clear_desc();\n    gx->vcdLo = 0;")
            scalar.append(body)
        texture = (gx / "GXTexture.c").read_text(encoding="utf-8")
        scalar.append(texture[texture.index("static void __GXGetTexTileShift("):
                              texture.index("void __GetImageTileCount(")].replace(
                                  "__cntlzw(", "__builtin_clz("))
        (root / "gx_scalar.inc").write_text("\n".join(scalar), encoding="utf-8")
        native = Path(__file__).resolve().parent
        shutil.copyfile(VITA / "game/texture_swizzle.h", root / "texture_swizzle.h")
        scalar_math(root, stadium_concat)
        # MTXPerspective and MTXOrtho write all four rows.
        vector = root / "src/melee/lb/lbvector.c"
        text = vector.read_text(encoding="utf-8")
        if text.count("    Mtx projMtx;") != 1:
            raise ValueError("Unexpected lbVector projection storage")
        vector.write_text(text.replace("    Mtx projMtx;", "    Mtx44 projMtx;"), encoding="utf-8")
        archive = root / "src/melee/lb/lbarchive.c"
        text = archive.read_text(encoding="utf-8")
        archive.write_text(text.replace("    if (HSD_ArchiveParse(archive, data, length)",
            "    extern void vita_prepare_archive(u32*, size_t);\n"
            "    vita_prepare_archive(data, length);\n"
            "    if (HSD_ArchiveParse(archive, data, length)").replace(
            "        if (symbol == NULL) {\n            return;",
            "        if (symbol == NULL) {\n"
            "            extern void vita_notice_camera(HSD_Archive*);\n"
            "            vita_notice_camera(archive);\n            return;", 1), encoding="utf-8")
        # Redirect only the SIS immediate FIFO writers; HSD still supplies every vertex.
        sis = root / "src/sysdolphin/baselib/hsd_3A76.c"
        text = sis.read_text(encoding="utf-8")
        for call in ("GXPosition3f32", "GXTexCoord2f32", "GXEnd"):
            text = text.replace(call + "(", "vita_" + call + "(")
        if not direct:
            sis.write_text('#include "gx_draw.h"\n' + text, encoding="utf-8")
        for name in ("startup.c", "crash.c", "gx_startup.c", "gx_draw.c", "gx_draw.h", "overlay.c", "display_copy.c", "display_copy.h",
                     "notice.c", "notice.h", "movie.inc", "dvd_io.inc", "audio_startup.c", "audio_startup.h", "ax_native.c", "reverb_std.h",
                     "toy_storage.h", "trophy_metadata.h", "sound_data.h", "card_storage.c", "archive_data.c"):
            shared = name in ("movie.inc", "dvd_io.inc", "crash.c", "gx_startup.c", "gx_draw.c", "gx_draw.h", "display_copy.c",
                              "display_copy.h", "reverb_std.h", "toy_storage.h", "trophy_metadata.h", "sound_data.h", "card_storage.c")
            shutil.copyfile((native.parent if shared else native) / name, root / name)
        toy = root / "src/melee/ty/toy.c"
        text = toy.read_text(encoding="utf-8")
        start = text.index("/* 4A26B8 */ static struct _Toy_804A26B8_t")
        end = text.index("/* 4D5A40 */", start)
        text = text[:start] + "VitaToyStorage vita_toy;\n" + text[end:]
        text = text.replace("&_Toy_804A26B8.x0", "&_Toy_804A26B8")
        start = text.index("void Toy_80311960(void)")
        end = text.index("\n}", start)
        reset = text[start:end].replace("u8* base;", "Toy26B8* base;").replace(
            "(u8*) &_Toy_804A26B8", "&_Toy_804A26B8").replace(
            "((u16*) (base + 0x194))[i + 5]", "base->trophy_flags[i]")
        for index, field in (("CE", "x19C"), ("CD", "x19A"), ("1F4", "selectedIdx"),
                             ("1F5", "selectedTrophyId"), ("1F6", "trophy_count")):
            reset = reset.replace(f"((u16*) base)[0x{index}]", f"base->{field}")
        toy.write_text(text[:start] + reset + text[end:], encoding="utf-8")
        header = toy.with_suffix(".h")
        text = header.read_text(encoding="utf-8")
        text = text.replace("extern u16 Toy_804A284C[302];", '#include "toy_storage.h"')
        header.write_text(text.replace("extern ToyAnimState Toy_804A2AA8;", ""), encoding="utf-8")
        if manual_stages:
            # GCC does not preserve the retail adjacency of the three trophy name arrays.
            display = toy.with_name("tydisplay.c")
            text = display.read_text(encoding="utf-8")
            text = text.replace("temp->arch_names", "_tyDisplay_803B8AE0").replace(
                "tables->arch_names", "_tyDisplay_803B8AE0")
            text = text.replace("*(TyDspArchNames*) tables->jobj_names", "_tyDisplay_803B8988").replace(
                "*(TyDspArchNames*) tables->matanim_names", "_tyDisplay_803B8A34")
            text += """
HSD_Archive* vita_trophy_archive(HSD_Joint* joint)
{
    for (int i = 0; i < 43; ++i) {
        HSD_Archive* a = _tyDisplay_804A2DE8[i];
        if (a && (uintptr_t)joint - (uintptr_t)a->data < a->header.data_size) return a;
    }
    return NULL;
}
"""
            display.write_text(text, encoding="utf-8")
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
        if direct:
            # Synchronous Vita reads can finish the first HPS block before the
            # next mixer tick. Its address edits must not mask the full header.
            text = text.replace("    if (sync & (AX_SYNC_FLAG_COPYLOOP | AX_SYNC_FLAG_COPYLOOPADDR |",
                                "    if (!(sync & AX_SYNC_FLAG_COPYADDR) && (sync & (AX_SYNC_FLAG_COPYLOOP | AX_SYNC_FLAG_COPYLOOPADDR |")
            text = text.replace("AX_SYNC_FLAG_COPYENDADDR | AX_SYNC_FLAG_COPYCURADDR))\n    {",
                                "AX_SYNC_FLAG_COPYENDADDR | AX_SYNC_FLAG_COPYCURADDR)))\n    {")
        # The two packed gain/predictor writes in AXSetVoiceAddr target big-endian u16 pairs.
        for word in ("0x08000000", "0x01000000"):
            if text.count(f"*(dst) = {word};") != 1:
                raise ValueError("unexpected AX PCM gain")
            text = text.replace(f"*(dst) = {word};", f"*(dst) = {word} >> 16;")
        voices.write_text(text, encoding="utf-8")
        driver = root / "src/sysdolphin/baselib/axdriver.c"
        text = driver.read_text(encoding="utf-8").replace(
            "static void AXDriverCallback(void)", "static void AXDriverCallback(int tick)")
        text = text.replace("if (AXDriver_804D77B0 <= bank_idx)",
                            "if (sound_id < 0 || AXDriver_804D77B0 <= bank_idx)")
        text = text.replace("    DVDClose(&fileInfo);", """    DVDClose(&fileInfo);
    vita_sem(AXDriver_804D7798, AXDriver_804D779C);""")
        driver.write_text('#include "sound_data.h"\n' + text, encoding="utf-8")
        audio = root / "src/melee/lb/lbaudio_ax.c"
        text = audio.read_text(encoding="utf-8")
        # Restoring interrupts can deliver the entire DVD/ARQ chain before
        # HSD_SynthSFXLoad returns. Publish the slot before its callback runs.
        queue = "lbl_80433A64[slot] = HSD_SynthSFXLoad(cur_ssm_file, 2, fn_80026C04, 0);"
        if text.count(queue) != 2:
            raise ValueError("unexpected asynchronous sound loads")
        text = text.replace(queue, f"""BOOL previous = OSDisableInterrupts();
        {queue}
        OSRestoreInterrupts(previous);""")
        audio.write_text('#include <dolphin/os.h>\n' + text, encoding="utf-8")
        synth = root / "src/sysdolphin/baselib/synth.c"
        text = synth.read_text(encoding="utf-8")
        # SSM relocation uses numeric u32 nibble addresses, AX consumes hi/lo pairs.
        text = text.replace("                *(u32*) &HSD_Synth_80407FD8.ratioHi =\n                    (65536.0F *",
                            "                u32 pitch = (65536.0F *")
        text = text.replace("                AXSetVoiceSrc(voices[voice_idx], &HSD_Synth_80407FD8);",
                            """                HSD_Synth_80407FD8.ratioHi = pitch >> 16;
                HSD_Synth_80407FD8.ratioLo = pitch;
                AXSetVoiceSrc(voices[voice_idx], &HSD_Synth_80407FD8);""")
        text = text.replace("                AXSetVoiceAddr(voices[voice_idx], &SFX_VOICE(voice_idx)->x10);",
                            """                AXPBADDR addr = SFX_VOICE(voice_idx)->x10;
                u16 hi = addr.currentAddressHi;
                addr.currentAddressHi = addr.currentAddressLo;
                addr.currentAddressLo = hi;
                hi = addr.endAddressHi;
                addr.endAddressHi = addr.endAddressLo;
                addr.endAddressLo = hi;
                hi = addr.loopAddressHi;
                addr.loopAddressHi = addr.loopAddressLo;
                addr.loopAddressLo = hi;
#ifdef VITA_CLASSIC_SMOKE
                if (sfx_id == 0x148) {
                    extern unsigned classic_failure_end;
                    __atomic_store_n(&classic_failure_end,
                        ((u32) addr.endAddressHi << 16) | addr.endAddressLo, __ATOMIC_RELEASE);
                }
#endif
                AXSetVoiceAddr(voices[voice_idx], &addr);""")
        text = text.replace("static u32 hsd_SynthSFXLoadBuf[", "static _Alignas(32) u32 hsd_SynthSFXLoadBuf[")
        # The retail linker placed the bank cursors immediately after the
        # group heads. Vita LTO can place an unrelated DVD queue there.
        cursor = "HSD_Synth_804C2AE0[bank_id + 0x80 / 4] = (void*) offset;"
        if text.count(cursor) != 1:
            raise ValueError("unexpected synth bank cursor")
        text = text.replace(cursor, "hsd_SynthSFXBank[bank_id] = offset;")
        if direct:
            text = text.replace("static struct pstHakoHeader_t {", "static _Alignas(32) struct pstHakoHeader_t {")
            # The first packet goes behind the playing slot. Synchronous reads
            # must not prefetch over the outgoing voice during its AX fade.
            text = text.replace("static int HSD_Synth_804D7760;",
                                "static int HSD_Synth_804D7760, fading_stream;")
            text = text.replace("        HSD_SynthPStreamStart_inline();",
                                "        fading_stream = HSD_Synth_804D7760;\n"
                                "        HSD_SynthPStreamStart_inline();")
            text = text.replace("    HSD_SynthPStreamMasterClockCallback_inline(pos);",
                                "    if (!getNode(fading_stream))\n"
                                "        HSD_SynthPStreamMasterClockCallback_inline(pos);")
            text = text.replace("*(u32*) ((u8*) node->voice[0] + 0x1B2)",
                                "((u32)node->voice[0]->pb.addr.currentAddressHi << 16 | node->voice[0]->pb.addr.currentAddressLo)")
            text = text.replace("    if (pos != HSD_Synth_804D7774) {",
                                '    if (pos >= 3) OSPanic(__FILE__, __LINE__, "HPS buffer index");\n'
                                "    if (pos != HSD_Synth_804D7774) {")
            text = text.replace("                *(u32*) &HSD_Synth_80407FD8.ratioHi =\n                    (u32) (65536.0F *",
                                "                u32 pitch = (u32) (65536.0F *")
            text = text.replace("            }\n            AXSetVoiceSrc(node->voice[i], &HSD_Synth_80407FD8);",
                                """                HSD_Synth_80407FD8.ratioHi = pitch >> 16;
                HSD_Synth_80407FD8.ratioLo = pitch;
            }
            AXSetVoiceSrc(node->voice[i], &HSD_Synth_80407FD8);""")
            text = text.replace("        node->voice_count = entry[3];",
                                "        vita_hps_header(entry);\n        node->voice_count = entry[3];")
            for callback in ("HSD_SynthPStreamFirstHakoHeaderCallback", "HSD_SynthPStreamHakoHeaderCallback"):
                start = text.index("    HSD_DevComRequest(", text.index("void " + callback + "("))
                text = text[:start] + """    vita_hps_block(&pstHakoHeader[HSD_Synth_804D7768]);
    vita_stream_packet(HSD_Synth_804D7780, HSD_Synth_804D7768,
                       pstHakoHeader[HSD_Synth_804D7768].x0, pstHakoHeader[HSD_Synth_804D7768].x4);
""" + text[start:]
        text = text.replace("        HSD_ASSERTREPORT(0xCD,", """        vita_ssm_header(hsd_SynthSFXLoadBuf, hsd_SynthSFXBankHead[bankID + 1] - hsd_SynthSFXBank[bankID],
                        HSD_Synth_804C2A60[0].entrynum, bankID);
        HSD_ASSERTREPORT(0xCD,""")
        text = text.replace("        bankID = HSD_Synth_804C2A60[0].bankID;", """        vita_ssm_records(HSD_Synth_804D7734, hsd_SynthSFXLoadBuf);
        bankID = HSD_Synth_804C2A60[0].bankID;""")
        synth.write_text('#include "sound_data.h"\n' + text, encoding="utf-8")
        devcom = root / "src/sysdolphin/baselib/devcom.c"
        text = devcom.read_text(encoding="utf-8")
        if direct:
            call = "DVDReadAsyncPrio(&fileinfo,"
            if text.count(call) != 2:
                raise ValueError("unexpected DevCom memory or relay read")
            text = '#include <melee/lb/lbdvd.h>\n' + text.replace(call, """vita_read_devcom(
                    dvdDC->callback == lbDvd_80017E64, dvdDC->type == 0x23 ? dvdDC->size : 0,
                    &fileinfo,""")
            text = text.replace("#include <dolphin/dvd.h>", """#include <dolphin/dvd.h>
void vita_read_devcom(BOOL, size_t, DVDFileInfo*, void*, s32, s32, DVDCallback, s32);""")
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
        # DVDInit loads the SIS atlas from the DOL. Debug fonts and MSL FILE
        # internals are still unavailable.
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
            if stadium_burst:
                flags.append("-DVITA_STADIUM_BURST")
            if trace_match:
                flags.append("-DVITA_TRACE_MATCH")
                collision = root / "src/melee/ft/ftcoll.c"
                source = collision.read_text(encoding="utf-8")
                limit = "                    if (scaled_dmg > 500.0f) {"
                if source.count(limit) != 1:
                    raise ValueError("unexpected fighter item damage check")
                collision.write_text(source.replace(limit, """                    if (item->xDC8_word.flags.x14 || scaled_dmg > 500.0f) {
                        extern void trace_item_damage(Item*, Fighter*, float, float, float, float, float, float);
                        trace_item_damage(item, fp, hit->damage, it_804D6D28->x80_float[5],
                                          it_804D6D28->x80_float[6], raw_dmg, f3, scaled_dmg);
                    }
""" + limit), encoding="utf-8")
                proc = root / "src/sysdolphin/baselib/gobj.c"
                source = proc.read_text(encoding="utf-8")
                invoke = "                    proc->on_invoke(proc->gobj);"
                if source.count(invoke) != 1:
                    raise ValueError("unexpected GObj dispatch")
                proc.write_text(source.replace(invoke, """                    extern unsigned match_calls[24];
                    if (gobj->p_link < 24) ++match_calls[gobj->p_link];
""" + invoke), encoding="utf-8")
            if debug_frame_dump:
                flags.append("-DVITA_DEBUG_FRAME_DUMP")
            if not reference:
                flags.append("-DVITA_MIXER")
                # Preserve AX voice admission and callbacks, not DSP command lists.
                ax = ax_dir / "AX.c"
                ax.write_text(ax.read_text(encoding="utf-8").replace(
                    "    __AXClInit();", "").replace("    __AXClQuit();", ""), encoding="utf-8")
            if dispatch:
                bound_dispatch(root, direct, stock_link, classic=manual_stages, classic_smoke=classic_smoke,
                               one_player=one_player)
                flags.append("-DTEST_DISPATCH")
                if direct:
                    main = direct_notice(root, main, stock_link, hardware, one_player)
                    flags.extend(["-DDIRECT_NOTICE", "-DVITA_MATCH_STORAGE"])
                    if stock_link:
                        flags.append("-DSTOCK_CALLBACKS")
                    if hardware:
                        flags.append("-DMANUAL_VS_HARDWARE")
                        if manual_stages:
                            flags.extend(["-DVITA_STADIUM_FAST", "-DVITA_WORLD_W=960", "-DVITA_WORLD_H=544",
                                          "-DVITA_CLASSIC_FIRST_MATCH", "-DVITA_REGULAR_ENDING"])
                            if classic_smoke:
                                flags.append("-DVITA_CLASSIC_SMOKE")
                            if classic_benchmark:
                                flags.append("-DVITA_CLASSIC_BENCHMARK")
                            if one_player:
                                flags.append("-DVITA_ONE_PLAYER")
                            if adventure_benchmark:
                                flags.append("-DVITA_ADVENTURE_BENCHMARK")
                        if menu_handoff:
                            flags.append(f"-DVITA_MENU_HANDOFF={int(menu_handoff == 'pooled')}")
                    if stadium_benchmark:
                        flags.append("-DVITA_STADIUM_BENCHMARK")
                        if stadium_concat:
                            flags.append("-DVITA_STADIUM_CONCAT")
                        if stadium_hot:
                            flags.append("-DVITA_STADIUM_HOT")
                        if stadium_cpu:
                            flags.append("-DVITA_STADIUM_CPU")
                        if stadium_prep:
                            flags.append(f"-DVITA_STADIUM_PREP={int(stadium_prep == 'before')}")
                        if stadium_480:
                            flags.append("-DVITA_STADIUM_480")
                        if stadium_480_check:
                            flags.append("-DVITA_STADIUM_480_CHECK")
                        if stadium_fast:
                            aux = ax_dir / "AXAux.c"
                            code, count = re.subn(r"^    __AXCallbackAux[AB] = callback;", r"    extern void vita_mix_join(void);\n    vita_mix_join();\n\g<0>",
                                                  aux.read_text(encoding="utf-8"), flags=re.M)
                            if count != 2:
                                raise ValueError("unexpected aux callback registration")
                            aux.write_text(code, encoding="utf-8")
                            width, height = {"480": (848, 480), "408": (720, 408)}[stadium_fast.split("-")[0]]
                            flags.extend(["-DVITA_STADIUM_FAST", "-DVITA_MIX_WORKER",
                                          f"-DVITA_WORLD_W={width}", f"-DVITA_WORLD_H={height}"])
                        if stadium_profile:
                            flags.append("-DVITA_STADIUM_PROFILE")
                        if stadium_motion:
                            flags.append("-DVITA_STADIUM_MOTION")
                            trace_floor_snap(root / "src/melee/mp/mpcoll.c")
                            trace_capture_release(root / "src/melee/ft/kinds/ftCommon/ftCo_Throw.c")
                        if stadium_angles:
                            flags.append("-DVITA_STADIUM_ANGLES")
                            cache_srt_angles(root / "src/sysdolphin/baselib/mtx.c")
                        if stadium_cloak:
                            flags.extend(["-DVITA_STADIUM_CLOAK", f"-DVITA_CLOAK_{stadium_cloak.upper()}"])
                        dispatch_path = root / "src/melee/gm/gm_1A3F.c"
                        code = dispatch_path.read_text(encoding="utf-8")
                        for anchor, replacement in (
                            ("    state_machine.routing.prev_mode = GM_COUNT;",
                             "    state_machine.routing.curr_mode = GM_VS;\n    state_machine.routing.prev_mode = GM_COUNT;"),
                            ("    while (!sm->pending_mode_change) {",
                             "    extern void benchmark_vs_mode(void);\n    benchmark_vs_mode();\n    while (!sm->pending_mode_change) {"),
                            ("    preloadState(state);",
                             "    preloadState(state);\n    extern void benchmark_vs_setup(int);\n    benchmark_vs_setup(state->info.scene_kind);"),
                        ):
                            if code.count(anchor) != 1:
                                raise ValueError(f"unexpected benchmark dispatch: {anchor}")
                            code = code.replace(anchor, replacement)
                        dispatch_path.write_text(code, encoding="utf-8")
            # Keep the ELF within the Windows vita-elf-create converter's limits.
            flags.append("-flto")
            prefix, boundary, _ = main.partition("    gm_801A4510();")
            if not boundary or prefix.count("int main(void)") != 1:
                raise ValueError("unexpected startup boundary")
            # The bounded master-disc test cannot connect to a development EXI server.
            start = prefix.index(" &&\n        hsd_803931A4(-1)")
            end = prefix.index("    db_InitScreenshot();", start)
            prefix = prefix[:start] + ')\n        OSPanic(__FILE__, __LINE__, "EXI debugger requested");\n\n' + prefix[end:]
            (root / "src/melee/gm/startup.inc").write_text(
                prefix.replace("int main(void)", "static void startup(void)") +
                (boundary if dispatch else "") + "\n}\n", encoding="utf-8")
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

int test_sem(void)
{
    if (AXDriver_804D779C != 132184 || AXDriver_804D77B0 != 55 ||
        AXDriver_804D77B8 != 4035 || !AXDriver_804D77BC ||
        AXDriver_804D77B4[1] != 528) return 0;
    for (int i = 0; i < AXDriver_804D77B8; ++i) {
        uintptr_t offset = (uintptr_t) AXDriver_804D77BC[i] - (uintptr_t) AXDriver_804D7798;
        if (offset < 16380 || offset > AXDriver_804D779C - 4 || (offset & 3)) return 0;
    }
    return 1;
}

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
            with synth.open("a", encoding="utf-8") as unit:
                unit.write("""
int test_bank_bytes(void)
{
    return hsd_SynthSFXBankNum == 3 && hsd_SynthSFXBankHead[3] == hsd_SynthSFXBankAREnd
        ? hsd_SynthSFXBankAREnd - hsd_SynthSFXBankHead[0] : -1;
}

int test_group(int bank, int entry, int first, int count, int bytes)
{
    struct SfxLoadStreamNode* node = (void*) HSD_Synth_804C2AE0[bank];
    while (node && node->x4 != entry) node = node->x0;
    if (!node || node->x8 != first || node->xC != count || node->x14 != bytes ||
        node->x10 < hsd_SynthSFXBankHead[bank] ||
        node->x10 + bytes > hsd_SynthSFXBank[bank]) return -1;
    for (int i = first; i < first + count; ++i) {
        struct SfxLoadStreamNode* sound = hsd_SynthSFXDataHash[i & 31];
        while (sound && sound->x4 != i) sound = sound->x0;
        if (!sound || sound->x8 < 1 || sound->x8 > 2 || sound->xC <= 0) return -1;
        for (int ch = 0; ch < sound->x8; ++ch) {
            u32* voice = (u32*) ((u8*) sound + 16 + 64 * ch);
            if (voice[3] < node->x10 * 2 || voice[3] > voice[2] ||
                voice[2] >= (node->x10 + bytes) * 2) return -1;
        }
    }
    return node->x10;
}
""")
            menu = (root / "src/melee/mn/mnmain.c").read_text(encoding="utf-8")
            request = menu.split('lbArchive_LoadSymbols(\n            "MnMaAll",', 1)[1].split("0);", 1)[0]
            roots = re.findall(r'"\w+"', request)
            if len(roots) != 83:
                raise ValueError("unexpected MnMaAll roots")
            (root / "menu-roots.inc").write_text(",\n".join(roots))
            shutil.copyfile(native / "boot_dependencies.c", root / "boot_dependencies.c")
            if hardware:
                for name in ("boot_dependencies.c", "startup.c", "card_storage.c"):
                    path = root / name
                    source = path.read_text(encoding="utf-8")
                    profile = "MLVSM0001-bench" if stadium_benchmark else "MLVSM0001"
                    if adventure_benchmark:
                        profile = "MLVSM0001-event"
                        if name == "boot_dependencies.c":
                            memory = root / "src/sysdolphin/baselib/memory.c"
                            text = memory.read_text(encoding="utf-8")
                            guard = "    HSD_ASSERT(52, adr);"
                            if text.count(guard) != 1:
                                raise ValueError("unexpected HSD allocation guard")
                            memory.write_text(text.replace(guard, """    if (!adr)
        OSPanic(__FILE__, __LINE__, "allocation bytes=%ld heap=%d free=%ld caller=%p",
                (long)size, HSD_GetHeap(), OSCheckHeap(HSD_GetHeap()), __builtin_return_address(0));
""" + guard), encoding="utf-8")
                            event_menu = root / "src/melee/mn/mnevent.c"
                            text = event_menu.read_text(encoding="utf-8")
                            select = "gm_801BEB74(data->first_event + data->page);"
                            if text.count(select) != 1:
                                raise ValueError("unexpected event menu selection")
                            event_menu.write_text(text.replace(select, """extern unsigned trophy_event;
            gm_801BEB74(trophy_event - 1);"""), encoding="utf-8")
                            event_game = root / "src/melee/gm/gmevent.c"
                            text = event_game.read_text(encoding="utf-8")
                            draw = "    return chars[HSD_Randi(count)];"
                            if text.count(draw) != 1:
                                raise ValueError("unexpected event roster draw")
                            event_game.write_text(text.replace(draw, """    extern unsigned trophy_seed;
    if (arg1 == 1) *HSD_RandSeedPtr = trophy_seed;
""" + draw), encoding="utf-8")
                    if classic_benchmark:
                        profile = "MLVSM0001-classic"
                    if menu_handoff:
                        profile = "MLVSM0001-menu"
                    if stadium_cloak:
                        profile = "MLVSM0001-cloak"
                    source = source.replace("ux0:data/MLNAT0001", "ux0:data/" + profile)
                    source = source.replace("ux0:data/GALE01.iso", "ux0:data/melee/GALE01.iso")
                    path.write_text(source, encoding="utf-8")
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
                "aobj", "axdriver", "card", "controller", "crypt", "devcom", "displayfunc", "fobj", "id",
                "class", "list", "lobj", "memory", "mtx", "rumble", "sislib",
                "pobj", "quatlib", "random", "robj", "shadow", "tev"))
            sources.extend(Path("src/melee/lb") / f"{name}.c" for name in (
                "lb_0195", "lbarq", "lbcardgame", "lbcardnew", "lbdvd", "lbheap", "lbmemory", "lbsnap",
                "lbtime", "lbmthp", "lblanguage", "lb_00B0", "lb_0192", "lbfile"))
            sources.extend(map(Path, ("src/melee/gm/gm_1601.c", "src/melee/gm/gmvs.c",
                                      "src/melee/mn/mnname.c", "src/melee/mn/mnnamenew.c")))
            if dispatch:
                sources.append(Path("src/melee/gr/stage.c"))
                if direct:
                    sources.extend(demo_preload_sources(root, stock_link))
                    if stock_link:
                        sources = list(dict.fromkeys([*sources, *stock_sources(root)]))
                    if manual_stages:
                        sources.append(Path("src/melee/gm/gm_1832.c"))
                    if one_player:
                        sources.extend(map(Path, ("src/melee/gm/gm_19EF.c", "src/melee/mn/mnevent.c")))
                        sources.extend(path.relative_to(root) for path in sorted((root / "src/melee/vi").glob("*.c")))
                    if classic_smoke or one_player:
                        sources.extend(Path("src/melee/gm") / f"{name}.c" for name in (
                            "gmgover", "gmregtyfall", "gm_1A7A", "gmregenddisp",
                            "gmstaffroll", "gmmovieend", "gm_1A9B", "gm_1BFA", "gmapproach"))
                        sources.append(Path("src/melee/if/ifprize.c"))
                    sources.extend(Path("src/sysdolphin/baselib") / f"{name}.c"
                                   for name in ("particle", "generator", "psappsrt", "hsd_3A64"))
                    sources.append(Path("src/melee/lb/lbspdisplay.c"))
                    sources.extend(Path("src/melee/mn") / f"{name}.c" for name in (
                        "mn_22EC", "mnmain", "mnmainrule", "mnitemsw", "mngallery", "mnsnap", "mncharsel",
                        "mnruleplus", "mnstagesw", "mnstagesel", "mnhyaku"))
                    sources.extend(Path("src/melee/gm") / f"{name}.c" for name in (
                        "gmmenu", "gmmenumode", "gmopening", "gmtitle", "gmtitlemode", "gm_181A",
                        "gmvsmode", "gm_1B03", "gm_17C0",
                        "gmregcommon"))
                sources.extend(Path("src/melee/gm") / f"{name}.c" for name in (
                    "gm_16F1", "gm_1736", "gm_1884", "gmscdata", "gmscene", "gm_1A36", "gmvsmelee", "gm_1ADD",
                    "gmscmemcard", "gmclassic", "gmadventure", "gmallstar", "gmcameramode",
                    "gmevent", "gmfixedcamera", "gmgiant", "gmhomerun", "gminvisible",
                    "gmlightning", "gmmultiman", "gmsinglebutton", "gmslomo", "gmstamina",
                    "gmsupersudden", "gmtiny", "gmtrainingmode"))
                sources.extend(map(Path, ("src/sysdolphin/baselib/hsd_3A76.c", "src/melee/lb/lb_013B.c")))
                sources.extend(Path("src/sysdolphin/baselib") / f"{name}.c" for name in (
                    "gobj", "gobjinit", "gobjproc", "gobjgxlink", "gobjobject", "gobjplink",
                    "gobjuserdata", "hsd_3910", "hsd_3924", "sobjlib", "cobj", "wobj", "fog",
                    "jobj", "dobj", "mobj", "tobj", "object", "bytecode", "util", "hash", "spline",
                    "texp", "texpdag", "perf", "hsd_392C", "hsd_3933"))
        else:
            entry.write_text(main.replace("int main(void)", "static int game_main(void)") + """
void vita_launch(int argc, char** argv);
int main(int argc, char** argv)
{
    vita_launch(argc, argv);
    return game_main();
}
""", encoding="utf-8")
        if not test or dispatch:
            sources.extend(Path("src/melee/if") / f"{name}.c" for name in (
                "if_2FF2", "textdraw", "textlib_1"))
        sources.extend(map(Path, ("src/melee/db/dbitem.c", "src/melee/db/dbscreenshot.c",
                                  "scalar_math.c", "libs/dolphin/src/dolphin/mtx/mtx44.c")))
        sources.extend((toy.relative_to(root), Path("src/melee/ty/tydisplay.c"),
                        Path("calendar.c"), Path("card_storage.c"), Path("archive_data.c")))
        sources.extend(sorted(path.relative_to(root) for path in ax_dir.glob("AX*.c")))
        sources.extend((fx / name).relative_to(root) for name in ("axfx.c", "delay.c", "reverb_std.c"))
        sources.extend(map(Path, ("startup.c", "crash.c", "gx_startup.c", "gx_draw.c", "overlay.c", "display_copy.c", "ax_native.c",
                                  "audio_startup.c", "libs/dolphin/src/dolphin/ar/arq.c",
                                  "dvdfs.c", "ntsc.c", "src/melee/db/dbinit.c",
                                  "libs/dolphin/src/dolphin/pad/PadClamp.c")))

        if direct:
            for name in ("jpeg_hw.c", "jpeg_hw.h", "point_sprite.h"):
                shutil.copyfile(VITA / "game" / name, root / name)
            sources.append(Path("jpeg_hw.c"))
            sources = [p for p in sources if p.name not in ("gx_startup.c", "gx_draw.c", "display_copy.c")]
            for name in ("texture_decoder.c", "texture_decoder.h", "gx_decoder.c", "gx_decoder.h"):
                shutil.copyfile(VITA / name, root / name)
            shutil.copyfile(native / "title.c", root / "title.c")
            if manual_stages:
                shutil.copyfile(native / "stage_fog.inc", root / "stage_fog.inc")
                shutil.copyfile(native / "vortex.inc", root / "vortex.inc")
            sources.extend(map(Path, ("notice.c", "title.c", "texture_decoder.c")))
            shutil.copyfile(native / "demo_draw.c", root / "demo_draw.c")
            shutil.copyfile(native / "ground_vertices.inc", root / "ground_vertices.inc")
            if stock_link:
                shutil.copyfile(native / "pause_buttons.h", root / "pause_buttons.h")
                subprocess.run([sys.executable, VITA / "generate_pause_exit_prompt.py",
                                "--buttons-only", root / "vita_pause_buttons.inc"], check=True)
            sources.extend(map(Path, ("demo_draw.c", "gx_decoder.c")))
        if test and not reference:
            sources = [p for p in sources if p.name not in ("AXOut.c", "AXCL.c")]

        profiler = os.environ.get("MELEE_VITA_PROFILER")
        if profiler:
            if stadium_fast != "480-check":
                raise ValueError("MELEE_VITA_PROFILER requires -StadiumFast 480-check")
            for src in ("src/vitaprofiler.c", "include/vitaprofiler.h"):
                shutil.copyfile(Path(profiler) / src, root / Path(src).name)
            shutil.copyfile(native / "match_profile.h", root / "match_profile.h")
            sources.append(Path("vitaprofiler.c"))

        hot_units = {
            Path("src/sysdolphin/baselib") / name for name in ("aobj.c", "fobj.c", "jobj.c")
        } | {
            Path("src/melee") / name for name in (
                "ft/ftanim.c", "ft/ft_081B.c", "mp/mpcoll.c", "mp/mplib.c")
        }
        if stadium_hot and not hot_units.issubset(sources):
            raise ValueError(f"Missing hot CPU units: {hot_units.difference(sources)}")

        def compile_unit(path):
            obj = path.with_suffix(".o")
            # robj.c builds its HSD_Rvalue chain through an HSD_SList sentinel.
            abi = ["-fno-strict-aliasing"] if path.parent.name == "ax" or path.name in (
                "ax_native.c", "toy.c", "synth.c", "axdriver.c", "particle.c", "generator.c",
                "robj.c") else []
            if path.name == "overlay.c" and not direct:
                abi.append("-DVITA_XFB")
            if profiler and path.name in ("boot_dependencies.c", "demo_draw.c", "ax_native.c",
                                          "audio_startup.c"):
                abi.extend(["-include", "match_profile.h"])
            if hardware and path in (Path("demo_draw.c"), Path("title.c"), Path("texture_decoder.c")):
                abi.append("-O3")
            if stadium_fast and path.name in ("ax_native.c", "axfx.c", "delay.c", "reverb_std.c"):
                abi.extend(["-O3", "-fno-strict-aliasing"])
            if stadium_hot and path in hot_units:
                abi.extend(["-O3", "-fno-strict-aliasing", "-ffp-contract=off"])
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
        libs = ["-lvita2d", "-lm", "-lSceLibKernel_stub", "-lSceSysmem_stub", "-lSceProcessmgr_stub",
                "-lSceDisplay_stub", "-lSceCtrl_stub", "-lSceIofilemgr_stub", "-lSceGxm_stub",
                "-lSceAudio_stub", "-lSceAppMgr_stub", "-lSceCommonDialog_stub"]
        if direct:
            libs[:0] = ["-lturbojpeg", "-lSceJpeg_stub"]
        if hardware:
            libs.append("-lScePower_stub")
        if stadium_fast:
            # Runtime shader compiler, for the GPU skinning trial.
            libs[:0] = ["-lvitashark", "-lSceShaccCgExt", "-ltaihen_stub", "-lSceShaccCg_stub"]
        link = [gcc, "-fno-short-enums", "-Wl,--gc-sections", "-Wl,-q",
                "-Wl,-z,max-page-size=4096", "-Wl,-z,nocopyreloc"]
        if test:
            # vita-elf-create appends module metadata and import stubs to RX.
            # The Vita linker script reserves this space before aligning RW.
            link.append("-Wl,--defsym=__sce_headroom=4096")
            if stock_link:
                link.append(f"-Wl,-Map={output / 'callbacks.map'},--cref")
            with (output / "link.log").open("wb") as log:
                result = subprocess.run([*link, "-flto", "@objects.rsp", *libs, "-o", output / "native.elf"],
                                        cwd=root, stderr=log, stdout=log)
            if result.returncode:
                raise SystemExit(f"Boot dependency link failed. See {output / 'link.log'}")
            if direct:
                symbols = subprocess.check_output([nm, output / "native.elf"], text=True)
                if hardware:
                    for symbol in ("movie_worker", "preload_worker", "sceJpegDecodeMJpegYCbCr",
                                   "tjDecompress2", "vita2d_start_drawing_advanced"):
                        if not re.search(rf"^[\da-f]+ [Tt] {symbol}(?:\.|$)", symbols, re.M):
                            raise SystemExit(f"Missing manual VS fast path: {symbol}")
                if stadium_480_check and "sceDisplayGetFrameBuf" not in symbols:
                    raise SystemExit("Missing 480p display readback")
                if classic_smoke and not classic_benchmark and "sceDisplayGetFrameBuf" not in symbols:
                    raise SystemExit("Missing Classic display readback")
                if trophy_visual and "sceDisplayGetFrameBuf" not in symbols:
                    raise SystemExit("Missing trophy scanout")
                if not (debug_frame_dump or stadium_burst or stadium_480_check or classic_smoke or trophy_visual) and "sceDisplayGetFrameBuf" in symbols:
                    raise SystemExit("Unexpected display readback in non-diagnostic ELF")
                if stock_link:
                    required = ("Fighter_Create", "Fighter_ChangeMotionState", "ftCa_Init_OnLoad",
                                "ftMr_Init_OnLoad", "ftLk_Init_OnLoad", "ftKp_Init_OnLoad", "ftMt_Init_OnLoad",
                                "ftSs_Init_OnLoad", "ftDk_Init_OnLoad",
                                "ftDr_Init_OnLoad", "ftYs_Init_OnLoad",
                                "ftFx_Init_OnLoad", "ftFc_Init_OnLoad", "ftPk_Init_OnLoad", "ftPc_Init_OnLoad",
                                "ftCl_Init_OnLoad", "ftMs_Init_OnLoad", "ftFe_Init_OnLoad",
                                "ftGn_Init_OnLoad", "ftLg_Init_OnLoad", "ftGw_Init_OnLoad", "ftNs_Init_OnLoad",
                                "ftKb_Init_OnLoad", "ftPr_Init_OnLoad", "ftPe_Init_OnLoad", "ftZd_Init_OnLoad",
                                "ftSk_Init_OnLoad", "ftPp_Init_OnLoad", "ftNn_Init_OnLoad",
                                "ftMh_Init_OnLoad", "ftCh_Init_OnLoad", "ftBo_Init_OnLoad",
                                "ftGl_Init_OnLoad", "ftSb_Init_OnLoad", "ftSb_WaitReverse_Phys",
                                "itMasterHandLaser_Logic84_EvtUnk",
                                "itMasterHandBullet_Logic85_EvtUnk", "itCrazyHandBomb_Logic86_EvtUnk",
                                "ftCo_Wait_Anim", "ftCo_800D34E0",
                                "Fighter_procHitlag", "Fighter_procAnim", "Fighter_procCpu", "Fighter_procInput",
                                "Fighter_procUpdate", "Fighter_procMap", "Fighter_procIK", "Fighter_procAccessory",
                                "Fighter_procCollPos", "Fighter_procGrabColl", "Fighter_procAttackColl",
                                "Fighter_procCollResolve", "Fighter_procDynamics", "Fighter_procCamera",
                                "Fighter_procPlayer")
                    missing = [s for s in required if not re.search(rf"^[\da-f]+ [Tt] {s}(?:\.|$)", symbols, re.M)]
                    if missing:
                        raise SystemExit(f"Missing stock callbacks: {missing}")
                forbidden = re.findall(r"^\w+ [Tt] ((?:GX[A-Z]|DSP[A-Z]|HSD_VICopy|HSD_MObjCompileTev|"
                                       r"__AXNextFrame|__AXWriteToCommandList|vita_vi_latch)\w*)", symbols, re.M)
                platform = ["sceGxmDraw", "sceAudioOutOutput", "sceIoPread"]
                if stadium_benchmark or menu_handoff or classic_smoke or adventure_benchmark:
                    if "sceCtrlPeekBufferPositive" in symbols:
                        forbidden.append("sceCtrlPeekBufferPositive")
                else:
                    platform.append("sceCtrlPeekBufferPositive")
                missing = [s for s in platform if f" T {s}\n" not in symbols]
                if forbidden or missing:
                    raise SystemExit(f"Unexpected direct guest platform linkage: {forbidden}, missing: {missing}")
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
    parser.add_argument("--boot-dispatch", action="store_true")
    parser.add_argument("--reference-display", action="store_true")
    parser.add_argument("--stock-link", action="store_true", help="Link-only Captain/Link callback audit")
    parser.add_argument("--manual-vs-hardware", action="store_true")
    parser.add_argument("--menu-handoff", choices=("control", "pooled"))
    parser.add_argument("--stadium-benchmark", action="store_true")
    parser.add_argument("--stadium-profile", action="store_true")
    parser.add_argument("--stadium-motion", action="store_true")
    parser.add_argument("--stadium-angles", action="store_true")
    parser.add_argument("--stadium-concat", action="store_true")
    parser.add_argument("--stadium-hot", action="store_true")
    parser.add_argument("--stadium-cpu", action="store_true")
    parser.add_argument("--stadium-prep", choices=("before", "after"))
    parser.add_argument("--stadium-480", action="store_true")
    parser.add_argument("--stadium-480-check", action="store_true")
    parser.add_argument("--stadium-fast", choices=("480", "408", "480-check", "408-check"))
    parser.add_argument("--stadium-cloak", choices=("control", "solo", "refract", "combined"))
    parser.add_argument("--trace-match", action="store_true")
    parser.add_argument("--stadium-burst", action="store_true")
    parser.add_argument("--debug-frame-dump", action="store_true")
    args = parser.parse_args()
    if args.trace_match and not args.manual_vs_hardware:
        parser.error("--trace-match requires --manual-vs-hardware")
    if args.manual_vs_hardware:
        args.stock_link = True
    if args.stock_link and (args.reference_display or args.boot_dispatch or args.boot_dependencies):
        parser.error("--stock-link is a separate ELF-only check")
    build(args.repo.resolve(), args.sdk.resolve(), args.revision, args.output.resolve(),
          args.boot_dependencies or args.boot_dispatch or args.reference_display or args.stock_link,
          args.boot_dispatch or args.reference_display or args.stock_link, args.reference_display, args.stock_link,
          args.manual_vs_hardware, args.debug_frame_dump, args.trace_match, args.stadium_burst, args.stadium_benchmark,
          args.stadium_cloak, args.stadium_profile, args.stadium_motion, args.stadium_angles, args.stadium_concat,
          args.stadium_hot, args.stadium_cpu, args.stadium_prep, args.stadium_480, args.menu_handoff,
          args.stadium_480_check, args.stadium_fast)
