"""Export the rig's current action to a clip JSON (30 fps, engine units).

GUI: open in the Scripting tab, Run Script, then JERICHO panel -> "JERICHO: export clip JSON"
     with the rig selected (frame range = scene start/end).
CLI: blender.exe -b rig.blend -P export_clip.py -- out.json
"""
import os
import sys

import bpy

try:
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
except NameError:
    sys.path.insert(0, os.path.dirname(bpy.path.abspath(bpy.context.space_data.text.filepath)))
import jer_rig as J

if "--" in sys.argv:
    a = sys.argv[sys.argv.index("--") + 1:]
    rig = next(o for o in bpy.data.objects if o.type == "ARMATURE")
    J.export_clip(rig, a[0])
else:
    J.register_gui()
