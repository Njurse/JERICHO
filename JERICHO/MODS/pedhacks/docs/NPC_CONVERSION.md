# Converting ambient pedestrians into pedhacks-compatible NPCs

Research and plan only. No code was changed and nothing was built or run for this document.
Goal: ambient (stock) pedestrians should be able to ragdoll and take custom behaviour, the way the
player's ped and `jer_npc` test peds already can.

Status marks: **(verified)** = read from the code in this repo. **(estimate)** = my arithmetic or
judgement, not measured. **(unverified)** = assumption, needs a test in game.
Written against `jer/ped-ragdoll` (78bd9d6a). Related docs: `RAGDOLL_SYSTEM.md`, `ANIM_LAYERS_IMPL.md`,
`ANIM_CLIPS.md`, `src_rebuild/Game/C/JERICHO/docs/ped-animation.md`, `JERICHO/d2pl/PEDHACKS_MIGRATION_PLAN.md`,
`JERICHO/MODS/mp/docs/PEDESTRIAN-AUTHORING.md`.

---

## 0. Short answer

* A stock ambient pedestrian is **not a skeleton ped at all**. It is a flat sprite figure (15 billboard quads
  driven by position-only animation data) plus one shared 3D head. The ragdoll, the layered animation system and the
  pose hooks all work on the 23-bone **Tanner skeleton**, which ambient peds do not have and have no models for.
* So "converting" an ambient ped means giving it a Tanner-skeleton body at draw time, a clip it can play on that
  skeleton, and an entry in the module-owned ped set so the hooks fire for it. The AI can stay stock.
* The cheap and reversible way is **lazy promotion**: keep every ped a sprite, and swap the nearest few (or any ped
  that is about to be hit) to a skeleton draw on the fly. Do not convert all 28.
* The expensive parts are not the per-ped memory (small) but: (1) the ragdoll is a **single global body** today,
  (2) the engine bone-matrix override is **single-ped**, (3) there are **no civilian 3D bodies or rotation clips** in
  the game data, so the look and the walk/dodge animation have to come from Tanner assets or new art.
* Rough size: a playable MVP (nearby civs promote, ragdoll on car hit / physgun / shot, AI resumes after) is
  about **2 to 3 weeks of focused work**. Full (new civilian models, clip set, behaviour layer) is **5 to 8 weeks**,
  most of the extra being art. Details in section 9.

---

## 1. How stock pedestrians are represented and drawn (verified)

### 1.1 Pool and caps

| Thing | Value | Where |
|---|---|---|
| `pedestrians[]` pool | `MAX_PEDESTRIANS` = **28** | `dr2limits.h:120`, `pedest.c:119` |
| Ambient / placed ped cap | `MAX_PLACED_PEDS` = **15** (`num_pedestrians >= 15` blocks spawns) | `pedest.c:1042`, `:2089` |
| Seated (cafe) ped cap | `MAX_SEATED_PEDS` = 20 | `pedest.c:2929` |
| Lists | `pUsedPeds` / `pFreePeds`, doubly linked | `pedest.c:121` |
| Motion lumps | `MAX_MOTION_CAPTURE` = 24, 14 loaded in the last log | `ragdoll` doc D.1 |

So the pool of 28 is shared by the player(s), module-spawned peds and ambient civilians; ambient spawning stops at
15 placed peds. The practical ceiling for "ambient peds that could be promoted" is therefore **15 (plus up to 13 other
slots)**, not 28. Ambient peds spawn on pavement 1536 to 1664 units from the player and are pinged out beyond about
20496 units (`PingOutPed`).

### 1.2 The `PEDESTRIAN` struct

`dr2types.h:957`: about 100 bytes **(estimate)**: list links, two state function pointers (`fpRestState`,
`fpAgitatedState`), `padId`, `pedType`, `position`, `dir`, `velocity`, `target`, `flags`, head fields, `frame1` (a `char`),
`motion` (pointer to the current lump), `speed`, `type` (a `PED_ACTION_*`), `pallet`, `pedEntry`. Nothing in it is
sprite or skeleton specific: the same struct drives both draw paths. That is the good news.

`pedType`: `TANNER_MODEL` 0, `OTHER_MODEL` 1, `OTHER_SPRITE` 2, `CIVILIAN` 3 (`dr2types.h:945`).

### 1.3 Draw dispatch (`DrawAllPedestrians`, `pedest.c:1094`)

For each ped in `pUsedPeds` that passes `PositionVisible` and `FrustrumCheck`:

| `pedType` | Draw function | Result |
|---|---|---|
| `TANNER_MODEL` | `DrawTanner` | skeleton, 3D polygon models |
| `OTHER_MODEL` | `DrawCharacter` | same skeleton path (mp's custom character, JMPPED entries) |
| `OTHER_SPRITE` | `DrawCharacter` | sprite-ish variant |
| `CIVILIAN` | **`DrawCiv`** | **sprites** |

### 1.4 What a civilian actually is (`DrawCiv`, `motion_c.c:2082`)

* `ped->motion` points at a **civilian-layout lump**: 30 `SVECTOR` per frame = 240 bytes/frame, i.e. 15 bones x 2
  end points, as **positions, not rotations**. Walk/run lumps are 31 frames (`AnimatePed` uses 31 frames for
  types 8 to 10, 16 for everything else); frames are interpolated at odd `frame1`.
* Projection: the 30 points are rotated by the ped's yaw and projected with GTE `rtpt`, three at a time.
* Each of the 15 bone pairs is drawn as one **billboard quad** (`DrawBodySprite`): width from `MainPed[bone].cWidth`
  (+3, or +8 if `flags & 0x4000` heavy, -3 if `flags & 0x8000` small), CLUT from `pallet`, texture from `MainPed[bone].ptd`.
  `pallet` is two nibbles: body palette and head palette, both rolled 0 to 4 at spawn (`pedest.c` ping-in).
* The **head is the one 3D part**: `DoCivHead` draws `gPed1HeadModelPtr` (a single shared model) at the head joint
  when the ped is closer than `switch_detail_distance / 2` (distance 10000 by default, `camera.c:602`). Beyond
  `switch_detail_distance` the ped is not drawn at all (`DrawCiv` returns).
* Shadow is a `RoundShadow` blob, not a projected shadow.
* Stock lumps used: `CIVWALK` 8, `CIVRUN` 9, `JUMP` 10 (the dodge leap), `CIVSIT` 11, `COPSTAND` 12, `COPCROUCH` 13,
  `TALK` 14, `STOPPING` 15. Sizes seen: 3840 bytes (31 frames) and 240 bytes (1 frame).

### 1.5 Stock AI (`ControlPedestrians`, `pedest.c:1156`)

Runs **only for `pedType == CIVILIAN`**, once per logic tick:

1. `CalculatePedestrianInterest`, then the state function (`fpAgitatedState` if set, else `fpRestState`). Civilians use
   `CivPedWalk` (follows pavement via `IsPavement`, turns at edges, `SetupCivPedWalk`), `CivPedDoNothing`, `CivPedSit`,
   `CivPedJump`, `CopStand`, `CivGetIn`.
2. `CheckForCar`: if the ped is inside any player-car collision box (or an explosion box, or the on-foot player's
   box) it calls `SetupCivJump`, which switches it to `PED_ACTION_JUMP` and makes it **leap away**. There is **no
   ped-gets-hit path**. A civilian never reacts to a car by being hit, it dodges first.
3. Cleanup: `PingOutPed(ped) || (flags & 1)` -> `DestroyPedestrian`. This is the only place ambient peds are removed.

`AnimatePed` (`pedest.c:1223`) integrates position from `speed` and `dir`, advances `frame1`, and fires
`JER_EVENT_PED_MOVE` **only for the player ped or a `jer_npc_owned` ped**.

Related existing JERICHO code: `jer_npc_nearest` already finds civilians (it only skips players and unowned
`TANNER_MODEL` peds), and the health table (`jer_npc_health`, 64 slots) tracks ambient peds lazily. So a shot or a
physgun grab can already **target** a civilian. What it cannot do is pose one.

---

## 2. How pedhacks skeleton peds work (verified)

### 2.1 Draw path (`DrawTanner` / `DrawCharacter`, `motion_c.c:2372`, `:2429`)

1. `SetSkelModelPointersForEntry(pedType, pedEntry)`: binds a model to each bone (Tanner's resident models, or a JMPPED entry).
2. `SetupTannerSkeleton(ped)`: reads `ped->motion` as a **rotation lump**: 14-byte header, 22 bind offsets, then per
   frame: root position + root rotation + 22 bone rotations (146 + 144 x frames bytes). Fills the global `Skel[]`.
3. `JerPedPoseHook`: fires `JER_EVENT_PED_POSE` **only if `padId >= 0` or `jer_npc_owned(ped)`**. This is where
   pedhacks anim clips and (planned) layers write rotations. It first copies the rotations into a private buffer so the
   shared lump cannot be corrupted.
4. `newRotateBones`: accumulates the matrix chain (applying the module bone-matrix override if set), and **transforms
   every vertex of every bone model in place** through the GTE.
5. `newShowTanner`: accumulates joint positions, fires `JER_EVENT_PED_SKELETON` (phases 0/1, also for the shadow
   pass), then plots each bone model with shading.
6. A projected `TannerShadow` is drawn for padId 0 peds only.

All of `Skel[]`, `vTannerList`, the model vertex arrays and the `gJerAnimMat` / `gJerPose*` caches are **globals reused
by every ped drawn in sequence**. That is fine because draws are sequential, but it means state that must survive
between draws has to be copied out per ped.

### 2.2 Ownership gate

`jer_npc_owned()` (`jer_npc.c:96`): a 32-entry pointer table plus a liveness walk of `pUsedPeds`. The hooks (`PED_POSE`,
`PED_SKELETON`, `PED_MOVE`) and therefore **everything pedhacks does** only fire for the player's ped or a ped in that
table. Ambient peds are deliberately never in it ("the engine never pays for ambient pedestrians").

### 2.3 What pedhacks has today

| System | State | Scales to many peds? |
|---|---|---|
| Ragdoll (`ragdoll.c`, 4327 lines) | Verlet points + constraints for 22 joints, 12 solver iterations, car trimesh collision, blood, sound. **One global body**: `sState`, `sPed`, `sPuppet` and ~218 file statics. `ragdoll_puppet_start(ped, vel)` already ragdolls a `jer_npc` owned ped (used by d2pl physgun and the test ped), but is **refused while another body is active**. | No, one body |
| Bone-matrix override | `jer_anim_set_bone_matrix(ped, limb, m)` in `motion_c.c`: **one ped slot** (`gJerBoneMatPed`); setting it for another ped clears the first. `gJerAnimMat` (stock animated matrices) is also single-ped | No, one ped |
| Anim clips | `anim/anim.c`: one clip playing, on the player ped | No, player only |
| Layers (`ANIM_LAYERS_IMPL.md`) | **Plan only**, not written. Sized for `PH_MAX_PEDS = 8`, slot 0 = player | Designed for 8 |
| Puppets via jer_npc | Tanner-model peds spawned by a module walk with `jer_npc_tick`, take pose hooks and can ragdoll one at a time | Works, proven by d2pl test ped |

---

## 3. What "conversion" means: the gap, piece by piece

| # | Piece | Stock civ | Needed | Difficulty |
|---|---|---|---|---|
| A | Draw path | `DrawCiv` sprites | skeleton draw (`DrawCharacter`) for chosen peds | Small engine change |
| B | Hooks fire | never (not owned) | add to the owned set | Small, but see 6.4 |
| C | Skeleton + models | none (sprites, one head) | Tanner models, or new JMPPED entries | Art + moderate tooling |
| D | Animation data | position lumps (8/9/10/11) | rotation clips on the Tanner skeleton | Medium, needs authoring |
| E | Ragdoll | one global body | N bodies | **Largest code task** |
| F | Bone override | single ped | per-ped table | Small engine change |
| G | AI | stock state functions, dodge | suspend/resume around ragdoll, hit instead of dodge, new reactions | Medium |
| H | Lifecycle | engine pings out and destroys | notify modules, keep ragdolled peds alive or clean up | Small, easy to get wrong |

### 3.1 A. Draw path swap

Do **not** change `pedType`. `ControlPedestrians`, `PingOutPed`, `DestroyPedestrian`, spawn counting and the civ-only
branches in `AnimatePed` (the -60 / -130 height flag, the `player[padId]` write skip) all key on `CIVILIAN`. Changing
it orphans the ped from the ambient system and makes the module responsible for driving, counting and despawning it.

Instead: add one predicate `jer_ped_skeletal(ped)` and in `DrawAllPedestrians`, send a `CIVILIAN` ped for which it is
true to `DrawCharacter` (which already has an `else if (pPed->pedType == CIVILIAN)` round-shadow branch, so the
engine already anticipates a civilian going through it). Notes:

* `DrawCharacter` binds models with `SetSkelModelPointersForEntry(pPed->pedType, pPed->pedEntry)`. For a civilian this
  must be told to use the Tanner set or a chosen JMPPED entry; today it would receive `CIVILIAN`.
* Its player-shadow condition `(pUsedPeds->pNext == NULL && pedType == TANNER_MODEL)` will not trigger for civilians,
  so they keep the round shadow. Acceptable; a projected shadow is optional later.
* Civilians keep `padId = 0` by default from `memset`? **(unverified)** `CreatePedestrian` zeroes the struct, so
  `padId` would be 0 and `DrawTanner`'s "shadow any padId 0 ped" and `JerPedPoseHook`'s `padId >= 0` gate would treat a
  civilian as a player. The player/module gates must be checked against this, the same trap `jer_npc.c` documents for
  stand-ins ("padId MUST stay negative"). Set `padId = -1` on promotion and restore on demotion.

### 3.2 B. Hook gating

Today ownership is a pointer table plus an O(n) liveness walk, called several times per ped per frame. Promotion could
reuse it (`jer_npc_own_add` via a new `jer_npc_adopt(ped)` / `jer_npc_release(ped)` pair), but 32 entries total and the
linear scan do not suit up to 15 to 28 peds. Prefer a flag bit or a small hash keyed by the ped pointer, set by the
promotion call and cleared by a `DestroyPedestrian` hook (see 3.8). **Not** a new bit in `PEDESTRIAN.flags`: stock
code uses 1, 2, 4, 8, 0x10, 0x2000, 0x4000, 0x8000 and reads `(flags >> 15) & 0xFF` as a shift, so the space is tighter
than it looks.

### 3.3 C. Skeleton and models

The game data contains **no 3D civilian body**. Options, cheapest first:

1. **Tanner body for every promoted civ**, recoloured with `jer_ped_palette` (`PED_DRAW` event; recolours the outfit
   rows and keeps skin; cached per team colour, 32 colours = 64 CLUT rows per level, there is room for about 336). Zero art.
   Everyone has Tanner's shape and face. Mixed with stock sprites (which have 25 palette combos) the swap will be
   visible at the moment of promotion.
2. **JMPPED entries as civilian bodies.** The multi-entry archive (v5) holds up to `JER_PED_MAX_ENTRIES` = 8 entries,
   each with 14 model slots plus hips and its own texture pages, authored through `JERICHO/MODS/bake/tools/ped`
   (Blender -> `extract / import / bake`). Entry 0 and Tanner are already in use and mp takes slots for players, so
   realistically **3 to 5 civilian base bodies** (man, woman, heavy, kid, coat) times palette variants. The skeleton is
   shared, so only the mesh differs.
3. **Matching the stock look** (flat cut-out sprites, the stock 25 palette combos) is not possible with skeleton
   peds. The stock sprite art is textures sliced per bone, and the head is the one real model. This is a style decision for Jaret:
   promoted peds will look like polygon characters next to billboard ones.

Body proportions: skeletons come from the lump's bind data (`pvOrigPos`), global per clip. A child, a fat ped
(`flags & 0x4000`) or a small ped (`0x8000`) cannot vary proportions per ped without an engine change (scale the rest
offsets in `SetupTannerSkeleton` by a per-ped factor, and scale the posed verts to match). Cheap alternative: choose a
different JMPPED entry for them.

The old **civilian head** (v4 archive "experiment") is read-only legacy; the shared `gPed1HeadModelPtr` head could be
reused as the skeleton's HEAD model to keep the stock civilian face on a Tanner body, which would soften the visual
swap. **(unverified)**

### 3.4 D. Animation

Stock civ lumps hold positions and cannot drive a rotation skeleton. A promoted civ needs rotation data for at least:
walk, run (flee), idle/stand, dodge leap (stock `JUMP`), plus ragdoll get-up and hit reactions later. Sources, in order of effort:

1. **Map civ actions onto Tanner stock clips**: CIVWALK -> WALK (type 0, 16 frames), CIVRUN -> RUN (type 1, 17 frames),
   idle -> frame 0 of WALK or a held pose. `SetupPedMotionData(ped)` re-points `ped->motion` by `ped->type` on every
   state change, so the remap has to be done **at draw time in the skeletal path** (choose the lump by a map from
   civ type, and map `frame1` (0 to 30) to the clip's frame count), not by editing AI state. The engine's civ cadence
   is 31 frames per cycle vs 16 for Tanner, so foot-sliding is likely until speeds are matched **(unverified)**.
2. **pedhacks clips** (`anims/*.json`, per-frame rotations, now playable on any skeleton): author `civ_walk`, `civ_run`,
   `civ_idle`, `civ_dodge` in Blender with the existing rig tools. The player-only limitation goes away with the layers
   plan (`PhPed` per ped, `PH_MAX_PEDS` raised from 8 to at least 16).
3. Sit (11), cop stand/crouch (12/13), talk (14) are separate. **Out of scope for the first version**: promote only
   walking and running civilians and leave seated, cop and talking peds as sprites.

### 3.5 E. Ragdoll integration (the big one)

What exists: `ragdoll_puppet_start` / `ragdoll_puppet_tick` already ragdoll any owned ped, including car-hit
detection (`CheckCarHit(p, puppet=1)`), joint hold for the physgun, and a get-up. What blocks multiple NPCs:

1. **Single body state.** About 218 file statics in `ragdoll.c` (`sP`, `sQ`, `sOff`, `sLen`, `sAcap`, `sDcap`, `sFcap`,
   `sInvMass`, state machine, settle counters, blood bookkeeping, `sPuppet`, `sPed`, `sMovePed`...). They need to
   move into a `RagBody` struct with a small array (N = 4 to start), leaving shared things global: settings/menu,
   car gather cache (`sBoxes`, `sCarPrev*`, the car mesh cache `sMesh`), sounds, blood pools. This is a mechanical but
   large and risky refactor of a 4.3k line file that is currently the player's only ragdoll, so the player's
   behaviour must not regress. Everything that reads "the" body (overlay, PED_INPUT masking, the camera follow for
   the player) must stay keyed to body 0 = player.
2. **Engine override.** Make `gJerBoneMat[]` and `gJerAnimMat[]` per-ped (array of N slots keyed by ped), or capture/apply
   them inside one draw per ped. `jer_anim_set_bone_matrix(ped, ...)` already takes the ped, so the API stays; the
   implementation in `motion_c.c` changes.
3. **Hooks.** The capture flow (`WANT_OFFSETS` in `PED_POSE`, `WANT_CAPTURE` in `PED_SKELETON` phase 1) relies on seeing the
   ped's own draw. Promoted peds get this through 3.1/3.2. Every hook handler must key on the event's `ped`, never on
   a cached "the ragdoll ped".
4. **Entry.** Car hit: replace the stock dodge (`SetupCivJump`) by a module decision: if a car is fast and close
   enough, ragdoll instead of leaping. The module already has the test (`CheckCarHit`); needing a hook before
   `CheckForCar` in `ControlPedestrians` (see 4). Other entries: physgun grab/throw (already goes through
   `ragdoll_puppet_start`), gunshot damage (d2pl health), explosions (`bAvoidBomb`), melee.
5. **AI suspension.** While ragdolled the ambient system keeps calling the ped's state function every tick. The
   puppet code zeroes `speed` each tick, but `CivPedWalk` also moves `dir`, may call `SetupCivJump`, and `CheckForCar`
   may re-trigger. Swap `fpRestState` / `fpAgitatedState` for a no-op during the ragdoll (what `jer_npc_park` does)
   and **save and restore them**, plus `type`, `flags` and `frame1`. After get-up: set `type` back to CIVWALK, clear
   `flags & 0x10` so `SetupCivPedWalk` re-picks a route, and place the ped at the pelvis (check the pelvis is on
   pavement or it walks off an edge; `CivPedWalk` turns it back).
6. **Pelvis to ped position.** For the player the invisible ped follows the pelvis. For puppets, check the ped
   struct is kept under the pelvis, otherwise `PingOutPed` and `IsPavement` are evaluated at the pre-hit spot. **(unverified)**
7. **Settle, lie, despawn.** Decide stay-down vs get-up per ped (health from `jer_npc_health`). A ragdolled civilian
   far from the player is pinged out by the engine: either mark it "do not ping out while ragdolled" (a check in
   `ControlPedestrians`) or handle the destroy hook cleanly (3.8).

### 3.6 F. Engine override table

Small: turn `gJerBoneMatOn[NUM_BONES]`, `gJerBoneMat[]`, `gJerAnimMat[]` and the two single-ped pointers into an array of
N slots (N = ragdoll body count); `newRotateBones` looks the slot up by `pDrawingPed`. About 60 lines in `motion_c.c`
**(estimate)**, plus `jer_anim.h` doc changes (both copies of the header, they must stay identical).

### 3.7 G. AI and behaviour hooks

Today there is **no event in the ambient AI path**. A module can only react indirectly (poll `pUsedPeds`, or write the
state function pointers and `speed` from outside). Recommended new surface, all small and in the engine:

| Hook | Where | Purpose |
|---|---|---|
| `JER_EVENT_CIV_THINK` (ped, out: handled) | `ControlPedestrians`, before the state function and before `CheckForCar` | replace or veto the stock state for this tick: ragdoll instead of dodge, flee, cower, follow |
| `JER_EVENT_CIV_SPAWN` / `CIV_DESTROY` | `CreatePedestrian` / `DestroyPedestrian` | lifecycle: promotion bookkeeping, free ragdoll/layers slot, no dangling pointers |
| `jer_ped_promote(ped)` / `jer_ped_demote(ped)` | new `jer_npc.c` calls | switch the draw path, set `padId`, add to the hook gate, restore on demotion |
| `jer_npc_set_state(ped, fn)` / save and restore | `jer_npc.c` | AI suspension in 3.5 (5) |

Behaviour layer (module-side, in pedhacks or a new small module): a table per promoted ped
`{mode, timer, threat position, saved stock state}`, with modes `STOCK`, `FLEE`, `COWER`, `RAGDOLL`, `GETTING_UP`,
`DEAD`. Inputs: gunshot (`D2plPanicShot` already exists for cars, `d2pl_panic.c`), car approaching, physgun, explosion
(`bAvoidBomb`), player on foot waving a weapon. Movement through the existing `jer_npc_move_to` / `jer_npc_set_speed` / `jer_npc_tick`
(these exist). **Pavement:** `CivPedWalk` keeps civilians on pavement with `IsPavement`; custom movement does not, so fleeing
peds will run into the road unless the behaviour calls `IsPavement` itself. And **cars do not see peds**, only the player-ped
override `gJerCivIgnorePed` exists (the civ AI treats the player ped as an obstacle; ambient peds are not). A ragdolled civilian lying in a lane is driven over.

### 3.8 H. Lifecycle

* `DestroyPedestrian` is called from the ambient cleanup, `jer_npc` spawn eviction (`jer_npc.c:213`, `:262`) and mission/cutscene code.
  Every module cache keyed by ped pointer (ragdoll bodies, layers, owned set, behaviour table, palette) goes stale
  silently. The existing `jer_npc_owned` guards by walking `pUsedPeds`, which is O(n) per query. A `CIV_DESTROY` event removes
  that whole class of bug.
* Recycled slots: a pool of 28 means the same pointer will be reused soon, so a stale entry will match a different ped.

---

## 4. Per-ped cost at the 28-ped pool

### 4.1 Memory (estimate; none of this was measured)

| Item | Per ped | At 28 | At realistic cap |
|---|---|---|---|
| `PEDESTRIAN` struct (already allocated) | about 100 B | 2.8 KB | n/a, already paid |
| Promotion record + behaviour state | under 0.2 KB | 6 KB | |
| Layer state (`PhPed`: 4 layer slots + pose cache + saved rotations, per `ANIM_LAYERS_IMPL.md`) | about 0.7 KB | 20 KB | 16 slots = 11 KB |
| Ragdoll body (23 joints x ~7 `V3` arrays + 23 `M3` + cluster matrix + misc) | about 4 to 5 KB | 130 KB if every ped | **4 bodies = about 20 KB** |
| Override table (bone matrices, 23 x 18 B + flags) | about 0.5 KB | 14 KB | |
| Shared, once: models | tens of KB per body type | | 3 to 5 types |
| Shared, once: texture pages, CLUT rows | 1 to 2 pages per body type; 2 CLUT rows per team colour | | pages budget is 127, CLUT strip about 336 rows |
| Clips (quats/floats built at load in the layers plan) | shared, not per ped | | a few hundred KB at most |

**Memory is not the constraint.** Even all 28 as full ragdoll bodies is about 130 KB.

### 4.2 CPU (estimate; needs measuring, Phase 0)

* **Draw.** A sprite civ costs about 10 `rtpt`, 15 quads and one head model. A skeleton ped costs
  `SetSkelModelPointersForEntry` + `SetupTannerSkeleton` + 22 matrix multiplies + **every vertex of every bone model
  transformed** in `newRotateBones` **and** plotted again in `newShowTanner`, twice per ped when the shadow/PED_SKELETON
  passes are counted. That is likely **one to two orders of magnitude more per ped than a sprite** **(unverified)**, but PC-class
  hardware doing a PS1-scale mesh (a few hundred vertices) should absorb 8 to 15 on screen. Measure by spawning
  15 `jer_npc_spawn_model(0, ...)` peds and timing `DrawAllPedestrians`.
* **Ragdoll sim.** About 100 constraints x 12 iterations x 30 Hz per body plus car triangle push-out. Car contact
  (6 cars x several body points x trimesh queries) is the dominant term and is **shared** if the car gather is done once per
  tick (`sBoxes` cache is already per-tick). One body is cheap; the player's ragdoll plus 3 or 4 NPC bodies should be fine **(unverified)**.
* **Hook overhead.** `jer_npc_owned` is O(n) and is called repeatedly per ped per frame today; fine at 8 owned peds, replace before 28.
* **Animation mixer** (layers plan): about 23 bones x 4 layers per ped per tick, negligible.

### 4.3 Recommended budget

* Promote only peds within about 2500 units of the player **and** visible, hard cap **8**.
* Ragdoll bodies cap **4** (oldest settled one is demoted when a fifth starts). Settled bodies sleep: no solver iterations once
  `settled` (the existing counter), only the pose publish.
* Demote (back to sprite) when a ped goes beyond the promotion radius, is not ragdolled, and is not mid-action.
* The promote/demote swap is a visible pop between two art styles. If new civ models are made to match, this is a non-issue.

---

## 5. Phased plan with effort

Effort is focused implementation days **(estimate)**: code only, not including art or debugging time in game, which in
this project has historically doubled the figures for ragdoll-class work. Phases 1 to 3 are the MVP.

| Phase | Deliverable | Touches | Effort | Done when |
|---|---|---|---|---|
| **0. Measure and prove** | Debug command spawns N Tanner skeleton peds through the ambient path and times draw; one NPC puppet ragdoll; confirm the `padId` and ownership traps (3.1) | pedhacks debug only, no engine | 1 to 2 d | Frame cost per skeleton ped known; list of surprises |
| **1. Promotion path** | `jer_ped_promote/demote`, draw swap in `DrawAllPedestrians`, civ->Tanner clip remap and frame mapping, `padId` handling, flag-or-hash ownership, `CIV_SPAWN` / `CIV_DESTROY` hooks, nearest-N LOD with cap, Tanner body + palette variety | `pedest.c`, `motion_c.c`, `jer_npc.c`, `jer_events.h`, pedhacks | 4 to 6 d | Civilians near the player render as skeleton peds, walk and turn like stock, demote cleanly when far, no leaked pointers |
| **2. Multi-body ragdoll** | `RagBody[N]` refactor, per-ped override table in `motion_c.c`, puppet start/tick per ped, AI suspend/resume, get-up/stay-down, pelvis to ped position, cleanup on destroy | `ragdoll.c`, `ragdoll.h`, `motion_c.c`, `jer_anim.h` x2 | 6 to 9 d | Player + 3 NPC bodies ragdoll at once, player ragdoll unchanged (regression-checked), NPC stands up and resumes walking |
| **3. Triggers and first behaviours** | `CIV_THINK` hook, car hit instead of dodge (with menu toggle), physgun/shot/explosion entries, flee and cower states using stock movement + pavement checks, link to d2pl health and `D2plPanicShot` | engine hook, pedhacks, d2pl glue (separate thread) | 4 to 6 d | Hit a civ with a car and it ragdolls; shoot near them and they run; they recover |
| **4. Animation set** | Layers phase 1 for non-player peds (`PH_MAX_PEDS` 16+, per-ped save/restore); civ clips (idle, walk, run, dodge, hit reactions, get-up); stock-lump remap replaced by clips | `anim/layers.c`, Blender, clips | 4 to 6 d code + art time | Civilians use authored walk/run, not Tanner's |
| **5. Civilian bodies** | 3 to 5 JMPPED base bodies + head reuse; per-ped proportion scale if wanted | bake/tools/ped, Blender, `SetupTannerSkeleton` | art 5 to 15 d, code 1 to 2 d | Promoted civ no longer reads as Tanner |
| **6. Hardening** | Perf pass, replay/MP behaviour, sit/cop/talk peds, projected shadows, diagnostics, docs | all | 3 to 5 d | Soak test with 15 peds, 4 bodies, driving through a crowd |

Totals **(estimate)**: MVP (0 to 3) about **15 to 23 focused days, i.e. 2 to 3 weeks**; with phases 4 to 6, **5 to 8 weeks**,
dominated by art and tuning. Phase 2 is the critical path and should not start before Phase 0's measurements.

### Cheaper variants if the full plan is too much

* **"Ragdoll on hit only" (about 8 to 12 d):** keep civilians as sprites. At the moment of a hit/shot, promote that
  one ped (skeleton draw, Tanner body + palette), start the single existing puppet ragdoll, and replace it with a
  sprite again after it stands. No multi-body refactor (one at a time), at the cost of a visible pop and at most one
  ragdolled NPC. This reuses phases 0 and 1 and an AI suspend/resume from phase 2, and is a good first milestone.
* **Behaviour without ragdoll (about 4 to 6 d):** only `CIV_THINK` + flee/cower on the stock sprite path. No skeleton at all.

---

## 6. Risks

1. **Look.** Polygon characters beside billboard sprites. Mitigation: promote near only, reuse the stock head, author
   matching civilian bodies (Phase 5), or accept a deliberate "stylised near peds" look.
2. **`padId` / ownership traps.** A zeroed civilian has `padId = 0`; several engine paths read that as "a player"
   (`DrawTanner` shadow, `JerPedPoseHook`, `player[ABS(padId)].pos` writes in `AnimatePed`). A promotion that forgets `padId = -1`
   can overwrite the local player's position or pose the wrong ped.
3. **Stale pointers.** 28-slot pool, `DestroyPedestrian` from several places, and about five module-side caches keyed by pointer. This is the likeliest source of intermittent crashes.
4. **Ragdoll refactor regressions.** `ragdoll.c` is 4.3k lines and the player's ragdoll, bail-out, physgun and car hit all pass through
   the same statics. Needs a written regression checklist (toggle, car hit, bail-out, get-up, F10 overlay) before and after.
5. **Single-ped engine globals.** Bone override, `gJerAnimMat`, `gJerPose*` and `Skel[]` rely on sequential draws. Any
   code that holds them across two peds (the shadow pass, a second draw of the same ped) reads the wrong ped.
6. **No wall/building collision** in the ragdoll (only ground and car hulls): an NPC thrown at a wall passes through it, and
   NPCs stand a good chance of being hit near buildings. Visible with crowds on pavement.
7. **Cars ignore peds.** Civilian traffic does not brake for ragdolled or standing NPCs (only the player-ped override exists), so bodies are driven over. Partially acceptable (it is "traffic"), but may need `gJerCivIgnorePed`-style handling for NPCs.
8. **Gameplay change.** Stock civilians always dodge; letting them be hit changes how Driver 2 feels and may interact with felony/cop logic
   (`NoteFelony` is triggered inside `SetupCivJump` for the player's car). If civ hits should count, call it explicitly.
9. **Replay / multiplayer.** Ambient peds are local and not synchronised; replays record placed peds, not their skeleton
   state **(unverified)**. Ragdolls will diverge between clients and replays. Declare NPC ragdolls local-only and non-recorded.
10. **Untested foundations.** The layers plan and clip player are unbuilt or untested in game; NPC puppets have only
    been run as a single d2pl test ped. Treat Phase 0 as a real go/no-go.
11. **Frame mapping.** `frame1` is a `char` (max 127), civ cycles are 31 frames, Tanner's are 16/17: wrong mapping gives foot sliding or a visible hitch at the loop point.
12. **Seated / cop / talking peds** use different lumps and states (types 11 to 15). Left as sprites; they will look inconsistent next to promoted peds.

---

## 7. Open decisions for Jaret

1. **Look:** Tanner-shaped recoloured bodies as a first step (zero art), or wait for 3 to 5 authored civilian bodies?
2. **Scope of "converted":** promote near peds on the fly (recommended), or only on hit/shot (cheapest), or all ambient peds all the time (not recommended: draw cost, art mismatch at range)?
3. **Should cars now hit civilians** (and count as felonies), or is ragdoll only triggered by the player's tools (physgun, guns, bail-out cars)?
4. **How many simultaneous NPC ragdolls** are wanted (this sets the size of the refactor and the CPU budget; the doc assumes 4)?

## 8. What I verified vs did not

Verified by reading code: pool sizes and caps, `PEDESTRIAN`, `DrawAllPedestrians`/`DrawCiv`/`DrawTanner`/`DrawCharacter`,
`ControlPedestrians`, `SetupCivJump`/`CheckForCar`, `AnimatePed`, `JerPedPoseHook` and ownership gate, `jer_npc.c`
(spawn, nearest, tick, owned table), `ragdoll_puppet_*`, the single-ped bone override in `motion_c.c`, the JMPPED entry
cap and archive layout, the pedhacks layers plan.
Not done: no build, no run, no profiling, no in-game check of any claim marked **(estimate)** or **(unverified)**.
Specifically still to measure: skeleton ped draw time, ragdoll step time, whether a civilian `padId` really is 0 at
promotion, and where the engine reads the Tanner/civ model tables for `pedType == CIVILIAN`.
