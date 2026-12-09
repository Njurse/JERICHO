# Alleycat — General-Purpose AI Driver for JERICHO

Alleycat is a **compiled-in (deep) JERICHO module** that drives the player's car (`CONTROL_TYPE_PLAYER`) by injecting synthetic `CAR_PAD_*` inputs each frame. It combines world-anchored occupancy-grid A\* pathfinding, full level road-graph extraction and city-wide A\* routing, slip- and grip-aware vehicle control, modular driving behaviors, 3D world debug overlays, a 4-line HUD panel, and an in-game pause-menu settings tree (`L2`).

> **Why compiled-in?** Alleycat omits `runtime = "dll"` in `mod.toml` because it directly accesses the engine's compiled-in road tables (`JerRoadInfoAt`, `Driver2StraightsPtr`, `Driver2CurvesPtr`, `Driver2JunctionsPtr`), depth-sorted 3D debug lines (`Debug_AddLineDepth`), and car/player globals — the same reason `mp` is compiled into the executable.

---

## Quick Start

1. **Enable the mod:** Toggle **Alleycat** on in `Options -> JERICHO -> Mods`, or set `Alleycat = 1` in `JERICHO/CONFIG/modlist.ini`.
2. **Open settings in-game:** Press **L2** while driving (when `menu_shortcut = 1`), or navigate to `Pause -> JERICHO Addons -> Alleycat`.
3. **Choose a behavior:** Cycle **Behavior** (`Manual`, `Joyride`, `Evade`, `Pursuit`, or `Drive to`), or pick **Drive to -> Pick destination on map** to place a target anywhere in the city.
4. **Tune live:** Every menu change writes immediately to `JERICHO/CONFIG/Alleycat.ini`, and external edits to `Alleycat.ini` are hot-reloaded every ~1 second (30 frames).

> **Multiplayer note:** Only enable a non-zero `mode` on an instance whose car no human is driving — when active, Alleycat replaces the local player's pad input. Set `mode = 0` (`Manual`) to keep manual control.

---

## Behaviors (`mode`)

| `mode` | Name | Summary |
|--------|------|---------|
| `0` | **Manual** | No pad injection; the player has full control of the car. |
| `1` | **Joyride** | Cruises continuously around the street network (or flees a target player when `flee = 1` in multiplayer). |
| `2` | **Evade** | Cruises at a configurable pace over the posted speed limit, steers clear of nearby police, optionally obeys red lights, and runs flat out if a pursuit starts. |
| `3` | **Pursuit** | Chases (and holds clearance from, or rams) another player's car in multiplayer; wanders like Joyride when no target is present. |
| `4` | **Drive to** | Drives to a destination picked on the fullscreen map (`Traffic` or `Fast` style), slows on approach, stops on arrival, and hands control back to `Manual`. |

Adding a new behavior requires only a `CAR_DATA* -> unsigned int` tick function and one entry in `behavior/alleycat_behavior.c`; the menu and config system pick it up automatically.

### Priority & Police Override (`flee_police`)

Whenever `flee_police = 1` (default) and the engine reports an active pursuit (`copsAreInPursuit` or `CopsCanSeePlayer`), **escaping the police outranks Joyride, Evade cruise, and Pursuit follow**:

- The driver targets a reachable bolt-hole away from the nearest `CONTROL_TYPE_PURSUER_AI` vehicle and enables `panicFlee`: speed caps and the corner-speed aggression scale are bypassed (`top_speed` ceiling), `offroad_cost` relaxes to `panic_offroad` so the car can cut across open ground, aim look-ahead extends by `panic_lookahead`, and goal re-picks wait 6× longer so the fleeing car commits to an escape line instead of thrashing.
- Once the pursuit ends, Alleycat automatically resumes the active behavior.
- **Requires `immune = 0` (default):** `immune = 1` pins `felonyRating` at zero every frame, preventing any police pursuit from starting.

### Joyride (`mode = 1`)

Picks road destinations inside a forward ~70° heading cone (preferring mid-road samples well ahead of the car) so wandering flows naturally down the streets without random U-turns. In multiplayer, if `flee = 1` on the host (or a `target_player` is selected), Joyride acts as the quarry and flees the chaser.

### Evade (`mode = 2`)

Acts like a cautious getaway driver until spotted:

- **Paced cruising:** Reads the road surface's speed limit every frame (`civ_ai.c` `speedLimits[]` via `ROAD_SPEED_LIMIT`, holding the previous limit across junctions) and caps speed at `roadLimit * (100 + pace_pct) / 100`.
- **Proactive cop avoidance:** Any police car (pursuer, patrolling `CONTROL_FLAG_COP` civilian AI, or MP cop player) within `cop_clearance` triggers an escape away from the cop **at the legal cruise pace** (speeding past a patrol car is what triggers a felony pursuit). Releases at `1.25 × cop_clearance` for clean hysteresis.
- **Traffic lights (`run_lights = 0`):** Reads junction light phases identically to `felony.c` (`flags & 1`, matching `ExitIdx`, `junctionLightsPhase[exit & 1]`), coasting from afar and braking to a stop within 900 units for red (or amber >600 units away). `run_lights = 1` (default) ignores lights.
- **Smooth steering cap (`max_steer`):** Limits maximum front wheel lock during normal cruising (below the engine's 352 digital lock); bypassed during emergency wall-evasion turns and reverse recovery.

### Pursuit & Multiplayer (`mode = 3`)

Uses the JERICHO net SDK (`jer_net_is_active`, `jer_net_is_host`) and `mp` player roster (`MpGetPlayer(i)->carId`; see `behavior/alleycat_follow.c`):

- **Client vs. Host roles:** By default (`target_player = -1`), a **client** in `Pursuit` tails the **host's car** (or the nearest player on a dedicated server where player 0 does not exist), while a **host** with `flee = 1` runs *from* the nearest player so joining bots have a moving quarry. `target_player` on the **Players** menu overrides this to `Auto (-1)`, `Nearest (-2)`, or a specific session player ID.
- **Clearance hold vs. Ram:**
  - With `pursuit_ram = 0` (default), the follower lifts off throttle inside `2 × follow_clearance` and stops cleanly via `AlleycatDriveHoldPad` inside `follow_clearance` (bypassing stuck detection so an intentionally parked follower never reverses).
  - With `pursuit_ram = 1`, clearance hold and approach lift-off are disabled; because the target car (`followCarId`) is excluded from traffic avoidance, Alleycat drives straight through to ram it.
- **Range (`follow_range`):** `0` (default) means unlimited city-wide range. Set a non-zero distance (world units) to abandon targets further away and fall back to wandering.
- **Single-player test levers & helper script:**
  - `follow_car` / `flee_car` accept a raw `car_data` index (`-1` = off) to test following or fleeing offline.
  - Run `python JERICHO/MODS/Alleycat/tools/follow_host.py` (or `tools/follow_host.bat`) while hosting a localhost match to launch an isolated client instance pre-configured to join and tail you (`--ram`, `--clearance`, `--range`, `--yaw-lead`, `--client-car`, `--dry`).

### Drive to (`mode = 4`)

`Pause -> JERICHO Addons -> Alleycat -> Drive to -> Pick destination on map` opens the engine's unrotated fullscreen map with a center reticle (`FullscreenMapScreenToWorld` in `overmap.c`):

- **Controls:** D-pad pans across the city; **Cross** sets the destination and switches `mode` to `Drive to`; **Triangle** cancels. A flashing target blip marks the destination on both the overhead and fullscreen maps.
- **Road snapping (`behavior/alleycat_dest.c`):** Clamps the pick two cells inside the level boundary, snaps onto the nearest streamed road via `RoadInCell`, and refines onto the nearest occupancy-grid road sample once within the planner window.
- **Styles (`dest_style`):**
  - `0` (**Traffic**): Obeys `roadLimit + pace_pct`, applies `max_steer`, and stops at red lights regardless of `run_lights`.
  - `1` (**Fast**): Top-speed driving with no pace cap and no red-light stops.
- **Arrival:** Inside 6,000 units, target speed ramps down smoothly; within 1,200 units, the car brakes to a stop and automatically resets `mode` back to `Manual`. Changing behaviors or loading a new level cancels the active destination.

---

## Architecture & Directory Layout

Each frame in `JER_EVENT_CAR_PAD`, the active behavior chooses or updates a goal, asks the navigation/planning layer for a path and aim point, and hands the aim to the vehicle controller to synthesize a `CAR_PAD_*` bitmask.

```text
Behavior (behavior/)
  └─> Navigation & World Model (nav/)
        ├─ City Road Graph + Macro A* Router (alleycat_road.*, alleycat_route.*)
        └─ World-Anchored Occupancy Grid + Micro A* / Flood (alleycat_map*, alleycat_star.*, alleycat_local.*)
              └─> Vehicle Controller (drive/)
                    ├─ Aim & Speed-Limiting Corner Scan (alleycat_plan.c, alleycat_speed.c)
                    ├─ Slip Counter-Steer & Traction Budget (alleycat_traction.c, alleycat_car.c)
                    └─ Scenery Feelers, Traffic Dodge & Pad Synthesis (alleycat_feel.c, alleycat_pad.c)
```

Every file has a single responsibility:

| Path | Responsibility |
|------|----------------|
| **Root** | |
| `mod.toml` | JERICHO deep-module manifest (`id = "Alleycat"`, `version = "0.6.2"`) |
| `alleycat.h` | Public config key names (`ALLEYCAT_CFG_*`) and mode/style constants |
| `alleycat_internal.h` | Shared `ALLEYCAT_STATE` (`gAlleycat`) and cross-subsystem declarations |
| **`core/`** | **Module lifecycle, config, HUD, logging, immunity, 3D overlays** |
| `core/alleycat.c` | Module entry (`jer_module_Alleycat_entry`) and engine hooks (`CAR_PAD`, `FRAME`, `GAME_START`, `GET_BUDDHA`, `DRAW_WORLD`) |
| `core/alleycat_config.c` | Reads/migrates/writes `JERICHO/CONFIG/Alleycat.ini` |
| `core/alleycat_hud.c` | 4-line top-left readout in `jer_hud_panel` slots 6–9 |
| `core/alleycat_immune.c` | Car damage clamping (`GET_BUDDHA`) and wanted-level suppression |
| `core/alleycat_log.c` | State-change log lines, `plan_log`, `steer_trace`, and 1 Hz `drive` lines |
| `core/alleycat_rand.c` | Per-run deterministic xorshift RNG |
| `core/alleycat_viz.c` | Depth-sorted 3D debug lines (`viz_road`, `viz_grid`, `viz_path`) |
| **`nav/`** | **World model, road graph, city-wide macro router, and local grid A\*** |
| `nav/alleycat_map.{h,c}` | `49 × 49` world-anchored occupancy grid (`CellEmpty`, smashable props, `JerRoadAt`, straight-lane flow) |
| `nav/alleycat_mapgrid.c` | **Pure:** grid queries, traversal/lane/stickiness cost model, 64-bit polyline projection & aim walk |
| `nav/alleycat_star.{h,c}` | **Pure:** bounded local A\* over `ALLEYCAT_MAP` with clearance-margin string-pulling |
| `nav/alleycat_local.{h,c}` | **Pure:** BFS reachability flood for road recovery, flee bolt-holes, and tangential detours |
| `nav/alleycat_road.{h,c}` | Extracts engine straights, true curve-arc midpoints/endpoints, and endpoint-averaged junctions + CSR adjacency |
| `nav/alleycat_route.{h,c}` | **Pure:** city-wide binary-heap A\* road-graph router, surface snapping, flee/wander planners, and horizon extraction |
| `nav/alleycat_roadinfo.c` | Live surface queries under/ahead of the car (speed limits and junction traffic-light phases) |
| `nav/alleycat_dump.c` | Exports `Alleycat_roadgraph.json` and `Alleycat_roadgraph.obj` |
| **`drive/`** | **Path tracking, corner speed, grip learning, feelers, and pad output** |
| `drive/alleycat_drive.{h,c}` | Public driver API for behaviors and per-level state reset |
| `drive/alleycat_drive_priv.h` | Internal seams across the `drive/` files |
| `drive/alleycat_engine.h` | Engine headers required by the vehicle controller |
| `drive/alleycat_plan.c` | Occupancy-grid rebuild throttling, local A\* invocation, speed-limiting curve scan, LOS-clipped aim |
| `drive/alleycat_speed.c` | Lateral-g corner speed + braking-distance model and per-car `grip_learn` adapter |
| `drive/alleycat_traction.c` | Slip-angle counter-steer and throttle/brake traction lifts |
| `drive/alleycat_feel.c` | 7-ray speed-scaled scenery feelers (with hold & slew) and world-frame multi-car capsule avoidance |
| `drive/alleycat_pad.c` | Wheel-angle / hysteresis steering, throttle duty-cycle, wall-evasion handbrake, inverted-steer stuck recovery |
| `drive/alleycat_car.c` | Reads player car kinematics (speed, heading yaw rate, velocity slip angle) |
| **`behavior/`** | **Driving modes, goal selection, map picker, and multiplayer targeting** |
| `behavior/alleycat_behavior.{h,c}` | Mode dispatch table (`id -> name -> tick`) |
| `behavior/alleycat_behavior_priv.h` | Internal seams across `behavior/` |
| `behavior/alleycat_goal.c` | Wander/flee goal selection, arrival tests, and window-rim clamping |
| `behavior/alleycat_wander.c` | Shared state machine for `Joyride` and `Pursuit` (including tangential stuck jinks) |
| `behavior/alleycat_evade.c` | `Evade` mode tick |
| `behavior/alleycat_driveto.c` | `Drive to` mode tick (`Traffic` and `Fast` styles) |
| `behavior/alleycat_dest.c` | Level-bounds clamping and road snapping for map destinations |
| `behavior/alleycat_mappick.c` | Fullscreen map reticle controller and overhead/fullscreen destination blip |
| `behavior/alleycat_lights.c` | Red/amber stop-and-hold helper shared by `Evade` and `Drive to` |
| `behavior/alleycat_follow.{h,c}` | Resolves multiplayer host/peer cars and nearby police threats |
| `behavior/alleycat_target.c` | `target_player` selection helper (`Auto`, `Nearest`, or session player ID) |
| **`menu/`** | **Pause-menu settings UI** |
| `menu/alleycat_menu.c` | `L2` physical-pad shortcut and close-button input masking |
| `menu/alleycat_menu_pages.c` | Main page (`alleycat`) and submenus (`alleycat.driving`, `.handling`, `.players`, `.driveto`, `.evade`, `.display`, `.debug`) |
| `menu/alleycat_menu_rows.c` | Row formatters/actions (including `Skill` presets and live readouts) |
| `menu/alleycat_menu_priv.h` | Menu descriptor structs and internal declarations |
| **`tools/`** | **Offline utilities** |
| `tools/follow_host.py` / `.bat` | Spawns an isolated localhost client that joins and follows the host in `Pursuit` mode |
| `tools/alleycat_steer_stats.py` | Parses `[Alleycat] steer` trace logs into heading, wheel-lock, flip-rate, slip, and grip statistics |

---

## Navigation & Pathfinding (`nav/`)

### 1. City Road Graph & Macro Router (`alleycat_road.*`, `alleycat_route.*`)

Whenever Alleycat is enabled and a level loads, `AlleycatEnsureRoadGraph` automatically extracts the level's compiled-in road topology into `gAlleycat.road`:

- **Accurate surface geometry:**
  - **Straights** (`Driver2StraightsPtr`): Placed at `(Midx, Midz)` with endpoints `±length / 2` along `angle`.
  - **Curves** (`Driver2CurvesPtr`): In Driver 2, `(Midx, Midz)` is the circle's *center of curvature* (off the road). Alleycat places curve nodes on the **true arc midpoint** at centerline radius `inside * 1024 + numLanes * 512`, with exact endpoints at `start` and `end`.
  - **Junctions** (`Driver2JunctionsPtr`): Placed at the average of the exact **connected road endpoints** (`ConnectIdx[0..1]` -> End B, `ConnectIdx[2..3]` -> End A) entering each intersection.
- **$O(1)$ lookup & CSR adjacency:** Direct surface-ID tables (`straightNode`, `curveNode`, `junctionNode`), lane-direction flow masks (`dirMask`, `hasAiLanes`), and bidirectional CSR arrays (`adjStart`, `adjTo`, `adjEdge`, `adjDist`).
- **Pure city-wide macro router (`alleycat_route.*`):** Zero-allocation binary min-heap A\* over `ALLEYCAT_ROAD_GRAPH` providing city-wide segment/arc snapping (`AlleycatRouteSnapEx`), speed/turn/one-way/dead-end/threat-weighted routing (`AlleycatRoutePlan`), TTL edge blacklisting, topological escape (`AlleycatRouteFlee`), continuous multi-block wander (`AlleycatRouteWander`), and monotonic window-horizon extraction (`AlleycatRouteHorizon`). *(Note: behaviors currently still clamp far targets directly to the local occupancy window via `AlleycatGoalClamp`; wiring behaviors onto `alleycat_route` is the next scheduled step.)*

### 2. Local Occupancy Grid & Micro A\* (`alleycat_map*`, `alleycat_star.*`, `alleycat_local.*`)

Local obstacle avoidance plans over a `49 × 49` grid at `256`-unit spacing (`12,544 × 12,544` world units, probe radius `350`), rebuilt at most once per frame:

- **World-anchored lattice (`AlleycatMapSnapOrigin`):** Sample coordinates sit on fixed multiples of `256` world units rather than sliding with the car's sub-sample offset, so walls stay in the exact same grid cells from one replan to the next.
- **Solid + smashable scenery blocking:** Runs both `CellEmpty` and `AlleycatMapCellHasSmashable` (which restores `MODEL_FLAG_SMASHABLE | MODEL_FLAG_CHAIR` objects that `CellEmpty` skips, such as light posts, fences, and street furniture) plus level-boundary checks.
- **Soft road, lane & clearance costs (`AlleycatMapCost` / `AlleycatMapMoveCost`):**
  - Base on-road cost is `100`; off-road adds `offroad_cost` (`90` normal, `panic_offroad` while chased) — a strong preference, never an impassable wall.
  - Road-edge distance (`AlleycatMapRoadEdge`) and squared obstacle clearance (`tight^2 * 4` up to 6 samples out) push routes firmly toward the center of wide streets rather than shaving building corners.
  - On straight roads with AI lanes, `lane_cost` penalizes sitting off a lane's center and charges `3 × lane_cost` for stepping against traffic flow.
  - **Route stickiness (`ALLEYCAT_MAP_STICK_COST = 20`):** Replans add a 20% surcharge to cells outside the previous route corridor so the car does not oscillate between two near-equal paths around a block.
- **Clearance-preserving smoothing (`AlleycatStarPlan`):** Waypoint 0 is the car's exact world position. String-pulling collapses staircases into up to 40 straight legs only where `AlleycatStarLineClearMargin` holds at least `2` samples of wall clearance (and does not trade road cells for lawn shortcuts).

---

## Vehicle Control & Car Dynamics (`drive/`)

### Engine Input Details (`JER_EVENT_CAR_PAD`)

Three engine invariants in `handling.c` shape how Alleycat drives:

1. **Digital steering channel (`useAnalogue = 0`):** `CAR_PAD_LEFT` / `CAR_PAD_RIGHT` are ignored unless `useAnalogue` is cleared on the event args.
2. **Heading sign (`CAR_PAD_LEFT` decreases `direction`):** With `diff = want - dir`, a positive heading error requires `CAR_PAD_RIGHT`.
3. **Handbrake side-door (`p->handled = 1`):** Emitting `CAR_PAD_HANDBRAKE` as a pad bit causes `handling.c` to cycle `g_PlayerControlMode` on press edges, handing the car to stock AI. Wall-evasion handbrake turns instead set `p->handled = 1` and write `car->handbrake = 1` directly.

### Aim Tracking, Feelers & Traffic Dodging

- **Pure-pursuit aim (`drive/alleycat_plan.c`):** Projects the car onto the planned polyline (`AlleycatPathProjectArc`, 64-bit safe on Windows LLP64) and walks forward by `look_ahead + |speed| * 8` (plus `panic_lookahead` when chased), ignoring points behind a ~110° forward gate.
- **Line-of-sight aim clipping:** If the straight line from the car to the aim point crosses a blocked grid sample (e.g., around a building corner), look-ahead shortens immediately (`100% -> 70% -> 50% -> 35%`) until visible and lengthens back slowly (`+3%/frame`) to prevent wheel sawing.
- **Short-range feelers (`drive/alleycat_feel.c`):** Seven speed-scaled fresh scenery probes fanned ahead of the nose (`±512`, `±256`, overlapping inner shoulders `±128`, and `0` nose) with a 6-frame release hold and a `160`/frame bias slew deflect the car around poles, barriers, and corners before the nose brake fires.
- **World-frame capsule vehicle avoidance (`AlleycatTrafficAvoid`):** Evaluates candidate headings around the planned `aimDir` in world space using continuous 64-bit line-segment capsules against all nearby cars' current, half-horizon, and full-horizon `FIXEDH(linearVelocity)` positions simultaneously (with side-pass commitment hysteresis and front-fender clearance). Active obstacle/traffic swerves automatically unlock high-speed front-wheel lock authority and `CAR_PAD_FASTSTEER` response. When compound traffic pinches all corridors (`boxed`), the controller scrubs speed immediately to let the widest gap open; when chased or wedged below speed `20` for ~0.7 s, **squeeze mode** pushes through without yielding.
- **Stuck recovery (`drive/alleycat_pad.c`):** After ~1.3 s (`40` frames) below speed `15` — or immediately when barely moving with scenery right on the nose — Alleycat reverses with **inverted steering** (so the nose swings *toward* the aim while backing up), stops early if a rear feeler detects a wall behind, discards the failed plan, and requests a fresh destination.

### Speed, Slip & Per-Car Grip Learning

- **Speed-limiting corner scan (`AlleycatScanCurve` + `AlleycatSpeedTarget`):** Evaluates *every* turn along the plan within `corner_lookahead` and picks the one that imposes the lowest current speed once braking distance (`sqrt(vCorner^2 + 2 * brake_gain * dist)`) is accounted for, scaled by `speed_scale`.
- **Per-car grip learner (`grip_learn`):** Scales `corner_g` dynamically (`65%..120%`, shown on the HUD as `(car NN%)`): drops quickly when slip exceeds ~25°, recovers slowly during clean cornering, and resets if the player switches cars.
- **Slide & traction management (`drive/alleycat_traction.c`):**
  - **Counter-steer (`slip_gain`):** Adds velocity slip beyond ~8° into the yaw-damped steering error (`pred = diff - yaw * yaw_lead + slipSteer`).
  - **Pedal lifts (`slip_lift`, `wheel_lift`):** Lifts throttle during a slide (`> slip_lift`) or near full lock at speed (`> wheel_lift`), and releases brakes in a deep slide (`> 1.5 × slip_lift`) so front tyres can regain steering bite.
- **Wheel-angle steering (`steer_mode = 1`):** Converts damped heading error into a speed-limited target front wheel angle and taps `CAR_PAD_LEFT/RIGHT` (plus `CAR_PAD_FASTSTEER` below `fast_steer_max` for large errors) to track it smoothly. `steer_mode = 0` selects the legacy hysteresis relay.

### Deliberate Non-Goals

- **No apex / inside-corner cutting bias:** Pulling aim inside the centerline puts heavy Driver 2 cars into building corners; wall-repelling feelers + high A\* clearance costs are safer and faster in city streets.
- **No analog steer-authority channel:** Stock `handling.c` zeroes small analog steering angles in its return-to-center block, so integrating digital wheel-angle targets (`steer_mode = 1`) provides cleaner control.

---

## Pause Menu, HUD, Overlays & Diagnostics

### Pause Menu (`L2` or `Pause -> JERICHO Addons -> Alleycat`)

```text
Alleycat
  Behavior         < Manual / Joyride / Evade / Pursuit / Drive to >
  Driving          Skill (Novice / Casual / Balanced / Expert / Inhuman / Custom)
                   Aggression  |  Top speed  |  Corner grip  |  Look ahead  |  Immunity
  Handling         Learn car grip  |  [This car's grip: NN%]  |  Slide steer
                   Slide lift  |  Lock lift  |  Fast steer to  |  Handbrake to
  Players          Target (Auto / Nearest / <player>)  |  Follow players
                   Pursuit: ram  |  Flee players  |  Flee police
  Drive to         Pick destination on map  |  Style (Traffic / Fast)
                   [Destination readout]  |  Cancel destination
  Evade settings   Pace  |  Red lights (Run / Stop)  |  Cop clearance  |  Max steer  |  [Road limit]
  Display          Road view  |  Path view  |  Feelers & dodge  |  Grid view  |  HUD lines
  Debug            Steer trace (off / every N frames)  |  Plan log  |  Dump road graph
                   [Steer/bias/dodge readout]  |  [Aim/clip readout]  |  [Viz/graph readout]
  L2 shortcut      On / Off
  Close
```

- **Skill presets:** Selecting `Novice`, `Casual`, `Balanced` (defaults), `Expert`, or `Inhuman` sets `speed_scale`, `corner_g`, `slip_lift`, `wheel_lift`, `slip_gain`, `look_ahead`, and `max_steer` together; adjusting any of the seven individually switches the label to `Custom`.

  | Preset | `speed_scale` | `corner_g` | `slip_lift` | `wheel_lift` | `slip_gain` | `look_ahead` | `max_steer` |
  |--------|---------------|------------|-------------|--------------|-------------|--------------|-------------|
  | **Novice** | `80%` | `2` | `150` | `220` | `40%` | `1600` | `288` |
  | **Casual** | `90%` | `2` | `180` | `280` | `50%` | `1400` | `320` |
  | **Balanced** | `100%` | `2` | `220` | `320` | `60%` | `1400` | `512` (no cap) |
  | **Expert** | `105%` | `3` | `270` | `340` | `80%` | `1200` | `512` (no cap) |
  | **Inhuman** | `115%` | `3` | `330` | `380` | `90%` | `1200` | `512` (no cap) |
- **Clean exit masking:** Whichever button closed the menu (`Cross`, `Triangle`, `Start`, `L2`) is masked off `JER_EVENT_CAR_PAD` until released so closing never triggers accidental throttle, car exit, or control-mode cycling.

### Top-Left HUD (`viz_hud = 1`)

Uses dedicated `jer_hud_panel` slots `6..9` (refreshed 3×/sec; never collides with the notice queue):

1. **Mode & state:** `Alleycat <Behavior> - <status>` (color-coded: cyan Joyride/Pursuit, green Drive to, amber Evade, red when `CHASED`).
2. **Speed & traction:** `Speed <now> / <target> [cap <n>] [slide | lock | brk off]` (amber while lifting for grip).
3. **Route:** `Route <n> pts [(part)], goal|dest <dist>`.
4. **Situation:** Nearest cop & road limit (`Evade`), target/chaser distance (`Pursuit`/flee), or limiting corner angle/distance & `grip%` / `(car NN%)`.

### 3D World Overlays (`viz_*`) & Road-Graph Export (`dump_now`)

- `viz_road` (`1`): Depth-sorted road graph around the car — blue edges, yellow straight crosses, orange curve-midpoint crosses, green junction crosses.
- `viz_path` (`1`): Current A\* route (red), goal cross (yellow), and pure-pursuit aim line (green).
- `viz_feel` (`0`): The 7 scenery feeler rays ahead of the nose (cyan = clear, red = blocked, amber = nose blocked) plus the active steered dodge vector (magenta = clear bypass, yellow = boxed/pinched).
- `viz_grid` (`0`): Nearby occupancy-grid samples — blocked walls/props (red) and drivable road cells (green).
- **Road-graph dump:** Trigger **Debug -> Dump road graph** (or `dump_now = 1`) while a level is loaded to write `Alleycat_roadgraph.json` (raw world coords) and `Alleycat_roadgraph.obj` (`world / 4096`, X-mirrored for DriverLevelTool) to the working directory.

### Logging & Steering Telemetry

Quiet by default: logs boot registration, per-level seed, road-graph node/edge counts, and `[Alleycat] state (...)` transitions.

- `plan_log = 1`: Logs every A\* plan (waypoint count, `+`/`-` lane flow) and goal pick.
- `steer_trace = N` (`1..30`): Logs `[Alleycat] steer` every `N` frames (pad, heading error, damped error, feeler bias, speed, target speed, actual front `wheel_angle`, look-ahead, aim distance, path bearing, cross-track offset, slip, traction lift, learned grip, aim clip) plus the 1 Hz `[Alleycat] drive` summary. Summarize any log with:
  ```bash
  python JERICHO/MODS/Alleycat/tools/alleycat_steer_stats.py JERICHO.log
  ```

---

## Configuration Reference (`JERICHO/CONFIG/Alleycat.ini`)

All keys live under `[Alleycat]` and are defined in `alleycat.h` with defaults in `core/alleycat_config.c`.

### General & Menu

| Key | Default | Description |
|-----|---------|-------------|
| `enabled` | `1` | Master module enable (`0` disables driving, HUD, and overlays) |
| `mode` | `0` | Active behavior: `0` Manual, `1` Joyride, `2` Evade, `3` Pursuit, `4` Drive to |
| `immune` | `0` | `1` = invulnerable car + wanted level pinned at 0 while driving (prevents police chases) |
| `menu_shortcut` | `1` | `1` = pressing `L2` in-game opens the Alleycat pause menu |
| `menu_open` | `0` | One-shot automation trigger: `1` opens the Alleycat menu on next refresh and resets to `0` |

### Driving, Speed & Local Planner

| Key | Default | Description |
|-----|---------|-------------|
| `top_speed` | `255` | Global speed ceiling across all behaviors (`0..255`) |
| `speed_scale` | `100` | Aggression percentage applied to computed corner target speeds (`20..150`) |
| `look_ahead` | `1400` | Base pure-pursuit look-ahead distance along the path (world units) |
| `corner_g` | `2` | Lateral-g cornering budget (higher carries more speed through curves) |
| `brake_gain` | `1` | Braking authority in `speed^2 / world_unit` for pre-corner deceleration (keep near `1`) |
| `corner_lookahead` | `6000` | Distance ahead along the path scanned for speed-limiting turns (world units) |
| `replan_ms` | `700` | Periodic local A\* route refresh interval (milliseconds) |
| `replan_move` | `700` | Goal movement threshold that forces an immediate replan (world units) |
| `offroad_cost` | `90` | Extra A\* cost for off-road grid samples (on-road base is `100`; `0` = no road preference) |
| `lane_cost` | `24` | Straight-road lane-centering weight (`3×` penalty against lane flow; `0` = off) |
| `turn_cost` | `80` | Extra A\* cost for changing step direction between grid samples (`0` = off) |
| `avoid_dist` | `1200` | Forward traffic-detection range in world units (hard-capped at `1200`) |

### Handling & Steering

| Key | Default | Description |
|-----|---------|-------------|
| `steer_mode` | `1` | `1` = speed-scaled front wheel-angle target; `0` = legacy hysteresis relay |
| `yaw_lead` | `4` | Steering damper: frames of car yaw rate subtracted from heading error (lower steers harder) |
| `grip_learn` | `1` | `1` = adapt `corner_g` per car (`65%..120%`) from observed slides; `0` = fixed `corner_g` |
| `slip_gain` | `60` | Percentage of velocity slip beyond ~8° added as counter-steer / lock unwind (`0` = off) |
| `slip_lift` | `220` | Slip angle (`4096` = 360°; `220` ≈ 19°) above which throttle lifts (and brake releases at `1.5×`; `0` = off) |
| `wheel_lift` | `320` | Front wheel angle (`352` = normal lock) above which throttle lifts at speed (`0` = off) |
| `fast_steer_max` | `90` | Max speed for normal `CAR_PAD_FASTSTEER` (`L1`) lock rate; above this, used only for huge errors |
| `handbrake_max` | `90` | Max speed for wall-evasion handbrake turns; faster speeds brake and steer without handbrake |

### Evade, Drive-to & Police Chase

| Key | Default | Description |
|-----|---------|-------------|
| `dest_style` | `0` | Drive-to style: `0` Traffic (speed limits + red lights), `1` Fast (top speed, ignores lights) |
| `pace_pct` | `25` | Cruise speed percentage above the road's posted speed limit (`Evade` and `Drive to` Traffic) |
| `run_lights` | `1` | `Evade` traffic lights: `1` = run lights, `0` = stop for red/amber when not chased |
| `cop_clearance` | `6000` | Police proximity radius (world units) that triggers `Evade` avoidance (releases at `1.25×`) |
| `max_steer` | `512` | Front wheel-angle cap for smooth cruising (`>= 352` = uncapped) |
| `flee_police` | `1` | `1` = override active behavior and flee flat out whenever police are in pursuit |
| `panic_offroad` | `30` | Replaces `offroad_cost` while actively chased by police (`0` = cut freely off-road) |
| `panic_lookahead` | `1600` | Extra look-ahead (world units) added while chased by police |
| `panic_wheelspin` | `1` | `1` = allow `CAR_PAD_WHEELSPIN` straight-line launches while fleeing police |

### Multiplayer Follow & Flee

| Key | Default | Description |
|-----|---------|-------------|
| `target_player` | `-1` | Player target: `-1` Auto, `-2` Nearest other player, or `>= 0` session player ID |
| `follow` | `1` | `1` = `Pursuit` follows the target player in multiplayer (`0` = wander only) |
| `follow_clearance` | `1500` | Stopping clearance (world units) held from the followed car when `pursuit_ram = 0` |
| `follow_range` | `0` | Max chase distance in world units (`0` = unlimited) |
| `pursuit_ram` | `0` | `1` = disable clearance hold and ram through the target car |
| `flee` | `1` | `1` = run from chasers in `Joyride` when host (or when `target_player` is chosen) |
| `flee_host` | `0` | `1` = client flees from the host instead of chasing |
| `follow_car` | `-1` | Offline test lever: `car_data` slot index to follow without a net session (`-1` = off) |
| `flee_car` | `-1` | Offline test lever: `car_data` slot index to flee without a net session (`-1` = off) |

### Display, Debug & Export

| Key | Default | Description |
|-----|---------|-------------|
| `viz_road` | `1` | Draw 3D road-graph nodes and edges around the car |
| `viz_path` | `1` | Draw 3D local A\* path, goal cross, and aim vector |
| `viz_feel` | `0` | Draw 3D scenery feeler rays and active traffic-dodge vector |
| `viz_grid` | `0` | Draw 3D occupancy-grid blocked and road samples |
| `viz_hud` | `1` | Show the 4-line top-left HUD readout |
| `steer_trace` | `0` | Log `[Alleycat] steer` every `N` frames (`0` = off) plus 1 Hz `drive` lines |
| `plan_log` | `0` | `1` = log every A\* route plan and goal selection |
| `aim_test` | `-1` | Debug override: lock aim to a fixed world heading (`0..4095`; `-1` = off) |
| `dump_now` | `0` | One-shot trigger: `1` exports `Alleycat_roadgraph.json` + `.obj` and resets to `0` |

---

## Build & Tests

### Game Build

Alleycat is compiled into the JERICHO executable via `src_rebuild/premake5.lua`:

```bat
JERICHO\build_game.bat
```

When source files are added or moved, regenerate Visual Studio / Make projects via premake (`src_rebuild\premake5.exe vs2019` or a full `JERICHO\build_game.bat` run).

### Host-Side Pure Tests

The engine-free navigation modules (`nav/alleycat_mapgrid.c`, `nav/alleycat_star.c`, `nav/alleycat_local.c`, and `nav/alleycat_route.c`) compile and run standalone as both **C99** and **C++** with zero game data:

```bash
# Full JERICHO test runner:
sh src_rebuild/Game/C/JERICHO/test/run_tests.sh

# Or compile the pure Alleycat suites directly:
gcc -std=c99 -Wall -Wextra -I JERICHO/MODS/Alleycat \
    src_rebuild/Game/C/JERICHO/test/test_alleycat_path.c \
    JERICHO/MODS/Alleycat/nav/alleycat_mapgrid.c \
    JERICHO/MODS/Alleycat/nav/alleycat_star.c \
    JERICHO/MODS/Alleycat/nav/alleycat_local.c -lm -o test_alleycat_path && ./test_alleycat_path

gcc -std=c99 -Wall -Wextra -I JERICHO/MODS/Alleycat \
    src_rebuild/Game/C/JERICHO/test/test_alleycat_route.c \
    JERICHO/MODS/Alleycat/nav/alleycat_route.c -lm -o test_alleycat_route && ./test_alleycat_route
```

- `test_alleycat_path.c`: World-anchored lattice snapping, cost/clearance queries, clearance-margin LOS smoothing, BFS local road/flee search, and 64-bit polyline projection/aim math.
- `test_alleycat_route.c`: $O(1)$ surface indexing, CSR adjacency, segment & curve-arc road snapping, river-bridge city A\* routing, turn/one-way/dead-end penalties, edge blacklisting, topological flee, deterministic wander, and monotonic horizon walking.

---

## Changelog

- **Post-0.6.2 (in progress):** Reorganized flat 47-file tree into `core/`, `nav/`, `drive/`, `behavior/`, and `menu/`; fixed curve-arc midpoint and connected-endpoint junction geometry in `nav/alleycat_road.*`; auto-built per-level CSR road graph; added pure city-wide A\* macro router (`nav/alleycat_route.*` + `test_alleycat_route.c`).
- **0.6.2:** Added **Skill** row on the Driving page (`Novice` / `Casual` / `Balanced` / `Expert` / `Inhuman` / `Custom`), coordinating 7 driving & handling knobs together.
- **0.6.1:** Added 20% replan route stickiness, asymmetric LOS aim-clip slewing (shorten immediately, recover slowly), retuned grip learner (`65%..120%`) and `slip_lift`/`wheel_lift` defaults (`tune_rev = 1` auto-migration), and auto-cancel of `Drive to` on behavior change.
- **0.6.0:** Added `Drive to` fullscreen map destination behavior (`Traffic` / `Fast`), multiplayer `target_player` picker (`Auto` / `Nearest` / player), and `menu_shortcut` (`L2`) toggle.
- **0.5.0:** Switched occupancy grid to world-anchored `256`-unit lattice, true car start at waypoint 0, clearance-preserving string-pulling, LOS aim clipping, slip counter-steer & traction pedal lifts, speed-limiting multi-corner scan, per-car grip learning, and multi-page pause menu.
