"""Headless round-trip test: stock clip JSON -> rig action -> clip JSON, compared numerically.

  blender.exe -b -P test_roundtrip.py -- [clipdir] [--render out.png]
"""
import glob
import json
import os
import sys

import bpy

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import jer_rig as J

a = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
clipdir = a[0] if a and not a[0].startswith("--") else os.path.join(HERE, "..", "..", "anims", "_stock")
tmp = os.path.join(os.environ.get("TEMP", "."), "jer_rt")
os.makedirs(tmp, exist_ok=True)

worst = 0
for path in sorted(glob.glob(os.path.join(clipdir, "clip_*.json"))):
    src = J.read_clip(path)
    if not src["frames"]:
        continue
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    J.import_clip(rig, path)
    out = os.path.join(tmp, os.path.basename(path))
    J.export_clip(rig, out)
    back = J.read_clip(out)
    me, mr, n, mmax = 0, 0, 0, 0.0
    for (r0, rot0), (r1, rot1) in zip(src["frames"], back["frames"]):
        for i in range(23):
            for k in range(3):
                d = abs(((rot0[i][k] - rot1[i][k] + 2048) % 4096) - 2048)
                me = max(me, d)
            S0, S1 = J.engine_S(*rot0[i]), J.engine_S(*rot1[i])
            mm = max(abs(S0[p][q] - S1[p][q]) for p in range(3) for q in range(3))
            mmax = max(mmax, mm)
        mr = max(mr, max(abs(r0[k] - r1[k]) for k in range(3)))
    print("RT %s frames %d/%d max rot err %d units (%.2f deg)  max root err %d  max MATRIX err %.5f (0 = identical orientation)" % (
        os.path.basename(path), len(src["frames"]), len(back["frames"]), me, me * 360.0 / 4096, mr, mmax))
    worst = max(worst, me)
print("RT worst rotation error: %d units" % worst)

if "--render" in a:
    # render one frame of the walk with the Tanner mesh from the side
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    obj = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bake", "tools", "ped", "out", "source", "havana", "source_models", "tanner", "model.obj"))
    J.add_mesh(rig, obj, "tanner", "Tanner_mesh")
    J.import_clip(rig, os.path.join(clipdir, "clip_00.json"))
    sc = bpy.context.scene
    sc.frame_set(int(a[a.index("--frame") + 1]) if "--frame" in a else 5)
    cam = bpy.data.objects.new("cam", bpy.data.cameras.new("cam"))
    sc.collection.objects.link(cam)
    cam.location = (3.2, 0.0, -0.1) if "--front" not in a else (0.0, -3.2, -0.1)
    cam.rotation_euler = (1.5708, 0, 1.5708) if "--front" not in a else (1.5708, 0, 0)
    sc.camera = cam
    cam.data.type = "ORTHO"
    cam.data.ortho_scale = 2.4
    sun = bpy.data.objects.new("sun", bpy.data.lights.new("sun", "SUN"))
    sc.collection.objects.link(sun)
    sun.rotation_euler = (0.8, 0.2, 0.5)
    sc.render.engine = "BLENDER_WORKBENCH"
    sc.render.resolution_x, sc.render.resolution_y = 500, 500
    sc.render.filepath = a[a.index("--render") + 1]
    bpy.ops.render.render(write_still=True)
