#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Path helpers, config names, and toolchain discovery for the JERICHO build driver."""

from __future__ import annotations

import os
import re
import shutil
import subprocess
import sys

# Directory the driver itself lives in (repo JERICHO/ or <bin>/<cfg>/JERICHO/).
# This package sits beside build.py, so the driver dir is the parent.
SCRIPT_DIR = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

DEFAULT_CONFIG = "Release_dev"
CONFIGS = ("Debug", "Release", "Release_dev")


def eprint(*a):
    print(*a, file=sys.stderr, flush=True)


# --------------------------------------------------------------------------
# small helpers
# --------------------------------------------------------------------------

def canonical_config(name):
    """Accept Release / release / release_dev_x64 ... -> the canonical name."""
    key = (name or "").strip().lower().replace("-", "_")
    table = {
        "debug": "Debug", "debug_x64": "Debug", "debug_x86": "Debug",
        "release": "Release", "release_x64": "Release", "release_x86": "Release",
        "release_dev": "Release_dev", "release_dev_x64": "Release_dev",
        "release_dev_x86": "Release_dev", "releasedev": "Release_dev",
    }
    if key in table:
        return table[key]
    raise SystemExit("build.py: unknown configuration %r (expected %s)"
                     % (name, ", ".join(CONFIGS)))


def parse_mod_toml(path):
    """Tiny mod.toml reader: flat key = value pairs, '#' comments."""
    out = {}
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            for line in f:
                line = line.split("#", 1)[0].strip()
                if not line or "=" not in line:
                    continue
                k, v = line.split("=", 1)
                out[k.strip()] = v.strip().strip('"').strip("'")
    except OSError:
        pass
    return out


def jericho_dir(src_dir):
    """The central JERICHO folder that lives beside src_rebuild."""
    return os.path.abspath(os.path.join(src_dir, "..", "JERICHO"))


def mods_dir(src_dir):
    return os.path.join(jericho_dir(src_dir), "MODS")


def scan_mods(src_dir):
    """[(id, toml_dict)] for every folder under JERICHO/MODS with a mod.toml."""
    root = mods_dir(src_dir)
    found = []
    if not os.path.isdir(root):
        return found
    for name in sorted(os.listdir(root)):
        d = os.path.join(root, name)
        toml = os.path.join(d, "mod.toml")
        if os.path.isdir(d) and os.path.isfile(toml):
            found.append((name, parse_mod_toml(toml)))
    return found


def _mod_runtime(toml):
    return (toml.get("runtime") or "").strip().lower()


def deep_mods(src_dir):
    """Compiled-in modules: mod.toml WITHOUT runtime = "dll" or "data"."""
    return [i for i, t in scan_mods(src_dir)
            if _mod_runtime(t) not in ("dll", "data")]


def addon_mods(src_dir):
    """Runtime addons: mod.toml WITH runtime = "dll" (data packs excluded)."""
    return [i for i, t in scan_mods(src_dir)
            if _mod_runtime(t) == "dll"]


def data_mods(src_dir):
    """Installed-only packs: mod.toml WITH runtime = "data"."""
    return [i for i, t in scan_mods(src_dir)
            if _mod_runtime(t) == "data"]


def release_mods(src_dir):
    """Ids in JERICHO_RELEASE_MODS (src_rebuild/premake5.lua).

    That table is the single source of truth for what a Release build
    carries. There is no mod.toml dev-only/experimental flag. Returns
    None when the file or table cannot be read.
    """
    path = os.path.join(src_dir, "premake5.lua")
    try:
        with open(path, "r", encoding="utf-8") as fh:
            text = fh.read()
    except OSError:
        return None
    match = re.search(r"JERICHO_RELEASE_MODS\s*=\s*\{(.*?)\}", text, re.S)
    if match is None:
        return None
    ids = re.findall(r"^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*true\b", match.group(1), re.M)
    return ids or None


def _is_build_release_mods_dir(path, src_dir):
    """True only for src_rebuild/bin/Release/JERICHO/MODS, not Release_dev."""
    expected = os.path.abspath(os.path.join(src_dir, "bin", "Release", "JERICHO", "MODS"))
    return os.path.normcase(os.path.abspath(path)) == os.path.normcase(expected)


def find_src_dir(explicit):
    """Locate the src_rebuild tree (the folder holding premake5.lua)."""
    if explicit:
        d = os.path.abspath(explicit)
        if not os.path.isfile(os.path.join(d, "premake5.lua")):
            raise SystemExit("build.py: %s is not a src_rebuild tree "
                             "(no premake5.lua)" % d)
        return d

    # 1) the repo layout: JERICHO/ is a sibling of src_rebuild/
    cand = os.path.abspath(os.path.join(SCRIPT_DIR, "..", "src_rebuild"))
    if os.path.isfile(os.path.join(cand, "premake5.lua")):
        return cand

    # 2) walk up from the driver's folder (covers <bin>/<cfg>/JERICHO)
    d = SCRIPT_DIR
    for _ in range(8):
        if os.path.isfile(os.path.join(d, "premake5.lua")):
            return d
        nxt = os.path.join(d, "src_rebuild", "premake5.lua")
        if os.path.isfile(nxt):
            return os.path.abspath(os.path.join(d, "src_rebuild"))
        parent = os.path.dirname(d)
        if parent == d:
            break
        d = parent
    return None


def find_premake(src_dir):
    name = "premake5.exe" if os.name == "nt" else "premake5"
    for cand in (os.path.join(src_dir, name),
                 os.path.join(os.path.dirname(src_dir), name),
                 os.path.join(SCRIPT_DIR, name)):
        if os.path.isfile(cand):
            return os.path.abspath(cand)
    found = shutil.which("premake5") or shutil.which("premake5.exe")
    if found:
        return found
    raise SystemExit(
        "build.py: premake5 not found. Put it in %s or on PATH "
        "(Linux: download premake-5.0.0-beta1-linux.tar.gz)." % src_dir)


def find_vswhere():
    pf86 = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    pf = os.environ.get("ProgramFiles", r"C:\Program Files")
    for d in (pf86, pf):
        c = os.path.join(d, "Microsoft Visual Studio", "Installer", "vswhere.exe")
        if os.path.isfile(c):
            return c
    return shutil.which("vswhere")


def _vswhere_find(requires, pattern):
    vswhere = find_vswhere()
    if not vswhere:
        return None
    try:
        out = subprocess.run([vswhere, "-latest", "-products", "*",
                              "-requires", requires, "-find", pattern],
                             capture_output=True, text=True)
    except OSError:
        return None
    for line in out.stdout.splitlines():
        line = line.strip()
        if line and os.path.isfile(line):
            return line
    return None


def find_msbuild():
    found = _vswhere_find("Microsoft.Component.MSBuild",
                          r"MSBuild\**\Bin\MSBuild.exe")
    return found or shutil.which("msbuild")


def find_vcvars64():
    found = _vswhere_find("Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                          r"VC\Auxiliary\Build\vcvars64.bat")
    return found
