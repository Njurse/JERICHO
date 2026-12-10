"""JERICHO ped rig + clip tools: Blender add-on wrapper around jer_rig.py (3D view sidebar, N -> JERICHO)."""
bl_info = {
    "name": "JERICHO ped rig + clip tools",
    "author": "JERICHO",
    "version": (1, 0, 0),
    "blender": (3, 6, 0),
    "location": "3D View > Sidebar (N) > JERICHO",
    "description": "Build the JERICHO ped rig, import/export engine animation clip JSON",
    "category": "Animation",
}
from . import jer_rig


def register():
    jer_rig.register_gui()


def unregister():
    jer_rig.unregister_gui()
