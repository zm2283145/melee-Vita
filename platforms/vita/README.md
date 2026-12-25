# Building the Vita port

For installation, controls, runtime requirements, and experimental status, see
the [main Vita README](../../README.md).

## Original scene port (not playable)

Use Python 3.12+, VitaSDK, Git and the local source checkout. The build reads
`cf1955f4cc84b60289d83509cea5031749318946` with `git archive`; it does not
compile working-tree edits or use the hybrid game units.

```powershell
.\platforms\vita\build-native.ps1 -Decomp D:\Claude\melee -BootDependencies
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\boot\native.vpk --boot-dependencies --iso D:\Claude\Vita3K\GALE01.iso --timeout 45
.\platforms\vita\build-native.ps1 -Decomp D:\Claude\melee -BootDispatch
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\dispatch\native.vpk --boot-dispatch --iso D:\Claude\Vita3K\GALE01.iso
.\platforms\vita\build-native.ps1 -Decomp D:\Claude\melee -SceneLink
```

`-BootDispatch` runs a separate cold launch through `gm_801A4510`. The
bounded build keeps all mode and scene IDs in `gmscdata.c` order, all 25
mode initializer calls, the original boot state table and the memory-card
entry, frame and (on direct GXM) exit callbacks. It omits unrelated modes'
state tables. Unexpected routes, debug input, host packets and
stage/fighter/effect preloads fail the test.
The full `-SceneLink` build does not apply these test restrictions.

Direct `--boot-dispatch` defaults to `--card-route opening`. The first run
creates a test save with 37 time matches through the original creation flow.
It keeps only `game.bin` and `game.dir` in `build-vita\native\opening-card`,
outside the dispatch build. Each launch loads a copy in an isolated Vita3K
profile without scripted input, checks the restored counter and verifies
both files stayed unchanged. If the save is invalid, the test fails without
replacing it. Other routes use disposable cards.

The direct executable opens `ux0:data/GALE01.iso` read-only. Only a missing
file triggers a second attempt at `ux0:data/melee/GALE01.iso`. The live
route (`03 00 00` in `ux0:data/MLNAT0001.route`) uses the controller,
`ux0:data/MLNAT0001-card` and the FPS overlay without capture or CPU3.

Use `--card-route capture` for the empty-card prompt test described below.
The original dispatcher selects `GM_BOOT` on the NTSC interlaced VI path.
The progressive preference is process-local. The guest checks mode defaults,
the opening-movie destination from `bootOnLoad`, GObj initialization, and
the result of `gm_Scene_MemCard_OnEnter`. It verifies the card icon and scene
roots, message SIS slot 3 and the `NtMsgWin.dat` camera on the original
message-window object. Inside `gm_801A4D34`, `lbCardGame_InitScene` loads
the Rev 2 `NtMemAc.usd` model. The guest checks both joints, four materials,
two I4 textures and three color tracks. The first controller tick runs
`gm_Scene_MemCard_OnFrame`: the isolated card returns `LbCardResult_NoFile`,
`gmMainLib_8015FA34` applies defaults and the scene selects decision 1.
`HSD_GObj_RunProcs` advances the material animation. Decision 5 displays
the original Create Game Data prompt. The test checks the icon, three
lines of text, both choices, selection, border and overlay in `dispatch\card.png`.

Append `--card-route live` to the direct `--boot-dispatch` smoke command
for Vita input (left/right, Cross or Start to confirm; Circle is not cancel).
The live guest holds the animated title after natural playback or the
original Start skip. Press Start again to enter the native main menu. The
harness stops after 600 title presentations (150-second timeout). Use
`--card-route live-load` for the same guest with the isolated retained card
and the ISO under `ux0:data/melee`. It requires natural playback unless
`--live-start` requests Start after 60 movie draws and checks the skip.
`--live-menu` adds a second Start after 600 title presentations and runs
the navigation sweep below on the same live route. It then compares logging
on Main and 1P, returns to the title, reopens the menu and returns again,
checking both recovery periods.

`--live-start --live-menu` uses diagnostic route bytes `03 00 00 06`.
Use only with a disposable card: this runs scripted input and exits.
After the sweep, each `MENU AB` pass settles for 60 presentations and runs
six Main to 1P round trips, 20 intervals per button. `to_main=1` measures
the 120 intervals following Back; `to_main=0` measures the 120 following
Confirm. `ram=0` runs first with normal worker writes. `ram=1` keeps the
same rendering and reporting in memory. Compare these totals, not the
`mixed` rows, which can include the settling period. This is a fixed-order
comparison, not a randomized test.
`--card-route yes`, `no` and `error` replay buttons
before PAD mapping. No declines creation, retries from the warning, then
continues without saving. Error opens a missing file without create flags.
`--card-images` stops at the corresponding message for a separate still;
framebuffer readback can slow subsequent frames in Vita3K. Timed routes
never read pixels. `WINDOW` includes cold frames and reports the slowest
30 presentation intervals; `CARD` reports the previous selection after
32 warmup frames. `SAVE` pending time spans multiple original updates.

Creation keeps the original LB task order but polls a busy task on the next
update instead of spinning. A worker prepares the isolated file. The game
thread owns callbacks, sector writes and close before confirmation. One
descriptor per mounted slot avoids reopening and seeking for each sector.
Direct dispatch reserves a private `creating` directory and renames a new
file into an absent slot. Physical `ux0` rejected exclusive file creation
with `0x80010016`. Existing files and stale reservations are not replaced.
Live decisions and raw storage errors go directly to `ux0:data/MLNAT0001.txt`.
`--card-route restart` uses three Vita3K processes in one disposable profile.
The first seeds 37 time matches before normal creation. The second must load
that value without the creation prompt. The third reads a zeroed payload and
must reach the original warning decision with the default counter. Both reads
must leave the payload and directory entry unchanged. This regression route
never uses the reusable opening save.
The direct routes run `bootOnLeave`, opening preload, fog, light, camera and
movie sprite setup, and the opening music request. The bounded guest advances
the original rate table once per game tick and decodes sequential `MvOpen.mth`
packets with VitaSDK TurboJPEG. A worker decodes one packet ahead on strict
routes and up to three on live runs. Only the original rate table advances
the displayed frame.
HSD schedules the movie and `TitleMark` draws.
Live playback tries full-size SceJpeg and logs any fallback to TurboJPEG.
It keeps displaying the last ready texture if decoding falls behind and
walks past superseded packets without decompressing them. `LIVE` records
window totals every three seconds: phases 1–4 are movie, slide, background
and held title. `ticks` and `batch` count game updates and the largest
batch; `packets` and `skipped` count consumed images and bypassed packets.
`upload` includes color conversion on SceJpeg. The CPU fields are sample
IDs, not utilization. Exclude `mixed=1` windows for timing, but include
every window for packet totals. At title entry `VIDEO` reconciles requested
packets with consumed, skipped and still pending packets. Window counts
separate first draws (`unique`), draws of the same image (`repeated`),
images replaced before drawing (`superseded`) and hidden sprite updates.
Strict non-live tests still decode every packet.

On live runs, game updates overlap the previous render. The movie worker
gets its old front texture back only after rendering completes. `finish`
can include display retirement and vblank; it is not a GPU timer.
After the first background frame, the sky and rays preceding the first
foreground object draw into a 480x272 surface at the original animation
rate. A bilinear opaque copy fills the 960x544 display before drawing the
lettering, bands, any later gradients and HUD at native resolution.
`TITLE TARGET` counts the passes actually submitted to the smaller target.
On the live standalone title and menu, `pipelined` counts frames that
draw the next background into a second surface while the previous foreground
can still be in flight. The live route alternates two 1 MiB vertex banks.
The backdrop fence retires both scenes before bank reuse and
before the foreground samples the new surface. `backdrop_wait_us` includes
any outstanding previous-frame work at that fence, not just background cost.
The offscreen probe keeps its vertices until all replays finish.
Only `--title-probe` forces a final-scene GXM wait for `probe_us`.
`TITLE CPU` reports submission time
in microseconds, not fragment time. GXM markers identify the background,
bands, glow, lettering and HUD for a GPU profiler. Capture runs still
finish rendering and presentation before reading the framebuffer.

For a separate diagnostic run, add `--title-probe` to `live-load` or `live`
(optional fourth route byte: bit 0 probes, bit 1 scripts Start on a retained
save, bit 2 runs the automated menu sweep). For manual menu testing use
`03 00 00 03` to skip the movie, wait for the probe and press Start yourself.
After 60 held-title presentations the guest
replays one frame's title geometry offscreen without the HUD, using the
same split resolution as the display. `passes` counts source draws, not
the extra upscale. `wait_us` includes both render waits where applicable.
`TITLE PROBE` masks select foreground (1), sky and gradient (2), and rays
(4). Compare clear-only (0), individual groups, background (6) and the full
scene (7) before and after. `total_us` includes CPU submission and the
GXM waits, not display retirement. The replay stalls presentation;
use a separate run without the probe for pacing.

At tick 950 the guest checks the 31 joints and 29 draw descriptors created
by `gmTitle_801A12C4`. This early overlay is removed at tick 974. The test
checks both rate changes (packets 1250 and 1644), then the original slide
starts at tick 5130. The game hides the video when the animated background
starts. The default route stops at the movie completion flag (tick 5678,
all 3036 packets), before demo preload. The corrupt route stops at the warning.

For attract-mode setup, append `--card-route demo` to the direct dispatch
command. It loads the same isolated save, presses Start after 60 movie draws,
and leaves the standalone title idle until the game selects the demo.
`--card-route demo-full` instead plays the entire opening, checks the same
movie and audio milestones, and waits for the original exit at tick 6130.
Neither route selects a stage, fighters or rules in the harness.

Both routes run `gm_PreloadTitleDemo`, `onEnterVs` and the first part of
`gm_Scene_Vs_OnEnter`. `NATIVE PASS demo first stage object` checks the file
cache, sound queue, four level-9 CPU slots, costumes, common player data,
stage parameters, particle banks and item pools. The game loads its selected
map through `Stage_802251E8` and builds live collision tables in `mpLibLoad`.
The guest checks every scaled vertex, line and joint against that map.
The test links the eight stage choices for the retained save; other picks
stop with an error rather than substituting a different stage.

The guest loads the selected fog and lights, then runs the stage's first
object initializer and checks its render registration, scaled joint hierarchy
and registered map points. Corneria starts with object 7 instead of the
point tree: the guest checks its three draw objects and uploaded textures,
including the indexed palette. This is object creation, not a rendered
stage. Scheduled callbacks, later objects, fighter spawning, match ticks
and return to title are not covered. The item task cannot run in this test.
`DEMO title` measures title presentation intervals
after the preload request; `slow30_us` is the longest 30-interval window.
`to_setup_us` measures from the last title presentation to that VS boundary,
not a gameplay frame. No gameplay FPS is reported.

### Main menu

Use the direct `-BootDispatch` build and the same isolated opening save:

```powershell
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\dispatch\native.vpk --boot-dispatch --iso D:\Claude\Vita3K\GALE01.iso --card-route menu
```

After the initial save creation, `menu` skips the movie after 60 draws,
presses Start on the standalone title, and checks the original selection
through VS, Special Melee,
Trophies, Options, Data, Records, 1-P, Regular Match and Stadium,
including returns to the parent menus. `entry_us` runs from the last title presentation
to the first menu presentation. The log separates archive conversion and
first-frame texture uploads from later uploads. The first 60 presentations
give 59 warmup intervals. The guest then counts
240 idle intervals, 1260 directional navigation intervals and 1080 submenu
transition intervals. Each button starts a 60-interval window. The 30-frame
low uses the slowest contiguous 30 intervals within a phase, never joining
separate visits across a phase change. Audio
counts cover PCM output, not verification of individual sound effects.
Use `--menu-image main`, `selected`, `vs`, `special-preview`, `special`,
`single-button`, `lightning` or `slomo` for separate untimed captures.
`main-80`, `main-100` and `main-120` sample the animated preview scan and
check that the right side of the label stays visible. The navigation sweep
checks all ten Special Melee selections and wraps back to Camera Mode.
Readback affects the live overlay in these images. Use the capture-free
`MENU` log for timing. The original menu autosaves power time to the
disposable card; the harness checks the retained save stays unchanged.

**CSS-08 interactive hardware test.** Use `10 00 00` (hex) in
`ux0:data/MLNAT0001.route` and a fresh copy of the seeded `game.bin` and
`game.dir` in `ux0:data/MLNAT0001-test/`. Keep the previous executable,
route and any existing test directory for rollback. This route never writes
the CSS-07 `MLNAT0001-card` profile. It needs the user's Rev 2 ISO separately.
The intro runs to the title without injected buttons. Start skips it manually;
press Start at the title to enter Main. The first Main visit sets 999 coins
without changing trophy ownership. The disposable profile can autosave.

* **Trophies → Lottery:** wait for the machine to settle, then press Cross
  for a one-coin draw. Circle resets a larger bet to one; press again to exit.
* **Data → Archives:** Cross plays Special Movie or How to Play. Cross,
  Circle or Start skips playback. Wait for the return to Archives before
  selecting the next clip. The original 60 Hz player uses 50,280 ticks for
  Special Movie and 4,760 ticks for How to Play, followed by the return delay.
* **VS Mode → Melee:** check cursor movement, fighter selection and return
  after both movies. Do not advance to stage select.

Keep `ux0:data/MLNAT0001.txt` for comparison. `MENU id=0` is Main and `id=2`
is VS. A window containing a menu change is a transition, including the
loading interval. Other windows with a changed selection or cooldown are
navigation. `over_budget` counts intervals longer than 1/60 second, not
dropped display frames. Compare idle windows separately from navigation.
The smoke harness's `--card-route manual` checks natural arrival and 600
title presentations. `--card-route archives` is a separate automated probe
that skips both clips after short samples, then enters and leaves VS CSS.
It does not verify full-length playback or audible synchronization.

`--card-route menu-live` requests Start after 60 movie draws, then leaves
title and menu input to the player. The smoke harness stops after 600 idle
title presentations; the hardware build waits for Start. Use the D-pad,
Cross to confirm and Circle to go back. This build includes the shared
`mnmain` screens, the Multi-Man selector and character select for VS Melee,
Special Melee, Training, Target Test, Home-Run Contest,
all six Multi-Man rows and Regular Match. Fixed Camera is supported.
All-Star requires an unlocked save. Tournament is not linked.
Use a disposable copy of the seeded 37-match card: the original menu autosaves. For hardware, use
`MLNAT0001.route` bytes `0B 00 00`. This selects live decoding, buffering
and presentation without the scripted navigation sweep. Press Start at the title, then move
the P1 cursor with the left stick, select with Cross, tap Circle to clear
and hold Circle for 31 game ticks to return. Avoid Rules, Name Entry and
advancing to stage selection or a match; those paths stop the probe.

`CSS LIVE` reports the gap from the last menu presentation to the first
character-select presentation and the reverse gap on return. The periodic
frame counts and elapsed microseconds exclude those transitions. No screen
capture is required. Compare `state=empty`, `hover` and `selected` separately;
`mixed` means P1 changed state during that window. `CSS COST` counts pipelined
intervals and totals draw and backdrop wait times in microseconds. The scripted
`menu-css --css-watch` probe uses the same live path with automated input.
The HUD uses the last 30 draw-start intervals, including scene changes.
It can show a dip after the slow frames have passed.

At title arrival the live CSS worker starts reading the two US
character-select archives through a separate handle to the same ISO. Only
fully prefetched ranges are copied; other requests read from disc as usual.
`CSS ENTRY` counts cache bytes, audio polling and texture uploads. Its PCM
sample includes the partial menu window since the last sample. The next
five frame rows and first CSS PCM window cover activity after entry. Entry
rows stay buffered rather than forcing a write on the first CSS frame.

Live character select queues fighter preload reads from the same ISO on a
worker. DevCom still chooses the next file and delivers callbacks on the game
thread. Clearing a selection keeps the active destination allocated until
completion. `CSS SPLIT dvd` counts only synchronous reads. `CSS RETURN`
reports background reads, bytes and worker time across the visit, plus the
time spent draining outstanding reads before teardown and converting the
menu archive. Worker time overlaps play; do not add it to `return_us`.
The worker reads up to 128 KiB of contiguous fighter animation data at once.
DevCom still delivers it through the original 16 KiB ARAM relay buffers.
Normal play dispatches one worker completion per presentation, with a
33.333 ms fallback for waits that stop presenting. Exit drains without pacing.
`CSS IO` counts those worker reads and bytes, bytes restored from the
unmodified `MnMaAll.usd` cache, and time from the last CSS presentation
to menu archive conversion. Transition rows share the buffered log write.

For a pending-read test, use `--card-route menu-css --css-stress` instead of
`--css-watch`. It delays the first ARAM preload read by four seconds, selects, clears,
moves, selects again and holds Circle to exit. The probe fails if the first
relay read is not still pending at teardown. The deliberate exit wait is not a
normal return benchmark. The interactive route never injects this delay.

`CSS FRAME` records each P1 state change, the five frames after selection,
the first interval after return and intervals over 40 ms. Its
`CSS SPLIT` times before-update, update, draw, finish and swap in microseconds.
`reads`, `relay` and `worker_us` count completions, the relay subset and
worker time charged at completion, not time blocked on the game thread.
Sound requests, preload processing, DVD reads, card transfers, texture uploads
and audio polling can overlap those phases; `output` is part of `audio`.
`CSS PCM frame` ends the one-second window containing earlier frame numbers.
Check the next window too: audio output runs independently. A completion gap
is not proof of an audible dropout. Reports are buffered for five windows or
until a scene change or buffer limit. Closing the app can lose the last
partial batch. `LIVE deferred` reports any rows dropped before submission.

Character select draws directly at 960x544. Its archive has no reduced
background meshes, so `backdrop_wait_us` should be zero there. The live
CSS route rotates three 1 MiB vertex banks for Vita2D's two pending
display swaps. The shared menu and title still use their reduced backdrop.

The menu also uses the smaller target for the background only. On the
hardware live route, `MENU LIVE` reports window totals for rendering,
display retirement and mixing. `background` counts background passes and
`reduced` counts passes submitted before the upscale. Exclude `mixed=1`
windows when timing one menu. `finish` includes `backdrop_wait_us` and
`gpu_wait_us` (a separate frame-start wait when overlap is unavailable).
Compare their sum and `swap` across builds, not just the frame-start wait.
The live menu leaves scanout queued until teardown. `probe_us` excludes the
earlier backdrop wait. `MENU PEAK` splits the longest interval in each
`MENU LIVE` window into time before the input ticks, game update through
draw start, draw, finish and swap, in microseconds. Audio, card transfers,
DVD reads and texture uploads can overlap these phases; do not add them.

`MENU PRE` splits that same peak's `before_ticks` into four consecutive
intervals: `post` (previous presentation's reporting and scripted input),
`events` (loop tail and host events), `input` (waiting for a nonempty pad
queue), and `service` (final service call and reset check). `polls` counts
empty queue iterations. `audio` is elapsed time inside audio polls before
the tick, including `output` time submitting PCM; `blocks` counts mixer
blocks. These times include any preemption and are not CPU attribution.
`summary=1` marks the interval after the scripted navigation summaries,
outside the two Main/1P measurements.

The live route keeps both standalone backdrop surfaces and the immutable
title textures. Texture keys use offsets into the pinned title archive,
not addresses from a previous scene heap. Menu textures are released after
retirement. The first full read of `GmTtAll.usd` saves the original padded
bytes in RAM; each reload gets a fresh copy for relocation and byte swapping.

`TITLE RETURN` measures Back to the first completed title presentation.
`gap_us` starts at the last menu presentation instead. `archive_at_us` and
`draw_at_us` are offsets from Back. `reads` includes `cached_reads`, and
`read_us` includes RAM copies. `cached_images` counts retained title
textures at archive entry. `TITLE FIRST` describes that first
draw. Each visit then reports `TITLE RECOVERY` and `TITLE COST` in roughly
one-second windows for three seconds, separate from steady title timing.
An early menu reentry ends the current window with `partial=1`.

Periodic live title and menu rows are written in groups on a worker.
`prev_write_us` measures the previous group's file I/O, not time to subtract
from this frame. `log_wait_us` measures the game thread's wait to reuse the
single snapshot, including worker setup on the first submission.
`peak_write_us` measures how much of the slowest frame interval overlapped
that write, not how much delay it caused. `deferred=1` marks buffered rows,
including both comparison summaries. The RAM pass and title recovery rows
share a 16 KiB buffer. The worker writes it after recovery ends, including
on early menu reentry. `LIVE deferred` reports bytes and lost pairs; the
smoke test rejects any loss. Closing the app before submission loses the
buffered rows.

The live menu can mix up to 50 ms ahead into six 10 ms stereo PCM slots.
`MENU PCM` counts completed output calls, silent packets, samples at either
16-bit limit and peak magnitude. `late` counts completion gaps over 15 ms;
`starved` counts waits over 10 ms for the producer. These are scheduling
indicators, not hardware underrun counts. A full-scale sample alone does
not prove audible distortion.

Use `--card-route menu-css` for the VS Melee character-select round trip.
`--css-mode` selects another route (see `--help`). The probe moves the
P1 cursor right, holds B through the original exit timer and checks the
return menu and row. `--css-image` captures the screen after movement
instead of measuring its 90 presentation intervals.

The six Multi-Man routes check the selector's own row on entry and return.
Regular Match routes use the original CSS state ID (`0x70`). Only the
`--css-mode all-star` probe enables All-Star on the disposable card copy;
live navigation follows the saved unlock status. These probes stop before
match setup.

`--css-mode event` selects Event 3. The first two events specify the
fighter and skip character select. `--css-mode camera-mode` logs the
Camera Mode prompt separately from CSS entry. Both probes check the
return row after holding Circle.

`--card-route trophy-full` checks one copy of each of the 293 trophies.
`--card-route trophy-coins` sets the balance to 999 coins. Both use the
disposable card copy and stop on the Lottery row, before entering the scene.
With `trophy-coins`, `--trophy-card PATH` copies a test save directory
containing `game.bin` and `game.dir` and reports owned IDs and copy counts.

`--card-route lottery-draw` attempts a one-coin draw from the coin profile.
Use an empty collection for this probe: it expects 998 coins and one trophy
after the draw. Add `--lottery-images` for an untimed Crate (ID 114) reveal.
Only this capture route overrides prize selection. Each image run prints
a separate capture directory beside the VPK so partial runs cannot mix
old and new frames. The idle check looks for gold coin and bet pixels,
light and dark pixels in each reel, and an opaque pedestal. Inspect the
actual numbers, machine and prize text in the images. The capture-free
run reports the entry delay, 120 idle intervals and 300 draw intervals,
with PCM output, starvation and GPU wait counters for each window.

For VS Melee, `--css-image portraits` captures the initial closed slots,
P1 hovering, P1 selected and P1 cleared. The closed N/A shutters should
cover the name tray. Without a tag, the active slot shows the fighter's
name only while a fighter is previewed or selected. Use `--css-watch`
instead for a 30-second visible run with separate timing for empty slots,
entry, hover, selection, exit and the cleared slot. It does not read back
the framebuffer. Never use capture runs to measure frame rate.

The renderer reads the background, panel, controls and cursor trees from
`MnMaAll.usd`. It blends envelope matrices, applies animated image and
color keys to the label textures and renders descriptions through SIS.
Menu textures upload on first use, with one pending animation key warmed
per frame after the first presentation. The native tint shader samples the
animated lights and linear fog once per primitive, not per pixel. Specular
highlights and layered materials are not a pixel match.

`title.c` decodes the pinned rigid meshes and texture frames at archive load.
Native GXM uses the animated HSD transforms, texture selection, color and
opacity, with destination alpha for independent letter masks. The curved
bands and backplate fill 960x544 without stretching the logo or text. This
is a scene-specific material path, not a general renderer or a pixel match.

`ROUTE` includes the transition (`first_movie_interval_us`). `MOVIE` measures
presentation intervals separately. `PACE` reports each phase's longest
30-interval presentation and HUD windows in microseconds (zero if too short).
`COST` reports averages per presentation and the breakdown at the longest
interval. Worker read/decode costs overlap rendering; only `wait` measures
time blocked on the next packet. `AUDIO` counts successful 10 ms stereo
outputs during the movie, not host speaker playback. `STREAM` counts individual
channel transitions. For untimed captures use `--movie-image video` or
`--movie-image mark`, `model`, `slide` or `title`. The last capture checks
the band corners and credits. `MODEL`, `SLIDE` and `BACKGROUND` report
presentation intervals separately in uncaptured runs. The foreground fits all active Rev 2 rows
19–462 at uniform scale, with dimmed video behind the sides. The FPS panel
is drawn last with depth comparison disabled.

Optional `--cpu3` on a timed or live route requests the fourth core for
the PCM output worker only. It requires successful affinity readback;
otherwise the worker uses normal scheduler placement. Stock Vita3K rejected
the request with `0x80028025`. No hardware support is assumed.

`notice.c` draws the original HSD camera, joint, material and SIS layout
through Vita2D/GXM. It decodes the 13 notice meshes and I4 textures at
load time and batches glyphs from the Rev 2 DOL atlas (CRC32 `c51d945b`).
This renderer supports the notice assets only. It does not run GX, TEV,
EFB/XFB copies or CPU scanout. The build checks the linked ELF for those
legacy paths. For comparison only, add `-ReferenceDisplay` to `-BootDispatch`
and use `reference\native.vpk` with `--boot-dispatch --reference-display`.
There is no runtime fallback.

The guest times 240 display-queue completion intervals after 32 presentations.
It freezes the 30-frame panel and primes emulator readback only after timing.
This measures guest presentation, not physical display refresh or gameplay.
`submit` includes the display wait; `output` is included in `audio`. Timers
can overlap. The reference measures successful immediate display submissions.

`-BootDependencies` is a bounded startup test, not a playable build. It runs
the beginning of `gmmain.c` in source order through `HSD_InitComponent`,
the full `lbAudioAx_8002838C`, controller initialization, LB heaps, DVD
preload state, ARQ, card and snapshot state, GM cold-start settings, movie
state and `HSD_SisLib_803A6048(0xC000)`. It checks allocation and release
in the 48 KiB SIS text heap. It runs `gmMainLib_8015FBA4`, screenshot
initialization, the startup report, item-spawn setup and ARM floating-point
exception clearing. It stops immediately before `gm_801A4510`. The bounded
guest rejects requests for the development EXI server.

The guest checks US save defaults, power count, name slots and trophy state.
`toy_storage.h` groups five adjacent GameCube globals in one allocation with
compile-time offset checks. The test fills that allocation with a sentinel,
runs `Toy_80311960`, checks every changed and unchanged byte, then restores it.

The Vita adapters provide an arena,
clock, vblank waits, built-in controller input, a read-only disc and an
isolated card directory/probe. Alarms use Dolphin's queue and cooperative
delivery on retrace and interrupt restoration, not hardware interrupts.
`VIWaitForRetrace` calls the registered pre/post callbacks on the game
thread with the same Vita vblank count. It does not emulate interrupts
between waits.
The direct guest schedules the original controller callback from Vita process
time. The dependency test uses the original periodic alarm. Each samples the HSD five-entry controller queue
and probes the card slots. Start+Select+L+R maps to the reset switch.
Only cold launch is tested, not process relaunch or external controllers.
The DVD adapter uses read-only `sceIoPread` and defers one outstanding completion
until interrupt restoration. Slot A uses private files in `ux0:data/MLNAT0001-card`
and process-local metadata, not the user's saves. The dependency guest checks the original LB queue's missing-file result,
then creates, writes, remounts, reads and deletes one 8 KiB test file through
the CARD adapter. It also checks rejection of an out-of-range read. Contents
do not persist across launches. This does not test an original game save.

The original `db_SetupCrashHandler` installs the HSD report buffer and
registers 12 handlers, including index 15 (one past the SDK table). The
adapter reserves 16 slots and routes explicit newlib `SIGILL` and `SIGSEGV`
signals. ARM diagnostics replace the PowerPC crash display. This does not
catch kernel faults or provide resumable PowerPC contexts. The guest checks
the registration mask, software signal delivery and HSD report line count.

Only the reference and dependency checks use the legacy display path.
HSD reserves two 640x480 framebuffers and a 256 KiB FIFO. `GXInit` creates
a native GXM context using whole pages inside the FIFO for its command ring.
`HSD_VIInit` configures NTSC 480i and issues the first copy. The Vita adapter
uses a linear GXM color surface, CPU filtering and packed YUYV conversion,
then scales to a pillarboxed 960x544 display. Only non-AA, unit-scale,
gamma 1.0 copies are supported. Color conversion is approximate. Copies
complete synchronously. The reference submits unlit geometry to GXM.

The guest checks the heaps, initial XFB contents, light and vertex state,
HSD ID allocation and collisions, and newlib stdout forwarding. A separate
copy/clear check queues both buffers using HSD's original callbacks and
checks ownership, blanking and scanout through `sceDisplayGetFrameBuf`.
It leaves the screen black. Process exit reclaims GXM after the display
queue drains; `sceGxmDestroyContext` itself still hangs on stock Vita3K
for this context with no submitted scenes.

The audio path uses a separate 16 MiB Vita memory block, the Dolphin ARAM
stack allocator and original ARQ queues. CPU copies complete on interrupt
restoration, not hardware DMA. The guest verifies a 4,128-byte round trip
across the 4 KiB chunk boundary, three bank reservations totaling 6,248,864 bytes
and all 96 entries in the AX driver's free list. The Vita adapter opens
stereo stream and DSP ports at requested rates of 48 and 32 kHz. It reopens
the DSP port for rate changes. Stock Vita3K returned zero for the frequency
query, so actual sample rates were not independently measured.

`lbAudioAx_80028690` loads the US `main`, `nr_name`, `pokemon`, `end` and
`nr_title` SSM files. The adapter converts the metadata, not the samples.
The guest checks 348 sound records, compares all 3,030,400 encoded bytes
in ARAM against the disc and checks 4,035 relocated `smash2.sem` pointers.
These checks do not play the banks.

`HSD_SynthInit` calls `AXInit`. Both direct and dependency guests use the
original voice tables, voice priorities, effects and callbacks without AX
command lists or DSP tasks. The game thread mixes 160 stereo pairs every
5 ms and queues 320-pair packets to a Vita audio thread. A full four-packet
queue defers mixing without advancing its deadline. Only the reference and
unbounded link audit retain the command processor. The original memory arena,
ARAM/ARQ addressing, controller structures, CARD and DVD callbacks still
need higher-level replacements; this is not a fully native game.

The guest checks synthetic big-endian PCM16 at native rate, stereo gain,
voice stop, buffer rotation, 80 driver clock increments and the first returns
from standard reverb and delay at frames 13 and 63. Standard reverb uses
a scalar translation of the supplied PowerPC kernel. This is not a DSP
emulator or proof of audible game sound. Direct routes also check nonzero
menu-bank ADPCM output with linear pitch conversion and stereo delay.
This is not the original interpolation filter. Surround and additional
voice modes are unsupported. The bounded guest
rejects chorus and high reverb explicitly; their original references remain
unresolved in the full graph. The guest stops DMA and releases the ports.

Both boot tests verify eight Rev 2 archive hashes and copy the ISO to a fresh
Vita3K profile (allow 1.5 GB of temporary space). No game files go in the VPK.
The LB loader converts archive metadata and pointer slots before HSD relocation,
then converts the static perspective cameras in `NtMemAc` and `NtMsgWin`.
The message table has a one-past-end pointer in its first slot; the loader
accepts that slot only and does not read it as glyph data. `-BootDependencies`
still invokes `bootOnLoad` in isolation and checks 87 roots across five archives.

`-SceneLink` starts at the complete original `main` and **currently fails the
executable link**. `build-vita\native\scenes` contains the partial ARM object,
`compile.log`, the pre-SDK `unresolved.txt`, the SDK `link.log` and distinct
undefined references in `missing.txt`. The partial object includes the mode
registry, scene dispatch, Player, HSD scheduling, menus and results.
Unresolved dependencies include camera functions, additional GX operations,
development file I/O, chorus and high reverb.
The game uses 32-bit enums; VitaSDK reports a different enum ABI in its
libraries. Do not assume cross-library structure compatibility.

## Native match and rendering probes (diagnostics only)

These use a separate diagnostic executable, not the original scene path.

From the repository root, with VitaSDK (Vita2D and mbedTLS), Git, Python
and a local decomp checkout:

```powershell
.\platforms\vita\build-native.ps1 -Decomp D:\Claude\melee
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --match --interactive 180
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --match --interactive 30 --replay
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --match
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --timeout 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --timeout 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --textured --timeout 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --reflections --timeout 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --background --timeout 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --animated
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --giga-bowser --timeout 40
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --giga-bowser --interactive 30
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --giga-idle
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --giga-walk --interactive 60
python platforms\vita\native\smoke.py D:\Claude\Vita3K\app_new build-vita\native\native.vpk --iso D:\Claude\Vita3K\GALE01.iso --giga-walk --interactive 32 --replay
```

### Playing a stock match

`--match --interactive 180` starts two Giga Bowsers on Battlefield with
three stocks each. P1 (red) uses the D-pad or left stick, Cross to jump
or double jump, Down to fast-fall and Square to jab. P2 (blue) approaches
and attacks automatically. Select toggles P2 between this simple CPU and
the same controller's right stick, Triangle (jump) and Circle (jab).
The HUD shows damage and remaining stocks (`S`). The white bar under a
player marks respawn protection. Press Start after the result to restart
within the remaining run time.

The match uses the movement code below for both players. Each fighter has
15 posed hurt capsules from `PlGk.dat`. Both attacks are checked before
either hit resolves. `build-native.ps1` extracts `ftColl_80079AB0` and its
damage-count helper from the pinned `ftcoll.c`. The native adapter passes
the jab's launch parameters, victim weight, `PlCo.dat` constants and unit
attack, defense and match ratios. This jab has **fixed knockback**: percent
accumulates but does not increase its launch strength. Battlefield map
points 0x97/0x98 set the blast limits; points 4/5 set rebirth positions.

This is a native match loop, not the original versus scene or HSD object
scheduler. Starting positions, CPU, HUD, camera, grounded landing response,
60-tick respawn delay and 60-tick protection are interim rules. All hits
use `DamageN1`; the loop lacks other moves, hitlag, directional influence,
shielding, ledge grabs, full collision boxes and retail KO transitions.
Simultaneous final losses draw. The VPK contains no game data.

`--match` alone drives both players through hits in both directions, a
miss, a jab over the edge, two missed jumps, two rebirths and a restart.
The host checks displayed damage and stocks. `--match --interactive 30
--replay` runs two CPUs instead and reports guest elapsed microseconds,
maximum interval, intervals over 20 ms and update/draw/wait totals after
120 warm-up frames. Wait includes the rendering fence and buffer swap,
not just GPU execution.

### Probe timing and data

All visual probes display the FPS/MS panel by default (five seconds under
`smoke.py`). `--interactive [SECONDS]` selects 1-255 seconds (default 30).
Direct diagnostic launches also default to 30
seconds with the panel. Both readings use the last 30 guest frame-start
intervals from `sceKernelGetProcessTimeWide`, including rendering and swap
waits. They are not simulation speed or isolated GPU timings. Interactive
frames wait for the shared vertex pool but do not read the display. At the
deadline the probe freezes the pose and timing window for six extra draws
to synchronize Vita3K's display buffers and verify the final capture.
Interactive runs check the panel instead of the deterministic frame hashes.
Use `--pixel-test` explicitly for the original overlay-free reference checks.

`MLNAT0001` builds `C_MTXMultVec`, `C_MTXCopy`, `C_MTXConcat`, `C_MTXInvXpose`, `HSD_MtxSRT`
and the Dolphin matrix headers from the local
Git object `cf1955f4cc84b60289d83509cea5031749318946`, not the checkout's
working files. It omits the PowerPC assembly and uses standard C assertions.
Without `--iso` the probe draws a synthetic triangle. With `--iso` the runner
reads the GALE01 Rev 2 filesystem and copies `GrNBa.dat` into the temporary
profile. All boss modes also read `PlGk.dat` and `PlGkNr.dat`.
The guest verifies each exact archive digest before
relocating pointers (`-12` means a digest mismatch). It follows `map_head`
to Battlefield foreground model 6, applies the static joint transforms and
expands the indexed polygon data once. The 7,920 triangles use a fixed
camera and default to diagnostic depth colors.
Vita2D submits the triangles to GXM without replaying GX commands. Neither
the ISO nor the archive goes into the VPK. Other targets retain their original
512-vertex decoder limit; the native target needs 516 for one quad batch.

`--textured` decodes 15 distinct CMPR, I4 and C8/RGB565 image/palette pairs
once. Of 54 foreground materials, 35 use explicit UVs, two generate reflection
coordinates from normals, and 17 use colors without textures. The four
dual-layer materials use only their base map in this comparison mode.

`--reflections` adds the four secondary maps (41 foreground layers total).
GXM multiplies the shared CMPR gradient into RGB at equal depth on 142
triangles. `--background` also draws the initial model 1 sky strip (456
triangles) using its RGB565 map and material opacity before the foreground.
The fixed camera shows a subtle dark gradient.

`--animated` reads model 1's first joint animation and applies the drawable
joint's linear Z rotation to the cached sky mesh and reflection coordinates.
The two packed keys span 3,600 ticks, but the looping clip rewinds at 400.
After warm-up the probe advances one tick per draw, not by wall-clock time.
It checks full frames and sky samples at ticks 0, 100, 200, 300 and 400.
The endpoints must match `--background` exactly. This mode defaults to a
180-second timeout. It does not run the event track, sky transitions, full
GameCube lighting or texture combiner, game boot or gameplay.

`--giga-bowser` uses `ftDataGkoopa` and `PlyGkoopa5K_Share_joint` from
the boss archives named by `ftGigaKoopa/ftgkoopa.c`. The 76-joint bind pose
faces right at the stage origin with no extra scale. Model group 0, variant
0 selects 50 of 124 drawables: 64 envelope and 12 rigid polygon objects,
5,345 triangles in 50 fighter draws. Forty drawables use CMPR diffuse maps
(including TEX1 when TEX0 is a bump map). Five bands modulate their diffuse
color with the shared 32x32 CMPR reflection map using posed normals. The
five sets of spikes use untextured material color. Bump mapping, fighter
lighting and controls are absent from this bind-pose probe. The runner
checks the tail, crest, torso, foot and surrounding stage against the fixed
camera capture, as well as the full frame digest.

`--giga-idle` additionally extracts just the first 10,984-byte segment of
`PlGkAJ.dat` into the temporary profile. It samples the original `Wait1`
FigaTree (114 rotation, 26 translation and one scale track on 59 joints).
Untracked channels retain their bind values. Each tick updates the hierarchy
and skins the cached vertices without decoding textures or polygons again.
The probe repeats the 200-tick clip on a static Battlefield, not the game's
idle selection or action state machine. It checks shell movement, foot
placement and exact frames at ticks 0, 50, 100, 150, 199 and 200, including
the return to tick 0. Add `--interactive 60` to watch with the FPS/MS panel.

`--giga-walk --interactive 60` reads the Vita D-pad or left stick. Press
left or right to face and walk that way; release to brake to idle. The
probe advances once per presented frame. It uses Giga Bowser's movement
attributes, the Rev 2 common walk thresholds and the original WalkSlow,
WalkMiddle and WalkFast clips from `PlGkAJ.dat`. It scales playback by
ground speed and preserves stride phase when changing gaits.

Press **Cross** to jump. Release during the six-tick startup for a short
hop or hold for a full jump. Steer in the air with the same horizontal
controls. The demo uses `Squat` for startup, `JumpF` or `JumpB` for launch,
`Fall` after walking off a platform or exhausting the jump clip, and
`Landing` for the 30-tick recovery. It applies the boss's launch velocity,
gravity, terminal speed and drift attributes.

Release **Cross** and press again in the air for one aerial jump. Holding
Cross does not repeat. Walking off a platform also leaves one aerial jump.
Landing restores the jump count. The second press selects `JumpAerialF` or
`JumpAerialB` according to stick direction and facing, then `FallAerial`
if still airborne when the clip ends.

Flick the left stick down or press D-pad Down as descent starts. The stick
must reach 0.6625 within four ticks of crossing 0.25 while the fighter is
descending. Holding Down from takeoff is too early. Giga Bowser's normal
terminal speed and fast-fall speed are both 2.4 units per tick; fast-fall
reaches that speed immediately rather than raising the limit.

The fighter origin stops at the ends of Battlefield's three connected
main-floor lines in `coll_data` (x = -85.5 to 85.5, y = 0). Jumping can
carry it beyond the edge. The three one-way platforms at y = 34 and 68
catch the origin only on descent. Walk off a platform to fall. The view
tracks upward above y = 38. Missing the stage resets the fighter at center
below y = -60, without a stock system. This is point collision, not the full
collision box, ledge, camera or match logic. Turns are immediate and landing
stops horizontal motion.

Tap **Square** (GameCube A) while standing or walking to jab in the current
facing direction. Holding it does not repeat. The local `PlGkAJ.dat` supplies
the 25-frame `Attack11` pose clip. `PlGk.dat` submotion 46 supplies three
5-damage hitboxes on joints 38, 34 and 30. They sweep between posed joint
positions on frames 7-10 (press = frame 0), clear on 11 and share a single
hit per target per swing. Walking or jumping can interrupt on frame 21.
This single-fighter mode has no opponent. Use `--match` for combat.

Replace `--giga-walk` with `--jab` for 23 rendered checkpoints and four
invisible, replay-only sphere targets over two right jabs and a left jab.
`--jab --interactive 10` loops the first jab and release with the timing
panel, without target checks or readback during motion.

Without `--interactive`, `--giga-walk` checks 77 rendered checkpoints over
1,850 controller samples, including recovery, return to walking, platform
traversal, a rejected third jump, restored aerial jumps and matched normal,
early-Down and fast-fall descents. Add `--interactive 32 --replay` to present each step
with the timing panel instead of reading back each checkpoint. Input stays
neutral after the sequence ends. Omit `--replay` for live control.

The Windows runner uses stock Vita3K's **windowed** SDL frontend (build 4221)
and Vulkan. It copies the runtime into a temporary directory, creates a fresh
portable profile and removes it on exit. The noninteractive stage probe reads each displayed
buffer during warm-up so Vita3K synchronizes it for CPU access. On frame 60
it checks foreground and background samples, then exports the display buffer
as RGBA. The runner checks the exact triangle rows or the full Battlefield
frame digest recorded at 1x resolution. Textured mode also checks seven
material samples on each raised platform. Layered modes check the main
platform reflection too, and the background mode checks three sky colors.
Different rasterizers may produce
different digests. This checks the guest display surface, not a screenshot of
the host window. A timeout, missing marker or nonzero exit also fails.

## Full-game Release build

`build-full.ps1` is the full-game build entry point on Windows and Linux. It
compiles the Melee/HSD sources, the native Vita platform layer, and the THP
decoder, then creates a SELF and a VPK with LiveArea assets.

The VPK bundles five alternate Giga Bowser costume archives from the supplied
mod pack. When the game first needs them, it copies missing archives to
`ux0:data/melee/costumes/`. The normal costume and all other fighter data
continue to load from the user's ISO. Existing files in the costume directory
are kept, so an eboot-only swap can also use a previously installed set.

Required on the build machine:

- PowerShell **7 or newer** (`pwsh`) and Python 3 (`python` on Windows,
  `python3` on Linux).
- [VitaSDK](https://vitasdk.org/) with `VITASDK` set and its `bin` directory on
  `PATH`. The build needs GCC's big-endian `scalar_storage_order` support;
  the CI SDK uses GCC 15.
- `libvita2d`, taiHEN import stubs, pthread support, and the SDK system stubs.
- [SceShaccCgExt](https://github.com/bythos14/SceShaccCgExt) and
  [vitaShaRK](https://github.com/Rinnegatamante/vitaShaRK), installed in
  VitaSDK. Build/install SceShaccCgExt first, then vitaShaRK.

From the repository root:

```powershell
$env:VITASDK = 'C:\vitasdk'
$env:PATH = "$env:VITASDK\bin;$env:PATH"
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8
```

On Linux, set `VITASDK` and add `$VITASDK/bin` to `PATH`, then run:

```sh
pwsh -NoProfile -File platforms/vita/build-full.ps1 -Configuration Release -Jobs 2
```

The output is **`build-vita/full/SmashMeleevita.vpk`**, with the game title
**Smash Melee Vita** and unchanged title ID `MLVITA002`.
[`version.json`](version.json) sets release version **0.8.15** and Vita's
two-part `APP_VER` value **00.93**. Update both entries for future releases.
The Press Start screen shows `VITA <release> BUILD <run>.<attempt>` in its
bottom-right corner. CI supplies the GitHub Actions run and attempt numbers;
local builds show `BUILD local` unless `-VitaBuildNumber`, or the
`MELEE_VITA_BUILD_NUMBER` environment variable, supplies a value such as
`37.1`. The label is not drawn in menus or gameplay.
Release is the default even if `-Configuration` is omitted. It uses `-O3`,
`NDEBUG`, and `MELEE_VITA_RELEASE`, with no `-g` flags. DebugNet logging,
ordinary OS reports, and the shader diagnostic callback are disabled.
Fatal panics still terminate with an error. VitaDebugger and kubridge are not
linked into the Release executable. The runtime shader compiler and persistent
shader cache are gameplay features and are not disabled.

Hardware test builds can merge shaders learned by the Vita into the built-in
cache before packaging:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -WarmCacheVita 10.1.1.93 -WarmCacheFtpPort 1337
```

This downloads `ux0:data/melee/shadercache/warm5.bin`, validates every record,
deduplicates it with `platforms/vita/shadercache/warm5.bin`, and packages the
merged cache. The option fails the build if the requested device cache cannot
be retrieved or validated. It is opt-in so offline and CI builds remain
reproducible and never require a networked Vita. This cache stores compiled
shader programs only; decoded trophy textures and archive data remain
session-local and are still released during scene teardown.

### Opt-in sealed shader cache experiment

Release builds normally compile a missing shader at runtime. A trained-cache
test build can instead seal runtime compilation after the fixed renderer
programs and both writable and packaged warm caches have loaded:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -EnableShaderCacheSeal
```

The switch is default-off. Cache hits in the renderer's RAM tables, the
indexed `warm5.bin` caches, and individual `.gxp` files continue to work after
the seal. A genuine miss is rejected and falls back through the existing
renderer path without calling vitaShaRK. `[GXR]` diagnostics are emitted every
300 frames and report RAM, writable/packaged warm-cache and disk hits, runtime
compile attempts/success/time, blocked misses, and renderer fallbacks. Train
and package the cache with sealing disabled before evaluating this mode.
Code with a controlled loading/gameplay boundary can use
`gxr_set_runtime_shader_compilation_enabled(false)` after prewarming and pass
`true` again during a training/loading phase; blocked entries are then retried
rather than treated as permanent compiler failures.

The monolithic warm-cache format is unchanged. At startup each record is
bounds-checked and validated with `sceGxmProgramCheck`, then placed in a
bounded in-memory index. Writable records take deterministic precedence over
packaged records, and the first duplicate within a file wins. Malformed input
is logged with its byte offset and rejected; index-capacity overflow retains
the validated linear-scan fallback for unindexed records.

### Opt-in internal-resolution experiment

`-InternalResolutionScale` accepts `100` (the default), `75`, `60`, or `50`.
Non-native values render the main EFB into an aligned offscreen target and
scale it to the unchanged 960x544 display surface:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -InternalResolutionScale 75
```

The 75% setting is 720x408, 60% uses the nearest alignment-safe 576x328
dimensions, and 50% is 480x272. Build-time and runtime guards require widths
aligned to 16 pixels, heights aligned to 8 pixels, and dimensions within
320x240 through 960x544. Presentation, pillarboxing, and the game's 640x480 UI
coordinate mapping remain native.

GX EFB copies/readback-style copies, shadow passes, and THP/YUV frames
automatically force the complete recorded frame back to native resolution
before the render thread begins it. They never return a reduced-resolution
success-shaped result. The periodic `[GXM]` diagnostic reports how many frames
fell back for each reason.

`-EnableScaledShadowFrames` is a separate default-off gameplay experiment that
requires a non-native internal scale. It keeps frames containing the
self-contained offscreen shadow pass at the selected internal resolution.
GX-copy/readback and THP/YUV frames still fall back to native 960x544:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -InternalResolutionScale 50 -EnableScaledShadowFrames
```

`-EnableScaledGxCopyFrames` is a further default-off gameplay experiment. It
allows supported `GXCopyTex` frames to remain at the selected internal
resolution, scales partial EFB clears into the internal target, and retains a
native fallback for invalid copy bounds or unavailable copy resources:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -InternalResolutionScale 50 -EnableScaledShadowFrames `
  -EnableScaledGxCopyFrames
```

Readback and THP/YUV frames remain native even with both gameplay switches.
Keep these switches separate from `-EnableShaderCacheSeal` when measuring each
experiment.

`-GameplayInternalResolutionScale` optionally selects a second internal target
for frames containing supported GX copies or shadow passes. For example, this
keeps ordinary menu frames at approximately 60% (576x328) while rendering
gameplay-class frames at 75% (720x408):

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -InternalResolutionScale 60 -GameplayInternalResolutionScale 75 `
  -EnableScaledShadowFrames -EnableScaledGxCopyFrames
```

The setting is default-off (`0`) and must differ from
`-InternalResolutionScale`. If the second target cannot be created, those
gameplay-class frames fall back to native resolution rather than silently using
the menu target.

`-EnableRuntimeResolutionMenu` adds separate **Menu Resolution** and
**Gameplay Resolution** selectors to the hidden Vita Debug menu and to the
normal **Options -> Vita Options** item, which replaces the GameCube-specific
Screen Display label and description on Vita. Vita Options opens a styled
modal resolution panel over the existing Options screen instead of entering
the deflicker screen. While the panel is open, D-pad input is consumed by it:
up/down selects a row, left/right changes its value, and Cross or Circle closes
it. The underlying Melee menu cannot move until the panel closes.

The modal's second page remaps Cross, Circle, Square, Triangle, L, R, Select,
and Start to the GameCube A, B, X, Y, L, R, Z, and Start actions. L/R switches
pages. During a paused match, hold the mapped L and R buttons and press
Start to quit the match; the pause overlay shows this Vita shortcut.
Where a mode supports retry, Select performs Melee's Z action with the default
mapping, and the pause overlay shows a Select icon.
The Display page renders touchable minus and plus buttons beside each
percentage. On the Controls page, select a Melee action with touch or the
D-pad and Cross, then press the Vita button to assign. All physical buttons,
including Cross and Circle, are captured instead of interpreted as Close
while the prompt is active; the touchscreen Cancel button remains available.
Triangle restores defaults when capture is inactive. Assigning an action
already used by another physical button swaps the two assignments, so every
action remains reachable. The mapping applies live and persists in
`ux0:data/melee/control-settings.bin`; malformed files restore defaults.
Reset to Default Controls and Close are part of D-pad row navigation as well
as dedicated touchscreen targets.

On PlayStation TV, the Controls page also captures DualShock 4 L2, R2, L3,
and R3. L1/R1 remain the default GameCube L/R bindings. Version-1 handheld
control settings are migrated in place; the additional DS4 inputs begin
unbound and can replace any existing action through the same capture prompt.
Select+Start cancels capture on PSTV when no touchscreen is available. The
left stick navigates Vita Options as it does other menus; the right stick
remains Melee's C-stick.

The Vita Options overlay uses a 936x520 full-screen-style panel patterned after
the Vita save-editor layout: large Display and Controls tabs, explicit touch
buttons, a full-width mapping list, Reset to Default Controls, and Close.
It remains a SisLib/GXM overlay so it does not introduce a competing VitaGL
rendering context.

Each selector offers Native, 75% (720x408), 60% (576x328), and 50%
(480x272). Changes are applied live after the render thread becomes idle; a
game restart is not required. Targets are allocated on first use and retained
in a four-entry bounded table. If allocation or sync-object creation fails,
the previous setting remains active and the failure is logged. Valid
selections persist in `ux0:data/melee/resolution-settings.bin`; malformed
settings are rejected in favor of the build defaults.

The runtime menu is also default-off and requires both scaled-shadow and
scaled-GX-copy support:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -Jobs 8 `
  -InternalResolutionScale 60 -GameplayInternalResolutionScale 75 `
  -EnableScaledShadowFrames -EnableScaledGxCopyFrames `
  -EnableRuntimeResolutionMenu
```

Readback, THP/YUV, native movie-overlay, and unsupported GX-copy frames
continue to force native 960x544 regardless of the live selections. Native
movies therefore avoid the extra EFB scale pass that can make video fall behind
audio. The Vita Debug menu also renders at native resolution so its late
DevText overlay cannot be hidden by the EFB presentation pass; the selected
scales resume when the debug route closes.

No game image or proprietary shader compiler module is needed at build time.
Neither belongs in source control, CI artifacts, or the VPK.

## Reproducing CI

The workflow uses an Ubuntu 24.04 host with PowerShell 7, Python 3, GNU Make,
CMake, Ninja, curl, Git, bzip2, and xz. From a clean checkout:

```sh
export VITASDK="$HOME/melee-vitasdk"
bash tools/setup_vita_ci.sh
export PATH="$VITASDK/bin:$PATH"
pwsh -NoProfile -File platforms/vita/build-full.ps1 -Configuration Release -Jobs 2
```

`setup_vita_ci.sh` is a Linux x86-64 setup helper, not a Windows SDK installer.
It refuses to replace an existing SDK. It verifies downloaded SDK/library
archives with pinned SHA-256 hashes and builds shader libraries at pinned Git
revisions. Dependencies are downloaded under ignored `build-vita/deps/`.
If the upstream legacy package assets change, checksum verification fails;
review and update the pinned archive/hash pair together instead of bypassing it.

The [workflow](../../.github/workflows/vita-release.yml) uploads the VPK and
creates a draft only for the `vita-port` branch in `zm2283145/melee-Vita`.
It never publishes a release automatically and does not build the PC targets.
`vita-port` must remain the default branch for the built-in Actions token to
create drafts when the Vita workflows differ from those on other branches.

## Opt-in VitaShell-style self-updater

See [UPDATER.md](UPDATER.md) for the feasibility result, security model,
release manifest, rollback behavior, and unresolved hardware questions. A
downloaded non-installed process cannot survive Melee exiting, so the opt-in
proof of concept embeds and temporarily promotes a dedicated helper title,
`MLVUPD001`. The updated game removes the helper only after a 300-frame health
acknowledgement.

Updater builds require `libsodium`, `curl-mbedtls`, and `libarchive`, plus a
real Ed25519 release public key:

```powershell
vdpm install libsodium curl-mbedtls libarchive
.\platforms\vita\build-full.ps1 -Configuration Release -EnableUpdater `
  -UpdaterPublicKeyHex '<64 hex characters>'
```

This path uses VitaShell's unsafe auth ID and internal PAF/promoter APIs. It is
intentionally disabled by default and must be tested on a disposable
HENkaku/taiHEN setup before distribution.

Updater-capable builds also include the Homebrew Update client. After network
initialization, the built-in updater queries the upcoming shell plugin for
title ID `MLVITA002`. Only `HOMEBREW_UPDATE_READY` disables built-in update
discovery; an absent or disabled service, hook errors, malformed responses,
and timeouts retain the existing built-in updater behavior.
Every VPK includes `sce_sys/homebrew_update.ini`, which points the plugin to
the stable `MLVITA002-ver.xml` asset on the latest GitHub release. The release
workflow generates that feed and `MLVITA002-changeinfo.xml` from the final VPK,
its APP_VER, and the current release-notes section.

### Native LiveArea updates with Homebrew Update

Installing and enabling
[VitaHomebrewUpdate](https://github.com/zm2283145/VitaHomebrewUpdate) lets
Melee updates appear through the native LiveArea workflow on its currently
validated retail firmware 3.65 scope. The plugin discovers Melee's packaged
`sce_sys/homebrew_update.ini`, downloads and verifies the release VPK, shows
the update's notification states, and stages it. Activating the notification
or starting Melee installs the staged update and then launches the updated
game.

**Before installing, read the VitaHomebrewUpdate repository's prominent
VitaDB daemon incompatibility warning. Do not enable the two daemon plugins
together unless that warning says the incompatibility has been resolved.**

If the Homebrew Update service is missing, disabled, or not ready, Melee
automatically keeps using its built-in updater.

## Opt-in Debug build

Debug builds are for development only and are **not** used by release CI.
They use `-Og -g3`, enable diagnostic logging, and require a built
[VitaDebugger](https://github.com/zm2283145/VitaDebugger) `libuvdb.a` and
[kubridge](https://github.com/zm2283145/kubridge) import library.
The matching kubridge plugin must be installed on the development Vita.

```powershell
.\platforms\vita\build-full.ps1 -Configuration Debug `
  -BuildDirectory .\build-vita\debug `
  -VitaDebuggerDirectory D:\dev\VitaDebugger `
  -KuBridgeLibrary D:\dev\kubridge\build\libkubridge_stub.a `
  -LogHost 192.168.1.100 `
  -DebugNetPort 18194
```

Add `-EnableDebugger` only when you intend to wait for a GDB connection.
It is rejected for Release builds. DebugNet sends logs to the selected host on
the selected UDP port (18197 by default); GDB uses TCP port 1234. Use a trusted
private LAN only. Specify your own paths and log host rather than relying on
the historical local-machine defaults.

Game archives use separate `Release` and `Debug` subdirectories so configuration
changes cannot accidentally reuse the other build's game objects. For a fully
clean build after toolchain/header changes, use a fresh `-BuildDirectory`.

### Hidden developer tools

The optimized normal Vita build contains a modernized presentation of Melee's
original developer scenes. It remains dormant at boot. In the normal Melee
**Options** screen, enter **Up, Up, Down, Down, Left, Right, Left, Right,
Select** on the D-pad to reveal **DEBUG TOOLS** for the current process.

The unlock is never written to the virtual memory card or another file and is
cleared by fully closing the game. Entering the hidden menu temporarily enables
the original DebugRom state for developer-menu routes; returning to the normal
title or menu restores Master behavior. The old title-screen Cross/Square/
Triangle shortcuts are not enabled in normal Release builds.

The menu retains the original descriptors and safe scene callbacks while using
an opaque backdrop, one fixed-position active page, a visible selection marker,
breadcrumbs, selected-entry help, and functional names. Use D-pad Up/Down to
navigate, D-pad Left/Right to change values, Cross to select, Circle to return,
and Start only where a page supports running a configured test.
Camera Mode uses the Vita controls instead of the original controller-port-4
input. To leave a running debug match, press Start, then hold L and R and press
Cross for Melee's DebugRom no-contest shortcut.

Memory-card formatting/deletion/snapshot tools, saved unlock/record mutations,
language/publicity changes, arbitrary global-data editing, and unsupported
GameCube hardware operations remain visible but disabled before their
initialization or callbacks can run.

See [DEBUG-TOOLS.md](DEBUG-TOOLS.md) for complete Vita menu workflows,
in-match shortcuts, item spawning, debug-camera controls, and limitations.

The legacy `-EnableDebugMenu` switch remains available only as an explicit
developer bypass:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -EnableDebugMenu
```

That non-default variant forces DebugRom at boot and restores the historical
title-screen developer shortcuts. It is not used by release CI.
`-EnableModernDebugMenu` is accepted as a deprecated compatibility no-op
because the modern presentation is now always compiled for Vita.

For direct Snag the Trophies renderer testing without navigating the legacy
debug-menu overlay, add `-EnableDirectSnag`. Triangle on the title screen then
opens Classic character select with route stage 6 selected, so starting the
route enters Snag the Trophies with normal Classic initialization:

```powershell
.\platforms\vita\build-full.ps1 -Configuration Release -EnableDebugMenu -EnableDirectSnag
```

Debug matches load `DbCo.dat` and other original debug-scene resources from the
game filesystem. The port cannot supply missing proprietary assets. Debug Tools
remains intended for development/navigation testing even though dangerous
operations are blocked.

For targeted renderer diagnosis without VitaDebugger, add
`-EnableRenderTrace`. This keeps Release optimization and writes unique GX
draw-state signatures to `ux0:data/melee/render-trace.log`. It is disabled by
default; use it only for a controlled capture because each line is flushed to
storage immediately.

`-UseCpuVertexPath` disables the cached display-list vertex shader path for an
A/B rendering diagnostic while retaining the same texture and TEV backend.
This option is also disabled by default and is not intended for release use.

## Source layout and older diagnostics

`game/` contains the native OS, DVD, PAD, audio, memory-card, VI, GX/GXM,
widescreen, and THP implementations. `gx_render.c` generates and caches
shaders; `game/pad.c` is the authoritative input mapping. Four-byte enums
preserve the original ABI. `sjis_literals.py` converts Japanese string
literals into CP932 escapes because the Windows Vita compiler lacks iconv.

The CMake `melee_vita` target and `build-smoke.ps1` are older diagnostic viewers,
not the full game. Their VPK is `melee-vita.vpk`, title ID `MLVITA001`.
The CMake `melee_vita_game` target builds a game-code archive only. These older
paths retain their bring-up/debugger dependencies and are not used for releases;
use `build-full.ps1` for the playable experimental port.
