#!/usr/bin/env python3
"""check_release_leak.py <package folder> - fail when unreleased work is in a Release package.

Ragdoll/stumble/anim (pedhacks) and d2pl live in the repo but ship in neither the Release package
nor the mod store until announced. Dev packages (Release_dev) are not checked.
    python tools/check_release_leak.py src_rebuild/bin/Release
"""
import os
import sys

BLOCK_DIRS = {"ragdoll", "d2pl", "stumble"}
BLOCK_PATHS = ("jericho/mods/pedhacks/anim", "jericho/mods/pedhacks/anims", "jericho/mods/pedhacks/ragdoll")


def main(root):
    bad = []
    for base, dirs, files in os.walk(root):
        rel = os.path.relpath(base, root).replace(os.sep, "/").lower()
        for n in dirs + files:
            p = (rel + "/" + n).lower().lstrip("./")
            if n.lower() in BLOCK_DIRS or any(p == b or p.startswith(b + "/") for b in BLOCK_PATHS):
                bad.append(p)
    if bad:
        print("RELEASE LEAK: unreleased work is in the package %s:" % root)
        for b in sorted(set(bad))[:40]:
            print("  " + b)
        return 1
    print("release leak check: clean (%s)" % root)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]) if len(sys.argv) > 1 else 2)
