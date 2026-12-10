> **SUPERSEDED.** The merged, current request list is `JERICHO/d2pl/ASSET_REQUESTS.md` section 2. Kept for history; names there win.

# Animation / pose wish list

Clip format: see `ANIM_CLIPS.md` (JSON, per-frame root + 23 rotations, 30 fps). Rig: `tools/blender`.
Priority: **P1** needed for the ragdoll to read well, **P2** nice to have, **P3** later.
"Loop" = cycle-able; "One-shot" = plays once and blends out to the ragdoll or idle.

## Bail-out and falling (blended into the ragdoll)
| Pri | Clip | Type | Notes |
|---|---|---|---|
| P1 | `bail_tuck` | one-shot ~0.4 s | seat to airborne tuck: arms across head, knees up |
| P1 | `air_flail` | loop | falling/thrown: arms windmilling, legs scissoring, slightly asymmetric |
| P1 | `air_brace_front` | loop | arms forward and up, head up (bracing for impact) |
| P2 | `air_spin` | loop | rolling in the air, limbs loose |
| P2 | `fall_scream_start` | one-shot | first 0.3 s of a ledge fall |

## Impact / hit reactions (muscle target poses, held 0.2-0.5 s, then limp)
| Pri | Clip | Notes |
|---|---|---|
| P1 | `hit_front`, `hit_back`, `hit_left`, `hit_right` | car or hard impact: spine arches away, arms fling out |
| P1 | `hit_legs` | struck at the legs: upper body folds forward |
| P2 | `hit_head` | head snaps back, hands to the head |

## On the ground (the "pile of laundry" set)
| Pri | Clip | Type | Notes |
|---|---|---|---|
| P1 | `ground_writhe_back` | loop | on back: rolling side to side, one knee up, hands to ribs |
| P1 | `ground_writhe_front` | loop | face down: kicking, trying to push up and failing |
| P1 | `ground_crumple_1..3` | one-shot | collapse from standing into a heap, three different heaps |
| P2 | `ground_kick_loop` | loop | legs kicking while lying, arms limp |
| P2 | `ground_curl` | one-shot | curl to the side, hands on the injured area |
| P2 | `ground_dead_still` | hold | last settled pose variants (2-3 sprawls) |

## Get up / recovery
| Pri | Clip | Type | Notes |
|---|---|---|---|
| P1 | `getup_from_back` | one-shot ~1.2 s | roll, hands, knees, stand |
| P1 | `getup_from_front` | one-shot ~1.2 s | push up, knees, stand |
| P2 | `getup_from_side` | one-shot | |
| P2 | `stagger_recover` | one-shot | after a small hit, stumble and catch balance |

## Jump (on foot)
| Pri | Clip | Type | Notes |
|---|---|---|---|
| P1 | `jump_start` | one-shot ~0.2 s | crouch to takeoff (idle and running variants) |
| P1 | `jump_air` | loop/hold | rising/apex pose, arms out, one knee up |
| P1 | `jump_land` | one-shot ~0.3 s | absorb the landing, then back to idle/run |
| P2 | `fall_air` | loop | longer drop, arms up, legs bicycling |
| P2 | `land_hard` | one-shot | heavy landing short of a ragdoll: deep crouch, hand to ground |

## Other on-foot ideas
| Pri | Clip | Notes |
|---|---|---|
| P2 | `dive_roll` | dodge a car |
| P2 | `vault_low` | step over a low obstacle |
| P3 | `climb_up` | ledge pull-up |
| P3 | `swim_*` | water |

## Per-clip checklist
- 30 fps, root at the pelvis, facing +Z in the rig, no root motion unless the clip is a locomotion clip.
- First and last frame match for loops. One-shots start from and end at a neutral stance.
- Keep knees and elbows inside their natural bend range (the ragdoll hinge limits will fight impossible poses).
- Mocap: export with the rig in `tools/blender`, clip names exactly as in the tables.
