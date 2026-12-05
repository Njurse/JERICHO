#!/usr/bin/env python3
"""Install the Python packages listed in this package's requirements.txt files.

SETUP_JERICHO and the BAKE_*.bat / .sh entry points run this with the same
Python they use for the rest of the work:

    python -m pip install -r <requirements.txt> --disable-pip-version-check

--user is tried first (no admin rights); the plain form is the fallback for a
virtual environment or a Python that rejects --user. An already-satisfied
environment is a no-op: a stamp of the file hash plus this interpreter skips
pip on a rerun, and a failed (offline) pip is not an error when every package
already imports. When something is actually missing, a clear message is
printed and the exit code is 1.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import re
import subprocess
import sys

PREFIX = "[deps]"

# Pip name -> the import the tools actually use.
IMPORT_NAME = {
    "pillow": "PIL",
    "customtkinter": "customtkinter",
    "numpy": "numpy",
    "pygame": "pygame",
    "pygame-ce": "pygame",
    "pyopengl": "OpenGL",
}

# Requirements files, relative to the JERICHO folder (the one with
# SETUP_JERICHO / BAKE_D1_CARS). First match of each real path is kept.
RELATIVE_REQS = (
    "requirements.txt",
    os.path.join("tools", "car", "requirements.txt"),
    os.path.join("JERICHO", "MODS", "bake", "tools", "requirements.txt"),
    os.path.join("JERICHO", "MODS", "bake", "tools", "car", "requirements.txt"),
)


def _run(command, **kwargs):
    """The one place a subprocess is started, so tests can replace it."""
    return subprocess.run(command, **kwargs)


def find_root(start=None):
    """The JERICHO folder that holds SETUP_JERICHO or BAKE_D1_CARS."""
    cur = os.path.abspath(start or os.getcwd())
    here = os.path.dirname(os.path.abspath(__file__))
    candidates = [cur, os.path.dirname(os.path.dirname(here))]
    seen = set()
    for base in candidates:
        walk = base
        for _ in range(8):
            if walk in seen:
                break
            seen.add(walk)
            if os.path.isfile(os.path.join(walk, "SETUP_JERICHO.bat")) or os.path.isfile(
                os.path.join(walk, "BAKE_D1_CARS.bat")
            ) or os.path.isfile(os.path.join(walk, "jericho_setup.py")):
                return walk
            parent = os.path.dirname(walk)
            if parent == walk:
                break
            walk = parent
    return cur


def requirement_files(root):
    """Existing requirements.txt files that apply to setup or the bake."""
    found = []
    seen = set()
    for rel in RELATIVE_REQS:
        path = os.path.normpath(os.path.join(root, rel))
        try:
            key = os.path.normcase(os.path.realpath(path))
        except OSError:
            key = os.path.normcase(os.path.abspath(path))
        if key in seen or not os.path.isfile(path):
            continue
        seen.add(key)
        found.append(path)
    return found


def packages_from(path):
    """Package names in a requirements file, without pins, extras or comments."""
    names = []
    with open(path, "r", encoding="utf-8") as fh:
        for raw in fh:
            line = raw.strip()
            if not line or line.startswith("#") or line.startswith("-"):
                continue
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            name = re.split(r"[=<>!~\[]", line, maxsplit=1)[0].strip()
            if name:
                names.append(name)
    return names


def import_name(package):
    return IMPORT_NAME.get(package.lower(), package)


def cache_dir():
    override = os.environ.get("JERICHO_REQS_CACHE")
    if override:
        return override
    if sys.platform == "win32":
        base = os.environ.get("LOCALAPPDATA") or os.environ.get("TEMP") or os.getcwd()
    else:
        base = os.environ.get("XDG_CACHE_HOME") or os.path.join(os.path.expanduser("~"), ".cache")
    return os.path.join(base, "JERICHO", "pip-reqs")


def _file_hash(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        h.update(fh.read())
    h.update(b"\0")
    h.update(sys.executable.encode("utf-8", "replace"))
    return h.hexdigest()


def stamp_path(req):
    return os.path.join(cache_dir(), _file_hash(req) + ".stamp")


def stamp_matches(req):
    return os.path.isfile(stamp_path(req))


def write_stamp(req):
    path = stamp_path(req)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(_file_hash(req) + "\n")


def module_available(name):
    try:
        result = _run(
            [sys.executable, "-c", "import " + name],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
    except OSError:
        return False
    return result.returncode == 0


def all_importable(packages):
    return all(module_available(import_name(p)) for p in packages)


def pip_available():
    result = _run(
        [sys.executable, "-m", "pip", "--version"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    return result.returncode == 0


def ensure_pip():
    if pip_available():
        return True
    print("%s pip is missing - bootstrapping it with ensurepip ..." % PREFIX)
    _run([sys.executable, "-m", "ensurepip", "--upgrade"])
    return pip_available()


def in_venv():
    """True inside a virtual environment, where pip rejects --user."""
    if os.environ.get("VIRTUAL_ENV"):
        return True
    return sys.prefix != getattr(sys, "base_prefix", sys.prefix)


def install_commands(req):
    """The installs to try, in order: --user first, then plain (venv)."""
    plain = [sys.executable, "-m", "pip", "install",
             "--disable-pip-version-check", "-r", req]
    if in_venv():
        return [plain]
    return [
        [sys.executable, "-m", "pip", "install", "--user",
         "--disable-pip-version-check", "-r", req],
        plain,
    ]


def install_requirements(req):
    for command in install_commands(req):
        print("%s   %s" % (PREFIX, " ".join(command)))
        if _run(command).returncode == 0:
            return True
    return False


def ensure_file(req, install=True):
    """Make one requirements file satisfied. Returns True if it is."""
    packages = packages_from(req)
    if not packages:
        return True
    if stamp_matches(req):
        print("%s %s: already installed" % (PREFIX, req))
        return True
    if install:
        if not ensure_pip():
            print("%s pip is not available for %s" % (PREFIX, sys.executable))
        elif install_requirements(req):
            write_stamp(req)
            print("%s %s: installed" % (PREFIX, req))
            return True
        # Offline or pip refused: still ok if everything already imports.
        if all_importable(packages):
            write_stamp(req)
            print("%s %s: already satisfied (install was skipped or failed)" % (PREFIX, req))
            return True
        print("%s could not install from %s" % (PREFIX, req))
        print("%s Python: %s" % (PREFIX, sys.executable))
        print("%s connect to the internet and run this again, or install it by hand:" % PREFIX)
        print('%s   "%s" -m pip install --user --disable-pip-version-check -r "%s"'
              % (PREFIX, sys.executable, req))
        return False
    if all_importable(packages):
        return True
    missing = [p for p in packages if not module_available(import_name(p))]
    print("%s %s: MISSING %s" % (PREFIX, req, ", ".join(missing)))
    return False


def ensure(root=None, install=True):
    """Install every applicable requirements.txt under root. Returns 0 or 1."""
    root = find_root(root)
    files = requirement_files(root)
    if not files:
        print("%s no requirements.txt found under %s" % (PREFIX, root))
        return 0
    print("%s checking Python packages for %s ..." % (PREFIX, sys.executable))
    ok = True
    for req in files:
        if not ensure_file(req, install=install):
            ok = False
    if ok:
        print("%s Python packages are ready." % PREFIX)
        return 0
    return 1


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Install the Python packages in this package's requirements.txt files.")
    parser.add_argument(
        "--check", action="store_true",
        help="only report; never install anything")
    parser.add_argument(
        "--root",
        help="JERICHO folder to search (default: this checkout or the current directory)")
    args = parser.parse_args(argv)
    return ensure(root=args.root, install=not args.check)


if __name__ == "__main__":
    sys.exit(main())
