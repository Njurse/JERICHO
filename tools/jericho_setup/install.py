"""add_image: one disc image in, one game folder updated."""

import datetime
import os
import shutil

from . import SCHEMA, __version__
from .discimage import open_image
from .errors import SetupError
from .extract import extract_audio, extract_files, plan_bytes, safe_join
from .iso9660 import read_tree
from .profiles import BY_ID, identify, profile_for_serial, serial_from_system_cnf
from .store import load_game, merge_tree, save_game


def _make_dir(path):
    try:
        os.makedirs(path, exist_ok=True)
    except OSError as e:
        raise SetupError("could not create the games folder \"%s\" (%s)." % (path, e.strerror or e),
                         "Windows does not allow writing there (for example C:\\Windows or Program Files), or the drive is read-only.",
                         "keep JERICHO in a normal folder such as Documents, or choose another games folder with --games-dir.")


def inspect(path):
    """Look at an image without writing anything. Returns a dict."""
    with open_image(path) as img:
        track = img.data_track
        volume, files, skipped = read_tree(img, track)
        paths = [e.path for e in files]
        prof, root = identify(paths)
        serial = ""
        for e in files:
            if e.path.upper() == "SYSTEM.CNF":
                serial = serial_from_system_cnf(img.user_data(track, e.extent)[0][:e.size])
        return {"image": img.source, "volume": volume, "serial": serial, "profile": prof.id if prof else None,
                "title": prof.title if prof else None, "game_root": root, "files": len(files),
                "audio_tracks": len(img.audio_tracks), "bytes": plan_bytes(files, img, True), "skipped": skipped,
                "top_level": sorted({p.split("/")[0] for p in paths})[:12]}


def add_image(path, games_dir, force_game=None, want_audio=True, force=False, progress=None):
    """Extract one disc into games_dir. Returns the updated game manifest."""
    progress = progress or (lambda stage, done, total, label: None)
    with open_image(path) as img:
        track = img.data_track
        progress("reading", 0, 1, "reading the disc's file list")
        volume, files, skipped = read_tree(img, track)
        serial = ""
        for e in files:
            if e.path.upper() == "SYSTEM.CNF":
                serial = serial_from_system_cnf(img.user_data(track, e.extent)[0][:e.size])
        sprof, disc_no = profile_for_serial(serial)
        if force_game and sprof and sprof.id != force_game:
            raise SetupError("this is a %s disc (%s), not %s." % (sprof.title, serial, BY_ID[force_game].title),
                             "the disc was added under the wrong game.",
                             "add it under %s instead." % sprof.title)
        prof, root = identify([e.path for e in files], force_game)
        if not prof and sprof and not force_game:
            prof, root = identify([e.path for e in files], sprof.id)
        if not prof:
            seen = sorted({e.path.split("/")[0] for e in files})[:8]
            raise SetupError("this disc is not one JERICHO knows (it holds: %s)." % (", ".join(seen) or "nothing"),
                             "it is a different game, or a disc that only holds extras (a demo, a bonus disc).",
                             "pick your Driver 1 or Driver 2 game disc. If you are sure it is one of them, run again with --game driver1 (or driver2).")
        game = load_game(games_dir, prof.id) or {
            "schema": SCHEMA, "id": prof.id, "title": prof.title, "profile": prof.id,
            "discs": [], "files": {}, "audio": []}
        disc_key = {"volume": volume, "serial": serial}
        for d in game["discs"]:
            if d["volume"] == volume and d["serial"] == serial and not force:
                raise SetupError("%s (%s) is already set up." % (prof.title, serial or volume),
                                 "this disc was added before.",
                                 "nothing to do. Use --force to extract it again, or add the game's other disc.")
        index = max([d["index"] for d in game["discs"]] + [0]) + 1
        total = plan_bytes(files, img, want_audio)
        _make_dir(games_dir)
        free = shutil.disk_usage(games_dir).free
        if free < total * 1.05 + (64 << 20):
            raise SetupError("not enough free space: this disc needs about %d MB and %d MB is free." % (total >> 20, free >> 20),
                             "the drive that holds the games folder (%s) is nearly full." % games_dir,
                             "free some space, or choose a games folder on a bigger drive with --games-dir.")
        tmp = os.path.join(games_dir, ".incoming-%d" % os.getpid())
        shutil.rmtree(tmp, ignore_errors=True)
        done = [0]

        def tick(n):
            done[0] += n
            progress("extracting", min(done[0], total), total, "")
        try:
            os.makedirs(tmp)
            info = extract_files(img, track, files, os.path.join(tmp, "files"), tick)
            audio = extract_audio(img, os.path.join(tmp, "audio"), tick) if want_audio else []
            gdir = os.path.join(games_dir, prof.id)
            moved = merge_tree(os.path.join(tmp, "files"), os.path.join(gdir, "files"), index,
                               os.path.join(gdir, "conflicts"))
            if audio:
                os.makedirs(os.path.join(gdir, "audio"), exist_ok=True)
                for a in audio:
                    name = "audio/disc%d_%s" % (index, os.path.basename(a["file"])) if game["discs"] else a["file"]
                    os.replace(os.path.join(tmp, a["file"]), os.path.join(gdir, *name.split("/")))
                    a["file"] = name
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
        for rel, meta in info.items():
            meta["disc"] = index
            game["files"][moved.get(rel, "files/" + rel) if rel in moved else "files/" + rel] = meta
        game["audio"] += [dict(a, disc=index) for a in audio]
        game["discs"].append({"index": index, "image": os.path.basename(img.source), "volume": volume,
                              "serial": serial, "disc_no": disc_no, "audio_tracks": len(img.audio_tracks),
                              "added": datetime.datetime.now().isoformat(timespec="seconds"),
                              "setup_version": __version__})
        # the folder that holds LEVELS/, across every disc merged so far
        paths = [k[len("files/"):] for k in game["files"] if k.startswith("files/")]
        _, game["game_root"] = identify(paths, prof.id)
        game["game_root"] = game["game_root"] or ""
        save_game(games_dir, game)
        game["_skipped"] = skipped
        return game
