# Active ragdoll ("living ragdoll") plan

Status: build steps 1 and 2 are WRITTEN (see section 9); steps 3+ are design only. Companion to RAGDOLL_SYSTEM.md (section E roadmap).
Rule for this work: new code goes in NEW files (`active.h`, later `poses.h`) so it does not collide with other work in `ragdoll.c`. `ragdoll.c` gets only small hook-in calls.

## 1. The idea in plain words

Today the ragdoll is passive: gravity plus joint limits, with a weak "muscle tone" that bends knees/elbows. Games like GTA (Euphoria) are *active*: each joint has a "muscle" that tries to reach a **target pose**, and a small **brain** (reflex rules) chooses the target from what is happening (falling forward -> arms out, hit from the left -> twist and step). The physics stays the same; only the targets and muscle strengths change.

So we need three parts, each simple on its own:

1. **Pose** = a list of target joint angles (hand-written numbers in code). No animation files.
2. **Muscle** = for each joint, a pull toward the pose, with a strength 0..1 (0 = limp, as now).
3. **Brain** = rules that every tick pick a pose and strengths from the state (speed, tilt, what hit us, time since hit).

## 2. Answer to "do we need a JSON -> lump packer?"

No, not for this. A lump packer is only needed to put new clips into the engine's own animation table. Active behaviours do not need that: the ragdoll already overrides every bone matrix (`jer_anim_set_bone_matrix`), so poses can simply be C arrays in pedhacks, applied to the physics points. Also, a stock clip is the wrong shape for stumbling or bracing, because those must react to the world each tick, not replay.

The packer only becomes useful later for authored clips (e.g. a polished get-up from the ground), and even there pose-keyframes in code (section 5) can do the job. The one engine fact worth keeping from RAGDOLL_SYSTEM.md D.1: we can already **read** the stock animated pose every tick (`jer_anim_get_bone_matrix`, `sAcap`), which gives us walk/run poses for free as targets.

## 3. Pose format (what you would edit by hand)

Because the sim is points, not rigid bodies, a pose is **a direction per bone in the body frame**, not Euler angles. Easiest to author and read:

```c
/* body frame: x = character's left, y = DOWN, z = forward (model facing). Unit-ish vectors, normalised at use. */
typedef struct { float x, y, z; } PoseDir;
typedef struct { PoseDir dir[RD_NJ]; } Pose;   /* dir[i] = direction from kPrev[i] to joint i; i = 0 unused */
```

Poses are then a small table: `POSE_BRACE_FWD` (arms up and forward, elbows slightly bent), `POSE_COVER_HEAD`, `POSE_FETAL`, `POSE_STAND` (comes from the captured animation), `POSE_SPREAD` (arms out for balance). The F10 overlay shows target vs real so you can tune numbers by eye.

## 4. Muscle (stage 2) - the only physics change

Add to `Step()` after the solver iterations, before ground: for each joint `i` with strength `k[i]`, soft-pull `sP[i]` toward `sP[kPrev[i]] + len[i] * R_body * dir[i]` using the existing `SolveDistanceSoft` style (same trick as `ToneBend`, just toward a direction instead of a distance). Plus a velocity damper (the "D" of PD) so it does not jitter. Per joint tunables: `stiffness`, `damping`, and a global `RD_ACTIVE_STRENGTH` the pause menu scales. Strength 0 reproduces today's behaviour exactly, so it can ship off-by-default.

Note: `ToneBend` already is a one-joint-pair version of this; the new code generalises it, then `ToneBend` becomes the "limp" pose.

## 5. Brain (stages 3-6) - small state machine, one file

States and what they do (all just pose + strength curves over time):

| State | Enters when | Pose / muscles | Leaves when |
|---|---|---|---|
| `LIMP` | big hit, or hit speed above `RD_LIMP_SPEED` | all strengths 0 (today's ragdoll) | settled |
| `BRACE` | falling (pelvis y-speed > threshold) and torso tilted > 35 deg and not limp | arms to `POSE_BRACE_FWD` toward the fall direction, head tucked (neck strength up), strong shoulders; arms go limp on ground contact | hands touch ground -> `LIMP` |
| `STUMBLE` | hit below the limp threshold, character still upright | torso leans away from hit (chest target tilted), one leg target swings under the centre of mass (step), arms `POSE_SPREAD` | upright for 20 ticks -> recover; tilt too big -> `BRACE` |
| `GETUP` | settled and auto get-up on | choose face-up / face-down from chest vs down vector, run a 3-4 keyframe pose sequence (hands to ground, knees under, stand), strengths up | pelvis near standing height -> hand back to animation (stage 1 blend) |

Balance (stage 6) is "step so the centre of mass is over a foot": for each foot compute where the ground point under the pelvis is, and if the COM leaves the support area pick the swing foot target there. It is the hardest part and comes last.

Brain inputs already exist in the sim: joint velocities, `BodyAxes()` (fwd/down/lateral), ground contact flags (`touching[]`), car hit info (`hitSet`, `hitV`), `sToneAge`. No new engine hooks.

## 6. Build order (each step playable and revertible)

1. **Blend in/out** (stage 1): fade bone matrices between animated and sim at entry so a hit starts from the walking pose, not a snap. Small.
2. **Muscle engine + overlay** (stage 2): `active.h` with `Pose`, per-joint strengths, `ApplyMuscles()`. Test with a pause-menu row "Pose test" holding `POSE_BRACE_FWD` at full strength; this proves the muscles work before any brain exists.
3. **BRACE** reflex (cheapest big visual win: arms out when thrown).
4. **Hit reaction + STUMBLE** (needs `STAGGER` upright state: a new `RAGDOLL_SEMI` meaning "physics on but trying to stay up").
5. **GETUP** sequence.
6. **Balance steps**, only if 1-5 look good.

## 7. Files touched

- New: `active.h` (included once by `ragdoll.c`, same pattern as `blood.h`), later `poses.h` (just the `Pose` tables, the file you edit by hand).
- `ragdoll.c`: one call `ApplyMuscles()` in `Step()`, one `BrainUpdate()` at the top of `Step()`, a few menu rows, `RAGDOLL_SEMI` handling. Coordinate with the thread that owns `ragdoll.c` before touching these.
- Menu rows / ini keys use the existing `pedhacks` section: `ragdoll_active`, `ragdoll_brace`, `ragdoll_stumble`, `ragdoll_strength_pct`.

## 8. Open questions for the owner

- Should `STUMBLE` (upright, hit lightly) apply to the player only, or pedestrians too? (Player only is much cheaper; the sim has a single instance today.)
- Any behaviour you most want first? Recommended order is bracing, then stumble, then get-up.

## 9. What is built (steps 1 and 2) and how to test it

Code: `active.h` (all of it, heavily commented) plus 8 one-line hook-ins in `ragdoll.c`, each marked by a call named `Active...`:
`#include "active.h"` before `Step()`; `ActiveTick()` and `ActiveMuscles()` inside `Step()`; `ActiveNotePublished()` in `PublishPose()`; `ActiveBeginBlendOut()` at the top of `Stop()`; `ActiveBegin()` at capture; the "Active" submenu entry; `ActiveRegister()` in `ragdoll_register()`.

Menu: Ragdoll -> Active (everything is Off by default, so the ragdoll behaves as before until you turn it on).

| Row | ini key | Meaning |
|---|---|---|
| Active muscles | `ragdoll_active` | Master switch. Off = old behaviour exactly. |
| Muscle strength | `ragdoll_active_pct` | 0-100. Scales every muscle. |
| Pose test | (not saved) | Holds a hand-written pose for the whole ragdoll: Arms out, Arms up, Brace forward, Cover head, Stand legs, Legs apart. |
| Entry blend | `ragdoll_active_entry` | Ticks (30/s). The pose you had when you toppled is held and fades out over this long. 0 = off. Ignored while a Pose test is chosen. |
| Exit blend | `ragdoll_active_exit` | Ticks. On get-up or F8/R1 toggle-off, bones and pelvis height slide from the lying pose to the live animation instead of snapping. 0 = off. |

Test recipe: Active muscles On, Pose test = Arms out, strength 100, then walk and press F8 (or R1): the body falls with its arms held out. Try Entry blend 30 while running and pressing F8: the legs keep running a moment and then go limp. Press F8 again (or let a car-hit get-up finish) with Exit blend 12: the body should rise into the standing pose over about 0.4 s.

To edit a pose: change the numbers in the `kActArmsOut` ... `kActLegsApart` tables at the top of `active.h` (format explained there), rebuild, use F10 to compare. To add a pose, add a table and one `ACT_POSE(...)` line in `kActPoses[]`.

Not verified in game yet (compile only). Things to watch: whether arms-up hits the shoulder limit and stops short (the joint limits in `SolveJoints` still apply), whether the exit blend looks right when lying face-down (it mixes matrices, it is not a real get-up animation; that is step 5), and the "muscle reaction" feel at 100% (`ACT_GAIN`).
