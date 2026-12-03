#!/usr/bin/env python3
"""check_release_mods.py — the release set, the mod folders and the generated registry agree.

    python3 tools/check_release_mods.py
    python3 tools/check_release_mods.py --ids
    python3 tools/check_release_mods.py --package DIR

`JERICHO_RELEASE_MODS` in `src_rebuild/premake5.lua` names what a Release build
carries. There is no mod.toml `dev-only` / `experimental` flag; a module is
Release if and only if it is in that table. The registry that build uses is
generated into `src_rebuild/Game/C/JERICHO/gen/jer_registry.c` by the same
premake run, and it holds only the COMPILED-IN modules. A runtime DLL addon
(`runtime = "dll"`, e.g. `bake`) is loaded from `JERICHO/MODS/<id>/<id>.dll`
at boot and has no registry entry: it is in the release set so the
Release-only mirror keeps its folder, not so it can be linked into the exe.

`--package DIR` is the belt on a built Release tree (bin/Release, or an
unpacked Release zip). It refuses a module folder with no mod.toml (the
loader ignores those, but they still shipped) and a folder that is not in
the Release set. `pcdriver1cars` is the one extra: it is a data pack, not
compiled or mirrored, and build.yml stages only its manifest.

If the set names a compiled-in mod the registry does not, the release silently
ships without it -- the runtime only reports `enabled but no compiled binary
found` when someone enables it.

The no-argument check refuses three drifts:

  1. a release id with no `JERICHO/MODS/<id>/mod.toml`;
  2. a COMPILED-IN release id absent from the generated
     `#ifdef JERICHO_RELEASE_MODS` table;
  3. an id in that table that is not a compiled-in release id (including a
     runtime DLL that should not be linked), or a count that disagrees with
     either side.

Exit: 0 clean, 1 problems.
"""

import argparse
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PREMAKE = os.path.join(ROOT, "src_rebuild", "premake5.lua")
REGISTRY = os.path.join(ROOT, "src_rebuild", "Game", "C", "JERICHO", "gen", "jer_registry.c")

# Data packs the Release package step stages (manifest only). Not in
# JERICHO_RELEASE_MODS: they are not compiled or mirrored. Keep this in
# sync with the pcdriver1cars copy in .github/workflows/build.yml.
RELEASE_PACKAGE_DATA = ("pcdriver1cars",)


def read(path):
    try:
        with open(path, "r", encoding="utf-8") as fh:
            return fh.read()
    except OSError as exc:
        print("check_release_mods: cannot read %s: %s" % (path, exc), file=sys.stderr)
        return None


def release_set(text):
    match = re.search(r"JERICHO_RELEASE_MODS\s*=\s*\{(.*?)\}", text, re.S)
    if match is None:
        return None

    # One `id = true` per line. Anchoring at the line start keeps a comment or
    # another table's true value from being read as a release mod.
    return re.findall(r"^\s*([A-Za-z_][A-Za-z0-9_]*)\s*=\s*true\b", match.group(1), re.M)


def load_release_ids():
    premake = read(PREMAKE)
    if premake is None:
        return None
    wanted = release_set(premake)
    if wanted is None:
        print("check_release_mods: JERICHO_RELEASE_MODS not found in premake5.lua", file=sys.stderr)
        return None
    if not wanted:
        print("check_release_mods: JERICHO_RELEASE_MODS names no mods", file=sys.stderr)
        return None
    return wanted


def release_registry(text):
    match = re.search(r"#ifdef\s+JERICHO_RELEASE_MODS(.*?)#else", text, re.S)
    if match is None:
        return None, None

    section = match.group(1)
    ids = re.findall(r'\{\s*"([^"]+)"\s*,', section)
    count = re.search(r"jer_registry_module_count\s*=\s*(\d+)", section)

    return ids, (int(count.group(1)) if count is not None else None)


def is_runtime_dll(mod):
    """True when JERICHO/MODS/<mod>/mod.toml declares runtime = "dll"."""
    path = os.path.join(ROOT, "JERICHO", "MODS", mod, "mod.toml")
    try:
        with open(path, "r", encoding="utf-8") as fh:
            for line in fh:
                line = line.split("#", 1)[0]
                if re.match(r'^\s*runtime\s*=\s*"dll"', line):
                    return True
    except OSError:
        return False
    return False


def package_mods_dir(root):
    """Locate JERICHO/MODS under a package tree, bin/<cfg> folder, or MODS itself."""
    root = os.path.abspath(root)
    for cand in (
        os.path.join(root, "JERICHO", "MODS"),
        os.path.join(root, "MODS"),
        root if os.path.basename(root) == "MODS" else None,
    ):
        if cand and os.path.isdir(cand):
            return cand
    return None


def check_package(root, wanted):
    """Refuse a Release package tree that has a nameless or dev-only module folder."""
    mods = package_mods_dir(root)
    if mods is None:
        print("check_release_mods: no JERICHO/MODS under %s" % root, file=sys.stderr)
        return 1

    allowed = set(wanted) | set(RELEASE_PACKAGE_DATA)
    problems = []

    try:
        names = sorted(os.listdir(mods))
    except OSError as exc:
        print("check_release_mods: cannot list %s: %s" % (mods, exc), file=sys.stderr)
        return 1

    for name in names:
        if name.startswith("."):
            continue
        path = os.path.join(mods, name)
        if not os.path.isdir(path):
            continue
        manifest = os.path.join(path, "mod.toml")
        if not os.path.isfile(manifest):
            problems.append("%s: module folder has no mod.toml (not shippable in Release)" % name)
            continue
        if name not in allowed:
            problems.append("%s: not a Release module (not in JERICHO_RELEASE_MODS)" % name)

    if problems:
        for problem in problems:
            print("ERROR " + problem)
        print("")
        print("check_release_mods: %d problem(s) in package %s" % (len(problems), root))
        return 1

    print("check_release_mods: package clean (%s; %d folder(s) allowed: %s)"
          % (mods, len(allowed), ", ".join(sorted(allowed))))
    return 0


def check_registry(wanted):
    if not os.path.exists(REGISTRY):
        print("check_release_mods: %s is generated, not tracked; run `./premake5 gmake2` "
              "(or vs2019) in src_rebuild first" % os.path.relpath(REGISTRY, ROOT), file=sys.stderr)
        return 1
    registry = read(REGISTRY)
    if registry is None:
        return 1

    have, count = release_registry(registry)
    if have is None:
        print("check_release_mods: the release section is missing from jer_registry.c", file=sys.stderr)
        return 1

    have_set = set(have)
    problems = []

    # A runtime DLL addon is in JERICHO_RELEASE_MODS so the Release-only mirror
    # keeps its folder; it is loaded from disk at boot and is NOT linked into
    # the exe, so the generated registry must not name it. Only compiled-in
    # release mods belong in the registry table and its count.
    compiled_set = set()
    runtime_set = set()

    for mod in wanted:
        manifest = os.path.join(ROOT, "JERICHO", "MODS", mod, "mod.toml")
        if not os.path.isfile(manifest):
            problems.append("%s: JERICHO/MODS/%s/mod.toml is missing" % (mod, mod))
            continue
        if is_runtime_dll(mod):
            runtime_set.add(mod)
        else:
            compiled_set.add(mod)

    for mod in sorted(compiled_set - have_set):
        problems.append("%s: compiled-in release mod, but absent from the generated release registry" % mod)

    for mod in sorted(have_set - compiled_set):
        if mod in runtime_set:
            problems.append("%s: runtime DLL addon must not be in the generated release registry" % mod)
        else:
            problems.append("%s: in the generated release registry but not a compiled-in release mod" % mod)

    if count is None:
        problems.append("the generated release registry has no jer_registry_module_count")
    else:
        if count != len(have):
            problems.append("release registry says %d modules but lists %d" % (count, len(have)))
        if count != len(compiled_set):
            problems.append("release registry says %d modules but JERICHO_RELEASE_MODS has %d compiled-in mod(s)"
                            % (count, len(compiled_set)))

    if problems:
        for problem in problems:
            print("ERROR " + problem)
        print("")
        print("check_release_mods: %d problem(s)" % len(problems))
        return 1

    print("check_release_mods: clean (%d release mod(s): %s; %d compiled in, %d runtime DLL)"
          % (len(wanted), ", ".join(wanted), len(compiled_set), len(runtime_set)))
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    parser.add_argument("--ids", action="store_true",
                        help="print JERICHO_RELEASE_MODS ids, one per line, and exit")
    parser.add_argument("--package", metavar="DIR",
                        help="fail if a Release package tree contains a module folder "
                             "without mod.toml or a module not in the Release set")
    args = parser.parse_args(argv)

    wanted = load_release_ids()
    if wanted is None:
        return 1

    if args.ids:
        for mid in wanted:
            print(mid)
        return 0

    rc = 0
    if args.package:
        rc = check_package(args.package, wanted)
        # --package is used on a built tree; do not also require jer_registry.c.
        return rc
    return check_registry(wanted)


if __name__ == "__main__":
    sys.exit(main())
