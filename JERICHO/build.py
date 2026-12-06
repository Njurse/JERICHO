#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""JERICHO cross-platform build driver.

This is the single source of truth for every JERICHO build step, on every
OS. Windows and Linux run *this same script*; each OS supplies a backend
(see BACKENDS below) that knows how to generate project files and call the
compiler. The in-game "Compile Mods" flow (jer_compile.c) and the developer
entry points (JERICHO/build_game.bat|.sh, JERICHO/build_mods.bat|.sh,
JERICHO/build_restart.bat|.sh) all call this script, so the build logic
lives in exactly one place.

The implementation lives in the jbuild/ package beside this file.

Usage
-----
    build.py game premake            generate the game project files
    build.py game mod <id>           build one compiled-in (deep) module
    build.py game exe                link the game executable
    build.py game exports            (Windows) two-pass exports.def + relink
    build.py game                    premake + every deep mod + the exe
    build.py mods                    build every runtime addon (DLL / .so)
    build.py sdk [<mod-folder>]      build one addon against the standalone SDK

Common options
--------------
    --src DIR       the src_rebuild tree (default: auto-detected)
    --runtime DIR   the JERICHO folder beside the exe (default: this script's)
    --config NAME   Release | Release_dev | Debug   (default: Release_dev)
    --jobs N        parallel jobs for make        (default: CPU count)
    --dry-run       print the commands instead of running them

Porting to a new OS
-------------------
Subclass Backend in jbuild/backends.py, implement its small method set, and
register the class with @register_backend. Nothing outside jbuild has to
change. When the OS is not in BACKENDS the driver exits with instructions
rather than silently doing nothing.
"""

from __future__ import annotations

import argparse
import os
import sys

from jbuild.backends import (
    BACKENDS,
    Backend,
    Ctx,
    LinuxBackend,
    WindowsBackend,
    backend_for_os,
    os_key,
    register_backend,
)
from jbuild.commands import (
    codegen_deep_mod,
    codegen_deep_mods,
    copy_addons,
    copy_mod_assets,
    do_game,
    do_mods,
    do_sdk,
    resolve_sdk_dir,
)
from jbuild.paths import (
    CONFIGS,
    DEFAULT_CONFIG,
    SCRIPT_DIR,
    _is_build_release_mods_dir,
    _mod_runtime,
    _vswhere_find,
    addon_mods,
    canonical_config,
    data_mods,
    deep_mods,
    eprint,
    find_msbuild,
    find_premake,
    find_src_dir,
    find_vcvars64,
    find_vswhere,
    jericho_dir,
    mods_dir,
    parse_mod_toml,
    release_mods,
    scan_mods,
)


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)

    p = argparse.ArgumentParser(
        prog="build.py",
        description="JERICHO cross-platform build driver.")
    p.add_argument("target", nargs="?", default="game",
                   choices=["game", "mods", "sdk"])
    p.add_argument("step", nargs="?", default=None,
                   help="premake|mod|exe|exports|all (game); <mod-folder> (sdk)")
    p.add_argument("id", nargs="?", default=None, help="module id for 'game mod <id>'")
    p.add_argument("--src", default=None, help="the src_rebuild tree")
    p.add_argument("--runtime", default=None,
                   help="the JERICHO folder beside the exe (default: this script's "
                        "folder when it is a JERICHO runtime)")
    p.add_argument("--config", default=os.environ.get("JERICHO_BUILD_CONFIG", DEFAULT_CONFIG))
    p.add_argument("--jobs", type=int, default=0)
    p.add_argument("--dry-run", action="store_true")
    args = p.parse_args(argv)

    # tolerate an empty or quote-wrapped --src (a batch shim can hand us "").
    src_arg = (args.src or "").strip().strip('"')
    src = find_src_dir(src_arg)
    config = canonical_config(args.config)
    jobs = args.jobs if args.jobs > 0 else (os.cpu_count() or 4)

    runtime = (args.runtime or "").strip().strip('"')
    if not runtime:
        # the driver usually lives in the JERICHO folder beside the exe
        runtime = SCRIPT_DIR
    ctx = Ctx(src or "", config, args.dry_run, jobs, backend_for_os(), runtime)

    print("[build] JERICHO driver | os=%s config=%s jobs=%d src=%s%s"
          % (ctx.backend.key, config, jobs, src or "(none)",
             "  [dry-run]" if args.dry_run else ""),
          flush=True)
    if ctx.extra_mods_dir():
        print("[build] runtime MODS: %s" % ctx.extra_mods_dir(), flush=True)

    if args.target == "sdk":
        return do_sdk(ctx, args.step)

    if src is None:
        raise SystemExit("build.py: could not find src_rebuild (pass --src).")

    if args.target == "game":
        return do_game(ctx, args.step, args.id)
    if args.target == "mods":
        return do_mods(ctx)
    raise SystemExit("build.py: unknown target %r" % args.target)


if __name__ == "__main__":
    sys.exit(main())
