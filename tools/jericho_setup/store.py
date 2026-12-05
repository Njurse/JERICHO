"""The GAMES/ folder: one subfolder per game, each with a game.json manifest.

GAMES/
  DRIVER/           (DRIVER2, EURO43, DRIVERPC alike: the game's own folder name)
    game.json       what is installed (discs, files with size + SHA-1, audio)
    LEVELS/ SOUND/  the disc's files, exactly as on the disc, names untouched
    _AUDIO/         CD audio tracks as WAV
    _CONFLICTS/     same-named files that differ between discs
"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tempfile

from . import SCHEMA
from .errors import SetupError
from .extract import safe_join
from .profiles import BY_ID


def find_repo_root(start=None):
    """The folder that holds JERICHO/ (where DRIVER/ and DRIVER2/ belong).

    Looks from where this tool lives first, then from the current folder. Not
    the current folder alone: a double-clicked script can start in
    C:\\Windows\\system32, and the games would be written there."""
    starts = [start] if start else [os.path.dirname(os.path.abspath(__file__)), os.getcwd()]
    for s0 in starts:
        d = os.path.abspath(s0)
        for _ in range(8):
            if os.path.isdir(os.path.join(d, "JERICHO")) and os.path.isfile(os.path.join(d, "jericho_setup.py")):
                return d
            if os.path.dirname(d) == d:
                break
            d = os.path.dirname(d)
    for s0 in starts:
        d = os.path.abspath(s0)
        for _ in range(8):
            if os.path.isdir(os.path.join(d, "JERICHO")):
                return d
            if os.path.dirname(d) == d:
                break
            d = os.path.dirname(d)
    return None


def default_games_dir(repo_root=None):
    env = os.environ.get("JERICHO_GAMES_DIR")
    if env:
        return os.path.abspath(env)
    root = repo_root or find_repo_root()
    if not root:
        raise SetupError("could not find the JERICHO folder.", "this tool was moved out of the JERICHO folder.",
                         "keep jericho_setup.py in the main JERICHO folder (beside the JERICHO folder), or pass --games-dir <folder>.")
    return os.path.join(root, "GAMES")


def game_dir(games_dir, game_id):
    return os.path.join(games_dir, BY_ID[game_id].folder)


def manifest_path(games_dir, game_id):
    return os.path.join(game_dir(games_dir, game_id), "game.json")


def load_game(games_dir, game_id):
    p = manifest_path(games_dir, game_id)
    try:
        with open(p, "r", encoding="utf-8") as f:
            return json.load(f)
    except (FileNotFoundError, NotADirectoryError):
        return None
    except (OSError, ValueError) as e:
        raise SetupError("could not read %s (%s)." % (p, e), "the manifest was edited by hand or damaged.",
                         "delete that game.json and run setup again: it will re-check what is on disk.")


def save_game(games_dir, game):
    p = manifest_path(games_dir, game["id"])
    os.makedirs(os.path.dirname(p), exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=os.path.dirname(p), suffix=".tmp")
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        json.dump(game, f, indent=2, sort_keys=True)
    os.replace(tmp, p)           # a crash never leaves half a manifest


def list_games(games_dir):
    out = []
    for gid in BY_ID:
        g = load_game(games_dir, gid)
        if g:
            out.append(g)
    return out


def merge_tree(src_files, dst_files, disc_index, conflicts_dir):
    """Move src into dst. A same-named file with different bytes (SYSTEM.CNF
    exists on every disc) goes to _CONFLICTS/disc<N>/ instead of overwriting."""
    moved = {}
    for base, _, names in os.walk(src_files):
        for n in names:
            src = os.path.join(base, n)
            rel = os.path.relpath(src, src_files).replace(os.sep, "/")
            dst = os.path.join(dst_files, *rel.split("/"))
            if os.path.exists(dst) and _sha1(dst) != _sha1(src):
                dst = os.path.join(conflicts_dir, "disc%d" % disc_index, *rel.split("/"))
                moved[rel] = "_CONFLICTS/disc%d/%s" % (disc_index, rel)
            elif os.path.exists(dst):
                continue
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            os.replace(src, dst)
    return moved


def _clear_readonly(path):
    """Disc copies often arrive with the read-only bit set; Windows then refuses rmtree."""
    for base, dirs, names in os.walk(path, topdown=False):
        for n in dirs + names:
            p = os.path.join(base, n)
            try:
                os.chmod(p, 0o700)
            except OSError:
                pass
    try:
        os.chmod(path, 0o700)
    except OSError:
        pass


def _rmtree(path):
    """Remove a folder, including read-only files. Raises OSError if it cannot."""
    if not os.path.lexists(path):
        return
    _clear_readonly(path)
    shutil.rmtree(path)


def _is_incomplete_leftover(dst, src, prof, game):
    """True when dst is a failed move into src: dst lacks the game's required level
    files, and EVERY file still in dst is recorded in the game's manifest with the
    same SHA-1 and is present in src. Anything else (a complete user folder, a file
    that is not in GAMES, or a changed file) is left alone."""
    if not os.path.isdir(src) or not os.path.isdir(dst) or _is_link(dst):
        return False
    manifest = (game or {}).get("files") or {}
    required = list(prof.required)
    any_of = list(prof.any_of)
    if required:
        if not all(os.path.isfile(os.path.join(src, *r.split("/"))) for r in required):
            return False
        if all(os.path.isfile(os.path.join(dst, *r.split("/"))) for r in required):
            return False
    elif any_of:
        if not any(os.path.isfile(os.path.join(src, *r.split("/"))) for r in any_of):
            return False
        if any(os.path.isfile(os.path.join(dst, *r.split("/"))) for r in any_of):
            return False
    else:
        return False
    for base, _, names in os.walk(dst):
        for n in names:
            path = os.path.join(base, n)
            rel = os.path.relpath(path, dst).replace(os.sep, "/")
            meta = manifest.get(rel)
            other = os.path.join(src, *rel.split("/"))
            if not meta or not os.path.isfile(other):
                return False
            if os.path.getsize(path) != meta.get("size") or _sha1(path) != meta.get("sha1"):
                return False
    return True


def _sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def verify_game(games_dir, game_id):
    """List of problems (empty = every recorded file is present and intact)."""
    g = load_game(games_dir, game_id)
    if not g:
        raise SetupError("%s is not set up." % game_id, "it was never added, or GAMES/ was moved.",
                         "run the setup and add its disc.")
    base = game_store_base(games_dir, g)
    problems = []
    for rel, info in sorted(g["files"].items()):
        p = os.path.join(base, *rel.split("/"))
        if not os.path.isfile(p):
            problems.append("missing: %s" % rel)
        elif os.path.getsize(p) != info["size"]:
            problems.append("wrong size: %s" % rel)
        elif _sha1(p) != info["sha1"]:
            problems.append("changed or damaged: %s" % rel)
    for a in g.get("audio", []):
        if not os.path.isfile(os.path.join(base, *a["file"].split("/"))):
            problems.append("missing: %s" % a["file"])
    return problems


def game_store_base(games_dir, game):
    """Folder the manifest's file paths are relative to.

    Normally GAMES/<GAME>/. A game found in a root DRIVER2/ (etc.) folder
    is recorded with external_path so we do not copy it into GAMES/.
    """
    ext = (game or {}).get("external_path")
    if ext:
        return os.path.abspath(ext)
    return game_dir(games_dir, game["id"])


def game_root_dir(games_dir, game):
    """Absolute folder that holds LEVELS/ (what DRIVER/ must point at)."""
    rel = game.get("game_root", "")
    return os.path.join(game_store_base(games_dir, game), *([p for p in rel.split("/") if p]))


def script_cmd(script):
    """Argv that runs a .bat or .sh, including when the path has spaces.

    An unquoted `cmd /c` path is split at spaces; `call` plus list2cmdline quoting is not.
    """
    if sys.platform == "win32":
        return ["cmd", "/c", "call", script]
    return ["bash", script]


def flatten_game_wrapper(games_dir, game):
    """Move GAMES/<GAME>/<wrapper>/... up to GAMES/<GAME>/ when an older extract
    kept the disc's DRIVER/ (or DRIVER2/) folder. Returns the (maybe updated) game.
    Leaves a hand-copied external folder and a conflicting tree alone.
    """
    if not game or game.get("external_path"):
        return game
    from .paths import _looks_like  # late: paths imports this module
    prof = BY_ID.get(game.get("profile") or game.get("id"))
    if not prof:
        return game
    base = game_store_base(games_dir, game)
    wrapper = game.get("game_root") or ""
    if not wrapper:
        cand = os.path.join(base, prof.folder)
        if _looks_like(cand, prof) and not _looks_like(base, prof):
            wrapper = prof.folder
    if not wrapper:
        return game
    src = os.path.join(base, *wrapper.split("/"))
    try:
        if not os.path.isdir(src) or os.path.samefile(src, base):
            return game
    except OSError:
        return game
    if not _looks_like(src, prof):
        return game
    if _looks_like(base, prof):
        if game.get("game_root"):
            game["game_root"] = ""
            save_game(games_dir, game)
        return game
    planned = []
    for name in os.listdir(src):
        s, d = os.path.join(src, name), os.path.join(base, name)
        if not os.path.exists(d):
            planned.append((s, d, "move"))
        elif os.path.isfile(s) and os.path.isfile(d) and _sha1(s) == _sha1(d):
            planned.append((s, d, "same"))
        else:
            return game      # a real conflict: leave the nested tree as it is
    for s, d, how in planned:
        if how == "move":
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.move(s, d)
        else:
            try:
                os.remove(s)
            except OSError:
                pass
    try:
        os.rmdir(src)
    except OSError:
        pass
    pre = wrapper.replace("\\", "/").rstrip("/") + "/"
    files = {}
    for rel, meta in game.get("files", {}).items():
        key = rel[len(pre):] if rel.replace("\\", "/").upper().startswith(pre.upper()) else rel
        files[key] = meta
    game["files"] = files
    game["game_root"] = ""
    save_game(games_dir, game)
    return game


def _is_link(p):
    if os.path.islink(p):
        return True
    if sys.platform == "win32" and os.path.lexists(p):   # not isdir: a junction whose target is gone is not a dir
        try:
            import ctypes
            attrs = ctypes.windll.kernel32.GetFileAttributesW(p)
            return attrs != -1 and bool(attrs & 0x400)       # REPARSE_POINT: junction
        except Exception:
            return False
    return False


def _enable_mod(repo_root, mod_id):
    """Switch a data mod on in CONFIG/modlist.ini unless the player already
    has a line for it (their choice wins)."""
    for base in (os.path.join(repo_root, "JERICHO", "CONFIG"),
                 os.path.join(repo_root, "src_rebuild", "bin", "Release_dev", "JERICHO", "CONFIG")):
        ini = os.path.join(base, "modlist.ini")
        if not os.path.isfile(ini):
            continue
        text = open(ini, encoding="utf-8", errors="replace").read()
        if any(l.split("=")[0].strip() == mod_id for l in text.splitlines() if "=" in l):
            continue
        with open(ini, "a", encoding="utf-8") as fh:
            fh.write(("" if text.endswith("\n") else "\n") + "%s = 1\n" % mod_id)


def publish_game(games_dir, game, repo_root, mode="auto"):
    """Make DRIVER/ (or DRIVER2/, EURO43/) beside the exe show this game, so
    BAKE_D1_CARS and the game work unchanged. Never touches a folder the user
    already filled in. Returns "link", "copy" or "already"."""
    prof = BY_ID.get(game["profile"])
    if not prof:
        raise SetupError("unknown game profile \"%s\"." % game["profile"], "game.json was edited.", "run setup again.")
    if prof.id == "driverpc":
        _enable_mod(repo_root, "pcdriver1cars")
    if not prof.legacy_dir:
        return "skipped"
    if not game.get("external_path"):
        game = flatten_game_wrapper(games_dir, game)
    src = game_root_dir(games_dir, game)
    dst = os.path.join(repo_root, prof.legacy_dir)
    if os.path.isdir(src) and os.path.isdir(dst):
        try:
            if os.path.samefile(src, dst):
                return "already"
        except OSError:
            pass
    if not os.path.isdir(src):
        raise SetupError("%s has no LEVELS folder to publish." % game["title"], "its disc was not fully extracted.",
                         "run setup again for this game with --force.")
    if os.path.lexists(dst):
        if _is_link(dst) and os.path.realpath(dst) == os.path.realpath(src):
            return "already"
        if _is_link(dst) and not os.path.exists(dst):
            # A link setup made earlier whose target is gone (the old GAMES/<id>/files
            # layout, or a moved GAMES/). It points at nothing, so it holds no player
            # files: drop it and link the real folder. Refusing it as "not managed by
            # setup" left the bake with no EURO43/ and no error.
            try:
                os.unlink(dst)
            except OSError:
                os.rmdir(dst)
        elif _is_incomplete_leftover(dst, src, prof, game):
            # "Move my DRIVER here" copies into GAMES/, then deletes the original.
            # Read-only disc files used to survive that delete, leaving a remnant
            # DRIVER/ (often only FLAT.LEV) that hid the real levels from the bake.
            try:
                _rmtree(dst)
            except OSError as e:
                raise SetupError("\"%s\" is a leftover folder from setup and could not be replaced with a link (%s)."
                                 % (dst, e.strerror or e),
                                 "some files are read-only or in use, and this folder is missing the game's level files.",
                                 "close the game, delete or rename that folder, then run setup again. The complete files are already in the games folder.")
        else:
            raise SetupError("\"%s\" already exists and is not managed by setup." % dst,
                             "you copied your game files there yourself earlier.",
                             "nothing is needed: the game and the bake already use that folder. To switch to GAMES/, rename or delete it and publish again.")
    if mode in ("auto", "link"):
        try:
            if sys.platform == "win32":
                r = subprocess.run(["cmd", "/c", "mklink", "/J", dst, src], capture_output=True)
                if r.returncode != 0:
                    raise OSError(r.stdout.decode(errors="replace"))
            else:
                os.symlink(src, dst, target_is_directory=True)
            return "link"
        except OSError:
            if mode == "link":
                raise SetupError("could not link %s to the games folder." % dst, "linking is not allowed on this drive (for example a USB stick or network share).",
                                 "run again with --copy to copy the files instead (uses more disk space).")
    shutil.copytree(src, dst)
    return "copy"
