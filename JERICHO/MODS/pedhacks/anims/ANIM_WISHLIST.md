> **SUPERSEDED.** The merged, current request list is `JERICHO/d2pl/ASSET_REQUESTS.md` section 2. Kept for history; names there win. (Also: clips in `anims/custom/` are NOT loaded; save to `anims/`.)

# Animation / pose wishlist (active ragdoll)

Author on `_rig/ped_rig.blend`, 30 fps, export like `_stock/clip_*.json`, save in `anims/custom/`.
Rotations in engine units (4096 = 360 deg). Root stays at zero (the sim places the body).
"Pose" = 1 frame, held as a muscle target. "Loop" = cycles. "Seq" = plays once start to end.
Priority: A = needed for the first useful version, B = nice, C = later.

## 1. Falling and impact reactions

| Name | Frames | Type | Description | Pri |
|---|---|---|---|---|
| fall_back_flail | 1 | Pose | Falling backward: arms flung out and up, back arched, legs trailing. | A |
| fall_fwd_brace | 1 | Pose | Falling forward: arms reaching ahead, one knee drawn up. | A |
| fall_cover_head | 1 | Pose | Hands over head, elbows in, knees bent (curl up before landing). | A |
| fall_side_catch | 1 | Pose | Hit from the side: one arm out wide, torso twisted away. | B |
| stumble_catch | 1 | Pose | Legs wide, knees bent, arms out for balance. | B |
| land_sprawl | 1 | Pose | Limp landing on the ground, limbs loose and splayed. | B |
| land_curl | 1 | Pose | Fetal curl after a hard landing. | C |

## 2. Writhing, kicking, flailing (while falling, bailing, or on the ground)

| Name | Frames | Type | Description | Pri |
|---|---|---|---|---|
| kick_legs | 16 | Loop | Alternating bicycle kicks, arms flailing loosely. | A |
| bail_flail | 12 | Loop | Fast full-body thrash for a thrown-from-car fall: arms and legs whipping. | A |
| writhe_ground | 20 | Loop | Slow torso twist on the ground, arms clawing, one knee drawing up. | B |
| twitch_still | 12 | Loop | Small trembling on the ground after a hard hit. | C |

(Alternative to a full loop: two key poses "A" and "B" plus which way it cycles; I alternate between them.)

## 3. Jump (the ragdoll thread is adding the jump)

| Name | Frames | Type | Description | Pri |
|---|---|---|---|---|
| jump_takeoff | 6 | Seq | Crouch, then push off: knees bend, arms swing back then up. | A |
| jump_air | 1 | Pose | Mid-air: knees tucked a little, arms out for balance. (Loops as a hold.) | A |
| jump_land | 8 | Seq | Touchdown: knees absorb, arms down, rise to stand. | A |
| jump_fall_long | 1 | Pose | Falling from height: legs bicycle slightly, arms out (feeds the fall-from-height ragdoll). | B |

## 4. Bail-out (thrown from a moving car)

| Name | Frames | Type | Description | Pri |
|---|---|---|---|---|
| bail_launch | 1 | Pose | Leaving the door: body twisted, arms cover the head, legs trailing. | A |
| bail_roll | 16 | Loop | Tumbling roll on the ground, limbs tucked then flung. | B |

## 5. Get-up (after the ragdoll settles)

| Name | Frames | Type | Description | Pri |
|---|---|---|---|---|
| getup_face_down | ~45 | Seq | Push up on hands, bring knees under, stand. | B |
| getup_face_up | ~45 | Seq | Roll or sit up, plant feet, stand. | B |
| getup_stagger | ~20 | Seq | Quick recovery from a stumble to standing. | C |

## Notes

- Total for priority A: 3 poses (section 1) + 2 loops (section 2) + jump set (3 clips) + 1 bail pose = about 10 items.
- Bone order is the 23-bone Tanner skeleton in `_rig` (same as `_stock`). If a pose only matters for some limbs (e.g. arms only), say so and I will leave the others limp.
- Per-frame names must stay stable once I wire them in, so the final name matters more than the content; content can be re-exported later.
