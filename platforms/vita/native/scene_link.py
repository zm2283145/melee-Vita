"""Compile the pinned scene graph or a bounded test of its startup dependencies."""

import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile


def scalar_math(root):
    mtx = root / "libs/dolphin/src/dolphin/mtx"
    parts = ["#include <dolphin.h>\n#include <math.h>\n#include <dolphin/mtx.h>"]
    for unit, names in (
            ("mtx", "Identity Copy Concat Inverse RotTrig RotAxisRad Scale Quat LookAt"),
            ("mtxvec", "MultVec MultVecSR"),
            ("vec", "Add Subtract Scale Normalize SquareMag Mag DotProduct CrossProduct")):
        source = (mtx / (unit + ".c")).read_text(encoding="utf-8")
        for name in names.split():
            symbol = ("C_VEC" if unit == "vec" else "C_MTX") + name
            body = re.search(rf"^(?:void|f32|u32) {symbol}\(.*?^}}", source, re.M | re.S)
            if not body:
                raise ValueError(symbol)
            parts.append(body[0])
            if name != "LookAt":
                parts.append(f'extern __typeof__({symbol}) PS{symbol[2:]} __attribute__((alias("{symbol}")));')
        if unit == "mtx":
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


def demo_preload_sources(root):
    # Keep the original indices for the eight demo picks and the Home-Run
    # and Multi-Man character-select preloads. Never substitute a stage.
    gr = root / "src/melee/gr"
    ground = (gr / "ground.c").read_text(encoding="utf-8")
    start = ground.index("static StageData* stage_datas[111]")
    table = ground[start:ground.index("};", start) + 2]
    stages = ("grcastle", "grkongo", "grgreatbay", "grzebes", "grstory",
              "grizumi", "grcorneria", "grpstadium", "grhomerun", "grbattle")
    names = {}
    for unit in stages:
        path = gr / f"{unit}.c"
        source = path.read_text(encoding="utf-8")
        match = re.search(r"StageData (\w+_StageData) = \{(.*?)\};", source, re.S)
        if not match or "&" + match[1] not in table:
            raise ValueError(f"missing stage descriptor: {unit}")
        fields = [field.strip() for field in match[2].split(",")]
        # Keep each original fog/light selector without linking object ticks.
        callbacks = re.search(rf"StageCallbacks {fields[1]}\[.*?\] = \{{(.*?)\n\}};", source, re.S)
        if not callbacks:
            raise ValueError(f"missing stage callbacks: {unit}")
        rows = re.findall(r"\{([^{}]*)\}", callbacks[1])
        flags = [row.strip().rstrip(",").split(",")[-1].strip() for row in rows]
        names[match[1]] = len(flags)
        source = (source[:match.start(2)] + f"""
    .grkind = {fields[0]}, .callbacks = {fields[1]}, .data1 = {fields[2]}, .on_init = {fields[3]},
    .on_touch_line = {fields[8]}, .on_check_shadow_render = {fields[9]},
""" + source[match.end(2):])
        # Preserve the complete first callback row, including the stage's
        # own object initializer. Later objects still supply light selectors.
        init = source.index(f"void {fields[3]}(void)\n{{")
        end = source.index("\n}", init)
        first = re.search(r"\n    (gr\w+)\((\d+)\);", source[init:end])
        if not first:
            raise ValueError(f"missing first stage object: {unit}")
        source = source[:init + first.end()] + source[end:]
        selectors = ",\n".join("    {" + rows[i] + "}" if i == int(first[2])
                                else f"    {{ .x10.flags = {flag} }}" for i, flag in enumerate(flags))
        source = source.replace(callbacks[1], "\n" + selectors)
        # RGB565 allocations use complete 4x4 tiles.
        source = re.sub(r"GXGetTexBufferSize\((\w+), (\w+), 4, (?:0|'\\0'), 0\)",
                        r"(((\1 + 3) & ~3) * ((\2 + 3) & ~3) * 2)", source)
        path.write_text(source, encoding="utf-8")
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
    return fighters + [Path("src/melee/gr") / f"{unit}.c" for unit in stages] + [Path("src/melee") / name for name in (
        "gr/ground.c", "gr/grdatfiles.c", "gr/grbigblue.c",
        "it/item.c", "it/iteffect.c", "it/it_3F14.c", "it/itspawn.c", "it/it_26B1.c",
        "gr/grdynamicattr.c", "gr/grmaterial.c", "gr/grdisplay.c", "gr/granime.c",
        "mp/mpisland.c", "lb/lbcommand.c", "lb/lb_0219.c", "lb/lbshadow.c",
        "gr/grinishie1.c", "gr/grvenom.c", "mp/mplib.c", "ft/ftcpuattack.c",
        "pl/player.c", "pl/plstale.c", "pl/plbonus.c", "pl/plattack.c", "pl/pl_040D.c", "gm/gm_16A2.c",
        "ft/ftdata.c", "ft/kinds/ftKirby/ftkirby.c", "ef/efasync.c", "lb/lbrefract.c", "lb/lb_00F9.c",
        "ef/efdata.c", "ef/eflib.c", "mp/mpcoll.c", "ft/ftdevice.c",
        "cm/camera.c", "ft/ftlib.c", "ft/ft_0877.c", "ft/kinds/ftCommon/ftCo_0A01.c")]


def bound_dispatch(root, direct):
    gm = root / "src/melee/gm"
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
        "GM_EVENT": "gmevent",
        "GM_CAMERA_MODE": "gmcameramode",
    }
    direct_modes = ("GM_OPENING_MV", "GM_TITLE", "GM_MENU", "GM_TOY_LOTTERY", *css_modes)

    def project(match):
        fields = re.findall(r"(\w+),", match[1])
        if len(fields) == 6:
            if fields[1] == "GM_BOOT" or (direct and fields[1] in direct_modes):
                return match[0]
            return "    { %s, %s, .on_init = %s }," % (fields[0], fields[1], fields[4])
        if len(fields) != 5:
            raise ValueError(fields)
        if direct and fields[0] in ("GS_MOVIE_OPENING", "GS_TITLE", "GS_MENU", "GS_CAMERA_VS", "GS_CSS", "GS_TOY_LOTTERY"):
            return match[0]
        if direct and fields[0] == "GS_VS":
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
                # Regular matches set their initial state to 0x70, the last
                # row in those tables. Preserve that ID and its callbacks.
                rows_kept = [row for row in re.findall(r"^    \{\n.*?^    \},", states, re.M | re.S)
                             if "GS_CSS," in row or "GS_CAMERA_VS," in row]
                if (len(rows_kept) != (2 if name == "gmcameramode" else 1)
                        or "GS_CSS," not in rows_kept[-1]):
                    raise ValueError(f"unexpected CSS state in {name}")
                table = table[:match.end()] + "\n" + "\n".join(rows_kept) + "\n    { -1 }," + table[table_end:]
            table = table.replace("extern UNK_T gmClassic_80470708[];", "extern CSSData gmClassic_80470708;")
            if name == "gmclassic":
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
        opening.write_text(table, encoding="utf-8")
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
    if (gm_804D67EC == 0x3B6) {
        if (!gm_804D67D8 || !gm_804D67D8->hsd_obj || gm_804D67D4)
            OSPanic(__FILE__, __LINE__, "opening model pose");
        extern void test_title_pose(HSD_JObj*);
        test_title_pose(gm_804D67D8->hsd_obj);
    }
""" + source[model:preload] + """
    if (lbMthp_8001F604() && !gm_804D67DC && gm_804D67D0) {
        if (card_route == 3) {
            live_title();
            if (!(gm_GetButtonsTriggered(PAD_MAX_CONTROLLERS) & HSD_PAD_START)) return;
        } else {
            extern void test_opening(HSD_Archive*);
            test_opening(opening_title);
        }
    }
""" + source[preload:].replace("    if (lbMthp_8001F604()", "    if (card_route != 3 && lbMthp_8001F604()").replace(
        "    if (gm_804D67D0 && (gm_804D67EC == gm_804D67E4))",
        "    if (card_route != 3 && gm_804D67D0 && (gm_804D67EC == gm_804D67E4))").replace(
        "        gm_PreloadTitleDemo();", """        gm_PreloadTitleDemo();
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
    if (mode_kind != GM_BOOT) OSPanic(__FILE__, __LINE__, "unexpected cold boot mode");
    mode = findMode(mode_kind);""")
    if direct:
        allowed = " && ".join(f"mode_kind != {mode}" for mode in direct_modes)
        text = text.replace("mode_kind != GM_BOOT)", f"mode_kind != GM_BOOT && {allowed})")
        # A truncated state table would otherwise silently wrap back to CSS.
        text = text.replace("            state->on_exit(state);", """            state->on_exit(state);
            if (state->info.scene_kind == GS_CSS && !sm->pending_mode_change)
                OSPanic(__FILE__, __LINE__, "unlinked scene after character select");""")
    text = text.replace("            modes[i].on_init();", """            modes[i].on_init();
            extern unsigned test_init_count;
            ++test_init_count;""")
    dispatch.write_text(text, encoding="utf-8")
    scene = gm / "gmscene.c"
    text = scene.read_text(encoding="utf-8")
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


def direct_notice(root, main):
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
    ty = root / "src/melee/ty"
    prize = "((HSD_Archive**) _tyFigupon_804D6EF8)[5]"
    adapt(ty / "toy.c", [
        ("                HSD_SetEraseColor(_Toy_803FDDE4", "            }\n        }\n        HSD_GObj_80390ED0",
         "                notice_clear(_Toy_803FDDE4.values[light_idx].color);\n"),
        ("        HSD_StateInitDirect(0, 2);", "\n    }\n}",
         """        HSD_CObjGetViewingMtx(cobj, viewMtx);
        notice_axis(viewMtx, interest, left, (GXColor){255, 0, 0, 255});
        notice_axis(viewMtx, interest, up, (GXColor){0, 255, 0, 255});
        notice_axis(viewMtx, interest, eye, (GXColor){0, 0, 255, 255});""")])
    for name, color in (("tyfigupon", "0x19, 0x19, 0x33, 0xFF"), ("tylist", "0, 0, 0, 0xFF")):
        edits = [(f"        HSD_SetEraseColor({color});", "        HSD_GObj_80390ED0(gobj, 7);",
                  f"        notice_clear((GXColor){{{color}}});\n")]
        if name == "tyfigupon":
            edits.append(("data->x20 = Toy_80305058(0x63, 3, 0, pct);",
                          "data->x20 = lottery_prize(Toy_80305058(0x63, 3, 0, pct));"))
            edits.append((f"                lbArchive_80016EFC({prize});",
                          f"                menu_release_prize({prize});\n                lbArchive_80016EFC({prize});"))
        adapt(ty / f"{name}.c", edits)
    for name in ("toy", "tyfigupon", "tylist"):
        path = ty / f"{name}.c"
        text = path.read_text(encoding="utf-8")
        path.write_text(text.replace("HSD_FogSet(", "notice_fog(HSD_CObjGetCurrent(), "), encoding="utf-8")
    adapt(gm / "gmvs.c", [
        ("    Camera_80030730(Ground_801C20D0());", "\n}", """    extern void test_demo_entry(StartMeleeData*) __attribute__((noreturn));
    test_demo_entry(arg0);""")])
    adapt(root / "src/melee/gr/ground.c", [
        ("        temp_r23 = HSD_JObjLoadJoint(temp_r24);", """        extern void vita_stage_model(UnkArchiveStruct*, int);
        vita_stage_model(archive, map_id);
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
    vita_stage_environment(grDatFiles_GetArchive(), stage_data->callbacks);
    Ground_801C1E94();""")])
    adapt(root / "src/melee/gr/grdisplay.c", [
        ("HSD_FogSet(0);", "notice_fog(HSD_CObjGetCurrent(), NULL);"),
        ("HSD_FogSet(GET_FOG(foggobj));", "notice_fog(HSD_CObjGetCurrent(), GET_FOG(foggobj));"),
        ("            HSD_StateInvalidate(-1);", "            notice_flush_text();")])
    # The test ends before the first scheduled item tick.
    adapt(root / "src/melee/it/itspawn.c", [
        ("    RandomItemSpawner* alloc = &it_804A0E30;\n    it_8026C88C_inline(alloc);",
         '    OSPanic(__FILE__, __LINE__, "unexpected item tick");')])
    adapt(root / "src/melee/ef/efasync.c", [
        ("    lbArchive_InitializeDAT(archive, data, length);", """    if (index != 0 && index != 31)
        OSPanic(__FILE__, __LINE__, "unconverted fighter effects: %d", index);
    lbArchive_InitializeDAT(archive, data, length);""")])
    effects = root / "src/melee/ef/eflib.c"
    source = effects.read_text(encoding="utf-8")
    for callback in ("render_callback", "particles_proc_main", "particles_proc_aux",
                     "Cb_SPtcl", "Cb_DPtcl", "Cb_PtclAppSRTHook"):
        start = source.index("\n{", source.rindex(f"\nvoid efLib_{callback}(")) + 2
        guard = f'\n    OSPanic(__FILE__, __LINE__, "unlinked effect {callback}");'
        source = source[:start] + guard + source[source.index("\n}", start):]
    effects.write_text(source, encoding="utf-8")
    adapt(root / "src/melee/lb/lbrefract.c", [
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
    adapt(root / "src/melee/cm/camera.c", [
        ("    if (cm_803BCB18.callback[game_camera.mode]) {", "\n}",
         '    OSPanic(__FILE__, __LINE__, "VS camera tick before match initialization");'),
        ("    s64 prio8_a;", "\n}",
         '    OSPanic(__FILE__, __LINE__, "VS camera draw before match initialization");')])
    menu = root / "src/melee/mn/mnmain.c"
    # These leaves leave the shared panel/cursor scene for separate screens.
    leaves = re.findall(r"^ +((?:mn[A-Z]\w+|mn_80231714)\(.*\);)$",
                        menu.read_text(encoding="utf-8"), re.M)
    if len(leaves) != 18:
        raise ValueError(f"unexpected menu leaves: {leaves}")
    adapt(menu, [
        ("        data->pending_mode = GM_TITLE;",
         "        live_menu_exit();\n        data->pending_mode = GM_TITLE;"),
        # Leave unlinked screens disabled before they can change scene state.
        ("    if (inputs_trigger & PAD_BUTTON_A) {", """    int kind = mn_804A04F0.cur_menu;
    int selection = mn_804A04F0.hovered_selection;
    bool css = (live_css || card_route == 12) &&
        ((kind == MENU_KIND_VS && selection == SEL_VS_MELEE) ||
         (kind == MENU_KIND_SPECIAL && selection >= SEL_SPECIAL_VS_STAMINA &&
          selection <= SEL_SPECIAL_VS_SLOMO) ||
         (kind == MENU_KIND_1P && selection == SEL_1P_TRAINING) ||
         kind == MENU_KIND_REG || kind == MENU_KIND_STADIUM || kind == MENU_KIND_MULTI_VS);
    if (!css && kind != MENU_KIND_MAIN &&
        !(kind == MENU_KIND_VS && selection == SEL_VS_SPECIAL) &&
        !(kind == MENU_KIND_DATA && (selection == SEL_DATA_RECORDS || selection == SEL_DATA_ARCHIVES)) &&
        !(kind == MENU_KIND_TOY && selection == SEL_TOY_LOTTERY) &&
        !(kind == MENU_KIND_1P && (selection == SEL_1P_REG || selection == SEL_1P_STADIUM))) {
        inputs_trigger &= ~PAD_CONFIRM;
    }
    if (inputs_trigger & PAD_BUTTON_A) {"""),
        # mn_8022A5D0 writes one cursor per option, not one per cursor part.
        ("    HSD_JObj* spA0[7];", "    HSD_JObj* spA0[ARRAY_SIZE(mn_803EAE68)];"),
        *((call, f'OSPanic(__FILE__, __LINE__, "unlinked screen {call.split("(")[0]}");')
          for call in leaves if not call.startswith(("mnHyaku_", "mnEvent_", "mnGallery_80259868"))),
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
    adapt(root / "src/melee/mn/mnevent.c", [
        ("static StaticModelDesc* getMainConEv(void)\n{", """unsigned test_event_cursor(void)
{
    if (!mnEvent_804D6C60) OSPanic(__FILE__, __LINE__, "missing event selector");
    MnEventData* data = mnEvent_GetData();
    return data->first_event + data->page;
}

static StaticModelDesc* getMainConEv(void)
{""")])
    # GmEvent.dat stores the stage as a big-endian halfword and numbers
    # bitfields from the high bit. The menu reads only these two packed fields.
    adapt(gm / "gmevent.c", [
        ("ev->x48 = (*pp)->evinit->stkind;", "ev->x48 = __builtin_bswap16((*pp)->evinit->stkind);"),
        ("return (*gm_804D6900)[arg0]->evinit->x1_0;",
         "return ((const u8*) (*gm_804D6900)[arg0]->evinit)[1] >> 7;")])
    # The SIS encoder consumes Shift-JIS pairs, not UTF-8 source bytes.
    for names in (gm / "gm_1601.c", root / "src/melee/mn/mnevent.c"):
        subprocess.run([sys.executable, Path(__file__).resolve().parents[1] / "sjis_literals.py",
                        names, names], check=True)
    adapt(base / "sislib.c", [
        ("        HSD_SisLib_804D1124[font_idx] = sis;",
         "        HSD_SisLib_804D1124[font_idx] = sis;\n"
         "        if (sis) notice_font(font_idx, tmp, sis[0]);")])
    sis = base / "hsd_3A64.c"
    source = sis.read_text(encoding="utf-8")
    formatter = "vsnprintf((char*) buffer, -1, fmt, args);"
    if source.count(formatter) != 2:
        raise ValueError("unexpected SIS formatters")
    sis.write_text(source.replace(formatter, """int length = vsnprintf((char*) buffer, sizeof(buffer), fmt, args);
        if (length < 0 || length >= (int) sizeof(buffer))
            OSPanic(__FILE__, __LINE__, "SIS text format");"""), encoding="utf-8")
    css = root / "src/melee/mn/mncharsel.c"
    sound_pairs = re.findall(r"lbAudioAx_80023870\(\s*icons\[sel\]\.sfx,[^;]+;\s*gm_80168C5C\([^;]+;",
                             css.read_text(encoding="utf-8"))
    if len(sound_pairs) != 3:
        raise ValueError("unexpected CSS fighter sound calls")
    adapt(css, [
        ("        lbDvd_80018254();", """        uint64_t preload_start = sceKernelGetProcessTimeWide();
        lbDvd_80018254();
        opening_times.css_preload += sceKernelGetProcessTimeWide() - preload_start;"""),
        *((pair, "uint64_t sound_start = sceKernelGetProcessTimeWide();\n" + pair +
           "\nopening_times.css_sound += sceKernelGetProcessTimeWide() - sound_start;")
          for pair in sound_pairs),
        ("            if (new_timer > 0x1E) {", """            if (new_timer > 0x1E) {
                extern unsigned test_css_back_ticks;
                test_css_back_ticks = new_timer;"""),
        ("void mnCharSel_Scene_OnFrame(void)\n{", """float test_css_cursor_x(void)
{
    if (!mnCharSel_804A0BC0[0]) OSPanic(__FILE__, __LINE__, "missing player one cursor");
    return mnCharSel_804A0BC0[0]->xC;
}

float test_css_cursor_y(void) { return mnCharSel_804A0BC0[0]->x10; }

unsigned css_preview_state(void)
{
    if (mnCharSel_803F0DFC.doors[0].sel_icon >= 25) return 0;
    return mnCharSel_804A0BD0[0] && mnCharSel_804A0BD0[0]->x5 ? 1 : 2;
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
        ("        mn_80231804(mnCharSel_804D6CD4, 1);",
         '        OSPanic(__FILE__, __LINE__, "unlinked CSS rules");'),
        ("        mnNameNew_EnterFromMnCharSel(mnCharSel_804D6CD4, mnCharSel_804D6CF9);",
         '        OSPanic(__FILE__, __LINE__, "unlinked CSS name entry");'),
        ("    HSD_FogSet(GET_FOG(gobj));", "    notice_fog(HSD_CObjGetCurrent(), GET_FOG(gobj));")])
    adapt(gm / "gmtitle.c", [
        ("    gm_PreloadTitleDemo();", """    if (card_route == 3) {
        live_title();
    } else {
        gm_PreloadTitleDemo();
        extern void test_demo_preload(void);
        test_demo_preload();
    }"""),
        ("    if (frame_count > 600) {", "    if (card_route != 3 && frame_count > 600) {"),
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
    adapt(base / "sobjlib.c", [
        ("    if (tlut != NULL) {\n        GXInitTlutObj(&sobj->x70_tlutobj", "    sobj->x0 = NULL;",
         """    if (tlut || use_secondary || (image->image_ptr && image->format != GX_TF_I4) ||
        !image->width || !image->height)
        OSPanic(__FILE__, __LINE__, "unsupported opening sprite");
"""),
        ("    HSD_SObjLib_803A4A68(sobj);", "    notice_mark(sobj);"),
        ("GXGetTexObjWidth(&sobj->x50_texobj)", "image->width"),
        ("GXGetTexObjHeight(&sobj->x50_texobj)", "image->height"),
        ("    Mtx viewmtx;\n\n    if (HSD_CObjSetCurrent(GET_COBJ(gobj))) {", "        HSD_GObj_80390ED0(gobj, 1);",
         "    if (HSD_CObjSetCurrent(GET_COBJ(gobj))) {\n"),
        ("    HSD_StateInvalidate(-1);\n    HSD_StateSetZMode(1, 3, 1);\n}\n\nvoid HSD_SObjLib_803A55DC",
         "}\n\nvoid HSD_SObjLib_803A55DC")])
    adapt(root / "src/melee/mn/mngallery.c", [
        ('"MvHowTo.mth"', '"MvHowto.mth"'),
        ("            HSD_SetEraseColor(0, 0, 0, 0xFF);", "            HSD_CObjEndCurrent();",
         "            title_resolve();\n            notice_clear((GXColor){0, 0, 0, 255});\n")])
    adapt(root / "src/melee/lb/lbmthp.c", [
        ("    MoviePlayer.power = 1;", """    MoviePlayer = (THPDecComp){0};
    MoviePlayer.power = 1;"""),
        ("        fn_8001F06C(lbMthp_GetDecoder(streamPlayer));",
         """        if (streamPlayer->num_frames == 3036 &&
            ((frame == 1250 && streamPlayer->unk_80 != 2500) ||
             (frame == 1644 && streamPlayer->unk_80 != 2894)))
            OSPanic(__FILE__, __LINE__, "opening cadence boundary");
        notice_movie_next(frame);
        streamPlayer->unk_78 = frame;"""),
        ("    intr = OSDisableInterrupts();\n    MoviePlayer.unk_90",
         """    if (MoviePlayer.unk_70) fn_8001F2A4(NULL, NULL);
    MoviePlayer.unk_70 = 1;
    intr = OSDisableInterrupts();
    MoviePlayer.unk_90"""),
        ("    THPInit();\n    data->file_entrynum", "    data->file_entrynum"),
        ("    lbFile_800161C4(data->file_entrynum, 0, (uintptr_t) data, 0x40, 0x21, 1);",
         "    notice_movie_load(data->file_entrynum, data);"),
        ("    memoryRequired = fn_8001EBF0(&MoviePlayer);", "\n}",
         "    MoviePlayer.unk_148 = 1;"),
        ("    fn_8001EF5C(streamPlayer);\n    if (streamPlayer->unk_148", "\n}",
         "    if (streamPlayer->unk_148) notice_movie(gobj->hsd_obj);")])
    adapt(root / "src/melee/if/textdraw.c", [("        HSD_FogSet(NULL);", "")])
    adapt(root / "src/melee/lb/lb_0195.c", [
        ("        VISetBlack(1);\n        VIFlush();", "        notice_black();"),
        ("    if (lb_804329F0.x48 != 0) {", "    lb_804329F0.x48 = 1;",
         "    vita_input_schedule(lb_804329F0.x40, fn_800195FC);\n"),
        ("        OSCancelAlarm(&lb_804329F0.alarm);", "        vita_input_schedule(0, NULL);")])
    adapt(base / "initialize.c", [
        ("    HSD_OSInit();", "    HSD_DVDInit();", "    HSD_OSInit();\n    notice_init();\n")])
    adapt(gm / "gmscene.c", [
        ("        while ((pad_queue_count = lb_80019894()) == 0) {\n"
         "            lb_800195D0();\n        }\n        lb_800195D0();",
         """        if (opening_times.post_end) opening_times.events_end = sceKernelGetProcessTimeWide();
        while ((pad_queue_count = lb_80019894()) == 0) {
            ++opening_times.polls;
            lb_800195D0();
        }
        if (opening_times.post_end) opening_times.input_end = sceKernelGetProcessTimeWide();
        lb_800195D0();"""),
        ("        for (i = 0; i < pad_queue_count; i++) {",
         "        opening_times.ticks = pad_queue_count;\n"
         "        if (opening_times.post_end) menu_tick_start();\n"
         "        for (i = 0; i < pad_queue_count; i++) {"),
        ("        GXInvalidateVtxCache();", "        HSD_GObj_80390FC0();", "        notice_begin();\n"),
        ("        HSD_VICopyXFBAsync(HSD_RP_SCREEN);", "        notice_present();"),
        ("    HSD_VIWaitXFBFlush();", "    notice_finish();"),
        ("temp_r25->unk_4 == 272", "!card_route && temp_r25->unk_4 == 278")])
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
    adapt(base / "pobj.c", [("    HSD_POBJ_INFO(&hsdPObj)->disp =", "    HSD_POBJ_INFO(&hsdPObj)->load =", "")])
    adapt(base / "mobj.c", [
        ("        HSD_MObjCompileTev(mobj);", "        notice_material(mobj);"),
        ("    HSD_MOBJ_INFO(&hsdMObj)->setup =", "    HSD_MOBJ_INFO(&hsdMObj)->load =", ""),
        ("    HSD_MOBJ_INFO(&hsdMObj)->make_texp =", "\n}", "")])
    adapt(base / "tobj.c", [("    HSD_TOBJ_INFO(&hsdTObj)->make_texp = TObjMakeTExp;", ""),
                            ("    Quaternion rot;", "    Vec3 rot;"),
                            ("    HSD_MkRotationMtx(m, (Vec3*) &rot);", "    HSD_MkRotationMtx(m, &rot);")])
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
         """                                        if (glyph_idx >= 0x4000U)
                                            tex_offset = notice_external_glyph(text->font_idx, tex_offset);
                                        notice_glyph(m, text->active_color, tex_offset, glyph_x, -quad_top,
                                            quad_right, -quad_bottom, text->pos_z, uv_left, uv_top, uv_right, uv_bottom);
                                    }
"""),
        ("            HSD_StateInvalidate(-1);", "            notice_flush_text();")])
    return main


def build(repo, sdk, revision, output, test, dispatch=False, reference=False):
    direct = dispatch and not reference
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
        shutil.copyfile(native.parent / "game/texture_swizzle.h", root / "texture_swizzle.h")
        scalar_math(root)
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
            shutil.copyfile(native / name, root / name)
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
            if not reference:
                flags.append("-DVITA_MIXER")
                # Preserve AX voice admission and callbacks, not DSP command lists.
                ax = ax_dir / "AX.c"
                ax.write_text(ax.read_text(encoding="utf-8").replace(
                    "    __AXClInit();", "").replace("    __AXClQuit();", ""), encoding="utf-8")
            if dispatch:
                bound_dispatch(root, direct)
                flags.append("-DTEST_DISPATCH")
                if direct:
                    main = direct_notice(root, main)
                    flags.append("-DDIRECT_NOTICE")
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
                "pobj", "random", "robj", "shadow", "tev"))
            sources.extend(Path("src/melee/lb") / f"{name}.c" for name in (
                "lb_0195", "lbarq", "lbcardgame", "lbcardnew", "lbdvd", "lbheap", "lbmemory", "lbsnap",
                "lbtime", "lbmthp", "lblanguage", "lb_00B0", "lb_0192", "lbfile"))
            sources.extend(map(Path, ("src/melee/gm/gm_1601.c", "src/melee/gm/gmvs.c",
                                      "src/melee/mn/mnname.c", "src/melee/mn/mnnamenew.c")))
            if dispatch:
                sources.append(Path("src/melee/gr/stage.c"))
                if direct:
                    sources.extend(demo_preload_sources(root))
                    sources.extend(Path("src/sysdolphin/baselib") / f"{name}.c"
                                   for name in ("particle", "generator", "psappsrt", "hsd_3A64"))
                    sources.extend(map(Path, ("src/melee/lb/lbspdisplay.c", "src/melee/lb/lb_00CE.c")))
                    sources.extend(Path("src/melee/mn") / f"{name}.c" for name in (
                        "mn_22EC", "mnmain", "mngallery", "mnsnap", "mncharsel", "mnhyaku", "mnevent"))
                    sources.extend(Path("src/melee/gm") / f"{name}.c" for name in (
                        "gmmenu", "gmmenumode", "gmopening", "gmtitle", "gmtitlemode", "gm_181A",
                        "gmvsmode", "gm_1B03", "gm_17C0", "gm_17DB", "gm_17E4", "gm_17EB", "gm_18A1",
                        "gmregcommon", "gmcamera", "gm_1A33", "gmtoygallery", "gmtoylottery", "gmtoycollection", "gmhowto"))
                    sources.extend(Path("src/melee") / name for name in (
                        "ty/tyfigupon.c", "ty/tylist.c", "lb/lbvector.c", "lb/lb_0146.c", "if/textlib.c"))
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
            for name in ("jpeg_hw.c", "jpeg_hw.h"):
                shutil.copyfile(native.parent / "game" / name, root / name)
            sources.append(Path("jpeg_hw.c"))
            sources = [p for p in sources if p.name not in ("gx_startup.c", "gx_draw.c", "display_copy.c")]
            for name in ("texture_decoder.c", "texture_decoder.h"):
                shutil.copyfile(native.parent / name, root / name)
            shutil.copyfile(native / "title.c", root / "title.c")
            sources.extend(map(Path, ("notice.c", "title.c", "texture_decoder.c")))
        if test and not reference:
            sources = [p for p in sources if p.name not in ("AXOut.c", "AXCL.c")]

        def compile_unit(path):
            obj = path.with_suffix(".o")
            abi = ["-fno-strict-aliasing"] if path.parent.name == "ax" or path.name in (
                "ax_native.c", "toy.c", "synth.c", "axdriver.c") else []
            if path.name == "overlay.c" and not direct:
                abi.append("-DVITA_XFB")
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
        link = [gcc, "-fno-short-enums", "-Wl,--gc-sections", "-Wl,-q",
                "-Wl,-z,max-page-size=4096", "-Wl,-z,nocopyreloc"]
        if test:
            with (output / "link.log").open("wb") as log:
                result = subprocess.run([*link, "-flto", "@objects.rsp", *libs, "-o", output / "native.elf"],
                                        cwd=root, stderr=log, stdout=log)
            if result.returncode:
                raise SystemExit(f"Boot dependency link failed. See {output / 'link.log'}")
            if direct:
                symbols = subprocess.check_output([nm, output / "native.elf"], text=True)
                forbidden = re.findall(r"^\w+ [Tt] ((?:GX[A-Z]|DSP[A-Z]|HSD_VICopy|HSD_MObjCompileTev|"
                                       r"__AXNextFrame|__AXWriteToCommandList|vita_vi_latch)\w*)", symbols, re.M)
                if forbidden or not all(f" T {s}\n" in symbols for s in
                                        ("sceGxmDraw", "sceAudioOutOutput", "sceCtrlPeekBufferPositive", "sceIoPread")):
                    raise SystemExit(f"Unexpected direct guest platform linkage: {forbidden}")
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
    args = parser.parse_args()
    build(args.repo.resolve(), args.sdk.resolve(), args.revision, args.output.resolve(),
          args.boot_dependencies or args.boot_dispatch or args.reference_display,
          args.boot_dispatch or args.reference_display, args.reference_display)
