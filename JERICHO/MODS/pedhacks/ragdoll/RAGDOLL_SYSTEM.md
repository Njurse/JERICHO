# Ragdoll system (pedhacks/ragdoll)

Plain-language reference for the on-foot player ragdoll: how it is built, every
tunable and menu row, the controls, how ped animations work in this engine and how
to supply a new one, and a staged roadmap towards "living ragdoll" behaviour.
Everything marked **(verified)** was read from the code in this repo; things marked
**(unverified)** are assumptions or not yet tested in game.

---

## A. Architecture

### A.1 Files

| File | What it is |
|---|---|
| `JERICHO/MODS/pedhacks/ragdoll/ragdoll.c` | The whole simulation, hooks, pause page, car hits, bail-out pickup, bone overlay. ~2400 lines. |
| `.../ragdoll/ragdoll.h` | Public API: `ragdoll_get_state()`, `ragdoll_set_state()`, `ragdoll_register()`. `RagdollState` = `RAGDOLL_NONE`, `RAGDOLL_SEMI` (reserved stub, only logs), `RAGDOLL_FULL`. |
| `.../ragdoll/blood.h` | Header of static functions (included once by `ragdoll.c`): blood droplets and ground splats. |
| `.../ragdoll/sound/impact/*.wav` | Impact sounds, played with `jer_sound_mod_wav_play_ex`. |
| `.../pedhacks/textures/blood_*.tga` | Blood art (3 splats, 1 droplet). |
| `.../pedhacks/pedhacks.c` | Calls `ragdoll_register(ctx)` at the end of `pedhacks_register`. |
| `src_rebuild/Game/C/motion_c.c` | Engine side of the bone-matrix override: `jer_anim_set_bone_matrix`, `jer_anim_get_bone_matrix`, `jer_anim_clear_bone_matrices`, plus the hook inside `newRotateBones`. |
| `src_rebuild/Game/C/civ_ai.c` | `gJerCivIgnorePed` / `jer_civ_ignore_ped()`: civilian AI skips the player's pedestrian collider. |
| `src_rebuild/Game/C/handling.c`, `handling.h` | Bail-out at speed: `gJerBailOutAtSpeed`, `gJerBailRequest`, `gJerBailVel/Pos`, `gJerCarVel`. |
| `JERICHO/sdk/include/jer_anim.h` (+ copy in `src_rebuild/Game/C/JERICHO/include/`) | Declarations for the anim API and `jer_civ_ignore_ped`. Keep the two copies identical. |

Build: `src_rebuild\build_dev.bat` (Release_dev). `ragdoll.c` is compiled as C++ by the
build (it uses reference parameters for `Debug_AddLine`), but is written as C.

### A.2 Engine hooks used

| Hook | Priority | What the ragdoll does there |
|---|---|---|
| `JER_EVENT_PED_INPUT` | -10000 (runs first) | Reads the raw mapped pad word `Pads[].mapped`. R1 edge toggles. While ragdolled: zeroes the pad and stick (no walking, no interacting). R2/L2/L1 held = push forward/back/up. Masks only the R1 press. |
| `JER_EVENT_PED_MOVE` | 0 | Latches the player's ped, F8 toggle, numpad push keys, tracks the ped's real travel velocity while idle, picks up a bail-out request, runs the car-hit test, sets `ped->speed = 0` and keeps the (invisible) ped under the pelvis (`FollowCamera`) while ragdolled. |
| `JER_EVENT_PED_POSE` | 0 | Draw-time driver: state machine steps (`WANT_OFFSETS` reads rest offsets), then while ACTIVE runs `Step()` (once per `FrameCnt`) and `PublishPose()`. Also auto get-up. |
| `JER_EVENT_PED_SKELETON` | 0 | Phase 1 (after bones accumulated): captures the animated pose + matrices (`WANT_CAPTURE`) and feeds the overlay. Phase 0: writes the pelvis position (`jointPos[ROOT]`) from the sim. |
| `JER_EVENT_DRAW_WORLD` | 0 | F10 overlay toggle and lines; blood particles/splats. |
| Engine API | - | `jer_anim_set_bone_matrix(ped, limb, short m[9])` (4096 = 1.0, row-major) replaces a bone's accumulated matrix in `newRotateBones`; `jer_anim_get_bone_matrix` returns the stock (animated) matrix computed just before any override; `jer_anim_clear_bone_matrices()` drops overrides. |

### A.3 Per-tick flow, toggle to output pose (verified)

1. **Toggle** (F8 or R1) -> `ragdoll_set_state(FULL)`. Needs: idle, "Ragdoll" row On, `PlayerOnFoot()`. Records `sStartSpeed/sStartDir`; state `WANT_OFFSETS`.
2. **PED_POSE (next draw)**, `WANT_OFFSETS`: latches the drawn ped, reads every bone's rest offset (`jer_anim_bone_rest`), builds the rest frame and the model's forward direction (from the toe offsets' z sign). -> `WANT_CAPTURE`.
3. **PED_SKELETON phase 1**, `WANT_CAPTURE`: joint world positions `sP[i] = playerPos + jointPos[i]`; stores the body frame, segment directions and the engine's animated bone matrices (`sAcap`, `sDcap`, `sFcap`); seeds velocities (see A.5); applies a queued car-hit/bail velocity; -> `ACTIVE`. Log: `ragdoll: captured ...`.
4. **Each tick while ACTIVE** (`PED_MOVE`, `PED_INPUT` keep the ped frozen and the camera on the pelvis; `PED_POSE` runs `Step()` once per `FrameCnt`):
   1. angular damping (each joint's velocity relative to its parent bleeds off), Verlet integrate with gravity;
   2. queued pushes (`sPendPush`, spin);
   3. gather up to 6 nearby cars -> two convex plane-sets each (see B);
   4. **12 solver iterations**: bone-length distance constraints, rigid torso cluster, joint cones/hinges (hip, shoulder, knee, elbow, neck, hand, foot), muscle-tone bend for knees/elbows (fades over 1.5 s), bone lengths again, ground plane (`MapHeight`), push joints out of the cars' triangle meshes (swept against the car's motion);
   5. car contact: hit joints take the car's velocity x impact gain, neighbours within 2 bones are whipped along;
   6. sounds, blood, ground friction (and bounce on first touch), "settled" counter.
5. **`PublishPose()`**: for each bone i = 1..21, build a 3x3 = `arc(captured segment dir rotated by the body rotation -> current segment dir) x body rotation x captured animated matrix`, and call `jer_anim_set_bone_matrix`. With nothing moved the output equals the animated pose exactly. Log `ragdoll: pose check` shows the max error for the first 4 frames.
6. **Pelvis**: phase-0 skeleton hook sets `jointPos[ROOT]` to the sim pelvis, so the whole accumulated chain starts there.
7. **End**: toggle again, car-hit auto get-up (`GetUp`), leaving foot state (`left foot`), or the ped disappearing (`ped gone`). `Stop()` clears overrides.

### A.4 Coordinates and units

- World frame: **y is DOWN**. The sim works in raw engine x/z and y-down. Ground height is `-MapHeight(&v)`. Car positions (`hd.where.t`) are y-UP, so the code negates y for cars.
- `jer_texture_*` draw calls and `Debug_AddLine` take the raw engine frame (y-UP / raw) - blood.h negates y when drawing.
- Assumed scale **1 unit = 1 cm**, logic rate **30 Hz** **(unverified)**. Gravity is `1.1 units/tick^2` from 980 cm/s^2 / 30^2.
- Angles: 4096 = one turn. Walk direction vector is `(RSIN, RCOS)((dir.vy - 2048) & 0xfff)`.

### A.5 Entry seeding (what gives it "momentum")

Each point starts with the ped's real travel velocity (ped position change per tick, tracked while idle, 2-tick smoothing) plus the animation's limb swing at half strength relative to the pelvis with upward motion removed. Feet keep 40% of the horizontal travel, knees 70%, so the body pitches forward. Upper body gets `RD_SHOVE_FWD` along the travel direction. Upward speed is capped (a real jump only). Car hits/bail-outs add a velocity weighted by `HitShare()`.

### A.6 Joints (points) - indices, draw-route parents, masses

The sim has one point per drawn joint (indices 0..21; bone 22 `JOINT` is not drawn). `kPrev` is the **draw route** parent (what `newShowTanner` adds each offset to); it differs from the strict skeleton tree for hips.

| idx | joint | parent (kPrev) | mass % | solver weight (sqrt, floor 0.6) |
|---|---|---|---|---|
| 0 | ROOT | - | 12.5 | 3.54 |
| 1 | LOWERBACK | 0 | 12.5 | 3.54 |
| 2 | JOINT_1 (upper back) | 1 | 12.5 | 3.54 |
| 3 | NECK | 2 | 3.0 | 1.73 |
| 4 | HEAD | 3 | 5.0 | 2.24 |
| 5 / 9 | LSHOULDER / RSHOULDER | 2 | 1.4 | 1.18 |
| 6 / 10 | LELBOW / RELBOW | 5 / 9 | 2.2 | 1.48 |
| 7 / 11 | LHAND / RHAND | 6 / 10 | 1.1 | 1.05 |
| 8 / 12 | LFINGERS / RFINGERS | 7 / 11 | 0.3 | 0.6 (floor) |
| 13 | HIPS | 1 | 12.5 | 3.54 |
| 14 / 18 | LHIP / RHIP | 13 | 5.0 | 2.24 |
| 15 / 19 | LKNEE / RKNEE | 14 / 18 | 7.3 | 2.70 |
| 16 / 20 | LFOOT / RFOOT | 15 / 19 | 3.0 | 1.73 |
| 17 / 21 | LTOE / RTOE | 16 / 20 | 0.7 | 0.84 |

Masses are Dempster/Winter segment fractions of 80 kg spread half-and-half onto each segment's two end points (trunk 50, head+neck 8, upper arm 2.8, forearm 1.6, hand 0.6, thigh 10, shank 4.6, foot 1.4, per side where applicable). Impulse spreading uses the percentages; the constraint solver uses the square roots so a 40:1 ratio cannot blow it up. Rigid torso cluster = ROOT, LOWERBACK, JOINT_1, NECK, LSHOULDER, RSHOULDER, HIPS, LHIP, RHIP.

### A.7 What the sim is NOT

Position-based Verlet **points + distance constraints**, not rigid bodies: there is no per-bone twist, no real torque/motor, no self-collision, no wall/building collision (only the ground height and car hulls). Bone orientation about its own axis comes from the captured animation, carried along by the body frame. Foot-to-slope alignment is not done.

---

## B. Tunables and menu reference

### B.1 `RD_*` defines in `ragdoll.c` (values as of this commit)

| Define | Value | Changes |
|---|---|---|
| `RD_TOGGLE_KEY` / `RD_TOGGLE_PAD` / `RD_OVERLAY_KEY` | F8 / R1 / F10 | Controls (F9 is AntFarm's). |
| `RD_MOMENTUM_MAX` | 25 | Cap on carried-over speed at entry, units/tick. |
| `RD_GRAVITY` | 1.1 | Gravity, units/tick^2 (menu scales it 30-300%). |
| `RD_DAMPING` | 0.998 | Velocity kept per tick. |
| `RD_ITERATIONS` | 12 | Solver iterations per tick (stiffness vs cost). |
| `RD_GROUND_FRICTION` | 0.44 | Tangential speed **kept** per grounded tick (was 0.55; lower = more friction). |
| `RD_LIMB_THICKNESS` | 6 | Non-foot joints rest this far above the ground plane. |
| `RD_BIAS_CLAMP` | 30 | Max trusted lowest-joint-to-ground offset at capture. |
| `RD_SHOVE_FWD` / `RD_SHOVE_SIDE` | 0.8 / 0.2 | Upper-body push at entry (side is currently unused). |
| `RD_MOVE_TIMEOUT` | 120 | Ticks with no move/input/draw before the ragdoll gives up ("ped gone"). |
| `RD_CAR_NEAR`, `RD_CAR_MAX` | 700, 6 | Cars considered (x/z distance from pelvis, count). |
| `RD_CAR_FRICTION` | 0.37 | Tangential speed **lost** against a car surface (was 0.30). |
| `RD_CAR_TRANSFER` | 1.0 | Share of the car's velocity a contacted joint takes. |
| `RD_CAR_IMPACT_GAIN` | 1.6 | Car speed -> ped speed multiplier (x menu "Car impact force" %). |
| `RD_HIT_MIN_SPEED`, `RD_HIT_RADIUS`, `RD_HIT_UP` | 6, 16, 0.35 | Car-hit trigger: min car speed, body sphere radius, upward share. |
| `RD_VEL_CLAMP` | 60 | Max joint speed after a hit. |
| `RD_SETTLE_SPEED`, `RD_SETTLE_TICKS`, `RD_GETUP_MIN_TICKS`, `RD_HIT_COOLDOWN` | 0.7, 40, 45, 45 | Get-up timing (car hits / bail-outs only). |
| `RD_HULL_*` | belt 0.1, cabin W 0.88, base 0.55, roof 0.25 | Fallback only: shape of the two-piece box hull used when a car's mesh cannot be read or disagrees with `colBox`. |
| `RD_HIT_MIN_SPEED`, `RD_HIT_MIN_CLOSING`, `RD_HIT_RADIUS` | 3, 1.5, 18 | Car-hit test: car speed, closing speed along the contact normal (a graze counts), body-sphere radius. |
| `RD_BOUNCE`, `RD_BOUNCE_MIN` | 0.25 (**unused**), 3.0 | Real bounce comes from the menu row; `MIN` = impact speed below which nothing bounces. |
| `RD_*_COS` (hip .42, shoulder -.34, knee -.766, elbow -.819, neck .77, hand .5, foot .5) | | Joint limits as cosines of the maximum angle from the cone axis. |
| `RD_ANG_DAMP`, `RD_ANG_DAMP_DISTAL` | 0.03, 0.05 | Fraction of relative-to-parent velocity bled per tick. |
| `RD_MASS_*_PCT`, `RD_MASS_MIN` | see A.6, 0.6 | Segment masses. |
| `RD_TONE_TICKS`, `_STRENGTH`, `_KNEE_DEG`, `_ELBOW_DEG` | 45, 0.06, 160, 150 | Muscle tone: weak pull of knees/elbows to a relaxed bend, fading out over 1.5 s (comes back part way after a hard knock). |
| `RD_SND_*`, `RD_CAR_SND_*` | see source | Sound thresholds (ground speed tiers 2.5/8/14, car tiers 4/12/24), cooldowns 8 / 10 ticks. |
| `BL_*` (blood.h) | | Blood limits: 48 particles, 32 splats, 780-tick life, thresholds 7 (car) / 9 (ground). |

### B.2 Pause menu rows and ini keys (all under section `pedhacks` in the JERICHO config)

| Menu path | Row | ini key | Default | Effect |
|---|---|---|---|---|
| Ragdoll | Ragdoll On/Off | `ragdoll_enabled` | On | Master switch (also disables bail-out). |
| Ragdoll | Toggle on foot: R1 / F8 | - | - | Info row. |
| Physics | Gravity % | `ragdoll_gravity_pct` | 100 | 30-300. |
| Physics | Bounce % | `ragdoll_bounce_pct` | 30 (was 25) | Restitution 0-60; saved values are kept. |
| Physics | Muscle tone | `ragdoll_tone` | On | See `RD_TONE_*`. |
| Physics | Push strength | `ragdoll_push` | 10 | 2-40, acceleration scale for held pushes. |
| Physics | Launch up | - | - | One-shot upward push (starts the ragdoll if idle). |
| Cars & bail-out | Cars ragdoll player | `ragdoll_car_hit` | On | A car hit starts the ragdoll. |
| Cars & bail-out | Car impact force | `ragdoll_car_force_pct` | 100 | 50-300. |
| Cars & bail-out | Auto get up after hit | `ragdoll_auto_getup` | On | Car-hit and bail-out ragdolls stand up when settled. |
| Cars & bail-out | Bail out at speed | `ragdoll_bail_out` | Off | Exit a moving car by being thrown out. |
| Cars & bail-out | Traffic ignores ped | `ragdoll_traffic_ignore` | Off | Civilian AI stops treating the on-foot player as an obstacle. |
| Cars & bail-out | Car collision | `ragdoll_cars` | On | Joints collide with the car's own triangle mesh (box hull fallback). |
| Sound | Impact sounds / Volume | `ragdoll_sounds`, `ragdoll_volume_pct` | On / 100 | |
| Effects | Blood effects / amount | `ragdoll_blood`, `ragdoll_blood_pct` | Off / 100 | |
| Debug | Bone overlay (F10) | `ragdoll_bone_overlay` | Off | Cyan = pose being drawn, orange = sim points. |

---

## C. Controls and log lines

| Input | Does |
|---|---|
| F8 or pad R1 | Toggle ragdoll (works while moving / other buttons held). |
| F10 | Bone overlay. |
| Numpad 8 / 2 / 4 / 6 | Push forward / back / left / right, **relative to the camera**, applied every tick while held (hold to accelerate). |
| Numpad 5 / 0 | Launch up / spin. |
| Pad R2 / L2 / L1 | While ragdolled: push forward / back / launch (held). |
| Exit-car (L3, or D-pad up + Triangle) with "Bail out at speed" On and wheel speed > 6 | Thrown out: skips the door animation, ragdolls with the car's velocity + a sideways kick + a little lift. |

Log (`src_rebuild/bin/Release_dev/JERICHO <ver>-dev.log`): `ragdoll: FULL`, `heading`, `captured (lowest joint y ground bias speed)`, `seed travel=... pelvisVel=...`, `pose check #N ... max err=...`, `tick pelvis=...` (first 8), `car hit! contact joint=... |dv|=...`, `bail out!`, `getting up`, `off (<reason>)`, `pad toggle, raw mapped word=...`, plus the `[pedhacks/ragdoll]` registration/menu lines and `blood: textures not found`.

---

## D. Animation authoring

### D.1 How ped animations work here (verified from `motion_c.c`, `main.c`)

- Animations are **motion-capture lumps**: `LUMP_MOTIONCAPTURE` (type 22) chunks inside the level (`.LEV`) stream, loaded by `ProcessMotionLump` into `MotionCaptureData[]` (max `MAX_MOTION_CAPTURE` = 24, appended in order). A ped plays lump `MotionCaptureData[ped->type]`; `ped->type` is a `PED_ACTION_*` value (0 WALK, 1 RUN, 2 BACK, 3 GETINCAR, 4 GETOUTCAR, 5 TIME, 6 PRESSBUTTON, 7 SIT, 8 CIVWALK, 9 CIVRUN, 10 JUMP, 11 CIVSIT, 12 COPSTAND, 13 COPCROUCH, 14 TALK, 15 STOPPING). `ped->frame1` (a `char`, so at most 127 frames) is the frame index; `SetupPedMotionData` sets `ped->motion`.
- **Tanner-style clips (the 23-bone skeleton, also used by JMPPED characters)** - layout read by `SetupTannerSkeleton`:

| Offset in lump | Size | Content |
|---|---|---|
| 0-13 | 14 | header (not read here; copy it from a stock clip) |
| 14 | 22 x 6 | bind-pose joint offsets for bones 1..22 (x,y,z shorts; motion block is **+Y up**, engine negates y and z) |
| 146 + 144 f | 6 | root position of frame f (3 shorts) |
| 152 + 144 f | 6 | root rotation (3 shorts, 4096 = full turn) |
| 158 + 144 f + 6 (i-1) | 6 each | rotation of bone i = 1..22 |

  So a clip is `146 + 144 x frames` bytes. Observed in the last log: sizes 2450 (16 frames: WALK, BACK, GETINCAR, GETOUTCAR, TIME), 2594 (17: RUN, SIT), 2882 (19: PRESSBUTTON). Lumps of 3840 and 240 bytes use the **civilian/cop layout** (`DrawCiv`: 30 `SVECTOR`s = 240 bytes per frame), which is not covered here.
- Rotations are applied in `newRotateBones` per parent: `RotMatrixZYX_gte` of the parent's rotation with **x negated** (or y negated for the root's children when `bReverseYRotation` is set), then multiplied down the chain. Because of these sign conventions, never hand-compute them - always round-trip against a stock clip (D.3).
- JMPPED characters (`bake/tools/ped`, `docs/PEDESTRIAN-AUTHORING.md`) change **models, textures and palettes** only. They share the Tanner skeleton and animations; the tools read only the bind pose from the first motion lump (`jmpped_level.py: motion_block`, `jmpped_extract.py` writes `skeleton.json`: 23 bones, name/parent/`motion_raw`/`engine` positions, coordinate notes: Blender copy uses (x, z, -y) and scale 1/1024).
- Where the stock clips live: in each level's `.LEV` (and the ped lump in `JMPPED.LEV` is models only, no clips). **There is no motion import in the bake suite today** (verified: nothing writes motion lumps).

### D.2 What format can you supply?

Feasible, in order of effort:

1. **No engine change needed (recommended first step):** a module allocates a clip in memory and points `ped->motion` at it, then sets `ped->frame1` each tick from the `PED_MOVE` hook (`SetupTannerSkeleton` reads `ped->motion` directly). Caveats: `SetupPedMotionData` re-points `ped->motion` at the stock lump on state changes, so re-assert it every tick; the frame-range guard only protects clips found in `MotionCaptureData`, so the module must keep `frame1 <= frames-1` itself. This is **unverified in game** but follows the code.
2. **Small engine addition (if you want clips in the normal table):** `jer_anim_register_clip(slot, data, size)` copying into `MotionCaptureData[slot]` (+ size array) - about 20 lines in `motion_c.c`. Slots after the loaded count (14 in the last log; stock cap 24) are free, but `ped->type` values 16+ have no state functions, so playback would still be module-driven as in (1).

**Input format to give me:** one JSON per clip, per frame at 30 fps:

```json
{ "name": "bailout", "fps": 30, "frames": [
  { "root": [x, y, z],
    "rot": { "ROOT": [rx, ry, rz], "LOWERBACK": [rx, ry, rz], "JOINT_1": [..], "NECK": [..], "HEAD": [..],
             "LSHOULDER": [..], "LELBOW": [..], "LHAND": [..], "LFINGERS": [..],
             "RSHOULDER": [..], "RELBOW": [..], "RHAND": [..], "RFINGERS": [..],
             "HIPS": [..], "LHIP": [..], "LKNEE": [..], "LFOOT": [..], "LTOE": [..],
             "RHIP": [..], "RKNEE": [..], "RFOOT": [..], "RTOE": [..], "JOINT": [..] } } ] }
```

Rotations in **engine units** (shorts, 4096 = 360 deg, the same numbers the lump stores). Bone order = `skeleton.json` (`ROOT, LOWERBACK, JOINT_1, NECK, HEAD, LSHOULDER, LELBOW, LHAND, LFINGERS, RSHOULDER, RELBOW, RHAND, RFINGERS, HIPS, LHIP, LKNEE, LFOOT, LTOE, RHIP, RKNEE, RFOOT, RTOE, JOINT`).

### D.3 Step by step

1. **Dump a stock clip to JSON** (to learn the conventions): a ~40-line Python script reading the lump layout above from the level's `LUMP_MOTIONCAPTURE` chunks (`main.c` shows the lump framing: int type, int size, payload). *Gap: this script does not exist yet.*
2. **Round-trip test**: pack the dump back into a lump and compare byte-for-byte with the original. Do this before anything else; it proves the layout and the sign handling.
3. **Author**: import `skeleton.json` into Blender (bone positions: Blender copy uses (x, z, -y), scale 1/1024), keyframe the 23 bones at 30 fps, export per-frame local Euler rotations. *Gap: a Blender export script that converts Blender Euler/axis conventions to the engine's (negated-x, ZYX, parent-relative) values. Calibrate it by exporting the stock WALK dump through Blender and checking it matches.*
4. **Pack**: JSON -> lump bytes (header copied from a stock clip, bind offsets copied from the same clip, then frames).
5. **Load and test**: the module from D.2(1) plus a debug key (e.g. F6 = play clip N on the player's ped, frames advance each tick) and the **F10 bone overlay** to compare the drawn pose with the expectation.

**Gaps summary:** no dump/pack tool, no Blender exporter, no loader/test key, rotation conventions only partly understood (needs the round-trip), `frame1` is 8-bit, civilian clips use a different layout.

---

## E. Roadmap towards "living ragdoll" behaviour

Each stage is small and independently testable. "Have" = already in the code.

| # | Stage | What it does | Tune | Needs from the engine | Risk |
|---|---|---|---|---|---|
| 0 | **Have:** muscle tone, SEMI stub | `ToneBend` soft-bends knees/elbows (fades 1.5 s); `RAGDOLL_SEMI` enum value exists but only logs "not implemented". | `RD_TONE_*` | - | - |
| 1 | Blend in/out with animation | Blend each bone's matrix between the animated and sim result over N ticks at entry/exit; get-up that matches the pose on the ground instead of snapping to frame 0. | blend length, per-bone weights | Nothing new: `jer_anim_get_bone_matrix` already gives the animated target. Needs the animation to keep advancing underneath (do not freeze `frame1`). | Medium: root/pelvis position mismatch at the end of the blend causes pops. |
| 2 | Per-joint motors (PD) | Each joint pulls toward a target pose (animation or authored) with stiffness/damping per joint; stiffness 0 = full ragdoll, 1 = animation. Implement as extra soft distance/angle constraints toward target positions. | stiffness, damping per joint | None | Medium: too stiff = jitter, too soft = no effect; this is the core of SEMI. |
| 3 | Reflexes | Falling: arms swing out/up to brace or cover the head; legs step under the body (stumble); hold-on. Drive the motor targets from the sim state (falling speed, torso tilt). | trigger thresholds, reach speed | Optional authored target poses (see D) | High: needs many tuning iterations. |
| 4 | Hit reactions by direction/body part | Impact direction and the joint hit choose a reaction: stagger clip + partial ragdoll, or full ragdoll above a threshold. | thresholds per body part | A few authored clips (D) | Medium. |
| 5 | Get-up animations | After settling, detect face-up / face-down and play the matching get-up clip, then blend to idle. | clip choice, blend | Authored clips; clip playback via D.2 | Medium: needs a good facing/lying test (the current `GetUp` uses the chest direction only). |
| 6 | Balance / footsteps | A controller keeps the centre of mass over the feet by stepping; the full "stumble instead of falling" behaviour. | gains | Possibly per-foot ground contact normals | Very high: this is the hardest part of Euphoria-style systems. |

Honest limits: this system moves **points**, not rigid bodies with torque, so torque-based motors, real friction cones and wall/building collision are not available without a larger rewrite (walls need per-ray calls into `objcoll.h` / `lineClear`). Real game-quality "living" behaviour is mostly stage 2-4 plus authored clips, tuned in game with the F10 overlay.


### Car collider (trimesh)

Car contact uses the car's clean low-poly model (`NewCarModel[slot]` triangles over `gCarCleanModelPtr[slot]` vertices, plus `cog`, the shape that is drawn), built once per model slot in the car's local frame (rebuilt if the model changes). Triangle winding is made outward: connected pieces are oriented by shared edges, then each piece is flipped if most of its area faces its centre. Each tick only the query point is moved into the car's frame (the drawn orientation, `drawCarMat`), after an AABB reject; contact is a closest-point query, so a body inside the shell is pushed out through the nearest face. The point's motion relative to the car (its own previous position and the car's per-tick travel) is swept in steps of ~0.75 r, so a fast car cannot skip over a body. A hit needs car speed >= `RD_HIT_MIN_SPEED` and closing speed >= `RD_HIT_MIN_CLOSING` along the contact normal. Log lines: `ragdoll: car mesh slot N: T tris ...` and `car mesh slot N rejected ...` (box hull then used).
