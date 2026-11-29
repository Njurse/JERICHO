# Alleycat nav work: progress report (branch jer/alleycat-nav, worktree wt\alleycat-nav on Babou)

Written Sat 2026-11-28 (America/Los_Angeles). Branch is at 08897139, pushed. Worktree is clean.

## Commits since f9ddd429 (all authored+committed as Jaret Ludvik; tools/ci/no_cursor_attribution.sh f9ddd429..HEAD exits 0)

| hash | subject |
|---|---|
| 5ec626c4 | Alleycat: port live 0.6.1 rework onto staging (Phase A: 45 live Alleycat files) |
| 3f195fed | Alleycat: dev-only nav instrumentation, fixed-route suite and stats tool (Phase B) |
| ce69cac4 | Alleycat nav suite: refuse game over, skip unstreamable teleports, combined stats |
| c465d18e | Alleycat: proportional analog steering controller (steer_analog, default on) (C1) |
| 08897139 | Alleycat: route far goals over the road graph (route_global, default on) (C2) |

### What each did
- **5ec626c4**: base is staging f9ddd429 plus the live tree's Alleycat files (copied from live, live untouched). The pure test test_alleycat_path was compiled by hand with clang: 207 checks, 0 failed. run_tests.sh needs WSL/Linux and was not run.
- **3f195fed / ce69cac4** (all `#ifdef JER_DEV_BUILD`, so Release builds are unaffected): `[AcNav]` CSV rows and `[AcNavEvt]` events, overlay, HUD slots 6-9, and a seeded fixed-route suite over the road graph (BFS, teleport, timeout 75 s, summary). It refuses the game-over menu, which otherwise hangs `-frames` runs forever. Teleports that cannot be streamed are skipped, and routes where the car fell are marked `fell` and excluded from the stats. `tools/alleycat_nav_stats.py` gives per-route tables and a combined ALL line.
- **c465d18e (C1, analog steering)**: new `alleycat_steer.c`. A pure-pursuit curvature controller picks the stick whose engine wheel angle is closest to the wanted wheel angle. It mirrors handling.c:1405-1425, including the engine's dead zone around stick 0. Yaw gain is learned per speed band from `carState.yaw`. The wheel is slewed 128/frame, and lock is capped by speed but opened up for large heading errors. Key bug found and fixed: the engine stores `wheel_angle & 0xfffc` in a short, so negative angles must be cast to short in the mirror table. Without that, left steering never matched and output was 0, which gave 1/8 on Chicago. `steer_analog=0` keeps the old digital path.
- **08897139 (C2, global routing)**: new `alleycat_route.c`. A* over the road graph (alleycat_road.c nodes, ConnectIdx edges) from the node nearest the car to the node nearest the goal. The local grid planner gets the furthest route node inside its window instead of the window-edge point toward the goal. `route_global=0` restores the old clamp.

## Nav suite numbers
Setup: 4 cities (chicago, havana, lasvegas, rio) x 8 routes, seed 1, timeout 75 s, immune=1, dest_style=FAST, `JERICHO_FF_LATCH=1`. The runs are deterministic (identical ticks run to run). 1 Las Vegas route is `fell` and excluded, so each total is over 31 routes.

| stage | arrived | arrive % | head_rms | xtk_rms | contacts/route | stuck/route | v_mean |
|---|---|---|---|---|---|---|---|
| baseline (port, digital steer) | 10/31 | 32.3 | 47.7 | 264 | 12.2 | 13.7 | 32.3 |
| + analog steering (c465d18e) | 12/31 | 38.7 | 39.0 | 228 | 10.4 | 9.3 | 33.2 |
| + road-graph routing (08897139) | 19/31 | 61.3 | 43.9 | 291 | 8.2 | 8.3 | 51.0 |

Per city arrived (baseline / analog / routing): chicago 5 / 5 / 6, havana 3 / 3 / 5, lasvegas 1 / 3 / 4 (of 7), rio 1 / 1 / 4.

## Uncommitted experiment, not kept
08897139 re-computes the road route almost every frame. Every route_graph event is one re-route, and there were thousands per run. Cause: the off-route test is "car more than 3500 from the route", but road nodes are only surface midpoints, so a car on a long straight is routinely more than 3500 from any node. Each re-route starts at the nearest node and the car is still far from it. In practice this acts like a goal that follows the car, and it measures best.

I tried a sticky route: segment-distance off-route test, threshold = 3500 + the distance at creation, at most one re-route per 45 frames. It brought re-routes down to about 2-3 per route, but arrived fell to 17/31 (chicago 4, havana 6, lasvegas 3, rio 4), with stuck/route 11.0 and contacts/route 10.1. Another variant (segment distance only) gave 13/31. With 31 routes and a chaotic car, this is within noise, but it is not better, so I did not commit it. I reverted the worktree to 08897139 and rebuilt. The patch is saved at /workspace/ac/route_sticky_wip.patch (and the full file at /workspace/ac/route_sticky_wip.c). /workspace/ac/alleycat_route.c is the committed version.

## Build / test status
- Release_dev builds clean with VS2019 (build_dev.bat). Run `premake5.exe vs2019` after adding new .c files (vs2022 has no v143 toolset). Last build: HEAD 08897139, exit 0.
- Pure test (clang, manual): 207 checks, 0 failed (run at Phase A; not re-run after C1/C2, which do not touch the pure path code).
- Alleycat is not in JERICHO_RELEASE_MODS. No Bake files touched. Live tree untouched, except that I briefly copied a patch file into the live tree root by mistake and removed it again within seconds; nothing else there was changed.

## Unverified / caveats
- Only one seed (1) and one suite size (8 routes per city). Differences of 1-2 routes are noise. Use more routes and seeds before treating small changes as real.
- The suite builds its routes from the same road graph that C2 routes over, which favours C2. Real destinations picked on the map may do worse where graph nodes are sparse or disconnected.
- The analog gain table and caps were tuned only on these 4 cities with the default car (model 1, carslot 0), immune=1, and FAST style. TRAFFIC style, other cars, and live traffic and police are untested. Analog steering is default on in code only; the live Alleycat.ini was not changed.
- head_rms, xtk_rms and xtk_max went up slightly with routing, because more of the hard routes now run to completion.
- `wheel_angle` being a short was inferred from behaviour; I did not find its declaration with grep (the grep for `wheel_angle;` returned nothing).

## Left to do
- C3: corner radius estimate (local curvature) and fixed-point corner_g / brake_gain.
- C4: speed-scaled feeler bias with car-width probes, progress-based stuck detection, flip detection and recovery. This is the next biggest win: stuck is still 8 per route, and the remaining timeouts show 15-20 stuck/noprogress events.
- C5: lane holding via JerRoadInfoAt lane data.
- C2 follow-up: make the route sticky properly. The first two tries did not beat the every-frame re-route.
- Phase D: AlleycatSkill struct and presets (Rookie/Pro/Ace/Inhuman) via `skill=` in Alleycat.ini.

## Facts for jeriche-ref
- `JERICHO_FF_LATCH=1` plus `-frames N` gives fast (about 7x), deterministic runs.
- Refuse `JER_PAUSE_GAMEOVER` via PAUSE_MENU `JER_RESULT_STOP`, or an unattended run hangs.
- For a teleport, set `hd.where` first, then `jer_map_spool_to`. Spooling first streams the wrong region and the car falls.
- The exe is GUI-subsystem, so use Start-Process and wait. It needs SDL2.dll, OpenAL32.dll and soft_oal.dll in bin\Release_dev.
- Mods live in JERICHO\MODS\<name> (repo root); `premake5 vs2019` for new files.
- Engine analog steering (handling.c:1405-1425) has a dead zone (sticks about ±25 give wheel 0). A negative angle is `& 0xfffc` stored in a short. "Center steering" runs unless LEFT/RIGHT is in the pad.
- CopyFromBox to Babou must run after the ship script finishes (not in the same parallel block).
