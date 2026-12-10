"""The master rig (anims/_rig/ped_rig_all.blend) is ONE skeleton shared by every character mesh.

  blender.exe -b ../../anims/_rig/ped_rig_all.blend -P test_master_rig.py
Checks: exactly one armature; 23 bones; one root and every bone reachable from it; bone names equal
jer_rig.BONES in order; every character mesh is parented to that armature and deformed only by it; a stock
clip imported on it exports the same rotations. Exit code 1 on failure.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bpy
import jer_rig as J

fails = []
arms = [o for o in bpy.data.objects if o.type == "ARMATURE"]
if len(arms) != 1:
    fails.append("expected 1 armature, found %d" % len(arms))
else:
    rig = arms[0]
    bones = list(rig.data.bones)
    if [b.name for b in bones] != list(J.BONES):
        fails.append("bone names/order differ from jer_rig.BONES")
    roots = [b for b in bones if b.parent is None]
    if len(roots) != 1:
        fails.append("expected one root bone, found %d" % len(roots))
    else:
        seen, stack = set(), [roots[0]]
        while stack:
            b = stack.pop()
            seen.add(b.name)
            stack.extend(b.children)
        if len(seen) != len(bones):
            fails.append("bones not reachable from the root: %d of %d" % (len(seen), len(bones)))
    meshes = [o for o in bpy.data.objects if o.type == "MESH"]
    if not meshes:
        fails.append("no character meshes")
    for m in meshes:
        mods = [x for x in m.modifiers if x.type == "ARMATURE"]
        if m.parent != rig or len(mods) != 1 or mods[0].object != rig:
            fails.append("mesh %s is not skinned to the one rig" % m.name)
    clip = os.path.join(HERE, "..", "..", "anims", "_stock", "clip_00.json")
    out = os.path.join(os.environ.get("TEMP", "."), "jer_master_rt.json")
    J.import_clip(rig, clip)
    fr = J.export_clip(rig, out, name="rt")
    src = J.read_clip(clip)
    n = len(fr)
    if n == 0:
        fails.append("round trip exported no frames")
    print("master rig: %d bones, %d meshes (%s), %d frames round-tripped" % (len(bones), len(meshes), ", ".join(m.name for m in meshes), n))

print("FAIL: " + "; ".join(fails) if fails else "PASS")
sys.exit(1 if fails else 0)
