"""Build the JERICHO ped rig (+ optional skinned Tanner/Jericho meshes) and export FBX/.blend.

    blender.exe -b -P build_rig.py -- [--out DIR] [--models DIR]

--out    default ../../anims/_rig
--models default ../../../bake/tools/ped/out/source/havana/source_models  (tanner/ + jericho/ model.obj)
Writes ped_rig.fbx/.blend (bare), ped_rig_tanner.fbx/.blend and ped_rig_jericho.fbx/.blend (rig + that character's mesh),
and ped_rig_all.fbx/.blend: THE rig to animate in. ONE armature (JERICHO_Ped, 23 bones, one root) with every
character mesh skinned to it as a swappable preview (JERICHO sidebar tab -> "Show character"). Animate once, export a clip
JSON; it plays on Tanner, Jericho, Tanner D3 and every JMPPED model, because they all share this skeleton.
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


def build_all(out, models):
    """One armature, every available character mesh skinned to it; only one shown at a time."""
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    meshes = []
    for variant in ("tanner", "jericho"):
        p = os.path.join(models, variant, "model.obj")
        if os.path.isfile(p):
            meshes.append(J.add_mesh(rig, p, variant, variant.capitalize() + "_mesh"))
    for i, m in enumerate(meshes):
        m.hide_viewport = i > 0
        m.hide_render = i > 0
    rig["characters"] = ",".join(m.name for m in meshes)
    rig["note"] = "One skeleton for all characters. Animate this armature; Show character swaps the preview mesh only."
    fbx(os.path.join(out, "ped_rig_all.fbx"), [rig] + meshes)
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, "ped_rig_all.blend"))
    print("wrote", os.path.join(out, "ped_rig_all.blend"), [m.name for m in meshes])


def main():
    out, models = _args()
    os.makedirs(out, exist_ok=True)
    # bare armature
    bpy.ops.wm.read_factory_settings(use_empty=True)
    rig = J.build_armature()
    fbx(os.path.join(out, "ped_rig.fbx"), [rig])
    bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, "ped_rig.blend"))
    # one rig per character: the same 23 bones (identical names, order, hierarchy, rest orientation
    # and bind offsets - the engine has ONE motion-block skeleton), skinned with that character's mesh
    for variant in ("tanner", "jericho"):
        p = os.path.join(models, variant, "model.obj")
        if not os.path.isfile(p):
            print("no", p, "- skipping the", variant, "rig")
            continue
        bpy.ops.wm.read_factory_settings(use_empty=True)
        rig = J.build_armature()
        rig.name = rig.data.name = "JERICHO_Ped_" + variant
        m = J.add_mesh(rig, p, variant, variant.capitalize() + "_mesh")
        fbx(os.path.join(out, "ped_rig_%s.fbx" % variant), [rig, m])
        bpy.ops.wm.save_as_mainfile(filepath=os.path.join(out, "ped_rig_%s.blend" % variant))
        print("wrote", os.path.join(out, "ped_rig_%s.blend" % variant))
    build_all(out, models)


if __name__ == "__main__":
    main()
