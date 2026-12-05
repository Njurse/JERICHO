# FULL TWIST

Driv3r-style tumbles from severe off-centre collisions, built on the collision
response the engine already computes.

## What it does

- Adds a **player-only patch** (`player_only`, default on): FULL TWIST only
  touches player cars. Traffic and every other non-player car keep the stock
  damping, torque, free-spin state and collision response.
- Adds a **free-spin** state for the player car after a hit, while airborne, or
  while resting on its body: the stock angular damping is lowered, the engine's
  lift-triggered `-avel/8` is cancelled only when ConvertTorque actually applied
  it, and the stopped-car spin kill is bypassed while the window lasts. Yaw
  keeps the stock damping whenever the wheels are down, so the tires stabilize
  the spin instead of letting it grow.
- Holds the chase camera's heading offset while the car tumbles
  (`hold_camera`, default on): the engine's settle-back lerp is suspended so
  the camera does not chase the spin. `camera_release` (default on) ends the
  hold as soon as the car is back on its wheels, upright and the spin sum is
  below `camera_release_av` (default 800000), so the camera locks on while the
  car is still rolling. `camera_snap` (default 75 %) then adds a share of the
  remaining angle per frame so the view comes back in quickly.
- A **horn cannon roll** (`horn_roll`, default off): a horn press gives the main
  player's car a high roll rate (`horn_roll_rate`, 3M) with a low launch
  (`horn_roll_launch`, 15000), so it rolls instead of being thrown.
- Adds one roll/pitch angular impulse from the **mesh hull** of the car, not a
  box heuristic: the contact point, lever and impulse angle come from the clean
  body mesh.
- Splits the impulse between roll and pitch by the hull's axis inertias
  (`hy^2 + hz^2` for pitch, `hx^2 + hz^2` for roll), then lets the stock
  quaternion integrator, suspension and ground contacts carry the tumble.
- Offers a **hull scenery override** of the engine's 2D `CarBuildingCollision`
  check. The hull's world-projected XZ footprint gates false 2D hits. The
  engine's contact point is never rewritten; the hull contact is logged and
  used only for FULL TWIST's own torque assist. This is also the
  ceiling/underside false-positive fix.
- Prebuilds every resident convex hull at the top of the frame after a level
  start or a model swap. Collision callbacks never build a hull; if one is not
  ready they fall back to the colBox.
- Restores a **wall bounce** slider (`wall_bounce`, 100 = stock restitution) in
  place of the old absorb-on-snag path, and scales the stock car-car recoil
  (`car_car_impulse`) so a shunt does not launch traffic.
- **No scripted uprighting.** Free Physics lets the car settle where its
  momentum and the ground contact put it; `rollover_catch` is accepted as a
  deprecated no-op so old inis still load.
- **COG gravity torque** (`body_gravity`, 100 %): while the hull is on the
  road in a side/partial pose, the contact normal acts through the lever from
  the centre of gravity. A car that barely clears a roll keeps falling; one
  that does not falls back. It is not an uprighting torque and is excluded in
  the fully upright and fully inverted poses.
  vertex is on the road, the contact-point slide is turned into a pivot about
  that point (the car hinges and tumbles over it). The car's linear momentum is
  left alone; `body_friction` now damps the contact spin (roll/pitch) instead
  of subtracting the slide from `linearVelocity`.

## Where it hooks

| Hook | Engine site | What FULL TWIST uses it for |
|---|---|---|
| `JER_EVENT_COLLISION` | `GlobalTimeStep` (`handling.c`) for car-vs-car; `CarBuildingCollision` (`bcollide.c`) for car-vs-world | impact point, surface normal, `howHard`, both cars |
| `JER_EVENT_CAR_STEP` | top of `StepOneCar` (`wheelforces.c`) | wheel mask, uprightness, airborne/landing detection, free-spin window, test levers |
| `JER_EVENT_CAR_TORQUE` | after `ConvertTorqueToAngularAcceleration` (`wheelforces.c`) | tumble damping, body spin damping, and the lift `-avel/8` cancellation |
| `JER_EVENT_GET_PHYSICS_PARAMS` | top of `StepOneCar` (`wheelforces.c`) | lower the base `angularDamping` for free-spin cars only |
| `JER_EVENT_GET_WALL_RESTITUTION` | `CarBuildingCollision` (`bcollide.c`) | `wall_bounce` (100 % = stock restitution) |
| `JER_EVENT_FRAME` | `GlobalTimeStep` | frame counter, per-frame latch reset, hull prebuild |
| `JER_EVENT_RESET_CAR` | damage/reset path | clear per-car tumble state |
| `JER_EVENT_GET_UPSIDE_DOWN_FRAMES` | `HandleGameOver` (`mission.c`) | raise the engine's upside-down total window from 180 to 720 frames while enabled |
| `JER_OVERRIDE_SLOT_SCENERY_COLLISION` | `CarBuildingCollision` (`bcollide.c`) | reject a false 2D scenery hit; never rewrites the point |

The module is an external `runtime = "dll"` addon. It links only the host API
(no engine headers and no engine data globals), so it can be rebuilt with
`JERICHO/sdk/build_mods.bat fulltwist` and installed without rebuilding the game.

## Files

| File | Owns |
|---|---|
| `fulltwist.c` | entry point and the event handlers |
| `fulltwist_config.c` | defaults, clamps, presets, ini load/save |
| `fulltwist_menu.c` | the FULL TWIST pause page |
| `fulltwist_hull.c` | prebuilt clean-mesh hull, projected XZ footprint, read-only scenery gate |
| `fulltwist_impulse.c` | contact/lever/torque/impulse math |
| `fulltwist_test.c` | deterministic crash and rollover levers |

## Why the latch is mandatory

The collision event is fired per collision pair per RK/subframe step:

- car-vs-car: up to **8** reports per frame for one pair;
- car-vs-world: up to **3** reports per frame for one contact.

A per-car, per-frame latch applies the first severe impact and lets a stronger
impact the same frame top up only the difference. Weaker repeats are ignored.

## Sensor and tunables

`Options -> JERICHO -> FULL TWIST` (or `JERICHO/CONFIG/fulltwist.ini`):

| Key | Default | Meaning |
|---|---|---|
| `enabled` | 1 | master switch |
| `intensity` | 100 | 0–200 % of the computed impulse |
| `min_impact` | 72000 | ignore contacts below this raw `howHard`/`strikeVel` |
| `off_center` | 30 | minimum lever offset, 0–200 % |
| `max_rate` | 4000000 | angular impulse at full severity |
| `ground_kick` | 50 | share of the tumble re-applied once on the first wheel contact |
| `damping` | 25 | extra roll/pitch damping while tumbling, 0–100 % |
| `rollover_damping` | 50 | extra damping after the window while on the side/roof |
| `spin_retention` | 50 | legacy offset of the stock 128 damping while tumbling |
| `window` | 120 | frames the tumble response stays active |
| `trip` | 20 | share redirected into roll/pitch when the physical torque is mostly yaw |
| `launch` | 80 | **scenery** contact impulse along the normal, 0–200 % |
| `wall_snag` | 45 | tangential velocity removed on a wall hit, 0–100 % |
| `wall_bounce` | 0 | wall restitution, 0–100 % (100 = stock bounce) |
| `free_spin` | 0 | 1 = lower the stock damping for cars in the free-spin state |
| `angular_damping` | 48 | 0–128, damping used for free-spin cars, applied per 30 Hz step as `avel * k / 4096` (stock 128 = 3.1 %/frame, 48 = 1.2 %/frame, spin halves in ~2 s; the old 24 took ~4 s) |
| `cancel_extra_damping` | 0 | 0–100 %, cancel the engine's lift `-avel/8` when it was applied (roll/pitch only) |
| `keep_spin_at_rest` | 0 | 1 = keep `hd.speed` off zero while free-spinning |
| `free_spin_window` | 90 | frames the free-spin state stays active |
| `hold_camera` | 1 | hold the chase camera heading offset while the car tumbles |
| `camera_snap` | 75 | 0–100 %, extra share of the settle-back per frame after a tumble |
| `camera_release` | 1 | 1 = release the heading hold when the car settles on its wheels |
| `camera_release_av` | 800000 | angular-velocity sum below which the car counts as settled |
| `horn_roll` | 0 | 1 = a horn press gives a cannon roll (opt-in) |
| `horn_roll_rate` | 3000000 | roll rate for the cannon roll |
| `horn_roll_launch` | 15000 | upward launch for the cannon roll |
| `hull_contact` | 0 | 1 = log/use the hull lever for FULL TWIST's assist (never rewrites the engine point) |
| `hull_footprint` | 0 | 1 = use the projected hull footprint as a planar gate |
| `scenery_mode` | 0 | 0 = severity assist, 1 = hull-led (launch `r x J` only) |
| `car_car_impulse` | 100 | 0–100 % of the stock car-car impulse and torque |
| `car_car_launch` | 80 | car-car contact impulse, 0–200 % |
| `car_car_tumble` | 100 | car-car roll/pitch assist, 0–200 % |
| `body_kick` | 50 | body-landing assist, 0–200, clamped to the angular clamp |
| `body_friction` | 100 | 0–100 % body-ground spin damping (roll/pitch); never removes linear velocity |
| `body_hinge` | 100 | 0–200 % of the contact-point slide turned into a rotation about the contact |
| `body_gravity` | 100 | 0–200 % COG gravity torque at body contact; zero in fully upright/inverted poses |
| `scenery3d` | 1 | enable the hull/scenery override |
| `player_only` | 1 | 1 = player car only; traffic keeps the stock physics |
| `debug_log` | 0 | recorder lines in the JERICHO log |
| `test_kick` | 0 | deterministic settle kick at level start |
| `test_crash` | 0 | spawn an oncoming car and drive both together |
| `test_smash` | 0 | spawn a car beside the player and shove them together |
| `test_rollover` | 0 | rotate the player 90° about its long axis and shove it |
| `test_horn` | 0 | fire the horn cannon roll at level start |

The defaults above are the **Free Physics** values. Free Physics is the only
shipped preset and sets
`free_spin=1`, `angular_damping=48`, `cancel_extra_damping=100`,
`keep_spin_at_rest=1`, `free_spin_window=120`, `hold_camera=1`,
`camera_snap=75`, `camera_release=1`, `camera_release_av=800000`,
`horn_roll=0`, `horn_roll_rate=3000000`, `horn_roll_launch=15000`,
`hull_contact=0`,
`hull_footprint=1`, `scenery_mode=1`, `wall_snag=0`, `wall_bounce=100`,
`car_car_impulse=50`, `car_car_launch=0`, `car_car_tumble=50`, `body_kick=0`,
`body_friction=100`, `body_hinge=100`, `body_gravity=100`,
`damping=0`, `rollover_damping=50`, `spin_retention=0`,
`ground_kick=25`, `window=180`, `trip=20`, `launch=40`.

Presets: **Free Physics**, **Off**. Free Physics is used when the ini has no
`preset` key and by **Reset to Defaults**; a legacy `preset = 0` (Cinematic) or
`preset = 1` (Arcade) is folded into Free Physics on load, so every player gets
the same tuning. Any hand adjustment switches the preset to **Custom**.

## Menu

`Options -> JERICHO -> FULL TWIST` (0.4.6 layout; ini keys unchanged):

```
FULL TWIST
  Enabled / Preset / Intensity / Player only
  Impacts          min impact, off-centre, max rate, ground kick, trip, scenery launch, wall snag
  Spin & Damping   free spin, free-spin window, keep spin at rest, spin damping,
                   cancel lift damping, tumble window, tumble damping, spin retention, rollover damping
  Ground Contact   body spin damping, body hinge, body gravity, body kick
  Scenery & Cars   scenery mode, 3D scenery, hull contact assist, hull footprint,
                   wall bounce, car-car impulse / tumble / launch
  Triggers         horn cannon roll (off by default), horn roll rate, horn launch
  Camera           hold tumble camera, camera snap, camera release, camera release spin
  Debug            debug log, rollover side, Test Kick/Crash/Smash/Rollover/Rest Flip/Horn
  Reset to Defaults
```
## Test levers

`FULL TWIST -> Debug -> Test Kick / Test Crash / Test Smash / Test Rollover /
Test Horn`, or
the matching ini keys for a `-frames` run:

- **Test Kick** applies a known roll/pitch rate and upward launch. Use it to
  compare settling on flat ground, after a jump, or after roof/side contact.
- **Test Crash** spawns a car about 420 units ahead of the player, facing back,
  and gives both a closing velocity. It exercises the car-car hull path.
- **Test Smash** spawns a car beside the player, parks it, and applies the
  roll-test shove toward it. It exercises the car-car contact path.
- **Test Rollover** turns the car's heading 90° (yaw, not roll), holds that
  pose for one second (30 frames at the 30 Hz sim step), then applies a lateral
  impulse perpendicular to the car's direction — 8× the old test shove
  (1,200,000) plus a 7,200,000 roll rate. The log reports `rollover count` each
  time the up vector crosses the horizon, so multiple rollovers are visible
  directly.

## Measuring

Turn `debug_log` on and the log carries:

```
[fulltwist] hull ready slot=... verts=... size=(...) footprint=...
[fulltwist] hull skipped slot=... (reason)
[fulltwist] hull pending slot=... (model changed; colBox fallback)
[fulltwist] camera hold car=... frame=... tumble=... free=...
[fulltwist] camera snap car=... frame=... delta=... left=...
[fulltwist] camera release car=... frame=... av=... releaseAv=...
[fulltwist] horn roll car=... frame=... rate=... launch=...
[fulltwist] test horn car=... frame=...
[fulltwist] hit frame=N car=... mode=... torque=(pitch,yaw,roll) rollMix=...
            pitchMix=... rate=... launch=... hull=1 inertia=(...) contact=(...)
[fulltwist] scenery lever car=... stock=(...) hull=(...) hullY=(...) buildingY=(...)
[fulltwist] scenery response car=... point=(...) hullContact=... footprint=...
[fulltwist] scenery reject car=... hullY=(...) buildingY=(...) point=(...)
[fulltwist] scenery skip car=... hullY=(...) buildingY=(...)
[fulltwist] car-car recoil car0=... car1=... scale=...% normal=(...)
[fulltwist] car-car scale skip car0=... car1=... pair=... usable=... scale=...
[fulltwist] free spin car=... damp=... cancel=... extra=... av=(...)
[fulltwist] tire damp car=... frame=... yawK=... avY=...
[fulltwist] body contact car=... point=(...) groundY=... vy=... rate=... free=...
[fulltwist] body hinge car=... local=(...) slip=... dw=(...) hinge=...
[fulltwist] body spin damp car=... frame=... k=... av=(...)
[fulltwist] body gravity car=... up=... r=(...) a=(...) g=...
[fulltwist] test rollover rotate car=... frame=... up=... impulse_at=...
[fulltwist] test rollover impulse car=... frame=... lateral=... rate=...
[fulltwist] rollover count car=... count=... up=...
[fulltwist] settled car=... rolls=N
```

Headless recipe:

```
JERICHO_dev.exe -level chicago -nointro -frames 400
grep '\[fulltwist\]' <log>
```

with the relevant `test_* = 1` in the ini.

## Notes / risks

- The engine treats `hd.where.m[1][1] < 100` for 180 frames as an upside-down
  death (`mission.c`). FULL TWIST answers `JER_EVENT_GET_UPSIDE_DOWN_FRAMES`
  with 720 frames (4x) while enabled, and the Free Physics preset ships
  `rollover_damping=50`. There is no uprighting catch: a car that comes to rest
  on its roof stays there, and a car with enough momentum finishes its roll on
  its own. `rollover_catch` remains a deprecated no-op key. The wheel/body
  contact hysteresis decides what is genuinely airborne: a roof slide no
  longer refreshes the free-spin window on a single contact-free frame.
- The scenery collision event is fired **after** `bcollide.c` negates
  `collisionResult.hit.vy` (`bcollide.c:942`). The override runs before that
  negation and is read-only; `ftHandleCar` un-negates the event point for
  scenery hits. Do not mix the two conventions.
- The car-car recoil scale writes the engine's shared collision normal in place
  at the end of `ftOnCollision`. The engine uses that normal for the stock
  impulse and torque immediately afterwards. FULL TWIST is listed after crumple
  in `JERICHO/CONFIG/modlist.ini`, so crumple's dent snapshot sees the original;
  a collision handler registered after FULL TWIST would see the scaled normal.
- `angular_damping` is applied only to cars in the free-spin state, so another
  physics module's value (cainescrossfire uses 512) survives on every other car.
- Every resident hull is built from `gCarCleanModelPtr[slot]` at the frame top
  after a level start or a model swap. A swap marks the slot dirty and rebuilds
  at the next frame; the contact that saw the swap falls back to the colBox.
- The scenery gate is conservative: it rejects only when the projected hull and
  the building box do not overlap in XZ (with the engine's +15 car margin) or
  vertically. A real hit keeps the engine's stock point and normal; the hull
  contact is only logged and used for FULL TWIST's own torque.
- Rewriting `args->point` was removed in `438fe59a` because it crashed after
  repeated wall hits; FULL TWIST must never do it again. `hull_contact` is an
  assist-only log/lever switch and defaults to 0.
- A live traffic car can have no cosmetics (a model that is not built or was
  released mid-level). The engine now skips it in the car-car box build, step,
  revs, scenery test and damage paths; the skip is logged once. FULL TWIST also
  requires `JerCarSlotUsable` before touching a car.
- The car-car normal scale is skipped unless the other car is a real, resident
  model (`JerCarSlotUsable`); the skip is logged as `car-car scale skip`.
- The tumble camera hold sets `JER_EVENT_CAMERA_LOOK.gripOrbit`, which suspends
  the engine's settle-back lerp on `PLAYER.cameraAngle`; it resumes when the
  tumble window/free-spin state ends. Any module that also grips the orbit keeps
  it gripped.
- The camera snap runs on `JER_EVENT_CAMERA` and moves `PLAYER.cameraAngle`
  toward `baseDir + gCameraAngle` by `camera_snap` % for 8 frames after the
  hold ends; it is additive to the engine's own 1/8 settle-back.
- The free-spin cancellation reads `JER_ARGS_CAR_TORQUE.extraDamping`, set only
  when ConvertTorque applied the lift `-avel/8`. Roll/pitch are cancelled; yaw
  keeps the body damping, and the stock yaw damping is restored while the wheels
  are down.
- `player_only = 1` is the default; set it to 0 only for an all-cars sandbox.
- The vehicle deformation/import features still own their own collision logic;
  FULL TWIST only writes `st.n.angularVelocity`, `st.n.linearVelocity` and
  `hd.aacc`.
