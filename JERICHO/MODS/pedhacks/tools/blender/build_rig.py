"""Build the JERICHO ped rig (+ optional skinned Tanner/Jericho meshes) and export FBX/.blend.

    blender.exe -b -P build_rig.py -- [--out DIR] [--models DIR]

--out    default ../../anims/_rig
--models default ../../../bake/tools/ped/out/source/havana/source_models  (tanner/ + jericho/ model.obj)
Writes ped_rig.fbx, ped_rig.blend, ped_rig_tanner_mesh.fbx, ped_rig_jericho_mesh.fbx.
"""
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import bpy
import jer_rig as J


def _args():
    a = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    out = os.path.normpath(os.path.join(HERE, "..", "..", "anims", "_rig"))
    models = os.path.normpath(os.path.join(HERE, "..", "..", "..", "bake", "tools", "ped", "out", "source", "havana", "source_models"))
    for i, v in enumerate(a):
        if v == "--out":
            out = a[i + 1]
        elif v == "--models":
            models = a[i + 1]
    return out, models


def fbx(path, objs):
    bpy.ops.object.select_all(action="DESELECT")
    for o in objs:
        o.select_set(True)
    bpy.ops.export_scene.fbx(filepath=path, use_selection=True, object_types={"ARMATURE", "MESH"},
                             add_leaf_bones=False, bake_anim=False, apply_scale_options="FBX_SCALE_ALL",
                             armature_nodetype="ROOT", mesh_smooth_type="FACE")
    print("wrote", path)


def main():
    out, models = _args()
    os.makedirs(out, exist_ok=True)
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    fbx(os.path.join(out, "ped_rig.fbx"), [rig])
    meshes = {}
    for variant in ("tanner", "jericho"):
        p = os.path.join(models, variant, "model.obj")
        if not os.path.isfile(p):
            print("no", p, "- skipping the", variant, "mesh")
            continue
        m = J.add_mesh(rig, p, variant, variant.capitalize() + "_mesh")
        meshes[variant] = m
        m.hide_viewport = False
    for variant, m in meshes.items():
        for o, mm in meshes.items():
            mm.hide_set(o != variant)
        fbx(os.path.join(out, "ped_rig_%s_mesh.fbx" % variant), [rig, m])
    for mm in meshes.values():
        mm.hide_set(False)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, "ped_rig.blend"))
    print("wrote", os.path.join(out, "ped_rig.blend"))


if __name__ == "__main__":
    main()
