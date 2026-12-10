"""Build jericho_ped_tools.zip (installable in Blender 4.2-5.x: Edit > Preferences > Get Extensions >
v menu > Install from Disk). Copies jer_rig.py into the package so the zip is self-contained."""
import os, zipfile
here = os.path.dirname(os.path.abspath(__file__))
pkg = os.path.join(here, "jericho_ped_tools")
out = os.path.join(here, "jericho_ped_tools.zip")
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for f in ("__init__.py", "blender_manifest.toml"):
        z.write(os.path.join(pkg, f), f)
    z.write(os.path.join(here, "jer_rig.py"), "jer_rig.py")
print(out)
