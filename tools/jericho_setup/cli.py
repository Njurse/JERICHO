"""Command line for JERICHO game setup. No arguments starts a guided prompt."""

import argparse
import os
import sys

from . import __version__
from .errors import SetupError
from .folderimport import adopt_legacy, import_folder
from .install import add_image, inspect
from .paths import register_existing
from .profiles import PROFILES, describe_release, release_of
from .store import (default_games_dir, find_repo_root, game_root_dir, heal_published, list_games, load_game,
                    published_ok, publish_game, verify_game)

IMAGE_EXT = (".cue", ".iso", ".bin", ".img", ".ccd")


def _mb(n):
    return "%d MB" % (n >> 20)


def _bar(stage, done, total, label):
    if stage == "extracting" and total:
        pct = int(done * 100 / total)
        sys.stdout.write("\r  extracting ... %3d%%  (%s of %s)" % (pct, _mb(done), _mb(total)))
        sys.stdout.flush()
        if done >= total:
            sys.stdout.write("\n")


def find_images(paths):
    """Image files in/under the given paths. A .cue hides its .bin."""
    found = []
    for p in paths:
        p = os.path.abspath(os.path.expanduser(p))
        if os.path.isfile(p):
            found.append(p)
            continue
        for base, _, names in os.walk(p):
            low = {n.lower(): n for n in names}
            for n in sorted(names):
                ext = os.path.splitext(n)[1].lower()
                if ext not in IMAGE_EXT:
                    continue
                if ext in (".bin", ".img") and os.path.splitext(n)[0].lower() + ".cue" in low:
                    continue
                if ext in (".bin", ".img") and os.path.getsize(os.path.join(base, n)) < (8 << 20):
                    continue            # extra audio tracks: tiny bins, not a disc
                found.append(os.path.join(base, n))
            if base.count(os.sep) - p.count(os.sep) >= 3:
                names[:] = []
    return found



def _detect_existing(a, games):
    """Record games already on disk from a previous run or a root DRIVER2/ folder."""
    root = getattr(a, "repo", None) or find_repo_root()
    if not root:
        return []
    found = register_existing(root, games)
    for g in found:
        print("  found existing %s" % g["title"])
    return found


def cmd_scan(a):
    imgs = find_images(a.paths)
    if not imgs:
        print("No disc images found. Look for files ending in .cue, .iso or .bin.")
        return 1
    for p in imgs:
        try:
            r = inspect(p)
            tag = r["title"] or "not a Driver disc"
            print("%s\n    %s  [%s]  %d files, %d music tracks, %s" % (p, tag, r["serial"] or r["volume"], r["files"], r["audio_tracks"], _mb(r["bytes"])))
        except SetupError as e:
            print("%s\n    skipped: %s" % (p, e.what))
    return 0


def _publish_after(games, game, repo=None, custom_games=False):
    """Link DRIVER*/ to what was just installed. Without this the game keeps saying \"not set up\"
    (it reads DRIVER2/, not GAMES/). Prints the result; a failure is a warning, not a crash."""
    if custom_games and not repo:
        print("  note: a custom --games-dir was given, so DRIVER2/ beside the game was not linked. Run: publish --repo <JERICHO folder>")
        return
    root = repo or find_repo_root()
    if not root:
        print("  warning: could not find the JERICHO folder, so DRIVER2/ was not linked. Run: publish --repo <folder>")
        return
    try:
        r = publish_game(games, game, root)
    except SetupError as e:
        print("  warning: " + e.what + " The game will not see these files until this is fixed.\n    cause: " + e.cause + "\n    to do: " + e.todo)
        return
    except OSError as e:
        print("  warning: could not link the game folder (%s)." % (e.strerror or e))
        return
    if r != "already":
        print("  linked: %s" % r)
    if not published_ok(root, game):
        print("  warning: %s does not have the files the game checks for yet (disc 2 only, or a half-copied folder?)." % game["title"])


def cmd_add(a):
    games = a.games_dir or default_games_dir()
    rc = 0
    targets = []
    for p in a.images:
        targets += (find_images([p]) or [p]) if os.path.isdir(os.path.expanduser(p)) else [p]
    for p in targets:
        print("Adding %s" % p)
        g = add_image(p, games, force_game=a.game, want_audio=not a.no_audio, force=a.force, progress=_bar)
        rel = describe_release(release_of(g))
        print("  done: %s%s (disc %d of this game, %d files so far)" % (g["title"], " " + rel if rel else "", len(g["discs"]), len(g["files"])))
        _publish_after(games, g, a.repo, bool(a.games_dir))
        for s in g.pop("_skipped", []):
            print("  note: skipped a file with an unsafe name: %s" % s)
        if g["id"] == "driver2" and len(g["discs"]) < 2:
            print("  tip: Driver 2 has two discs. Add disc 2 as well; it merges into the same folder.")
    return rc


def cmd_import(a):
    games = a.games_dir or default_games_dir()
    if a.folder:
        g = import_folder(a.folder, games, force_game=a.game, move=a.move, progress=_bar)
        print("\n  %s: %d files %s into %s" % (g["title"], len(g["files"]), "moved" if a.move else "copied", games))
        _publish_after(games, g, a.repo, bool(a.games_dir))
        return 0
    root = a.repo or find_repo_root()
    if not root:
        raise SetupError("could not find the JERICHO folder.", "setup was run from outside it.", "pass a folder to import, or --repo <path>.")
    got = adopt_legacy(root, games)
    for g in got:
        print("  moved your %s folder into %s" % (g["title"], games))
        publish_game(games, g, root)
    if not got:
        print("No hand-copied DRIVER/DRIVER2/EURO43 folders found beside JERICHO/ to move.")
    for t, r in (heal_published(games, root) if (a.repo or not a.games_dir) else []):
        print("  %s: %s" % (t, r))
    return 0


def cmd_list(a):
    games = a.games_dir or default_games_dir()
    _detect_existing(a, games)
    gs = list_games(games)
    print("Games folder: %s" % games)
    if not gs:
        print("  nothing set up yet. Run: python jericho_setup.py add <your .cue or .iso>")
    for g in gs:
        rel = describe_release(release_of(g))
        print("  %-16s %s%s, %d disc(s), %d files, %d music tracks" % (g["id"], g["title"], " [" + rel + "]" if rel else "", len(g["discs"]), len(g["files"]), len(g.get("audio", []))))
    return 0


def cmd_verify(a):
    games = a.games_dir or default_games_dir()
    _detect_existing(a, games)
    ids = [a.game] if a.game else [g["id"] for g in list_games(games)]
    bad = 0
    for i in ids:
        pr = verify_game(games, i)
        print("%s: %s" % (i, "ok" if not pr else "%d problem(s)" % len(pr)))
        for x in pr[:20]:
            print("    " + x)
        bad += bool(pr)
    return 1 if bad else 0


def cmd_publish(a):
    games = a.games_dir or default_games_dir()
    root = a.repo or find_repo_root()
    if not root:
        raise SetupError("could not find the JERICHO folder.", "setup was run from outside it.",
                         "run it from inside your JERICHO folder, or pass --repo <path>.")
    ids = [a.game] if a.game else [g["id"] for g in list_games(games)]
    for i in ids:
        g = load_game(games, i)
        if not g:
            raise SetupError("%s is not set up." % i, "it was never added.", "run: add <your disc image>")
        r = publish_game(games, g, root, "copy" if a.copy else "auto")
        if not a.quiet:
            print("%s -> %s" % (i, r))
        if not published_ok(root, g):
            print("warning: %s does not have the files the game checks for (DATA/FEFONT.BNK, GFX/FONT2.FNT): add Driver 2 disc 1 too, or re-import the full folder." % i)
    return 0


def cmd_doctor(a):
    games = a.games_dir or default_games_dir()
    print("Python      : %s" % sys.version.split()[0])
    try:
        import tkinter  # noqa: F401
        print("GUI toolkit : tkinter available")
    except ImportError:
        print("GUI toolkit : tkinter missing (Windows python.org installs include it; on Linux: sudo apt install python3-tk). The command line works without it.")
    try:
        import PIL  # noqa: F401
        print("Pillow      : available (needed by the car bake)")
    except ImportError:
        print("Pillow      : not installed (the bake installs it for you)")
    os.makedirs(games, exist_ok=True)
    import shutil
    print("Games folder: %s (%d GB free)" % (games, shutil.disk_usage(games).free >> 30))
    from .preflight import preflight
    for what, todo in preflight(find_repo_root(), games):
        print("PROBLEM     : %s\n  fix       : %s" % (what, todo))
    return 0


def interactive(a):
    games = a.games_dir or default_games_dir()
    print("JERICHO game setup %s\nGames will be stored in: %s\n" % (__version__, games))
    from .preflight import preflight
    for what, todo in preflight(None if a.games_dir else find_repo_root(), games) if not a.games_dir else []:
        print("WARNING: %s\n  %s\n" % (what, todo))
    found = _detect_existing(a, games)
    if found:
        print("Already set up from files on disk: %s.\n" % (", ".join(g["title"] for g in found)))
    print("Every game is optional: press Enter to skip one. For each you can give")
    print("a disc image (.cue or .iso; drag it onto this window), or a folder you")
    print("already have (such as your REDRIVER2 DRIVER2 folder, which is copied).\n")
    root = None if a.games_dir else find_repo_root()
    for t, r in (heal_published(games, root) if root else []):
        print("Repaired the game folder link for %s: %s\n" % (t, r))
    names = {"driver2": "Driver 2", "driver1": "Driver 1", "driver1-euro43": "Driver 1 Euro Demo 43 (for Beta Miami)", "driverpc": "Driver (PC)"}
    for p in PROFILES:
        if load_game(games, p.id) and p.id != "driver2":
            print("%s: already set up, skipping." % names[p.id])
            continue
        while True:
            more = "disc 1 or folder" if p.id == "driver2" and not load_game(games, p.id) else "disc 2" if p.id == "driver2" else "disc image or folder"
            if p.id == "driver2" and load_game(games, p.id) and len(load_game(games, p.id)["discs"]) >= 2:
                break
            v = input("%s - %s (Enter to skip)> " % (names[p.id], more)).strip().strip('"')
            if not v:
                break
            try:
                if os.path.isdir(v) and any(os.path.isdir(os.path.join(v, x)) and x.upper() == "LEVELS" for x in os.listdir(v)):
                    import_folder(v, games, force_game=p.id, progress=_bar)
                else:
                    for img in find_images([v]) or [v]:
                        add_image(img, games, force_game=p.id, progress=_bar)
                print("  added %s\n" % names[p.id])
                _publish_after(games, load_game(games, p.id), None, bool(a.games_dir))
                if p.id != "driver2":
                    break
            except SetupError as e:
                print(e.render())
    return cmd_list(a)


def build_parser():
    ap = argparse.ArgumentParser(prog="jericho_setup", description="Set up Driver game data for JERICHO.")
    ap.add_argument("--text", action="store_true", help="use the text prompt instead of the window")
    ap.add_argument("--games-dir", help="where games are stored (default: GAMES/ beside JERICHO/, or $JERICHO_GAMES_DIR)")
    sub = ap.add_subparsers(dest="cmd")
    s = sub.add_parser("scan", help="find disc images in a folder and say which game each is")
    s.add_argument("paths", nargs="+")
    s = sub.add_parser("add", help="extract one or more disc images into the games folder")
    s.add_argument("images", nargs="+")
    s.add_argument("--game", choices=["driver1", "driver1-euro43", "driver2", "driverpc"], help="skip auto-detection")
    s.add_argument("--no-audio", action="store_true", help="skip CD music tracks")
    s.add_argument("--force", action="store_true", help="extract again even if this disc was added")
    s.add_argument("--repo", help="the JERICHO folder (default: found from where setup lives)")
    s = sub.add_parser("import", help="bring in a game folder you already have (copies it; --move moves it). No folder = move the DRIVER2/ etc. sitting beside JERICHO/ into GAMES/")
    s.add_argument("folder", nargs="?")
    s.add_argument("--game", choices=["driver1", "driver1-euro43", "driver2", "driverpc"])
    s.add_argument("--move", action="store_true", help="move instead of copy (frees the original's disk space)")
    s.add_argument("--repo", help="the JERICHO folder")
    sub.add_parser("list", help="show what is set up")
    s = sub.add_parser("verify", help="check every extracted file against its recorded checksum")
    s.add_argument("game", nargs="?")
    s = sub.add_parser("publish", help="make DRIVER/ and DRIVER2/ beside the game point at GAMES/ (so the bake and game work unchanged)")
    s.add_argument("game", nargs="?")
    s.add_argument("--copy", action="store_true", help="copy instead of linking")
    s.add_argument("--quiet", action="store_true", help="print nothing on success")
    s.add_argument("--repo", help="the JERICHO folder")
    sub.add_parser("gui", help="open the setup window")
    sub.add_parser("doctor", help="check this computer is ready")
    return ap


def main(argv=None):
    a = build_parser().parse_args(argv)
    try:
        if a.cmd == "gui" or (not a.cmd and not a.text):
            try:
                from .gui import run as run_gui
                run_gui(a.games_dir)
                return 0
            except ImportError:
                print("The setup window needs tkinter, which this Python does not include.")
                print("(Windows: re-run the Python installer and tick \"tcl/tk\". Linux: sudo apt install python3-tk.)")
                print("Using the text prompt instead - it does the same job.\n")
            except Exception as e:      # no display, broken Tk
                if e.__class__.__name__ != "TclError":
                    raise
                print("The setup window could not open (%s). Using the text prompt instead.\n" % e)
        if not a.cmd:
            return interactive(a)
        return {"scan": cmd_scan, "add": cmd_add, "import": cmd_import, "list": cmd_list, "verify": cmd_verify,
                "publish": cmd_publish, "doctor": cmd_doctor}[a.cmd](a)
    except SetupError as e:
        print(e.render())
        return 1
    except KeyboardInterrupt:
        print("\nStopped. Anything half-written was cleaned up; run again to continue.")
        return 130
