"""jericho_runner.py - entry point of the frozen (PyInstaller) Windows tools.

One bundle, four exes, so players never need to install Python:

  jericho_py.exe     behaves like `python`: `jericho_py.exe script.py args`, `-c code`, `-m module`, `--version`.
                     The bake scripts (and anything that runs `sys.executable script.py`) keep working unchanged.
  SETUP_JERICHO.exe  the setup wizard (tools/jericho_setup) - GUI by default, CLI subcommands as before.
  BAKE_D1_CARS.exe   runs BAKE_D1_CARS.bat with the bundled interpreter (JERICHO_PY) instead of a system Python.

Every unhandled error writes JERICHO_TOOL_REPORT.txt beside the exe (tool, version, OS, arguments, traceback)
and says so, so a player can attach one file to an issue instead of describing a console window.
"""
import os
import platform
import runpy
import subprocess
import sys
import time
import traceback

FROZEN = getattr(sys, "frozen", False)
EXE = os.path.abspath(sys.executable if FROZEN else sys.argv[0])
HERE = os.path.dirname(EXE)
NAME = os.path.splitext(os.path.basename(EXE))[0].lower()
REPORT = os.path.join(HERE, "JERICHO_TOOL_REPORT.txt")


def _scrub(text):
    """Keep the player's Windows user name out of the report."""
    user = os.environ.get("USERNAME") or os.environ.get("USER") or ""
    return text.replace(user, "<user>") if len(user) > 2 else text


def write_report(tool, argv, exc_text):
    lines = [
        "JERICHO tool report - attach this file to your issue.",
        "time:    " + time.strftime("%Y-%m-%d %H:%M:%S"),
        "tool:    " + tool,
        "python:  " + sys.version.replace("\n", " "),
        "os:      " + platform.platform(),
        "frozen:  " + str(FROZEN),
        "folder:  " + HERE,
        "args:    " + " ".join(argv),
        "",
        exc_text,
    ]
    try:
        with open(REPORT, "w", encoding="utf-8") as f:
            f.write(_scrub("\n".join(lines)))
        return REPORT
    except OSError:
        return None


def fail(tool, argv):
    path = write_report(tool, argv, traceback.format_exc())
    print("\nSomething went wrong in %s." % tool, file=sys.stderr)
    if path:
        print("A report was written to:\n  %s\nPlease attach that file to your issue." % path, file=sys.stderr)
    pause()
    return 1


def pause():
    """Keep the window open when the exe was double-clicked (its own console)."""
    if os.name != "nt" or os.environ.get("JERICHO_NO_PAUSE"):
        return
    try:
        import ctypes
        pids = (ctypes.c_uint * 4)()
        if ctypes.windll.kernel32.GetConsoleProcessList(pids, 4) <= 1:
            input("\nPress Enter to close...")
    except Exception:
        pass


def run_python_like(args):
    """python-compatible: [options] script.py args | -c code args | -m module args | --version."""
    i = 0
    while i < len(args) and args[i].startswith("-") and args[i] not in ("-c", "-m", "-"):
        if args[i] in ("-V", "--version"):
            print("Python %s (JERICHO bundled)" % sys.version.split()[0])
            return 0
        i += 1
    if i >= len(args):
        print("Python %s (JERICHO bundled) - give a script, -c code or -m module." % sys.version.split()[0])
        return 0
    if args[i] == "-c":
        code = args[i + 1]
        sys.argv = ["-c"] + args[i + 2:]
        exec(compile(code, "<string>", "exec"), {"__name__": "__main__"})
        return 0
    if args[i] == "-m":
        mod = args[i + 1]
        if mod == "pip":
            print("pip is not available in the bundled tools; the packages the tools need are already included.")
            return 1
        sys.argv = [mod] + args[i + 2:]
        runpy.run_module(mod, run_name="__main__", alter_sys=True)
        return 0
    script = os.path.abspath(args[i])
    sys.argv = [script] + args[i + 1:]
    sys.path.insert(0, os.path.dirname(script))
    runpy.run_path(script, run_name="__main__")
    return 0


def run_setup(args):
    tools = os.path.join(HERE, "tools")
    if os.path.isdir(os.path.join(tools, "jericho_setup")):
        sys.path.insert(0, tools)
    from jericho_setup.cli import main
    return main(args) or 0


def run_bake(args):
    bat = os.path.join(HERE, "BAKE_D1_CARS.bat")
    if not os.path.isfile(bat):
        print("BAKE_D1_CARS.bat was not found beside this program (%s)." % HERE)
        return 1
    env = dict(os.environ, JERICHO_PY=os.path.join(HERE, "jericho_py.exe"), JERICHO_NO_PAUSE="1")
    return subprocess.call(["cmd", "/c", bat] + args, cwd=HERE, env=env)


def main():
    args = sys.argv[1:]
    tool = NAME
    try:
        if NAME.startswith("setup_jericho"):
            rc = run_setup(args)
        elif NAME.startswith("bake_d1_cars"):
            rc = run_bake(args)
        else:
            rc = run_python_like(args)
            tool = "python " + " ".join(args[:2])
        return rc
    except SystemExit as e:
        return e.code if isinstance(e.code, int) else (0 if e.code is None else 1)
    except KeyboardInterrupt:
        return 130
    except BaseException:
        return fail(tool, args)


if __name__ == "__main__":
    code = main()
    if code and NAME.startswith(("setup_jericho", "bake_d1_cars")):
        pause()
    sys.exit(code)
