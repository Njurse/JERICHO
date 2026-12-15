#!/usr/bin/env python3
"""build_exes.py - build the frozen Windows tools (SETUP_JERICHO.exe, BAKE_D1_CARS.exe, jericho_py.exe).

    python tools/build_exes.py [--out dist_exe]

Needs, on the BUILD machine only: pip install pyinstaller pillow customtkinter numpy
Output: <out>/jericho_tools/{SETUP_JERICHO.exe, BAKE_D1_CARS.exe, jericho_py.exe, tools_runtime/}.
Copy that folder's contents to the package root beside the .bat files (release scripts do this).
"""
import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "dist_exe"))
    a = ap.parse_args()
    for mod in ("PyInstaller", "PIL", "customtkinter", "numpy"):
        try:
            __import__(mod)
        except ImportError:
            sys.exit("build_exes: missing %s - run: python -m pip install pyinstaller pillow customtkinter numpy" % mod)
    work = os.path.join(ROOT, "build_exe")
    cmd = [sys.executable, "-m", "PyInstaller", "--noconfirm", "--clean", "--distpath", a.out, "--workpath", work,
           os.path.join(ROOT, "tools", "frozen", "jericho_tools.spec")]
    rc = subprocess.call(cmd, cwd=ROOT)
    shutil.rmtree(work, ignore_errors=True)
    if rc:
        sys.exit(rc)
    d = os.path.join(a.out, "jericho_tools")
    for exe in ("SETUP_JERICHO.exe", "BAKE_D1_CARS.exe", "jericho_py.exe"):
        if not os.path.isfile(os.path.join(d, exe)):
            sys.exit("build_exes: %s was not produced" % exe)
    print("built:", d)


if __name__ == "__main__":
    main()
