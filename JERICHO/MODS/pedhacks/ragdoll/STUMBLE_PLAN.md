# Stumble (balance-then-fall): working plan

Source spec: `Downloads/STUMBLE_PLAN.md` (design, state machine, tunables, test procedure — still the reference for numbers).
This file = the execution plan, checked against the current code in `ragdoll/ragdoll.c`.

## Verified against code
- `include "active.h"` at ragdoll.c:1974 → add `#include "stumble.h"` right after.
- `CheckCarHit` (3431): hit computed at 3491–3496 (`v`, clamped to `RD_VEL_CLAMP`); `sHitVel/sHitJoint/sHitPending/sHitTriggered` set 3500–3503; returns 1.
- Sole non-puppet caller, 3760: `if (sState == RD_IDLE && CheckCarHit(ped,0)) { sCause="car-hit"; ragdoll_set_state(FULL); }` → returning 0 from the stumble branch is enough to skip ragdoll. **No cooldown is set in CheckCarHit today**; stumble must set `sCooldownUntil` itself (but note the early gate `FrameCnt < sCooldownUntil` blocks the *second-hit-while-stumbling* case → check the stumble state before that gate).
- Puppet callers (3241, 3344) pass `puppet=1` → untouched.
- `ragdoll_impulse_at` (4846) / `ragdoll_blast` (4868): both bail when no live body → add the upright-player branch at the top.
- `EntryClip` 3884, `RagdollOnPedPose` 3895 (clip chosen at 3992), `RagdollOnPedMove` 3666.

## Milestones (each leaves a buildable, toggle-off-safe tree)

### M1 + M2 – DONE (unbuilt: `pedhacks` has no standalone build.bat; compiled into the game via `build_game.bat`/`build_mods.bat`)
Stumble defaults ON (`ragdoll_stumble=1`), toggle kept in menu Ragdoll → Stumble.

### M1 – Scaffolding + debug driver (no gameplay change)
- Create `ragdoll/stumble.h`: tunables, statics, `StumbleBegin/Tick/ApplyPose/Cancel`, `ragdoll_stumble_active()` stub.
- Hooks in ragdoll.c (include, `StumbleTick` after `AirTick`, `StumbleApplyPose` before `RD_WANT_CAPTURE`, cancel in `ragdoll_set_state(FULL)` and `Stop`).
- Pause-menu rows + ini keys; default `ragdoll_stumble` OFF.
- `ragdoll_command "stumble <dir> [mag]"` and "Stumble hold" row.
- Declare `ragdoll_stumble_active()` in ragdoll.h; `AnimOnPedPose` HardStop; d2pl drops `anim_hold_pose` while active (read `d2pl/HOLDTYPES.md` from a readable path first).
- Exit: builds clean, toggle off = identical behaviour.

### M2 – Pose (kinematic layer)
- Spine lean on bones 1,2 (40/60 split), arms spread bones 5–12 (mirror per `kMirror`), step leg hips/knees 14/15, 18/19.
- Use Stumble hold to fix axis/sign for fwd/back/left/right on Tanner; record the final signs in a comment block in stumble.h.
- Exit: all four directions look right when held.

### M3 – Timing, slide, recover
- **Velocity + centre of gravity (added):** keep one scalar `com` = horizontal offset of the centre of mass from the planted foot, in ped space (fwd, side), as a damped inverted pendulum: `com += shove/mass + walkVel*k` (walk velocity from `sTravel`, in ped space), restored by a step that moves the support point toward `com`. Lean angle = `com`, not a scripted envelope; stumble length falls out of how long `com` takes to return under the step limit; FALL when `|com| > RD_STUMBLE_FALL_LEAN`. Shove along the walk direction therefore leans further and steps longer; shove against it recovers faster. Replaces the fixed lean/step envelope from M2.
- LEAN→STEP→RECOVER phases, slide decay 0.88, `player[0].pos` sync (as `GetUp`), pad/attack/enter-car lockout while `sStm`.
- Pause/freeze: follow `pauseflag` pattern so the stumble doesn't tick in menu.
- Exit: `stumble fwd 0.2` recovers and walks on, standing/walking/running.

### M4 – Fall handoff
- FALL path (sHitVel from stumble velocity, `sCause="stumble-fall"`, `sStmFell`), `EntryClip` returns NULL when `sStmFell`; clear in `Stop`.
- Confirm stumble pose is written before capture; optionally raise `sActEntry` when `sStmFell`.
- Exit: no pose pop; `ragdoll.log` shows `cause=stumble-fall`.

### M5 – Real triggers
- **CheckCarHit gate fix (decided):** the stumble-in-progress check goes BEFORE the `FrameCnt < sCooldownUntil` early-out (a 2nd hit mid-stumble → fall), and the stumble's own start sets `sCooldownUntil` only for the *after-recovery* window. Do not reuse the cooldown to mean "stumbling".
- Car: gate in `CheckCarHit` (`imp = hypot(v.x,v.z)`; in [MIN,MAX) → `StumbleBegin`, sound/blood, set cooldown, return 0). Second hit while stumbling → add `RD_STUMBLE_HIT_EXTRA` and fall.
- Bullets (`ragdoll_impulse_at`) and blasts (`ragdoll_blast`, outer ring only) for the upright player.
- Exit: car regression – fast hit identical to pre-change build.

### M6 – Tuning, interrupts, docs
- Run spec §9 tests 1–9, incl. F8, enter-car, menu pause, Jericho/custom ped model.
- Add one-line pointer in `ACTIVE_RAGDOLL_PLAN.md` §6 only once working; update `RAGDOLL_SYSTEM.md`.
- Report tuned defaults (`MIN/MAX`, lean, step) and anything unresolved.

## Risks / watch items
1. Cooldown gate order in `CheckCarHit` (see above) — easy to miss the double-hit case.
2. `v` has a `y` component (`-sp*RD_HIT_UP`); stumble uses only horizontal `imp`, and car-force scale (`sSetCarForce`) affects the thresholds → tune MIN/MAX after the force scale.
3. Skeleton write order: stumble pose must be applied after the clip/hold-pose writers each tick or it will be overwritten.
4. d2pl hold poses write bones 1–12; stumble must win while active.
5. Shared build tree: check no `cl.exe`/`link.exe`/`build_dev.bat` is running; use `MODS\pedhacks\build.bat` only.
6. Slide has no collision; shorten slide if it clips walls, don't add collision code.

## Open questions
- `d2pl/HOLDTYPES.md` — which path should I read to wire the d2pl hand-off?
- Should stumble be ON by default after tuning, or stay opt-in?
