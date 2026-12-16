#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Build backends and the execution context they receive."""

from __future__ import annotations

import os
import shutil
import subprocess
import sys

from jbuild.paths import (
    eprint,
    find_msbuild,
    find_premake,
    find_vcvars64,
    mods_dir,
)


# --------------------------------------------------------------------------
# Execution context handed to the backends
# --------------------------------------------------------------------------

class Ctx:
    def __init__(self, src, config, dry_run, jobs, backend, runtime=None):
        self.src = src
        self.config = config
        self.dry_run = dry_run
        self.jobs = jobs
        self.backend = backend
        # the JERICHO folder beside the exe. When it is a different tree from
        # the repo's (a dev build runs from bin/<cfg>/JERICHO), the store
        # installs compiled-in mods THERE, so premake has to scan it too.
        self.runtime = os.path.abspath(runtime) if runtime else None

    def extra_mods_dir(self):
        """The runtime MODS dir, unless it is the repo's own MODS dir."""
        if not self.runtime:
            return None
        mods = os.path.join(self.runtime, "MODS")
        if not os.path.isdir(mods):
            return None
        repo_mods = os.path.abspath(mods_dir(self.src)) if self.src else None
        if repo_mods and os.path.normcase(os.path.abspath(mods)) == os.path.normcase(repo_mods):
            return None
        return os.path.abspath(mods)

    def premake_env(self, base=None):
        env = dict(base if base is not None else os.environ)
        extra = self.extra_mods_dir()
        if extra:
            env["JERICHO_EXTRA_MODS"] = extra
        else:
            env.pop("JERICHO_EXTRA_MODS", None)
        return env

    def run(self, cmd, cwd=None, env=None):
        """Print and run a command. Returns its exit code (0 in dry-run).

        `cmd` is a list of argv (run directly) or a single string (run through
        the platform shell — needed on Windows when the command itself carries
        quotes, e.g. 'call "C:\\...\\vcvars64.bat" && cl ...').
        """
        shell = isinstance(cmd, str)
        printable = cmd if shell else " ".join(cmd)
        where = "" if cwd is None else "   (cwd %s)" % cwd
        print("[build] %s%s" % (printable, where), flush=True)
        if self.dry_run:
            return 0
        try:
            return subprocess.call(cmd, cwd=cwd, env=env, shell=shell)
        except FileNotFoundError as exc:
            eprint("[build] ERROR: %s" % exc)
            return 127
        except OSError as exc:
            eprint("[build] ERROR: %s" % exc)
            return 126


# --------------------------------------------------------------------------
# Backends — one per OS family. Add a class + @register_backend to port.
# --------------------------------------------------------------------------

BACKENDS = {}


def register_backend(cls):
    BACKENDS[cls.key] = cls
    return cls


def os_key():
    if os.name == "nt":
        return "windows"
    if sys.platform.startswith("linux"):
        return "linux"
    if sys.platform == "darwin":
        return "darwin"
    return sys.platform


def backend_for_os():
    key = os_key()
    if key not in BACKENDS:
        raise SystemExit(
            "build.py: no build backend for this OS (%s).\n"
            "To port: subclass Backend, implement its methods, and add\n"
            "    @register_backend\n"
            "    class MyBackend(Backend): key = %r; ...\n"
            "See the 'Porting to a new platform' JERICHO docs." % (key, key))
    return BACKENDS[key]()


class Backend:
    key = None
    lib_ext = ".so"

    # --- project generation -------------------------------------------------
    def premake_action(self):                       # pragma: no cover - abstract
        raise NotImplementedError

    def premake(self, ctx, mods_only=False):        # pragma: no cover - abstract
        raise NotImplementedError

    # --- per-step builds ----------------------------------------------------
    def build_deep_mod(self, ctx, mod_id):          # pragma: no cover - abstract
        raise NotImplementedError

    def build_exe(self, ctx):                       # pragma: no cover - abstract
        raise NotImplementedError

    def build_exports(self, ctx):
        raise SystemExit("build.py: exports.def is a Windows/MSVC mechanism; "
                         "on %s the exe exports its symbols with the linker's "
                         "--export-dynamic and no .def is needed." % self.key)

    def build_addons(self, ctx):                    # pragma: no cover - abstract
        raise NotImplementedError

    def build_sdk_addon(self, ctx, include, folder, mod_id, out):  # pragma: no cover
        raise NotImplementedError

    def make_config(self, ctx):
        return ctx.config


@register_backend
class WindowsBackend(Backend):
    key = "windows"
    lib_ext = ".dll"

    def premake_action(self):
        # vs2019 matches the original in-game flow; override for CI/locally.
        return os.environ.get("JERICHO_PREMAKE_ACTION", "vs2019")

    def _premake_env(self, ctx):
        env = dict(os.environ)
        deps = (("SDL2_DIR", "SDL2-2.30.2"),
                ("OPENAL_DIR", "openal-soft-1.23.1-bin"),
                ("JPEG_DIR", "jpeg-9d"))
        for var, sub in deps:
            p = os.path.join(ctx.src, "dependencies", sub)
            if os.path.isdir(p):
                env[var] = p
        return ctx.premake_env(env)

    def premake(self, ctx, mods_only=False):
        premake = find_premake(ctx.src)
        if mods_only:
            cmd = [premake, "--file=premake5_mods.lua", self.premake_action()]
        else:
            cmd = [premake, self.premake_action()]
        return ctx.run(cmd, cwd=ctx.src, env=self._premake_env(ctx))

    def _msbuild(self):
        mb = find_msbuild()
        if not mb:
            raise SystemExit("build.py: MSBuild not found - install the "
                             "Visual Studio 'Desktop development with C++' "
                             "workload, or run from a Developer Command Prompt.")
        return mb

    def _build_proj(self, ctx, proj, config):
        return ctx.run([self._msbuild(), proj,
                        "/p:Configuration=" + config, "/p:Platform=x64",
                        "/m", "/v:m", "/nologo"], cwd=ctx.src)

    def build_deep_mod(self, ctx, mod_id):
        return self._build_proj(ctx, os.path.join("build", "mod_%s.vcxproj" % mod_id),
                                ctx.config)

    def build_exe(self, ctx):
        return self._build_proj(ctx, os.path.join("build", "JERICHO.vcxproj"),
                                ctx.config)

    def build_exports(self, ctx):
        # Two-pass so the .def matches the build's own symbol set:
        #   1. link with a throwaway empty def -> writes the .map
        #   2. gen_exports reads the .map -> exports.def, then relink.
        exe = {"Release": "JERICHO", "Release_dev": "JERICHO_dev",
               "Debug": "JERICHO_dbg"}[ctx.config]
        def_path = os.path.join(ctx.src, "exports.def")
        gen = os.path.join(ctx.src, "bin", ctx.config, "gen_exports.exe")
        mapf = os.path.join(ctx.src, "bin", ctx.config, exe + ".map")

        print("[build] (pass 1) truncate %s to EXPORTS and link for the map" % def_path,
              flush=True)
        if not ctx.dry_run:
            with open(def_path, "w") as f:
                f.write("EXPORTS\n")
        rc = self.build_exe(ctx)
        if rc:
            return rc
        rc = ctx.run([gen, mapf, def_path], cwd=ctx.src)
        if rc:
            return rc
        print("[build] (pass 2) regenerate the def from the map, then relink",
              flush=True)
        return self.build_exe(ctx)

    def build_addons(self, ctx):
        rc = self.premake(ctx, mods_only=True)
        if rc:
            return rc
        # Match the game configuration: the addon links that config's import
        # library (JERICHO.lib / JERICHO_dev.lib / JERICHO_dbg.lib), and a dev
        # tree has only the dev one.
        return self._build_proj(ctx, os.path.join("build_mods", "JERICHO_MODS.sln"),
                                ctx.config)

    def build_sdk_addon(self, ctx, include, folder, mod_id, out):
        sources = [os.path.join(folder, f) for f in sorted(os.listdir(folder))
                   if f.lower().endswith(".c")]
        if not sources:
            raise SystemExit("build.py sdk: no .c sources in %s" % folder)

        lib_dir = os.path.join(os.path.dirname(include), "lib", "x64", "Release")
        parts = ['cl /nologo /LD /TP /EHsc /DNDEBUG /DJERICHO_MODULE_BUILD',
                 '/I"%s"' % include, '/I"%s"' % folder]
        parts += ['"%s"' % s for s in sources]
        parts.append('/link')
        if os.path.isfile(os.path.join(lib_dir, "JERICHO.lib")):
            parts.append('/LIBPATH:"%s"' % lib_dir)
            parts.append('JERICHO.lib')
        parts.append('/OUT:"%s"' % out)

        inner = " ".join(parts)
        vcvars = find_vcvars64()
        if vcvars:
            inner = 'call "%s" >nul && %s' % (vcvars, inner)
        # a single shell string: the command carries quotes (vcvars path, /I
        # paths), which subprocess would mangle if passed as one argv element.
        return ctx.run(inner, cwd=folder)


@register_backend
class LinuxBackend(Backend):
    key = "linux"
    lib_ext = ".so"

    def make_config(self, ctx):
        return {"Debug": "debug_x64", "Release": "release_x64",
                "Release_dev": "release_dev_x64"}[ctx.config]

    def premake_action(self):
        return "gmake2"

    def premake(self, ctx, mods_only=False):
        premake = find_premake(ctx.src)
        if mods_only:
            cmd = [premake, "--file=premake5_mods.lua", "gmake2"]
        else:
            cmd = [premake, "gmake2"]
        return ctx.run(cmd, cwd=ctx.src, env=ctx.premake_env())

    def _make(self, ctx, build_dir, target, config):
        make = shutil.which("make") or "make"
        cmd = [make, "-C", build_dir, "config=" + config]
        if target:
            cmd.append(target)
        cmd.append("-j%d" % ctx.jobs)
        return ctx.run(cmd, cwd=ctx.src)

    def build_deep_mod(self, ctx, mod_id):
        return self._make(ctx, "build", "mod_" + mod_id, self.make_config(ctx))

    def build_exe(self, ctx):
        # the make target is the premake PROJECT name, not the exe file name
        return self._make(ctx, "build", "JERICHO", self.make_config(ctx))

    def build_addons(self, ctx):
        rc = self.premake(ctx, mods_only=True)
        if rc:
            return rc
        # match the game configuration (release_x64 / release_dev_x64 / debug_x64)
        return self._make(ctx, "build_mods", None, self.make_config(ctx))

    def build_sdk_addon(self, ctx, include, folder, mod_id, out):
        sources = [os.path.join(folder, f) for f in sorted(os.listdir(folder))
                   if f.lower().endswith(".c")]
        if not sources:
            raise SystemExit("build.py sdk: no .c sources in %s" % folder)

        cc = os.environ.get("CC", "cc")
        # no import library on Linux: the addon .so resolves the game's symbols
        # from the --export-dynamic exe at dlopen() time.
        return ctx.run([cc, "-shared", "-fPIC", "-O2",
                        "-Wl,--allow-shlib-undefined", "-o", out,
                        "-I", include, "-I", folder] + sources, cwd=folder)
