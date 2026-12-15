"""Bring in a game folder the player already has (for example a hand-copied
DRIVER2/ or a REDRIVER2 install's DRIVER2/) instead of a disc image."""

import datetime
import os
import shutil

from . import SCHEMA, __version__
from .errors import SetupError
from .profiles import BY_ID, PROFILES, identify, paths_under_root, profile_for_serial, release_for_serial, serial_from_paths, serial_from_system_cnf
from .store import _sha1, _rmtree, _is_link, game_dir, load_game, save_game


def _walk(folder):
    out = []
    for base, _, names in os.walk(folder):
        for n in names:
            out.append(os.path.relpath(os.path.join(base, n), folder).replace(os.sep, "/"))
    return out


def import_folder(folder, games_dir, force_game=None, move=False, progress=None):
    """Copy (or move) an existing game folder into GAMES/. Returns the manifest."""
    progress = progress or (lambda *a: None)
    folder = os.path.abspath(os.path.expanduser(folder.strip().strip('"')))
    if not os.path.isdir(folder):
        raise SetupError("\"%s\" is not a folder." % folder, "the path has a typo or the folder was moved.",
                         "pick the folder that contains LEVELS (for example your DRIVER2 folder).")
    rels = _walk(folder)
    all_rels = list(rels)      # before the wrapper is stripped: the boot exe may sit outside it
    prof, root = identify(rels, force_game)
    mapping = paths_under_root(rels, root) if prof else {}
    if not prof:
        raise SetupError("\"%s\" does not look like a Driver game folder." % folder,
                         "it has no LEVELS folder with the game's .LEV files, or it is one folder too high or low.",
                         "pick the folder that directly contains LEVELS (DRIVER2\\LEVELS\\HAVANA.LEV should exist inside it). Use --game if you are sure.")
    if load_game(games_dir, prof.id):
        raise SetupError("%s is already set up in %s." % (prof.title, games_dir), "it was added before.",
                         "nothing to do. To replace it, delete GAMES/%s first." % prof.folder)
    dest = game_dir(games_dir, prof.id)
    if os.path.exists(dest):
        raise SetupError("%s already exists." % dest, "a previous import stopped half way.", "delete that folder and run again.")
    rels = list(mapping.keys())
    need = sum(os.path.getsize(os.path.join(folder, *r.split("/"))) for r in rels)
    from .install import _make_dir
    _make_dir(games_dir)
    same_drive = os.stat(folder).st_dev == os.stat(games_dir).st_dev
    if (not move or not same_drive) and shutil.disk_usage(games_dir).free < need * 1.05 + (64 << 20):
        raise SetupError("not enough free space: this folder is %d MB and %d MB is free." % (need >> 20, shutil.disk_usage(games_dir).free >> 20),
                         "the drive holding the games folder is nearly full.", "free some space or use --games-dir on a bigger drive.")
    tmp = os.path.join(games_dir, ".import-%d" % os.getpid())
    shutil.rmtree(tmp, ignore_errors=True)
    done = 0
    try:
        os.makedirs(tmp)
        for r in rels:
            stored = mapping[r]
            src, dst = os.path.join(folder, *r.split("/")), os.path.join(tmp, *stored.split("/"))
            os.makedirs(os.path.dirname(dst) or tmp, exist_ok=True)
            shutil.copy2(src, dst)      # copy first even for a move: the original goes only after the copy is verified
            done += os.path.getsize(src)
            progress("extracting", done, need, stored)
    except OSError as e:
        shutil.rmtree(tmp, ignore_errors=True)
        raise SetupError("could not copy (%s)." % (e.strerror or e), "the disk is full, or a file is locked by another program.",
                         "close the game and anything using the folder, free some space, and run again.")
    files = {}
    for r in rels:
        stored = mapping[r]
        p = os.path.join(tmp, *stored.split("/"))
        files[stored] = {"size": os.path.getsize(p), "sha1": _sha1(p), "disc": 1}
    os.replace(tmp, dest)
    # a folder copied straight off a disc still has SYSTEM.CNF beside LEVELS/; it names the release
    serial = ""
    for r in rels:
        if r.upper() == "SYSTEM.CNF" or r.upper().endswith("/SYSTEM.CNF"):
            try:
                with open(os.path.join(dest, *r.split("/")), "rb") as f:
                    serial = serial_from_system_cnf(f.read(4096))
            except OSError:
                pass
            if serial:
                break
    # no SYSTEM.CNF (or an unreadable one): the boot exe's file name is the same product code
    if not serial:
        serial = serial_from_paths(all_rels)
    rel = release_for_serial(serial)
    game = {"schema": SCHEMA, "id": prof.id, "title": prof.title, "profile": prof.id, "audio": [], "files": files,
            "game_root": "",
            "discs": [{"index": 1, "image": "folder: " + folder, "volume": "", "serial": serial,
                       "disc_no": profile_for_serial(serial)[1],
                       "region": rel["region"] if rel else "", "language": rel["language"] if rel else "", "audio_tracks": 0,
                       "added": datetime.datetime.now().isoformat(timespec="seconds"), "setup_version": __version__,
                       "moved": bool(move)}]}
    if rel:
        game["release"] = rel
    save_game(games_dir, game)
    if move:
        # copies are hash-recorded; only now remove the original (a link is removed,
        # never followed). Read-only files from a disc must be made writable first:
        # shutil.rmtree(..., ignore_errors=True) used to leave a remnant DRIVER/
        # (often with only FLAT.LEV) that then hid GAMES/DRIVER from the bake.
        if _is_link(folder):
            os.unlink(folder)
        else:
            try:
                _rmtree(folder)
            except OSError as e:
                raise SetupError(
                    "the game is in the games folder, but the original \"%s\" could not be removed (%s)."
                    % (folder, e.strerror or e),
                    "some files are read-only or in use by another program.",
                    "close the game and anything using that folder, delete or rename it, then run setup again so DRIVER/ can be linked to the games folder.")
    return game


def adopt_legacy(repo_root, games_dir):
    """Move DRIVER/, DRIVER2/, EURO43/ that sit beside JERICHO/ into GAMES/. Returns [game]."""
    out = []
    for p in PROFILES:
        if not p.legacy_dir:
            continue
        d = os.path.join(repo_root, p.legacy_dir)
        if os.path.isdir(d) and not load_game(games_dir, p.id):    # a link counts: it is unlinked, its target stays
            try:
                out.append(import_folder(d, games_dir, force_game=p.id, move=True))
            except SetupError:
                continue
    return out
