> **Asset request list: see `JERICHO/d2pl/ASSET_REQUESTS.md`** (current names, paths, export settings, what is wired). This file is the format/tooling reference.

# Anim clips (pedhacks/anim)

A clip is a JSON file of per-frame bone rotations. The game plays it on the player ped by
overwriting the stock animation's rotations at draw time (`JER_EVENT_PED_POSE`), blended in
and out. No lump packing, no level changes. The ragdoll always wins: starting it stops a clip.

Files: `anim/anim.c` (player, dumper, menu, mailbox), `tools/anim_companion.py` (window),
`tools/dump_stock_offline.py`, `tools/blender/` (rig + import/export). Clips live in
`JERICHO/MODS/pedhacks/anims/*.json`; dumped stock clips in `anims/_stock/`, rig in `anims/_rig/`.
Verified = checked against the code or run; **untested in game** = built but I have not seen it play.

## 0. Hold poses (d2pl idle clips, round 27)

`anim_hold_pose(skel, name, mirror, weight)` (`anim/anim.c`, declared in `anim.h`; `anim_clip_exists(name)` beside it)
applies a clip's **first frame** as a pose from inside `PED_POSE`, without the clip player. Rules:
* bones **1-12 only** (LOWERBACK..RFINGERS); ROOT, hips, legs and JOINT are never written, so stock locomotion shows through;
* `null` and all-zero rows are "not keyed" and skipped (an all-zero row is what an export of an unposed bone looks like);
* `mirror=1` writes left-side keys to the right bone and right-side keys to the left (table `kMirror`), arms only (bones 5-12),
  x kept, y and z **negated** (a reflection across the body; negating all three twisted one hand the wrong way); if a mirrored
  arm looks wrong, author a `dualwield_idle` clip instead (it takes priority);
* `weight` 0..1 blends from the current rotation (angle lerp).
It is the seed of the layer system (`ANIM_LAYERS_IMPL.md` phase 0): one fixed mask (bones 1-12), no fade, no stack. d2pl calls it
for `<holdtype>_idle` while a weapon is out and not aiming (see `d2pl/HOLDTYPES.md`).

## 1. Clip schema (30 fps)

```json
{ "name": "bailout", "fps": 30, "loop": 0, "units": "engine",
  "frames": [ { "root": [0, 4, 0],
                "rot": [[rx,ry,rz], ... 23 triples, in bone order ...] } ] }
```
* `rot`: array of 23 triples **or** an object `{"LHIP": [rx,ry,rz], ...}` (missing bones = 0).
  A `null` triple (array form) means "leave the stock rotation of that bone" (partial clips).
* Bone order: ROOT, LOWERBACK, JOINT_1, NECK, HEAD, LSHOULDER, LELBOW, LHAND, LFINGERS,
  RSHOULDER, RELBOW, RHAND, RFINGERS, HIPS, LHIP, LKNEE, LFOOT, LTOE, RHIP, RKNEE, RFOOT, RTOE, JOINT.
* `units`: `"engine"` (default; 4096 = one turn, the same numbers the stock lumps hold) or `"deg"`.
* `root`: `[x, y, z]` engine units, optional. **Only root Y is applied** (relative to the stock
  frame's root Y, scaled by the blend); x/z are stored and round-trip but ignored in game.
* `fps` other than 30 is resampled by time. `loop` is a hint; the menu/companion loop setting wins.
* Extra keys (`bones`, `bind`, `source`) are ignored by the game.

## 2. Conventions (verified from `motion_c.c`, `LIBGTE.C`)

* Rotation of bone *i* turns bone *i*'s **children** (and the mesh part drawn on them): the matrix chain is
  `F_i = F_parent(i) * S_i`, `S_i = Rz(rz) * Ry(ry) * Rx(-rx)` (note **x is negated**), angle = value/4096 turn.
* A child joint sits at `pos_parent_route + F_parent * offset`, offset = bind(child) - bind(parent).
* Engine draw space is +Y **down**; motion/bind data is +Y up. Blender copy = (x, z, -y).
* Quirk kept on purpose: HIPS' position hangs off LOWERBACK (draw route) while its rotation frame comes from ROOT.
* Stock clips: 14 lumps in the level, indexed by ped action type (0 WALK, 1 RUN, 2 BACK, 3 GETINCAR,
  4 GETOUTCAR, 5 TIME, 6 PRESSBUTTON, 7 SIT; 8-13 are civilian/cop layouts, not dumped as frames).
  Tanner lump = 146 + 144 x frames bytes (root pos at +146, 23 rotations at +152).

## 3. In game

| Key (numpad) | Action |
|---|---|
| `+` / `-` | select next / previous clip |
| `Enter` | play selected / stop (blends out) |
| `*` | reload clips from disk (hot reload; keeps selection by name) |
| `/` | dump every loaded stock lump to `anims/_stock/clip_NN.json`, then reload |

Pause menu: Ragdoll -> **Anim clips**: Clip (left/right selects), Play/Stop, Loop, Speed (25-300%),
Reload, Dump stock clips. Loop and speed persist (`pedhacks` ini: `anim_loop`, `anim_speed_pct`).
Log lines: `[pedhacks/anim] clip loaded: ...`, `playing '<name>' ...`, `stopped '<name>' (<why>)`,
`companion command: <cmd>`. Blend: 6 ticks in, 8 ticks out. The F10 bone overlay shows the played pose.
Stock clips (`stock_00_WALK` ... `stock_07_SIT`) are loaded too, so you can play them as a sanity check.
Limits: player ped only, on foot; root x/z ignored; walking/input is not locked while a clip plays; **untested in game**.

## 4. Companion window and protocol (file mailbox, no network)

`python JERICHO/MODS/pedhacks/tools/anim_companion.py [anims-folder]` (stdlib tkinter). Buttons:
Play, Stop, Reload, Dump stock clips, Loop checkbox, Speed slider, ragdoll Toggle/Bail/Push, live status.

Why a file mailbox, not HTTP: the engine has no socket layer (jer_net is the multiplayer bridge only), and
raw winsock would add a firewall prompt and a listener for no gain. Files work offline, cannot be reached
from other machines, and are trivially scriptable. Latency ~170 ms (polled every 10 ticks).

* Companion -> game: write `anims/_cmd.json` (write `_cmd.json.tmp`, then rename). The game reads it, **deletes it**, runs it.
  `{"id": 12, "cmd": "play", "name": "bailout", "loop": true, "speed": 1.0}`
  Commands: `play` (name or substring; loop, speed), `stop`, `reload`, `dump`, `list`,
  `ragdoll` (`arg`: on|off|toggle), `bail`, `push` (`arg`: fwd|back|left|right|up|spin).
  One command per file; wait until the file is gone before sending the next.
* Game -> companion: `anims/_status.json`, rewritten on changes and every ~2 s:
  `{"tick":N,"ack":<last id>,"ragdoll":0|1,"playing":"name"|null,"frame":f,"frames":n,"loop":0|1,"speed":1.0,"ending":0|1,"selected":i,"clips":[{"name","frames","fps"}]}`
* The folder is the repo copy a dev build reads (found via the pedhacks texture path), so run the companion on the repo `anims/`.

## 5. Blender (5.0 tested) - rig, animate, export

Files in `anims/_rig/`: `ped_rig.fbx/.blend` (armature only), `ped_rig_tanner.fbx/.blend` and
`ped_rig_jericho.fbx/.blend` (armature + that character's mesh, rigid skin: each part has weight 1 on the bone
that turns it). Rebuild: `"C:\Program Files\Blender Foundation\Blender 5.0\blender.exe" -b -P tools/blender/build_rig.py`.
Rig scale 1 unit = 1 m at 1/160 (about 1.8 m tall). Meshes are untextured.

**Animate in `anims/_rig/ped_rig_all.blend`** (round 26): ONE armature (`JERICHO_Ped`, 23 bones, one root) with the Tanner and
Jericho meshes both skinned to it. Use the JERICHO sidebar tab -> "Preview mesh" to swap which character you see; the skeleton and every
keyframe are shared, so one exported clip plays on Tanner, Jericho, Tanner D3 and every JMPPED model (use the Jericho preview for the
non-Tanner ones). The per-character files below stay for reference. Rebuild with `build_rig.py`; check with
`blender -b anims/_rig/ped_rig_all.blend -P tools/blender/test_master_rig.py` (one armature, one root, 23 bones in engine order, meshes bound to it).
Rig tidy (round 27, `jer_rig.py`): bone tails now sit on the main child's head, so chains read as one skeleton (ROOT>LOWERBACK>JOINT_1>NECK>HEAD,
shoulder>elbow>hand>fingers, hip>knee>foot>toe); **hand and finger bones point along the forearm** (the engine's wrist/finger joints zigzag,
so they used to look crooked); heads, and therefore every pose and clip value, are unchanged. A "Show character" operator picks the preview mesh.
`tools/gen_hold_clips.py` (the placeholder `pistol_*`/`rifle_*` clips) now solves in **engine draw space (y down)**; regenerate with
`python tools/gen_hold_clips.py [anims-dir]` and replace with authored clips of the same names.
Author clips per **d2pl holdtype** (see `JERICHO/d2pl/HOLDTYPES.md`: `pistol_*`, `rifle_*`, `shotgun_*`, `fist_*`, `melee_*`, `physgun_*`), not per weapon.

**Round 25 changes / which rig for which character**
* There is ONE skeleton: the 23-bone motion-block hierarchy and bind offsets are shared by Tanner, Jericho and every
  JMPPED character (Tanner D3 included). Only the mesh-part-to-bone binding differs (Jericho has no neck part and a long
  torso). So both rigs have identical bones, order, parents, heads and rest orientation, and **one clip plays on all of them**;
  use the Tanner rig for Tanner-like characters and the Jericho rig for Jericho / Tanner D3 / Driv3r-style ones (it only
  changes the mesh you see while animating). Clips hold rotations only (root Y is the one position that matters).
* Bones now share one local-axis convention (+Y along the bone, +Z up for sideways/forward bones, +Z forward for vertical
  ones; left and right mirror), so rotation values read alike on hands, arms and legs. Rotation values did not change.
* The clip player no longer skips non-Tanner models (it was gated on `isTanner`, so clips never played on Jericho/JMPPED).
* Checks: `blender -b -P tools/blender/rig_alignment.py` (mesh part vs bone, flipped-part detection) and
  `-P tools/blender/test_parity.py` (both rigs identical, posed joints equal the engine FK, exported rotations equal across rigs).

Steps:
1. Open `anims/_rig/ped_rig.blend` (or import an FBX). Scripting tab -> Open `tools/blender/jer_rig.py` -> Run Script.
   A **JERICHO** tab appears in the 3D view sidebar (N). The ped faces -Y (Blender front view).
2. Select the armature. To start from a stock clip: JERICHO: import clip JSON -> `anims/_stock/clip_00.json`. Otherwise just pose and key bones
   (any rotation mode; use Pose mode, keys on 30 fps frames, scene start/end = your clip). Move the **ROOT** bone up/down for crouch/fall height.
3. JERICHO: export clip JSON -> save into `JERICHO/MODS/pedhacks/anims/mything.json`. Name = file name.
4. In game press numpad `*` (or Reload in the menu / companion), pick the clip, Enter.

Keep the hierarchy as is (HIPS is parented under LOWERBACK on purpose). Bones you do not animate export their rest value (0).
Command line: `-P import_clip.py -- clip.json`, `-P export_clip.py -- out.json`.

**Round-trip test** (`tools/blender/test_roundtrip.py`, Blender 5.0.1 background mode): every stock Tanner clip (8 clips, 133 frames)
imported to the rig and exported again: max orientation error 0.00000 (matrices identical), root error 0. Two clips differ by 180 degrees in
individual Euler components - an equivalent Euler triple of the same rotation, not a difference. A render of the stock walk on the Tanner mesh
looks like a walk (no torn limbs), which confirms the axis/sign conventions and mesh binding. Not yet checked: that the in-game result matches (game untested).
