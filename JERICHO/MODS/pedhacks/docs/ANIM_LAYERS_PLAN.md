# Layered animation plan (pedhacks) - Source / Garry's Mod style

Plan only, no code yet. Read together with `JERICHO/d2pl/PEDHACKS_MIGRATION_PLAN.md` (what d2pl needs) and
`ANIM_CLIPS.md` (today's clip player: one whole-skeleton clip, blend in 6 / out 8 ticks, rotations only, root Y only).

**Implementation detail (structs, mixer, final `pedhacks_*` API, Blender workflow, d2pl migration, viewmodel hooks, phases): `ANIM_LAYERS_IMPL.md`. Where the two differ, IMPL wins (e.g. API names are `pedhacks_*`).**

**Status (round 27):** a first slice exists - hold-type idle clips pose bones 1-12 via `anim_hold_pose`, with a built-in IK fallback; `dualwield` mirrors the idle and runs IK on both arms while aiming. See `ANIM_LAYERS_IMPL.md` section 0. Everything else here is still plan.

## 1. Model

Per ped, a **stack of layers** evaluated bottom to top, once per draw in `PED_POSE`, on the 23 bone rotations:

```
pose = stock locomotion (the engine's own walk/run/idle frame)         <- base layer, always there
for layer in stack (low priority -> high):
    pose = blend(pose, layer.pose, layer.weight * mask[bone])          <- masked override
         | pose + (layer.pose - refpose) * layer.weight * mask[bone]   <- additive
ragdoll / bail / clip-takeover overrides everything after the stack
```
* **Base**: stock locomotion, or a full-body clip (today's `anim_play`) which is just "a layer with the full mask".
* **Override layers**: replace (blend toward) the clip's rotation on masked bones. Bones a clip leaves `null` stay untouched (already supported).
* **Additive layers**: the clip is stored as a pose; at play time the delta from a **reference pose** is added. Used for fire kick, flinches, breathing.
* **Weights 0..1**, fade in/out in ticks (30 Hz); weight can also be driven per frame by code (aim blend, hold-type strength).
* **Priority**: fixed slots, higher slot wins on overlapping bones: `BASE < FULL < UPPER < ARM_R < ADDITIVE < AIM < OVERRIDE(ragdoll)`. Two plays in one slot cross-fade.

## 2. Representation

* Rotations stay engine shorts (4096 = turn, `Rz*Ry*Rx(-rx)`, see `ANIM_CLIPS.md`). Blend = angle lerp (what `AngLerp` does now).
* **Additive** must not be a per-axis subtract (Euler wraps, gimbal). Convert to matrices/quaternions at play time:
  `delta_q = q(clip) * inverse(q(ref))`, `out_q = slerp(identity, delta_q, w) * q(stock)`, then back to the engine triple.
  The conversion code already exists in `tools/blender/jer_rig.py` (`engine_S`, `engine_angles`); port it to C once.
* **Reference pose** of an additive clip: new optional clip field `"ref": "clipname"` or `"ref_frame": n` (default: frame 0 of the same clip).
* **Compatibility**: all new JSON fields are optional; an old clip plays as an override with the full mask. Clip JSON format is otherwise unchanged:
  `"mode": "override"|"additive"` (default override), `"mask": "<preset>"` (default full), `"ref"`, `"events": [{"frame":n,"name":"hit"}]` (phase 4).

## 3. Bone masks

Masks are 23 floats (0..1), by preset name, in a table in code; custom masks also as `"mask": {"LSHOULDER":1, ...}` in the clip.

| Preset | Bones (weight 1 unless noted) |
|---|---|
| `full` | all |
| `upper` | LOWERBACK 0.5, JOINT_1, NECK, HEAD, both shoulders/elbows/hands/fingers |
| `arms` | shoulders, elbows, hands, fingers (both) |
| `arm_r` / `arm_l` | one side only, shoulder to fingers |
| `head` | NECK, HEAD |
| `spine` | LOWERBACK, JOINT_1 |
| `lower` | HIPS, LHIP..RTOE, ROOT |
| `no_root` | all but ROOT / JOINT |

Rule for rotations: a bone's rotation turns its children, so masking `arm_r` at the shoulder bone is what moves the whole arm; fingers follow.

## 4. API (C header in the SDK, `jer_anim_layers.h`; pedhacks implements)

Peds are the same pointer handles `jer_npc_*` uses. `NULL` ped = the player's drawn ped. Everything is a harmless no-op when the ped is ragdolled.
d2pl's plan names the calls `pedhacks_*`; they are thin aliases of these (same signature), so both names exist.

```c
enum { ANIM_L_FULL, ANIM_L_UPPER, ANIM_L_ARM_R, ANIM_L_ADD, ANIM_L_AIM, ANIM_L_COUNT };
enum { ANIM_LOOP = 1, ANIM_HOLD_LAST = 2, ANIM_ADDITIVE = 4, ANIM_RESTART = 8 };

int  anim_layer_play(void* ped, int layer, const char* clip, int flags, int blendInTicks, int speedPct);
void anim_layer_stop(void* ped, int layer, int blendOutTicks);
void anim_layer_set_weight(void* ped, int layer, float w);          /* per-frame driving */
void anim_layer_set_mask(void* ped, int layer, const char* preset); /* or a custom mask: anim_layer_set_mask_bones */
int  anim_layer_playing(void* ped, int layer);                       /* clip name / finished */
int  anim_kick(void* ped, const char* clip, int scale4096);          /* one-shot additive, auto-removed */

/* aim layer: pitch/yaw in 4096-per-turn, relative to the body */
typedef struct { const char *center, *up, *down; int torsoLimit, headLimit, pitchLimit; } AnimAimSet;
void anim_aim_begin(void* ped, const AnimAimSet* set, int blendInTicks);
void anim_aim_set(void* ped, int pitch, int yaw, int weight4096);    /* every frame */
void anim_aim_end(void* ped, int blendOutTicks);

int  anim_bone_pos(void* ped, int bone, int out[3]);                 /* world position of a joint of the drawn ped */
void* anim_player_ped(void);
int  anim_body_state(void* ped);                                     /* NORMAL / AIRBORNE / RAGDOLL / GETTING_UP */
```
**Sequences / activities by name**: a small table `activity -> clip` per hold type (`ACT_IDLE`, `ACT_AIM_CENTER`, `ACT_RELOAD`, `ACT_FLINCH_FRONT`, ...) loaded from `anims/activities.json`; `anim_activity(ped, "pistol", "reload")` resolves and plays. Clips stay plain files; the table is the only naming layer.

**Aim layer**: three single-pose clips (`up`, `center`, `down`) blended by pitch (center at 0, linear toward up/down, clamped at `pitchLimit`);
yaw twist is procedural and generic: distribute `yaw` over LOWERBACK 25%, JOINT_1 45%, NECK 15%, HEAD 15%, each clamped, with `torsoLimit`/`headLimit` capping the total (excess means "turn the whole ped", which d2pl's movement does). Implemented as an additive yaw rotation about the spine's up axis.

**Bone position query**: reuse the engine's FK exactly as `ragdoll.c`/`jer_rig.py` do (draw route, F_i = F_parent * S_i); cache the last drawn joint positions from `PED_SKELETON` phase 1 (`jointPos + playerPos`), return them in world units. Muzzle = hand joint + a per-weapon offset applied by the caller.

**Any skeleton**: remove the `isTanner` gate (done for the clip player in round 25); Tanner, Jericho and JMPPED characters share the one 23-bone motion-block skeleton, so masks and clips are identical for all. Bones without rotation data are skipped.

## 5. Interaction

* **Ragdoll wins**: stack is skipped while ragdolled; layers stop with "ragdoll took over" (as the clip player does). Later a **semi-ragdoll** mask: the ragdoll writes only bones outside the animated mask (e.g. legs ragdoll while the arms keep aiming), driven by the same mask tables. Get-up blends from the ragdoll pose into the stack.
* **Jump / air**: base stays stock; upper layers and aim keep running; carry/idle layers drop.
* **Companion window**: add a layer picker (slot, clip, mask, mode, weight slider), a stack readout (`_status.json` gets a `layers` array), and "solo layer" for authoring. Debug overlay draws mask weights per bone.
* **d2pl** drives `ANIM_L_AIM` / `ANIM_L_ADD` only; it never touches rotations.

## 6. d2pl migration mapping

| d2pl hack (`d2pl_pose.c`) | Replaced by |
|---|---|
| Torso/neck yaw twist (JOINT_1, HEAD adds) | aim layer yaw distribution (`anim_aim_set`) |
| Spine pitch lean | aim layer pitch blend (`up/center/down` poses) |
| Right-arm IK at the aim point | `*_aim_center/up/down` clips on the aim layer |
| Left-arm support IK + `gripElbow` (rifle) | the rifle aim poses already contain the support hand |
| Idle weapon-carry IK (`idleIk/idlePitch/idleWeight`) | `*_idle_carry` clip on `ANIM_L_UPPER` |
| Fire recoil buckle/lean (`gD2plRecoil`) | `anim_kick("pistol_fire_kick", scale)` (additive) |
| Non-Tanner reduced path / `isTanner` gating | one path for all skeletons |
| Private save/restore of rotations, shoulder chain | layer stack owns the pose; nothing saved |
| Root-yaw calibration, predict-elbow math | deleted |
| Hand / left-shoulder world position (PED_SKELETON phase 1) | `anim_bone_pos(ped, LHAND/RHAND, out)` |
| Draw-ped learning (`D2plIsDrawPed`) | `anim_player_ped()` |
| Hold-type `aimIk/twoHand/grip*/poseHook` | hold type = clip names + limits (`AnimAimSet`) |
| "is the player ragdolled" checks | `anim_body_state()` |

## 7. Phases

1. **Layer stack + masks + weights** (override only): slots, presets, per-layer weight and fade, mask JSON field, companion layer picker. Existing `anim_play` becomes layer `FULL`.
2. **Additive**: matrix/quaternion delta, `ref` field, `anim_kick`; Blender export of a delta clip (`export_clip.py --ref`).
3. **Aim blend space**: `anim_aim_*`, pitch blend of three poses, yaw twist, `anim_bone_pos`, `anim_player_ped`, `anim_body_state`. This unblocks d2pl step 4.
4. **Events/notifies**: clip `events` (footstep, hit frame, reload-done) delivered as a hook callback / `jer_event`; activity table.
5. **IK-lite**: two-bone arm/leg solver as an optional correction on the aim layer (only if the arm-off-the-ray error is visible), foot planting later.

## 8. Risks / open questions

* **Euler gimbal in additive math**: do all blending in matrices/quaternions, convert once per bone (cost: 23 conversions per draw, negligible).
* **Mask hierarchy**: masking only a child bone detaches it from a moving parent unless the parent is masked too; presets are authored on whole chains for that reason.
* **Draw order / double draw**: `PED_POSE` fires on both draw paths and per shadow pass; evaluate once per logic tick and cache, as `anim.c` does for time.
* **Stock root motion**: root Y only is applied today; layers keep that rule until a locomotion-clip story exists.
* **Arm-on-the-ray accuracy** (d2pl): pose blend is approximate by design; decide after phase 3 whether phase 5 is needed.
* **Per-ped state**: today one player; NPC layers (hit flinch, death) need per-ped stacks and a cap (e.g. 8 peds).
* **Open**: weapon-hold clips as full poses vs deltas on the idle; whether activities live in one JSON or per hold-type folders; do events need sample-accurate timing at 30 Hz (assume yes).
