#!/usr/bin/env python3
"""d1_pc_bake.py - build and verify the Driver 1 PC car banks (PC CARS 1, PC CARS 2,
PC TRAFFIC, PC NEWCASTLE) for the pcdriver1cars mod, from the player's own Driver (PC).

BAKE_D1_CARS runs this beside the PS1 Driver 1 cars. The source is the Driver (PC)
install that SETUP_JERICHO stores in GAMES/DRIVERPC (or a DRIVERPC/ folder beside the
script); nothing is written to it. With no Driver (PC) the step is skipped, not failed.

    python d1_pc_bake.py --version 14 [--d2 DRIVER2/LEVELS] [--force]

Output: JERICHO/MODS/pcdriver1cars/banks/<bank>/<NAME>.LEV, .LCF, .RAW and
<NAME>.portraits/, a BAKE_VERSION stamp, then a check that every file is on disk.
Exit code: 0 built / up to date / skipped, 1 a bank is missing or failed.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

# bank folder, bank name, portrait file prefix in assets/portraits/DRIVERPC, extra pc_bank args
BANKS = [
    ("pccars1", "PC CARS 1", "1", []),
    ("pccars2", "PC CARS 2", "2", []),
    ("pctraffic", "PC TRAFFIC", "T", []),
    ("pcnewcastle", "PC NEWCASTLE", "NC", ["--newcastle"]),
]


def find_ci(base, *names):
    """Case-insensitive path walk (a Windows-made folder on Linux keeps its own case)."""
    cur = base
    for n in names:
        if not os.path.isdir(cur):
            return None
        hit = next((e for e in os.listdir(cur) if e.lower() == n.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
    return cur


def first_dir(root, options):
    for opt in options:
        p = find_ci(root, *opt)
        if p and os.path.isdir(p):
            return p
    return None


def locate_tools(root):
    for base in (root, os.path.normpath(os.path.join(root, "..", "..", ".."))):
        t = os.path.join(base, "JERICHO", "MODS", "bake", "tools", "car")
        if os.path.isfile(os.path.join(t, "pc_bank.py")):
            return t
    return None


def portrait_dir(root):
    for base in (root, os.path.normpath(os.path.join(root, "..", "..", ".."))):
        p = os.path.join(base, "JERICHO", "MODS", "carhacks", "assets", "portraits", "DRIVERPC")
        if os.path.isdir(p):
            return p
    return None


def portrait_files(pdir, prefix):
    """{model number: png path} for '<prefix> <n>.png'."""
    got = {}
    if pdir:
        for n in os.listdir(pdir):
            stem, ext = os.path.splitext(n)
            parts = stem.split(" ")
            if ext.lower() == ".png" and len(parts) == 2 and parts[0] == prefix and parts[1].isdigit():
                got[int(parts[1])] = os.path.join(pdir, n)
    return got


def inject_portraits(bank_dir, name, pngs):
    """Copy each authored picture beside its car and point handling.json at it."""
    done = 0
    for model, src in sorted(pngs.items()):
        car = os.path.join(bank_dir, "cars", "%s_model%d" % (name, model))
        hj = os.path.join(car, "handling.json")
        if not os.path.isfile(hj):
            continue
        shutil.copyfile(src, os.path.join(car, "portrait.png"))
        with open(hj, "r", encoding="utf-8") as fh:
            h = json.load(fh)
        h.setdefault("textures", {})["portrait"] = "portrait.png"
        with open(hj, "w", encoding="utf-8") as fh:
            json.dump(h, fh, indent=2)
        done += 1
    return done


def verify(banks_dir, pdir):
    """List of problems; empty when every bank has its LEV/LCF and its portraits on disk."""
    bad = []
    for folder, name, prefix, _extra in BANKS:
        d = os.path.join(banks_dir, folder)
        for ext in (".LEV", ".LCF"):
            f = os.path.join(d, name + ext)
            if not os.path.isfile(f) or os.path.getsize(f) == 0:
                bad.append("%s: %s is missing" % (name, os.path.basename(f)))
        if portrait_files(pdir, prefix):
            raw = os.path.join(d, name + ".RAW")
            pdr = os.path.join(d, name + ".portraits")
            if not os.path.isfile(raw) or os.path.getsize(raw) == 0:
                bad.append("%s: %s.RAW (car-select pictures) is missing" % (name, name))
            if not os.path.isdir(pdr) or not any(e.lower().endswith(".raw") for e in os.listdir(pdr)):
                bad.append("%s: %s.portraits is missing or empty" % (name, name))
    return bad


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--version", default="0", help="the BAKE_VERSION of the calling script")
    ap.add_argument("--d2", help="Driver 2 LEVELS folder (default: GAMES/DRIVER2/LEVELS or DRIVER2/LEVELS)")
    ap.add_argument("--force", action="store_true", help="rebuild even when the stamp is current")
    ap.add_argument("--verify-only", action="store_true", help="only check the files, build nothing")
    ap.add_argument("--root", default=HERE)
    args = ap.parse_args(argv)
    root = os.path.abspath(args.root)

    banks_dir = os.path.join(root, "JERICHO", "MODS", "pcdriver1cars", "banks")
    pdir = portrait_dir(root)
    stamp = os.path.join(banks_dir, "BAKE_VERSION")

    levels = first_dir(root, [("GAMES", "DRIVERPC", "Levels"), ("DRIVERPC", "Levels")])
    have_pc = bool(levels and find_ci(levels, "miami_01.lev") and find_ci(levels, "Miami.d3d"))
    if args.verify_only:
        bad = verify(banks_dir, pdir)
        for b in bad:
            print("  PC cars: " + b)
        return 1 if bad else 0
    if not have_pc:
        print("  (no Driver (PC) found in GAMES\\DRIVERPC\\Levels -- PC CARS 1, PC CARS 2, PC TRAFFIC and")
        print("   PC NEWCASTLE stay out. Add Driver (PC) in SETUP_JERICHO, then run this again.)")
        return 0
    if not find_ci(levels, "NC_01.lev") or not find_ci(levels, "NC_01.d3d"):
        print("  note: this Driver (PC) has no NC_01 level -- PC NEWCASTLE will be skipped")

    cur = ""
    if os.path.isfile(stamp):
        with open(stamp, "r") as fh:
            cur = fh.read().strip()
    if cur == str(args.version) and not args.force and not verify(banks_dir, pdir):
        print("  PC cars are up to date (bake %s)." % cur)
        return 0

    tools = locate_tools(root)
    if not tools:
        print("PC cars: the bake tools (pc_bank.py) are missing from this copy of JERICHO.")
        return 1
    d2 = args.d2
    if not d2:
        try:
            tools = os.path.join(root, "tools")
            if tools not in sys.path:
                sys.path.insert(0, tools)
            from jericho_setup.paths import resolve
            d2 = resolve(root).get("D2") or None
        except Exception:
            d2 = first_dir(root, [("GAMES", "DRIVER2", "LEVELS"), ("DRIVER2", "LEVELS")])
    if not d2:
        print("PC cars: no Driver 2 LEVELS folder (GAMES/DRIVER2/LEVELS or DRIVER2/LEVELS) for the wheel and handling donors.")
        return 1
    d2 = os.path.abspath(d2)
    assets = os.path.join(tools, "out", "pcassets")
    os.makedirs(banks_dir, exist_ok=True)

    failed = []
    for folder, name, prefix, extra in BANKS:
        if extra and not (find_ci(levels, "NC_01.lev") and find_ci(levels, "NC_01.d3d")):
            continue
        bdir = os.path.join(banks_dir, folder)
        if os.path.isdir(bdir):
            shutil.rmtree(bdir, ignore_errors=True)
    # one pc_bank run per source level; Miami's three banks first, then Newcastle's
    runs = [([], os.path.join(assets, "miami"))]
    if find_ci(levels, "NC_01.lev") and find_ci(levels, "NC_01.d3d"):
        runs.append((["--newcastle"], os.path.join(assets, "nc")))
    for extra, adir in runs:
        print("  PC cars: reading %s ..." % ("Newcastle's cars" if extra else "Miami's cars"))
        # The red Buick export (Newcastle run) needs carhacks/assets/cars/REDBUICK/redcar.bmp,
        # which is not shipped, and its car is switched off (INCLUDE_RED_BUICK = False), so skip it.
        runner = ("import sys; sys.path.insert(0, sys.argv[1]); import pc_bank; "
                  "pc_bank.export_red_buick = lambda *a, **k: False; sys.exit(pc_bank.main(sys.argv[2:]))")
        rc = subprocess.call([sys.executable, "-c", runner, tools, "--levels", levels,
                              "--d2", d2, "--assets", adir, "--out", banks_dir] + extra)
        if rc:
            failed.append("pc_bank.py %s exited with %d" % (" ".join(extra) or "(Miami)", rc))

    sys.path.insert(0, tools)
    try:
        import pc_bank  # noqa: E402
    except Exception as e:  # missing Pillow etc.
        print("PC cars: could not load pc_bank.py (%s)" % e)
        return 1
    for folder, name, prefix, extra in BANKS:
        bdir = os.path.join(banks_dir, folder)
        if not os.path.isfile(os.path.join(bdir, "bank.json")):
            continue
        n = inject_portraits(bdir, name, portrait_files(pdir, prefix))
        print("  %s: %d car-select picture(s) attached" % (name, n))
        if not pc_bank.bake_and_install(bdir, name):
            failed.append("%s did not bake (see %s)" % (name, os.path.join(bdir, "bake.log")))
            continue
        # bake_and_install leaves the loose per-car pictures in build/; the game reads
        # <NAME>.portraits/ beside the LEV.
        built = os.path.join(bdir, "build", name + ".portraits")
        if os.path.isdir(built):
            shutil.rmtree(os.path.join(bdir, name + ".portraits"), ignore_errors=True)
            shutil.copytree(built, os.path.join(bdir, name + ".portraits"))

    bad = verify(banks_dir, pdir)
    for b in bad:
        print("  PC cars: " + b)
    if failed or bad:
        for f in failed:
            print("  PC cars: " + f)
        print("PC cars: NOT complete -- see the lines above.")
        return 1
    with open(stamp, "w") as fh:
        fh.write(str(args.version) + "\n")
    print("PC cars: done -- %s on disk with their pictures." % ", ".join(n for _f, n, _p, _e in BANKS
          if os.path.isfile(os.path.join(banks_dir, _f, n + ".LEV"))))
    return 0


if __name__ == "__main__":
    sys.exit(main())