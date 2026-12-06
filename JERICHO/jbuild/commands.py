#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""High-level build targets: game, mods, and the standalone SDK."""

from __future__ import annotations

import os
import shutil
import sys

from jbuild.paths import (
    SCRIPT_DIR,
    _is_build_release_mods_dir,
    addon_mods,
    deep_mods,
    eprint,
    jericho_dir,
    mods_dir,
    release_mods,
)


# --------------------------------------------------------------------------
# addon artifact copy (shared by all backends)
# --------------------------------------------------------------------------

def copy_addons(ctx):
    ext = ctx.backend.lib_ext
    root = mods_dir(ctx.src)
    targets = []

    def add_target(path):
        path = os.path.abspath(path)
        if path not in targets:
            targets.append(path)

    # the runtime JERICHO beside the exe for the configuration we just built.
    # A dev tree's runtime is bin/Release_dev, not bin/Release: without this the
    # addon was built but never installed, so the loader reported "no compiled
    # binary found" and the module's pause page was missing.
    rt = os.path.join(ctx.src, "bin", ctx.config, "JERICHO", "MODS")
    if os.path.isdir(os.path.dirname(rt)):
        add_target(rt)

    # addons are configuration-neutral, so an existing Release runtime still
    # gets them (CI builds Release with `--config Release`; older trees may have
    # both and run either).
    legacy = os.path.join(ctx.src, "bin", "Release", "JERICHO", "MODS")
    if os.path.isdir(os.path.dirname(legacy)):
        add_target(legacy)

    # when the driver itself runs from the runtime JERICHO folder, land them
    # right there too (the loader looks beside the exe).
    if ctx.runtime and os.path.basename(ctx.runtime) == "JERICHO":
        own = os.path.join(ctx.runtime, "MODS")
        if os.path.abspath(own) != os.path.abspath(root):
            add_target(own)
    elif os.path.basename(SCRIPT_DIR) == "JERICHO":
        own = os.path.join(SCRIPT_DIR, "MODS")
        if os.path.abspath(own) != os.path.abspath(root):
            add_target(own)

    if not targets:
        return 0

    # A Release package must not receive dev-only runtime addons
    # (debugorbit, example, directorbox, ...). copy_addons used to land
    # every addon in bin/Release as well as bin/<config>, which is how
    # those DLLs shipped without their mod.toml. Only addons named in
    # JERICHO_RELEASE_MODS (currently bake) go there. Release_dev, Debug,
    # and a player's runtime MODS folder still get every built addon.
    release_ids = release_mods(ctx.src)
    if release_ids is None:
        eprint("build.py: cannot read JERICHO_RELEASE_MODS from premake5.lua; "
               "refusing to copy runtime addons into bin/Release")

    for mid in addon_mods(ctx.src):
        built = os.path.join(root, mid, mid + ext)
        if not os.path.isfile(built):
            continue
        for t in targets:
            if _is_build_release_mods_dir(t, ctx.src) and (
                    release_ids is None or mid not in release_ids):
                if not ctx.dry_run:
                    print("[build] skip dev-only addon %s -> bin/Release" % mid, flush=True)
                continue
            dst = os.path.join(t, mid)
            if ctx.dry_run:
                print("[build] (dry-run) copy %s -> %s" % (built, dst), flush=True)
                continue
            os.makedirs(dst, exist_ok=True)
            shutil.copy2(built, dst)
    return 0


def copy_mod_assets(ctx):
    """Copy the compiled-in modules' runtime assets beside the exe.

    JMPPED.LEV is the self-contained Jericho pedestrian bake. The canonical
    copy ships with the mp mod at JERICHO/MODS/mp/JMPPED.LEV. A fresh build
    copies it to bin/<config>/JERICHO/MODS/mp/ and still places a copy at
    DRIVER2/LEVELS/JMPPED.LEV so older fallback lookups keep working. A
    missing bake is not a build failure -- the engine falls back to Havana's
    streamed pages.

    Source order: the mp-mod copy, then BAKE's ped suite, then the old mp
    tools path for trees that have not updated the submodules yet.
    """
    src = os.path.join(mods_dir(ctx.src), "mp", "JMPPED.LEV")

    if not os.path.isfile(src):
        src = os.path.join(mods_dir(ctx.src), "bake", "tools", "ped", "JMPPED.LEV")

    if not os.path.isfile(src):
        src = os.path.join(mods_dir(ctx.src), "mp", "tools", "JMPPED.LEV")

    if not os.path.isfile(src):
        return 0

    bin_root = os.path.join(ctx.src, "bin", ctx.config)
    targets = [
        os.path.join(bin_root, "JERICHO", "MODS", "mp"),
        os.path.join(bin_root, "DRIVER2", "LEVELS"),
    ]

    # A runtime JERICHO beside the exe: the game root is its parent. The repo's
    # own JERICHO is NOT a runtime layout -- copying there would create a stray
    # DRIVER2/ tree at the repository root.
    if (ctx.runtime and os.path.basename(ctx.runtime) == "JERICHO" and
            os.path.abspath(ctx.runtime) != jericho_dir(ctx.src)):
        game_root = os.path.dirname(ctx.runtime)
        targets.append(os.path.join(ctx.runtime, "MODS", "mp"))
        targets.append(os.path.join(game_root, "DRIVER2", "LEVELS"))

    for target in targets:
        if ctx.dry_run:
            print("[build] (dry-run) copy %s -> %s" %
                  (src, os.path.join(target, "JMPPED.LEV")), flush=True)
            continue

        os.makedirs(target, exist_ok=True)
        shutil.copy2(src, os.path.join(target, "JMPPED.LEV"))

    return 0


# --------------------------------------------------------------------------
# commands
# --------------------------------------------------------------------------

def codegen_deep_mod(ctx, mod_id):
    """Run a module's build-time data generator, if it ships one.

    A deep module may keep authored data (JSON) and generate a C table from it.
    The generator is a tool under <mod>/tools/gen_profiles.py; run it before
    compiling so an edited JSON file cannot be compiled stale.
    """
    tool = os.path.join(mods_dir(ctx.src), mod_id, "tools", "gen_profiles.py")
    if not os.path.isfile(tool):
        return 0
    print("[build] generate profile data for %s" % mod_id, flush=True)
    return ctx.run([sys.executable, tool], cwd=os.path.dirname(tool))


def codegen_deep_mods(ctx):
    for mid in deep_mods(ctx.src):
        rc = codegen_deep_mod(ctx, mid)
        if rc:
            return rc
    return 0


def do_game(ctx, step, mod_id):
    b = ctx.backend
    if step == "premake":
        rc = codegen_deep_mods(ctx)
        if rc:
            return rc
        return b.premake(ctx)
    if step == "mod":
        if not mod_id:
            raise SystemExit("build.py: 'game mod' needs a module id")
        rc = codegen_deep_mod(ctx, mod_id)
        if rc:
            return rc
        rc = b.build_deep_mod(ctx, mod_id)
        if rc:
            return rc
        return copy_mod_assets(ctx) if mod_id == "mp" else 0
    if step == "exe":
        return b.build_exe(ctx)
    if step == "exports":
        return b.build_exports(ctx)
    if step in (None, "", "all"):
        rc = codegen_deep_mods(ctx)
        if rc:
            return rc
        rc = b.premake(ctx)
        if rc:
            return rc
        for mid in deep_mods(ctx.src):
            print("[build] deep module: %s" % mid, flush=True)
            rc = b.build_deep_mod(ctx, mid)
            if rc:
                return rc
        rc = copy_mod_assets(ctx)
        if rc:
            return rc
        return b.build_exe(ctx)
    raise SystemExit("build.py: unknown game step %r "
                     "(premake|mod <id>|exe|exports|all)" % step)


def do_mods(ctx):
    rc = ctx.backend.build_addons(ctx)
    if rc:
        return rc
    return copy_addons(ctx)


def resolve_sdk_dir(src_dir=None):
    """Locate the JERICHO SDK folder.

    A build.py (and jbuild/) copied INTO the SDK folder is standalone (the SDK
    is its own directory); otherwise the SDK is JERICHO/sdk beside this script,
    or beside src_rebuild.
    """
    if os.path.isfile(os.path.join(SCRIPT_DIR, "include", "jericho.h")):
        return SCRIPT_DIR

    cand = os.path.join(SCRIPT_DIR, "sdk")
    if os.path.isfile(os.path.join(cand, "include", "jericho.h")):
        return cand

    if src_dir:
        cand = os.path.join(jericho_dir(src_dir), "sdk")
        if os.path.isfile(os.path.join(cand, "include", "jericho.h")):
            return cand

    return None


def do_sdk(ctx, mod_arg):
    sdk_dir = resolve_sdk_dir(ctx.src or None)
    if sdk_dir is None:
        raise SystemExit("build.py sdk: cannot find the JERICHO SDK - copy build.py and "
                         "the jbuild/ package into the SDK folder, or pass the addon folder by path.")

    include = os.path.join(sdk_dir, "include")

    folder = os.path.abspath(mod_arg) if mod_arg else os.path.join(sdk_dir, "example")
    if not os.path.isdir(folder):
        raise SystemExit("build.py sdk: %s is not a folder" % folder)
    if not os.path.isfile(os.path.join(folder, "mod.toml")):
        raise SystemExit("build.py sdk: %s has no mod.toml (not an addon folder)" % folder)

    mod_id = os.path.basename(os.path.normpath(folder))
    out = os.path.join(folder, mod_id + ctx.backend.lib_ext)

    print("[build] sdk addon: %s -> %s" % (folder, out), flush=True)
    return ctx.backend.build_sdk_addon(ctx, include, folder, mod_id, out)
