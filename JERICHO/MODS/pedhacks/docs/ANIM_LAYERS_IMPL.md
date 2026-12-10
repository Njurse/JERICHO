> **Asset request list: see `JERICHO/d2pl/ASSET_REQUESTS.md`** (current names, paths, export settings, what is wired). Which clips to author is listed there; this file is the implementation plan.

# Layered animation - implementation plan (pedhacks, for d2pl)

Plan only; no code written. Extends `ANIM_LAYERS_PLAN.md` (the model, masks, API sketch - still the reference for *what*)
and `d2pl/PEDHACKS_MIGRATION_PLAN.md` (what d2pl needs). This doc is the *how*: structs, the per-draw mixer, the final API,
Blender workflow, d2pl migration, phases. Scale target: PS1-era. One player ped, a handful of NPCs, 23 bones, 30 Hz.

Decisions made here (they override the sketch where they differ):
* **One API name set: `pedhacks_*`** (what d2pl's plan already uses). The `anim_layer_*` names in the sketch are dropped.
* **Pose = 23 quaternions in the mixer**, engine triples only at the boundary (read stock / write result). One conversion each way per bone per draw.
* **Layers are data on the ped slot, not code.** d2pl never touches a rotation; pedhacks never knows what a weapon is.
* **Holdtype = a row of clip names + limits** (d2pl owns it); pedhacks only sees clip names through `PedhacksAimSet` and `pedhacks_layer_play`.

## 0. What already exists in the tree (uncommitted, round 27) - treat as phase 0

* `anim_hold_pose` / `anim_clip_exists` (`anim/anim.c`): pose from a clip's first frame, bones 1-12, keyed bones only, optional mirror. Fixed mask, no fade, no stack, no per-ped state, not additive. Details in `ANIM_CLIPS.md` section 0.
* d2pl holdtypes: `none, pistol, rifle, fists, melee, shotgun, physgun, rpg, dualwield` (`D2PL_HOLD_*`, ids 0-8). Each looks up `anims/<holdtype>_idle.json` when not aiming (`D2plHoldtypeClipPose`); missing clip falls back to the built-in IK idle. Placeholder idle clips exist for pistol, rifle, shotgun.
* dualwield: pistol idle mirrored onto the left arm; **while aiming both arms use the arm IK solver from their own shoulder to the shared aim point** (`PoseDualLeft`). DUAL SMG test weapon + `D2PL_VM_RIFLE_DUAL` viewmodel (two passes).
* `gen_hold_clips.py` fixed to engine draw space (y down); `jer_rig.py` hand/finger bones aligned to the forearm.
* Still hand-written IK in `d2pl_pose.c`: aim (right arm, left support arm, dual left arm), twist, pitch, recoil buckle, melee hook. Aim clips, fire kick and reload clips are not read yet.

How this maps to the plan: the idle row of the migration table (section 7) is **done in its simple form**; it becomes `pedhacks_layer_play(ped, PH_LAYER_UPPER, "<ht>_idle", PH_LOOP, 6, 100)` in phase 1 (gaining fades, the air rule and per-ped state) and `anim_hold_pose` is then deleted or kept as the one-frame helper. Mirror in the real system: the mirrored-idle trick is fine for a pose at rest, but aim is never mirrored; it stays IK (or a per-hand aim set: `dualwield_aim_*` on the left arm with `PH_LAYER_ARM_L`, add that slot when needed). Add `PH_LAYER_ARM_L` to the enum if dual aim clips replace the IK.

## 1. Data structures (all in `anim/layers.c`, header `anim/layers.h`; public part mirrored in `sdk/include/jer_anim_layers.h`)

```c
#define PH_NB 23                       /* bones, engine order (ANIM_CLIPS.md) */
typedef struct { short x, y, z, w; } PhQuat;      /* Q15; compact, no float in clip storage */

typedef struct {                       /* extends the existing Clip in anim.c */
    /* existing: name, fps, nframes, loop, rot[nframes*23*3] (AN_SENT = leave), root[nframes*3] */
    unsigned char mode;                /* PH_MODE_OVERRIDE | PH_MODE_ADDITIVE */
    unsigned char maskId;              /* preset index, or 0xFF = custom (maskCustom) */
    float *q;                          /* nframes*23*4, built once at load from rot (null bones: flag below) */
    unsigned int  have[nframes];       /* bit b = bone b has data in this frame (AN_SENT -> 0) */
    int refFrame;                      /* additive: frame used as reference (default 0), or refClip name -> index */
    PhEvent *events; int nevents;      /* phase 4 */
    float maskCustom[PH_NB];
} PhClip;

typedef struct {                       /* one active play on one layer */
    int   clip;                        /* index into sClips, -1 = empty */
    float frame, speed;                /* frame is a float; advance once per logic tick (FrameCnt delta, as today) */
    float weight, target, step;        /* fade: weight moves toward target by step/tick; target 0 + weight 0 = free the slot */
    int   flags;                       /* PH_LOOP | PH_HOLD_LAST | PH_RESTART */
    int   startTick, lastTick;
    float userWeight;                  /* pedhacks_layer_set_weight, multiplies the fade */
    const float *maskOverride;         /* pedhacks_layer_set_mask, else the clip's mask */
} PhPlay;

typedef struct {                       /* per ped */
    void *ped;                         /* LPPEDESTRIAN key; slot freed when not seen for N ticks */
    PhPlay layer[PH_LAYER_COUNT];      /* fixed slots, evaluated in enum order */
    struct { PhAimSet set; int pitch, yaw, weight; float w, target, step; int active; } aim;
    struct { int clip, tick0; int scale; } kick[PH_KICKS];   /* PH_KICKS = 3: overlapping shots on auto fire */
    int bodyState;                     /* NORMAL / AIRBORNE / RAGDOLL / GETTING_UP, set each draw */
    int lastSeenTick;
} PhPed;
static PhPed sPeds[PH_MAX_PEDS];       /* PH_MAX_PEDS = 8; slot 0 reserved for the player ped */
```
Layer slots (evaluation order, later wins on overlap): `PH_LAYER_FULL, PH_LAYER_UPPER, PH_LAYER_ARM_R, PH_LAYER_AIM(implicit), PH_LAYER_ADD`.
The aim layer is not a clip slot; it is the `aim` struct above, evaluated between ARM_R and ADD. `PH_LAYER_ADD` is where kicks/flinches sum.
The existing `anim_play` (clip player, companion, menu) becomes `layer_play(player, PH_LAYER_FULL, ...)`; its single-clip statics move into `sPeds[0].layer[FULL]`.

Masks: `static const float kMask[PH_MASK_COUNT][PH_NB]` built at init from bone-group lists (table in ANIM_LAYERS_PLAN.md section 3). Custom masks parse from clip JSON.
Rule kept: masks are authored on whole chains (parent included) so a masked child never detaches.

## 2. The mixer: one entry point per draw

`PED_POSE` handler (already exists in `anim.c`, becomes `LayersOnPedPose`):

```
PhPed *p = FindPed(a->ped);                      // null -> return CONTINUE (cheap path for ordinary peds)
if no layer active, no aim, no kick: return.
if ragdoll_get_state()!=NONE (player) / ped ragdolled (npc): stop layers "ragdoll took over", return.
tick the state once per logic tick (not per draw: shadow pass + double draw path): advance frames, fade weights, expire kicks.
cache: if p->evalTick == FrameCnt, reuse p->pose[23] (PhQuat) and skip to write-back.

q[b] = quat(stock rotation of bone b)             // read via jer_anim_bone_rotation
for slot in FULL, UPPER, ARM_R:                   // override layers
    for b: m = mask[b] * w;  if m>0 && clip has bone b: q[b] = nlerp(q[b], clipQ(b, frame), m)
aim:                                              // section 3
additive (kick + ADD layer):
    for b: m = mask[b] * w * scale;
           delta = clipQ(b,frame) * inverse(clipQ(b,ref));   // precomputed per clip as dq[nframes][23] at load
           q[b] = slerp_identity_to(delta, m) * q[b]
write back: engine triple from q[b] (reuse jer_rig.py's engine_angles ported to C: Rz*Ry*Rx(-x) decomposition)
root Y: only FULL layer contributes (existing sRootDy logic), keep as is.
```
* Frame sampling = lerp of frame i0/i1 with nlerp on the quats (clips are 30 fps, short; slerp unnecessary).
* **Additive deltas are precomputed at load** (`dq`), so play-time cost is one quat multiply per masked bone.
* Cost: ~23 bones x ~4 layers x a few dozen flops, once per ped per tick. Negligible; cap at `PH_MAX_PEDS` anyway.
* The save/restore problem d2pl's pose code has (`pvRotation` points into the shared motion buffer): **the mixer must not leave writes behind.** Plan: at `PED_POSE` entry, restore the previously-saved stock rotations for that ped's skeleton (a `short saved[23][3]` per PhPed), then save, then write. Same trick d2pl uses today; it moves here once and d2pl stops doing it. Verify against how anim.c does it today (it writes the shared buffer directly; the stock walk re-reads each frame so it was fine, but aim reads the *stock* value every draw, so the restore is mandatory once blending uses the stock pose as input).
* **Ordering vs d2pl's old pose** (migration steps 4-5): pedhacks `PED_POSE` runs before d2pl's; when `D2PL_POSE_IK=3` d2pl's handler returns immediately.

## 3. Aim layer

Inputs each frame from d2pl: `pedhacks_aim_update(ped, yaw, pitch, weight)`; yaw/pitch are camera aim relative to the body, 4096 = turn, pitch > 0 = up.
1. **Pitch blend**: three one-frame clips `center/up/down` (override, mask = `upper`). Weight toward up = clamp(pitch/up_ref, 0..1), toward down likewise (`up_ref` = authored angle stored in the clip name's `_aimdeg` or in `activities.json`, default 60 deg). Pose = nlerp(center, up|down, k). Clamped at `pitchLimit`.
2. **Yaw twist**: procedural, after the pose: rotate about the spine up axis by `yaw` distributed LOWERBACK 25 / JOINT_1 45 / NECK 15 / HEAD 15, torso total capped by `torsoLimit`, head by `headLimit` (excess is the caller's job: it turns the ped). Done as quaternion multiply in the parent's frame, not Euler adds (the current d2pl adds to `vy`, which is only right near the identity).
3. Whole layer is multiplied by `weight` (aim fade) and the layer fade. Aim off => the UPPER carry clip (idle) shows through.
Authoring rule (unchanged): aim poses are made facing straight ahead; they contain the support hand for the rifle.

## 4. Public API (`pedhacks_*`; SDK header `jer_anim_layers.h`)

```c
enum { PH_LAYER_FULL, PH_LAYER_UPPER, PH_LAYER_ARM_R, PH_LAYER_ADD, PH_LAYER_COUNT };   /* aim is separate */
enum { PH_LOOP=1, PH_HOLD_LAST=2, PH_RESTART=4 };
enum { PH_BODY_NORMAL, PH_BODY_AIRBORNE, PH_BODY_RAGDOLL, PH_BODY_GETTING_UP };

int   pedhacks_layer_play(void *ped, int layer, const char *clip, int flags, int blendInTicks, int speedPct); /* 1 ok, 0 missing clip (logged once) */
void  pedhacks_layer_stop(void *ped, int layer, int blendOutTicks);
void  pedhacks_layer_set_weight(void *ped, int layer, int w4096);
void  pedhacks_layer_set_mask(void *ped, int layer, const char *preset);        /* NULL = clip's own */
int   pedhacks_layer_playing(void *ped, int layer, char *nameOut, int nameMax); /* 0 idle, 1 playing, 2 fading out */
int   pedhacks_kick(void *ped, const char *clip, int scale4096);                /* additive one-shot, auto-removed */
void  pedhacks_aim_begin(void *ped, const PedhacksAimSet *s, int blendInTicks);
void  pedhacks_aim_update(void *ped, int yaw, int pitch, int weight4096);
void  pedhacks_aim_end(void *ped, int blendOutTicks);
void *pedhacks_player_ped(void);                                                /* the DRAWN player ped */
int   pedhacks_bone_world(void *ped, int limb, int out[3]);                     /* JER_LIMB_*, world units, last drawn frame */
int   pedhacks_body_state(void *ped);
```
`ped == NULL` means the drawn player ped. All calls on a ragdolled ped return 0 / no-op. Missing clip: log once, return 0, weapon keeps working.
Exposure: pedhacks is a built-in mod linked into the exe (same as `anim_play` today), so d2pl calls these directly via the pedhacks header; the SDK header exists so a runtime DLL d2pl can bind later through `jer_host_api`.
Activity names (optional, phase 4): `anims/activities.json` maps `"pistol.reload" -> "pistol_reload"`; `pedhacks_activity(ped, "pistol", "reload")` is sugar over `layer_play`. Skip until a second holdtype needs overrides.

`pedhacks_bone_world`: cache `jointPos[23] + playerPos` from `PED_SKELETON` phase 1 (per PhPed). `pedhacks_player_ped` = the existing `IsPlayerPed` match, exposed; replaces d2pl's draw-ped learning.

## 5. Blending with locomotion and ragdoll

* **Base**: stock walk/run/idle keeps playing underneath; UPPER/ARM_R/AIM masks never include HIPS..legs, so legs keep the locomotion. FULL clips replace everything (bailout, emotes), root Y only.
* **Fades**: weight step = 1/blendTicks per tick (default in 6, out 8, as today). Replacing a clip on the same slot cross-fades: old play keeps a `fadeOut` shadow entry (second PhPlay per slot) for its blend time.
* **Air**: when `bodyState == AIRBORNE` (jump hook in pedhacks/d2pl exposes it): drop UPPER carry weight to ~0.4, keep AIM. FULL clips unaffected. Jump pose writing its own rotations runs *before* the mixer so layers sit on top.
* **Ragdoll override**: the existing contract (ragdoll wins) holds: `ragdoll_get_state() != NONE` => mixer returns before touching the skeleton and layers are stopped (`"ragdoll took over"`). For NPC ragdolls the same check keyed on the ped's ragdoll flag.
  **Get-up**: when ragdoll ends, set `bodyState = GETTING_UP` for ~12 ticks, during which layer weights ramp 0 -> authored (the stock pose already comes from the get-up lump); no extra code beyond the ramp.
  **Semi-ragdoll (phase 5+)**: ragdoll writes only bones where `1 - mask[b] > 0`; the mixer's mask table is reused as "animated set". Not needed for d2pl.
* **Additive on ragdoll entry**: kicks are dropped, not carried (they would fight the sim).

## 6. Clip authoring workflow in Blender (what Jaret does)

Uses what exists: `anims/_rig/ped_rig_all.blend` (one armature, preview mesh swap), JERICHO sidebar tab, `export_clip.py`.
1. Open `ped_rig_all.blend`, run `jer_rig.py` (JERICHO tab). Preview mesh: Jericho or Tanner.
2. **Aim/carry poses** (1 frame, override): pose with body facing +Z straight ahead; key **only** the bones the clip owns (spine, shoulders/elbows/hands/fingers). Un-keyed bones export `null` = "keep stock", so legs stay on the walk. Export `pistol_aim_center.json` etc. into `anims/custom/`. The three aim poses share the same bone set so the blend is well defined; keep the *same* pelvis/legs un-keyed in all three.
3. **Additive clips (fire kick, flinch)**: author as a normal motion **starting from and ending on the reference pose** (frame 1 = the `aim_center` pose, via "import clip JSON" of `pistol_aim_center`). Export with `export_clip.py -- out.json --additive --ref pistol_aim_center` (new flags: writes `"mode":"additive","ref":"pistol_aim_center"`). The game derives `delta = q * inv(q_ref)` at load; nothing else to bake. Peak by frame 2-3, settle by 6-8 frames; the clip's last frame should equal the ref so the delta decays to zero.
4. **Masks**: default per name: `*_aim_*`, `*_idle`, `*_reload` -> `upper`; `*_fire_kick`, `*_flinch` -> additive with the mask of the keyed bones (the exporter writes `"mask": {...}` listing bones that have keys; no manual mask authoring). Override with a `"mask":"arm_r"` custom property on the action if wanted.
5. Names follow `<holdtype>_<activity>` (HOLDTYPES.md); missing = the activity just does nothing.
6. Test loop: save json -> numpad `*` reload (or companion Reload) -> pick slot + clip in the companion layer picker, Play, tweak weight slider; `solo layer` draws only that layer over the stock pose.
Validation (cheap, in `tests`): loader asserts mode/ref/mask names resolve, additive clip's `ref` exists, frame counts > 0. Placeholder clips from `gen_hold_clips.py` already exist (`pistol_*`, `rifle_*`) and are the first test data (they use the `null`-bone convention already).

## 7. Migrating `d2pl_pose.c` (another thread edits d2pl; this lists the cut, do not edit it as part of this plan)

Strategy: `D2PL_POSE_IK=3` early-out switch, old code stays until step 6 (matches the existing migration plan, section 7).

| Today in `d2pl_pose.c` | New |
|---|---|
| `D2plOnPedPose` save/restore + torso/neck twist | mixer restore + aim yaw distribution |
| `PoseArm`, `PoseArmSide*`, `AimSegment`, `PredictElbow`, matrix helpers | aim center/up/down clips |
| `PoseSupportArm`, `gripForward/gripElbow` | rifle aim clips carry the support hand |
| `idleIk/idlePitch/idleWeight` | `*_idle` clip on `PH_LAYER_UPPER`, played on weapon draw, stopped on holster |
| `gD2plRecoil` buckle/lean | `pedhacks_kick("<ht>_fire_kick", 4096 * shotPower)` from `D2plFireShot`; `D2PL_RECOIL_DECAY` stays only for the viewmodel/muzzle flash (see 8) |
| `D2plPoseMeleeHook` (IK sweeps) | `fist_*`/`melee_*` swing clips on `PH_LAYER_UPPER` (one-shot, `PH_HOLD_LAST` off) driven by `gD2plMeleeLeft` start edge; keep the hook until clips exist |
| `D2plShoulderWorld`, `gD2plHand`, `gLShoulderWorld`, muzzle cache (`PED_SKELETON`) | `pedhacks_bone_world(ped, JER_LIMB_RHAND/..)` |
| `D2plIsDrawPed`, `gD2plDrawPed0`, `gDrawMiss` re-learn | `pedhacks_player_ped()` |
| "is player ragdolled / airborne" checks | `pedhacks_body_state()` |
| `D2plHoldtype` fields `aimIk,idleIk,twoHand,grip*,poseHook` | replaced by `idleClip, aimCenter, aimUp, aimDown, fireKick, reload` + keep `torsoLimit, headLimit, pitchLimit, allowBackpedal` |

d2pl per-frame hook sketch: on weapon change -> `aim_end(old)`, `aim_begin(new set)`, `layer_play(UPPER, idleClip, LOOP, 6)`; each frame while aiming -> `aim_update(yaw, pitch, weight)`; on shot -> `kick`; reload -> `layer_play(UPPER, reload, 0, 4)` and finish when `playing == 0`.

## 8. Integration with the viewmodel thread (`d2pl_viewmodel.c`, being built in parallel)

Current coupling (from `d2pl_viewmodel.h/.c`): `D2plOnViewModel` is a `PED_SKELETON` phase-1 handler; the gun frame is built from RHAND and RELBOW joint positions (`BuildFrame(hand, elbow)`: forward = hand - elbow, up = world up pulled square); recoil arrives as `D2plViewModelSet(model, recoil 0..4096, drawPed)` and drives slide kick + muzzle flash.
Integration points (none require edits to this plan's code; they are contracts):
1. **Hand source**: keep reading `jointPos[JER_LIMB_RHAND]`/`RELBOW` in phase 1 - layers change rotations in `PED_POSE`, which run *before* the skeleton, so the viewmodel automatically follows the animated hand. Later swap to `pedhacks_bone_world` for the player/draw ped lookup only (optional).
2. **Grip/roll in the animation**: clips may twist the wrist (RHAND rotation); `BuildFrame` derives up from world up, so it ignores wrist roll. Option for the model thread: use RHAND's full bone matrix as the frame (a `pedhacks_bone_frame(ped, limb, m3)` query, same cache, phase 1) so authored hand roll moves the gun. Add only when a clip needs it.
3. **Recoil**: `D2plViewModelSet`'s `recoil` stays the visual kick; the body kick is the additive clip. Fire both from the same shot event; they decay independently (clip curve vs `D2PL_RECOIL_DECAY`).
4. **Per-weapon grip origin**: the viewmodel `D2PL_VM_TUNE_*` stays per weapon model; animation is per holdtype. Two weapons on one holdtype differ only in grip offset (tune), never in clips. A new weapon model needs: model + grip tune + holdtype id. Zero animation work.
5. **Left hand (rifle)**: the gun is plotted from the right hand; the support hand comes from the aim clip. Mismatch shows as the left hand off the fore-grip; the fix is a per-weapon `foreGrip` point exposed to a later IK-lite step (phase 5), not a per-weapon clip.
6. **Draw/holster**: viewmodel `model` switches immediately; the UPPER carry clip fades in over 6 ticks. If it looks like the gun pops, delay the viewmodel by the blend ticks (a `D2plViewModelSet` argument, not a pedhacks change).
7. **Reload**: reload clip length (frames) is the authority for the reload timer; weapon code reads `pedhacks_layer_playing` end rather than a hard-coded duration once the clip exists (until then the existing timer stays).
8. **Draw-ped**: `D2plViewModelSet(..., drawPed)` gets `pedhacks_player_ped()` once that exists.

## 9. Phases (each leaves the game working; old IK stays default until 5)

| # | Deliverable | Touches | Done when |
|---|---|---|---|
| 1 | `PhPed`, slots, masks table, loader fields (`mode/mask/q/have`), mixer with override-only, per-ped state, save/restore, existing `anim_play` rerouted to FULL; `PedhacksAimSet`-less. Companion: layer picker + stack readout in `_status.json` | `anim/anim.c` (split into `layers.c`), `tools/anim_companion.py` | Existing clips behave exactly as before; `pistol_idle` plays on UPPER while walking, legs keep stock walk |
| 2 | Additive (`dq` precompute, `ref`, `pedhacks_kick`, 3 kick slots), `export_clip.py --additive --ref`, quat<->engine triple port with a test against `rig_alignment`/`test_parity` data | `layers.c`, `tools/blender/*` | `pistol_fire_kick` kick visible from the companion `kick` command, decays to zero, no drift after 1000 kicks |
| 3 | Aim layer (pitch blend + yaw distribution), `pedhacks_player_ped/bone_world/body_state`, non-player ped slots | `layers.c`, `anim.h`, SDK header | Companion "aim test" slider sweeps pitch/yaw on the player ped, arm stays on clip poses, no ragdoll fight; this unblocks d2pl step 4 |
| 4 | d2pl switch `D2PL_POSE_IK=3` (separate thread), events + activity table | `d2pl_*` | A/B vs old IK per the migration plan section 7 step 5 checklist |
| 5 | Delete old IK, hold-type table to clip names, melee clips, reload/equip clips, semi-ragdoll mask, IK-lite only if arm-on-ray error is visible | | `d2pl_pose.c` a few dozen lines |

Rough size: phase 1 ~400 lines C, 2 ~250, 3 ~300, plus Python glue. No new files outside `anim/` and `tools/`.

## 10. Risks / open points specific to this plan

* **`pvRotation` is the shared motion buffer**: layers on NPC peds sharing a skeleton buffer with the player (same model type) will leak between peds unless save/restore is per-draw and the mixer runs inside the same `PED_POSE` call as that ped's bake. Confirm in `ped-animation.md` before phase 1; if buffers are shared per type, non-player layers must restore at the *end* of that ped's draw (needs a post-draw hook or a re-restore at the next `PED_POSE` for any ped).
* **Decomposition accuracy**: engine rotations are shorts (4096/turn); round-trip through quats loses <1 unit; fine, but untouched bones (no layer data) must keep their exact stock values (skip, do not round-trip).
* **Pose approximation**: three-pose pitch blend is not exact aim; accepted until phase 3 is judged in game.
* **Untested in game**: everything above, as is the current clip player.
* **Open**: where `PH_BODY_AIRBORNE` comes from (pedhacks jump hook vs a ped flag read from the engine); whether `_status.json` should list all peds or only the player (suggest player only).
