"""Import a clip JSON onto the JERICHO rig as an action.

GUI: open this file in Blender's Scripting tab and Run Script, then use the JERICHO panel
     (3D view sidebar, N) -> "JERICHO: import clip JSON" with the rig selected.
CLI: blender.exe -b ped_rig.blend -P import_clip.py -- clip.json [--save out.blend]
"""
import os
import sys

import bpy

try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
except NameError:  # Text editor run: use the text's own path
    sys.path.insert(0, os.path.dirname(bpy.path.abspath(bpy.context.space_data.text.filepath)))
import jer_rig as J

if "--" in sys.argv:
    a = sys.argv[sys.argv.index("--") + 1:]
    rig = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    J.import_clip(rig, a[0])
    if "--save" in a:
        bpy.ops.wm.save_as_mainfile(filepath=a[a.index("--save") + 1])
else:
    J.register_gui()
