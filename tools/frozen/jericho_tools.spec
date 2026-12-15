# PyInstaller spec: one shared bundle, four exes (see jericho_runner.py).
#   python -m PyInstaller --noconfirm --distpath dist_exe --workpath build_exe tools/frozen/jericho_tools.spec
import ast, os, sys

ROOT = os.path.abspath(os.path.join(SPECPATH, "..", ".."))
SCAN = [os.path.join(ROOT, p) for p in ("tools/jericho_setup", "JERICHO/MODS/bake/tools", "JERICHO/MODS/mp/tools")] + \
       [os.path.join(ROOT, f) for f in ("d1_pc_bake.py", "d1_portraits.py")]
SKIP = {"OpenGL", "pygame", "bpy", "bmesh", "ziglang", "pytest"}      # previews / Blender-only / tests

std = set(sys.stdlib_module_names)
local = set()
files = []
for p in SCAN:
    if os.path.isfile(p):
        files.append(p); local.add(os.path.basename(p)[:-3]); continue
    for d, dirs, fs in os.walk(p):
        dirs[:] = [x for x in dirs if x != "__pycache__"]
        local.add(os.path.basename(d))
        for f in fs:
            if f.endswith(".py"):
                local.add(f[:-3]); files.append(os.path.join(d, f))

hidden = set(["customtkinter", "PIL", "numpy", "tkinter"])
for f in files:
    try:
        tree = ast.parse(open(f, encoding="utf-8", errors="ignore").read())
    except SyntaxError:
        continue
    for n in ast.walk(tree):
        names = []
        if isinstance(n, ast.Import):
            names = [a.name for a in n.names]
        elif isinstance(n, ast.ImportFrom) and n.level == 0 and n.module:
            names = [n.module]
        for m in names:
            top = m.split(".")[0]
            if top in SKIP or top in local:
                continue
            if top in std or top in ("PIL", "numpy", "customtkinter"):
                hidden.add(m)
hidden.update(m for m in ("jericho_setup.cli", "jericho_setup.gui", "jericho_setup.install", "jericho_setup.extract",
                          "jericho_setup.discimage", "jericho_setup.iso9660", "jericho_setup.profiles",
                          "jericho_setup.store", "jericho_setup.folderimport", "jericho_setup.iniedit",
                          "jericho_setup.errors"))

from PyInstaller.utils.hooks import collect_data_files
a = Analysis([os.path.join(SPECPATH, "jericho_runner.py")], pathex=[os.path.join(ROOT, "tools")],
             hiddenimports=sorted(hidden), excludes=sorted(SKIP | {"matplotlib", "scipy", "pandas"}),
             datas=collect_data_files("customtkinter"), noarchive=False)
pyz = PYZ(a.pure)

exes = [EXE(pyz, a.scripts, [], exclude_binaries=True, name=n, console=True, contents_directory="tools_runtime")
        for n in ("jericho_py", "SETUP_JERICHO", "BAKE_D1_CARS")]
coll = COLLECT(*exes, a.binaries, a.datas, name="jericho_tools")
