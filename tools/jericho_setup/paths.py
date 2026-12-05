"""Locate Driver game folders for the bake and for setup.

0.14 keeps the files in GAMES/<GAME>/. Setup also tries to junction
DRIVER2/ (and DRIVER/, EURO43/) at the install root onto that folder, but
the junction is optional: it can fail when a leftover folder is in the way,
the drive does not allow links, files arrived read-only, or the path has
characters that confuse `if exist` in cmd.exe. The bake therefore resolves
GAMES/<GAME> directly (including game.json's game_root) and only falls
back to a root folder. It never requires the junction.
"""

from __future__ import print_function

import argparse
import datetime
import os
import sys

from . import SCHEMA, __version__
from .profiles import BY_ID, PROFILES, identify
from .store import (
    _sha1,
    default_games_dir,
    find_repo_root,
    flatten_game_wrapper,
    game_dir,
    load_game,
    save_game,
)


def _find_ci(base, *names):
    """Case-insensitive walk. A Windows-made folder on Linux keeps its own case."""
    cur = base
    for n in names:
        if not os.path.isdir(cur):
            return None
        hit = next((e for e in os.listdir(cur) if e.lower() == n.lower()), None)
        if hit is None:
            return None
        cur = os.path.join(cur, hit)
    return cur


def _levels_dir(base):
    """The LEVELS (or PC Levels) folder under base, or base itself if it is one."""
    if not base or not os.path.isdir(base):
        return None
    for name in ("LEVELS", "Levels"):
        hit = _find_ci(base, name)
        if hit:
            return hit
    try:
        names = os.listdir(base)
    except OSError:
        return None
    if any(n.upper().endswith(".LEV") for n in names):
        return base
    return None


def _has_any_lev(levels, names):
    if not levels or not os.path.isdir(levels):
        return False
    try:
        have = {n.lower() for n in os.listdir(levels)}
    except OSError:
        return False
    return any(name.lower() in have for name in names)


def _marker_names(prof):
    """Level file names that mean this game is present (any one is enough)."""
    if prof.id == "driverpc":
        return ("miami_01.lev",)
    names = list(prof.required) + list(prof.any_of) + list(prof.leaf_any_of)
    return tuple(n.split("/")[-1] for n in names if n.lower().endswith(".lev") or "/" in n)


def _looks_like(base, prof):
    return _has_any_lev(_levels_dir(base), _marker_names(prof))


def _join_root(base, rel):
    rel = "/".join(p for p in (rel or "").replace("\\", "/").split("/") if p)
    return os.path.join(base, *rel.split("/")) if rel else base


def candidate_bases(repo_root, games_dir, prof, game=None):
    """Folders that may hold LEVELS/, GAMES first, root junction last.

    Yields (base, kind) where kind is "games" or "legacy".
    """
    folder = prof.folder
    seen = set()

    def emit(path, kind):
        if not path:
            return
        try:
            key = os.path.normcase(os.path.realpath(path))
        except OSError:
            key = os.path.normcase(os.path.abspath(path))
        if key in seen or not os.path.isdir(path):
            return
        seen.add(key)
        yield_box.append((os.path.abspath(path), kind))

    yield_box = []
    gdir = os.path.join(games_dir, folder) if games_dir else None
    game = game or (load_game(games_dir, prof.id) if games_dir else None)

    # Manifest-preferred locations first (external_path, game_root, old files/).
    if game and games_dir:
        ext = game.get("external_path")
        if ext:
            emit(_join_root(ext, game.get("game_root", "")), "legacy" if not _under(ext, games_dir) else "games")
        emit(_join_root(game_dir(games_dir, prof.id), game.get("game_root", "")), "games")

    if gdir:
        emit(gdir, "games")
        emit(os.path.join(gdir, folder), "games")          # one folder too deep
        emit(os.path.join(gdir, "files"), "games")         # earlier 0.14 layout
    # Earlier 0.14 also used GAMES/<id>/files
    if games_dir:
        emit(os.path.join(games_dir, prof.id, "files"), "games")
        emit(os.path.join(games_dir, prof.id), "games")

    if repo_root and prof.legacy_dir:
        emit(os.path.join(repo_root, prof.legacy_dir), "legacy")

    return yield_box


def _under(path, parent):
    try:
        path, parent = os.path.abspath(path), os.path.abspath(parent)
        return os.path.normcase(path) == os.path.normcase(parent) or os.path.normcase(path).startswith(
            os.path.normcase(parent) + os.sep
        )
    except OSError:
        return False


def find_game(repo_root, games_dir, game_id):
    """The folder that holds LEVELS/ for this game, or None.

    Prefers a GAMES/<GAME> copy over a root DRIVER2/ (etc.) folder.
    """
    prof = BY_ID[game_id]
    game = load_game(games_dir, game_id) if games_dir else None
    for base, _kind in candidate_bases(repo_root, games_dir, prof, game=game):
        if _looks_like(base, prof):
            return base
    return None


def _sound_file(base, levels, name):
    """SOUND/<name> in the game folder that holds LEVELS, wherever that folder is nested.

    base is the folder find_game() chose and levels its LEVELS folder. When the .LEV
    files sit in base itself (a flat copy), SOUND is a sibling of base instead.
    """
    homes = [base]
    if levels and os.path.normcase(os.path.abspath(levels)) == os.path.normcase(os.path.abspath(base)):
        homes.append(os.path.dirname(os.path.abspath(base)))
    for home in homes:
        hit = _find_ci(home, "SOUND", name)
        if hit and os.path.isfile(hit):
            return os.path.abspath(hit)
    return ""


def resolve(repo_root, games_dir=None):
    """Absolute paths the bake scripts need. Missing games are omitted or empty."""
    repo_root = os.path.abspath(repo_root) if repo_root else None
    games_dir = os.path.abspath(games_dir) if games_dir else (
        default_games_dir(repo_root) if repo_root else None
    )
    out = {
        "ROOT": repo_root or "",
        "GAMES": games_dir or "",
        "LEV": "",
        "D2": "",
        "D2ROOT": "",
        "D2MISSIONS": "",
        "EURO43": "",
        "EURO43LEV": "",
        "HAVE_D2": "0",
        "HAVE_D1": "0",
        "BETA": "0",
        "VOICES": "",
        "SBK": "",
    }

    d2 = find_game(repo_root, games_dir, "driver2")
    if d2:
        levels = _levels_dir(d2)
        out["D2ROOT"] = os.path.abspath(d2)
        out["D2"] = os.path.abspath(levels or d2)
        missions = _find_ci(d2, "MISSIONS")
        out["D2MISSIONS"] = os.path.abspath(missions) if missions else os.path.join(out["D2ROOT"], "MISSIONS")
        if _has_any_lev(out["D2"], ("HAVANA.LEV",)):
            out["HAVE_D2"] = "1"

    d1 = find_game(repo_root, games_dir, "driver1")
    if d1:
        levels = _levels_dir(d1)
        out["LEV"] = os.path.abspath(levels or d1)
        if _has_any_lev(out["LEV"], ("MIAMI.LEV",)):
            out["HAVE_D1"] = "1"
        out["VOICES"] = _sound_file(d1, levels, "VOICES.BLK")

    euro = find_game(repo_root, games_dir, "driver1-euro43")
    if euro:
        levels = _levels_dir(euro)
        out["EURO43"] = os.path.abspath(euro)
        out["EURO43LEV"] = os.path.abspath(levels or euro)
        if _has_any_lev(out["EURO43LEV"], ("MIAMI.LEV", "BETAMIAMI.LEV")):
            out["BETA"] = "1"
        out["SBK"] = _sound_file(euro, levels, "SOUND.SBK")

    return out


def ensure_writable(*paths):
    """Clear the read-only bit on a folder (and a named file) so JMPPED.LEV can be written."""
    for path in paths:
        if not path:
            continue
        try:
            if os.path.isdir(path) or os.path.isfile(path):
                os.chmod(path, 0o700 if os.path.isdir(path) else 0o600)
        except OSError:
            pass


def _walk(folder):
    out = []
    for base, _, names in os.walk(folder):
        for n in names:
            if n.lower() == "game.json":
                continue
            out.append(os.path.relpath(os.path.join(base, n), folder).replace(os.sep, "/"))
    return out


def register_existing(repo_root, games_dir):
    """Record games already on disk from a previous setup or a hand-copied folder.

    Writes a game.json in GAMES/<GAME>/ when one is missing, without copying
    the files. A root DRIVER/DRIVER2/EURO43 folder is recorded in place
    (external_path) so the user is not asked to add the game again.
    Returns the list of newly recorded manifests.
    """
    recorded = []
    if not repo_root or not games_dir:
        return recorded
    for prof in PROFILES:
        if load_game(games_dir, prof.id):
            continue
        hit = None
        kind = None
        for base, k in candidate_bases(repo_root, games_dir, prof):
            if _looks_like(base, prof):
                hit, kind = base, k
                break
        if not hit:
            continue
        dest = game_dir(games_dir, prof.id)
        # Walk GAMES/<GAME>/ when the files live under it so a nested
        # DRIVER2/DRIVER2/LEVELS layout becomes game_root="DRIVER2".
        # A root DRIVER2/ folder is recorded in place and not copied.
        external = None
        if kind == "games" and _under(hit, dest):
            walk_root = dest if os.path.isdir(dest) else hit
        else:
            walk_root = hit
            external = os.path.abspath(hit)
        rels = _walk(walk_root)
        _prof, root = identify(rels, prof.id)
        files = {}
        for r in rels:
            fp = os.path.join(walk_root, *r.split("/"))
            try:
                files[r] = {"size": os.path.getsize(fp), "sha1": _sha1(fp), "disc": 1}
            except OSError:
                continue
        if not files:
            continue
        game = {
            "schema": SCHEMA,
            "id": prof.id,
            "title": prof.title,
            "profile": prof.id,
            "audio": [],
            "files": files,
            "game_root": root or "",
            "discs": [{
                "index": 1,
                "image": "existing-folder",
                "volume": "",
                "serial": "",
                "audio_tracks": 0,
                "added": datetime.datetime.now().isoformat(timespec="seconds"),
                "setup_version": __version__,
                "detected": True,
            }],
        }
        if external:
            game["external_path"] = external
        save_game(games_dir, game)
        if not external:
            game = flatten_game_wrapper(games_dir, game)
        recorded.append(game)
    return recorded


def format_env(vals, fmt):
    """Bake-launcher assignments for cmd.exe or sh."""
    keys = ("LEV", "D2", "D2ROOT", "D2MISSIONS", "EURO43", "EURO43LEV",
            "HAVE_D2", "HAVE_D1", "BETA", "VOICES", "SBK", "GAMES", "ROOT")
    lines = []
    if fmt == "bat":
        for k in keys:
            lines.append('set "%s=%s"' % (k, vals.get(k, "")))
    else:
        for k in keys:
            v = (vals.get(k, "") or "").replace("'", "'\"'\"'")
            lines.append("%s='%s'" % (k, v))
    return "\n".join(lines) + "\n"


def main(argv=None):
    # When run as a file (BAKE_D1_CARS does this), tools/ may not be on sys.path.
    tools = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    if tools not in sys.path:
        sys.path.insert(0, tools)

    ap = argparse.ArgumentParser(description="Resolve Driver 1 / Driver 2 / Euro 43 folders for the bake.")
    ap.add_argument("--root", help="the folder that holds JERICHO/ and BAKE_D1_CARS (default: look upwards)")
    ap.add_argument("--games-dir", help="GAMES/ folder or JERICHO_GAMES_DIR")
    ap.add_argument("--out", help="write assignments to this file (default: stdout)")
    ap.add_argument("--format", choices=("bat", "sh", "text"), default="bat")
    ap.add_argument("--prepare-write", action="store_true",
                    help="clear the read-only bit on the Driver 2 LEVELS and MISSIONS folders")
    a = ap.parse_args(argv)

    root = a.root or find_repo_root()
    if not root:
        print("could not find the JERICHO folder.", file=sys.stderr)
        return 1
    root = os.path.abspath(os.path.expanduser(root))
    # A trailing backslash on --root (from %~dp0) is fine; abspath handles it.
    games = a.games_dir or os.environ.get("JERICHO_GAMES_DIR") or os.path.join(root, "GAMES")
    vals = resolve(root, games)
    if a.prepare_write:
        ensure_writable(vals.get("D2"), vals.get("D2MISSIONS"),
                        os.path.join(vals["D2"], "JMPPED.LEV") if vals.get("D2") else "")
    if a.format == "text":
        text = "".join("%s=%s\n" % (k, vals[k]) for k in (
            "LEV", "D2", "D2ROOT", "D2MISSIONS", "EURO43", "EURO43LEV",
            "HAVE_D2", "HAVE_D1", "BETA", "VOICES", "SBK", "GAMES", "ROOT"))
    else:
        text = format_env(vals, a.format)
    if a.out:
        # No BOM: cmd runs a .cmd that starts with one as "<BOM>set ..." and the first
        # assignment fails. cmd reads batch files in the OEM code page, so use that
        # on Windows (plain ASCII paths are identical in every code page).
        enc = "utf-8"
        if a.format == "bat" and sys.platform == "win32":
            try:
                text.encode("oem")
                enc = "oem"
            except (LookupError, UnicodeEncodeError):
                enc = "utf-8"
        with open(a.out, "w", encoding=enc, newline="\r\n" if a.format == "bat" else "\n") as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    return 0
