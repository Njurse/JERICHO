"""Numeric rig/mesh alignment report (and assertions) for both characters.

  blender.exe -b -P rig_alignment.py

Per mesh part: distance between the part's centroid and the midpoint of the joints it spans (engine
units), and how far the part extends along its bone (min/max along the bone vs bone length). A part
whose extent runs along -bone would be flipped. Exit code 1 on a failure.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bpy
import jer_rig as J
from mathutils import Vector

models = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bake", "tools", "ped", "out", "source", "havana", "source_models"))
bad = 0
for variant in ("tanner", "jericho"):
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    m = J.add_mesh(rig, os.path.join(models, variant, "model.obj"), variant, variant)
    print("== %s: bone | part-on-bone | centroid-to-joint-mid err | extent along bone (min..max) / bone length" % variant)
    inv = {v: k for k, v in J.BIND_PARTS[variant].items()}
    for gi, g in enumerate(m.vertex_groups):
        vs = [vt.co for vt in m.data.vertices if any(gr.group == gi for gr in vt.groups)]
        if not vs:
            continue
        b = rig.data.bones[g.name]
        # the limb this group's part ends at (child bone whose binding names the part)
        child = [k for k in J.BIND_PARTS[variant] if J.BONES[J.PARENT[J.BONES.index(k)]] == g.name]
        end = rig.data.bones[child[0]].head_local if child else b.tail_local
        h = b.head_local
        c = sum(vs, Vector()) / len(vs)
        mid = (h + end) * 0.5
        d = (end - h).normalized()
        proj = [(x - h).dot(d) * 160 for x in vs]
        L = (end - h).length * 160
        err = (c - mid).length * 160
        flip = max(proj) < 0.25 * L           # part lies behind the joint: flipped
        print("  %-9s %-18s err %5.1f  %6.1f..%6.1f / %5.1f%s" % (g.name, J.BIND_PARTS[variant][child[0]] if child else "-", err, min(proj), max(proj), L, "  <-- FLIPPED" if flip else ""))
        if flip:
            bad += 1
    # axis conventions: every bone's local Y points along head->tail, Z per the roll rule
    for bn in J.BONES:
        bone = rig.data.bones[bn]
        z = bone.matrix_local.to_3x3().col[2]
        y = (bone.tail_local - bone.head_local).normalized()
        want = Vector((0, -1, 0)) if abs(y.z) > 0.7 else Vector((0, 0, 1))
        if (z - want * z.dot(want)).length > 1.0 and z.dot(want) < 0.5:
            print("  roll mismatch on", bn)
            bad += 1
print("ALIGN %s" % ("FAILED (%d)" % bad if bad else "OK"))
sys.exit(1 if bad else 0)
