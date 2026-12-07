"""Rotation parity test across the Tanner and Jericho rigs (and the engine's own FK).

  blender.exe -b -P test_parity.py

For each stock clip: import it on the Tanner rig and on the Jericho rig, check
  1. both rigs have identical bone names / order / hierarchy / rest matrices / head positions,
  2. posed bone head positions equal the engine's forward kinematics (the engine adds the same
     bind offsets for both characters: ONE motion-block skeleton) on both rigs,
  3. exporting each rig back gives the same rotation numbers as the source clip and as each other.
Exit code 1 on any failure.
"""
import glob
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bpy
import jer_rig as J
from mathutils import Vector

models = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bake", "tools", "ped", "out", "source", "havana", "source_models"))
clipdir = os.path.join(HERE, "..", "..", "anims", "_stock")
tmp = os.path.join(os.environ.get("TEMP", "."), "jer_parity")
os.makedirs(tmp, exist_ok=True)
fails = 0


def make(variant):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    J.add_mesh(rig, os.path.join(models, variant, "model.obj"), variant, variant)
    return rig


# 1. rest identical
rest = {}
for v in ("tanner", "jericho"):
    rig = make(v)
    rest[v] = [(b.name, b.parent.name if b.parent else None, tuple(round(x, 6) for x in b.head_local),
                tuple(round(x, 6) for r in b.matrix_local.to_3x3() for x in r)) for b in rig.data.bones]
if rest["tanner"] != rest["jericho"]:
    print("PARITY FAIL: rest rigs differ")
    fails += 1
else:
    print("PARITY rest rigs identical: %d bones (names, order, parents, heads, rest orientation)" % len(rest["tanner"]))

clips = sorted(glob.glob(os.path.join(clipdir, "clip_0[0-7].json")))
worstpos, worstrot, worstx = 0.0, 0.0, 0
for path in clips:
    src = J.read_clip(path)
    if not src["frames"]:
        continue
    outs = {}
    for v in ("tanner", "jericho"):
        rig = make(v)
        J.import_clip(rig, path)
        sc = bpy.context.scene
        # joint positions of the posed rig vs the engine's FK, a few frames
        for f in (0, len(src["frames"]) // 2, len(src["frames"]) - 1):
            sc.frame_set(1 + f)
            root, rot = src["frames"][f]
            _F, pos = J.forward_kinematics(rot, root)
            dg = bpy.context.evaluated_depsgraph_get()
            oe = rig.evaluated_get(dg)
            for i in range(23):
                e = J.mvec(J.CMAT, pos[i])
                want = Vector((e[0] * J.SCALE, e[1] * J.SCALE, e[2] * J.SCALE))
                got = oe.pose.bones[J.BONES[i]].head
                worstpos = max(worstpos, (got - want).length / J.SCALE)
        out = os.path.join(tmp, "%s_%s" % (v, os.path.basename(path)))
        J.export_clip(rig, out)
        outs[v] = J.read_clip(out)
    for (r0, rot0), (rt, rott), (rj, rotj) in zip(src["frames"], outs["tanner"]["frames"], outs["jericho"]["frames"]):
        for i in range(23):
            for k in range(3):
                b = abs(((rott[i][k] - rotj[i][k] + 2048) % 4096) - 2048)
                worstx = max(worstx, b)
            S0, S1 = J.engine_S(*rot0[i]), J.engine_S(*rott[i])
            worstrot = max(worstrot, max(abs(S0[p][q] - S1[p][q]) for p in range(3) for q in range(3)))
print("PARITY posed joint position vs engine FK, worst: %.3f engine units" % worstpos)
print("PARITY exported rotation MATRICES vs source clip, worst element error: %.5f (equal orientation; a few clips use the equivalent Euler triple +-2048 at gimbal, which this ignores)" % worstrot)
print("PARITY tanner-rig export vs jericho-rig export, worst: %d units" % worstx)
if worstpos > 0.5 or worstrot > 1e-3 or worstx > 0:
    fails += 1
print("PARITY %s (%d clips)" % ("FAILED" if fails else "OK", len(clips)))
sys.exit(1 if fails else 0)
