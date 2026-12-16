"""Tests for tools/jericho_setup using synthetic discs built here (no game data).

    python -m unittest tools/test_jericho_setup.py        (from the repo root)
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from jericho_setup.cli import find_images, main  # noqa: E402
from jericho_setup.discimage import SYNC, open_image  # noqa: E402
from jericho_setup.errors import SetupError  # noqa: E402
from jericho_setup.folderimport import adopt_legacy, import_folder  # noqa: E402
from jericho_setup.iniedit import get_value, set_value  # noqa: E402
from jericho_setup.install import add_image, inspect  # noqa: E402
from jericho_setup.profiles import D2_RELEASES, describe_release, identify, profile_for_serial, release_of, serial_from_paths, serial_from_system_cnf  # noqa: E402
from jericho_setup.paths import find_game, register_existing, resolve  # noqa: E402
from jericho_setup.store import find_repo_root, heal_published, list_games, load_game, published_ok, publish_game, verify_game  # noqa: E402


def _rec(name, extent, size, is_dir=False):
    nb = name.encode()
    ln = 33 + len(nb)
    ln += ln % 2
    r = bytearray(ln)
    r[0] = ln
    struct.pack_into("<I", r, 2, extent)
    struct.pack_into(">I", r, 6, extent)
    struct.pack_into("<I", r, 10, size)
    struct.pack_into(">I", r, 14, size)
    r[25] = 2 if is_dir else 0
    r[32] = len(nb)
    r[33:33 + len(nb)] = nb
    return bytes(r)


def _dir_bytes(self_ext, parent_ext, entries):
    d = _rec("\x00", self_ext, 2048, True) + _rec("\x01", parent_ext, 2048, True)
    for e in entries:
        d += _rec(*e)
    assert len(d) <= 2048
    return d.ljust(2048, b"\x00")


def build_iso(tree, form2=()):
    """tree: {"LEVELS/MIAMI.LEV": bytes} or nested {"DRIVER/LEVELS/MIAMI.LEV": bytes}.
    Returns (list of 2048-byte sectors, set of form2 sector numbers)."""
    dirs = {""}
    files_in = {"": []}
    for path, data in tree.items():
        parts = path.split("/")
        acc = []
        for p in parts[:-1]:
            acc.append(p)
            d = "/".join(acc)
            dirs.add(d)
            files_in.setdefault(d, [])
        parent = "/".join(parts[:-1])
        files_in.setdefault(parent, []).append((parts[-1], data, path))

    dir_list = [""] + sorted(d for d in dirs if d)
    dir_ext, nxt, sectors, f2, ents = {}, 18, {}, set(), {d: [] for d in dirs}
    for d in dir_list:
        dir_ext[d] = nxt
        nxt += 1
    for d, items in files_in.items():
        for name, data, full in items:
            ext = nxt
            n = max(1, (len(data) + 2047) // 2048)
            for i in range(n):
                sectors[ext + i] = data[i * 2048:(i + 1) * 2048].ljust(2048, b"\x00")
                if full in form2:
                    f2.add(ext + i)
            nxt += n
            ents[d].append((name + ";1", ext, len(data)))
    for d in dirs:
        if d:
            parent, _, name = d.rpartition("/")
            ents[parent].append((name, dir_ext[d], 2048, True))
    for d in dir_list:
        parent = d.rpartition("/")[0] if d else ""
        sectors[dir_ext[d]] = _dir_bytes(dir_ext[d], dir_ext[parent or ""], ents[d])
    pvd = bytearray(2048)
    pvd[0], pvd[1:6], pvd[6] = 1, b"CD001", 1
    pvd[40:72] = b"TESTDISC".ljust(32)
    pvd[156:190] = _rec("\x00", 18, 2048, True)[:34]
    sectors[16] = bytes(pvd)
    term = bytearray(2048)
    term[0], term[1:6], term[6] = 255, b"CD001", 1
    sectors[17] = bytes(term)
    return [sectors.get(i, b"\x00" * 2048) for i in range(nxt)], f2


def to_raw(sectors, f2=()):
    out = bytearray()
    for i, s in enumerate(sectors):
        if i in f2:
            hdr = SYNC + b"\x00\x02\x00\x02" + bytes([0, 0, 0x64, 0]) * 2     # submode form 2
            out += hdr + s[:2048] + b"\x00" * (2352 - 24 - 2048)
        else:
            hdr = SYNC + b"\x00\x02\x00\x02" + bytes([0, 0, 0x08, 0]) * 2
            out += hdr + s + b"\x00" * 280
    return bytes(out)


def d1_tree():
    t = {n: (n.encode() * 300) for n in ("LEVELS/MIAMI.LEV", "LEVELS/FRISCO.LEV", "LEVELS/NEWYORK.LEV", "LEVELS/LA.LEV",
                                          "SOUND/VOICES.BLK", "SOUND/BANK.VAB", "SOUND/BANK.VH")}
    t["SYSTEM.CNF"] = b"BOOT = cdrom:\\SLUS_008.42;1\r\nTCB = 4\r\n"
    t["MOVIES/INTRO.STR"] = os.urandom(5000)
    return t


def write_disc(d, tree, name="game", audio_secs=2, form2=(), cue=True):
    secs, f2 = build_iso(tree, form2)
    data = to_raw(secs, {i for i in f2})
    audio = b"".join(struct.pack("<hh", i % 3000, -(i % 3000)) for i in range(audio_secs * 44100))
    audio = audio[:(len(audio) // 2352) * 2352]
    with open(os.path.join(d, name + ".bin"), "wb") as f:
        f.write(data + audio)
    if cue:
        fr = len(data) // 2352
        msf = "%02d:%02d:%02d" % (fr // 4500, fr // 75 % 60, fr % 75)
        txt = 'FILE "%s.bin" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n' % name
        if audio:
            txt += '  TRACK 02 AUDIO\r\n    INDEX 00 %s\r\n    INDEX 01 %s\r\n' % (msf, msf)
        open(os.path.join(d, name + ".cue"), "w").write(txt)
    return os.path.join(d, name + ".cue"), len(audio)


class T(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.d = self.tmp.name
        self.games = os.path.join(self.d, "GAMES")

    def tearDown(self):
        self.tmp.cleanup()

    def test_wrapped_driver_folder_is_flattened(self):
        # A disc whose files sit in DRIVER/ (or DRIVER2/) must land in GAMES/<GAME>/LEVELS,
        # not GAMES/<GAME>/DRIVER/LEVELS.
        tree = {"DRIVER/" + p: d for p, d in d1_tree().items()}
        cue, _ = write_disc(self.d, tree)
        g = add_image(cue, self.games)
        self.assertEqual(g["id"], "driver1")
        self.assertEqual(g["game_root"], "")
        self.assertTrue(os.path.isfile(os.path.join(self.games, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertFalse(os.path.isdir(os.path.join(self.games, "DRIVER", "DRIVER")))
        self.assertIn("LEVELS/MIAMI.LEV", g["files"])
        self.assertNotIn("DRIVER/LEVELS/MIAMI.LEV", g["files"])

        d2 = {"DRIVER2/LEVELS/HAVANA.LEV": b"h" * 5000, "DRIVER2/SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_011.61;1\r\n"}
        cue, _ = write_disc(self.d, d2, name="d2")
        g2 = add_image(cue, self.games)
        self.assertEqual(g2["id"], "driver2")
        self.assertEqual(g2["game_root"], "")
        self.assertTrue(os.path.isfile(os.path.join(self.games, "DRIVER2", "LEVELS", "HAVANA.LEV")))
        self.assertFalse(os.path.isdir(os.path.join(self.games, "DRIVER2", "DRIVER2")))

    def test_wrapped_driver_folder_import_is_flattened(self):
        src = os.path.join(self.d, "dump", "DRIVER", "LEVELS")
        os.makedirs(src)
        open(os.path.join(src, "MIAMI.LEV"), "wb").write(b"m" * 100)
        open(os.path.join(src, "FRISCO.LEV"), "wb").write(b"f" * 100)
        open(os.path.join(src, "NEWYORK.LEV"), "wb").write(b"n" * 100)
        open(os.path.join(src, "LA.LEV"), "wb").write(b"l" * 100)
        from jericho_setup.folderimport import import_folder
        g = import_folder(os.path.join(self.d, "dump"), self.games)
        self.assertEqual(g["id"], "driver1")
        self.assertEqual(g["game_root"], "")
        self.assertTrue(os.path.isfile(os.path.join(self.games, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertFalse(os.path.isdir(os.path.join(self.games, "DRIVER", "DRIVER")))

    def test_driver1_serials_include_pal_and_japan(self):
        for s in ("SLUS-00842", "SLES-01816", "SLES-01975", "SLES-01976",
                  "SLES-01977", "SLES-01978", "SLPS-02613", "SLPS-03273"):
            self.assertEqual(profile_for_serial(s)[0].id, "driver1", s)
        self.assertIsNone(profile_for_serial("SLUS-00279")[0])

    def test_extract_works_when_the_path_has_spaces(self):
        folder = os.path.join(self.d, "Nuova cartella")
        os.makedirs(folder)
        cue, _ = write_disc(folder, d1_tree())
        games = os.path.join(folder, "GAMES")
        g = add_image(cue, games)
        self.assertEqual(g["id"], "driver1")
        self.assertTrue(os.path.isfile(os.path.join(games, "DRIVER", "LEVELS", "MIAMI.LEV")))

    def test_script_cmd_runs_a_bat_in_a_folder_with_spaces(self):
        folder = os.path.join(self.d, "Nuova cartella")
        os.makedirs(folder)
        bat = os.path.join(folder, "go.bat")
        out = os.path.join(folder, "ok.txt")
        open(bat, "w").write("@echo off\r\necho ok>ok.txt\r\n")
        from jericho_setup.store import script_cmd
        r = subprocess.run(script_cmd(bat), cwd=folder, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertTrue(os.path.isfile(out))

    def test_flatten_existing_nested_games_folder(self):
        from jericho_setup.store import flatten_game_wrapper, save_game
        from jericho_setup.store import publish_game
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        nested = os.path.join(games, "DRIVER", "DRIVER", "LEVELS")
        os.makedirs(nested)
        for name in ("MIAMI.LEV", "FRISCO.LEV", "NEWYORK.LEV", "LA.LEV"):
            open(os.path.join(nested, name), "wb").write(name.encode() * 20)
        game = {"schema": 1, "id": "driver1", "title": "Driver 1", "profile": "driver1",
                "audio": [], "game_root": "DRIVER",
                "files": {"DRIVER/LEVELS/MIAMI.LEV": {"size": 9, "sha1": "x", "disc": 1}},
                "discs": []}
        save_game(games, game)
        g = flatten_game_wrapper(games, load_game(games, "driver1"))
        self.assertEqual(g["game_root"], "")
        self.assertTrue(os.path.isfile(os.path.join(games, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertFalse(os.path.isdir(os.path.join(games, "DRIVER", "DRIVER")))
        self.assertIn("LEVELS/MIAMI.LEV", g["files"])
        self.assertEqual(publish_game(games, g, repo), "link")
        self.assertTrue(os.path.samefile(os.path.join(repo, "DRIVER"), os.path.join(games, "DRIVER")))

    def test_cue_bin_extract_files_audio_manifest(self):
        tree = d1_tree()
        cue, alen = write_disc(self.d, tree)
        info = inspect(cue)
        self.assertEqual(info["profile"], "driver1")
        self.assertEqual(info["serial"], "SLUS-00842")
        g = add_image(cue, self.games)
        base = os.path.join(self.games, "DRIVER")
        for p, data in tree.items():
            self.assertEqual(open(os.path.join(base, *p.split("/")), "rb").read(), data, p)
            self.assertEqual(g["files"][p]["sha1"], hashlib.sha1(data).hexdigest())
        with wave.open(os.path.join(base, "_AUDIO", "track02.wav")) as w:
            self.assertEqual((w.getnchannels(), w.getframerate(), w.getnframes()), (2, 44100, alen // 4))
        self.assertEqual(verify_game(self.games, "driver1"), [])
        self.assertEqual(g["game_root"], "")
        self.assertTrue(os.path.isfile(os.path.join(base, "game.json")))           # manifest sits in the game root
        self.assertFalse(os.path.exists(os.path.join(base, "files")))
        self.assertEqual([x["id"] for x in list_games(self.games)], ["driver1"])
        self.assertFalse([n for n in os.listdir(self.games) if n.startswith(".")])   # temp cleaned

    def test_verify_catches_damage(self):
        cue, _ = write_disc(self.d, d1_tree())
        add_image(cue, self.games)
        with open(os.path.join(self.games, "DRIVER", "LEVELS", "MIAMI.LEV"), "r+b") as f:
            f.write(b"X")
        self.assertEqual(verify_game(self.games, "driver1"), ["changed or damaged: LEVELS/MIAMI.LEV"])

    def test_plain_iso_and_bare_bin(self):
        secs, _ = build_iso(d1_tree())
        iso = os.path.join(self.d, "g.iso")
        open(iso, "wb").write(b"".join(secs))
        self.assertEqual(inspect(iso)["profile"], "driver1")
        binp = os.path.join(self.d, "g2.bin")
        open(binp, "wb").write(to_raw(secs))
        self.assertEqual(inspect(binp)["profile"], "driver1")

    def test_xa_form2_file_is_kept_raw(self):
        tree = d1_tree()
        tree["XA/MUSIC.XA"] = os.urandom(2048 * 4)
        cue, _ = write_disc(self.d, tree, form2={"XA/MUSIC.XA"})
        g = add_image(cue, self.games)
        meta = g["files"]["XA/MUSIC.XA"]
        self.assertTrue(meta["raw"])
        self.assertEqual(meta["size"], 2352 * 4)
        self.assertNotIn("raw", g["files"]["LEVELS/MIAMI.LEV"])

    def test_two_discs_merge_and_conflicts(self):
        t1 = {"LEVELS/HAVANA.LEV": b"h" * 3000, "SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_011.61;1\r\n"}
        t2 = {"LEVELS/CHICAGO.LEV": b"c" * 3000, "SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_012.67;1\r\n"}
        os.makedirs(os.path.join(self.d, "a")); os.makedirs(os.path.join(self.d, "b"))
        c1, _ = write_disc(os.path.join(self.d, "a"), t1, audio_secs=0)
        c2, _ = write_disc(os.path.join(self.d, "b"), t2, audio_secs=0)
        add_image(c1, self.games)
        g = add_image(c2, self.games)
        self.assertEqual([x["index"] for x in g["discs"]], [1, 2])
        base = os.path.join(self.games, "DRIVER2")
        self.assertTrue(os.path.isfile(os.path.join(base, "LEVELS", "CHICAGO.LEV")))
        self.assertTrue(os.path.isfile(os.path.join(base, "LEVELS", "HAVANA.LEV")))
        self.assertIn(b"011.61", open(os.path.join(base, "SYSTEM.CNF"), "rb").read())
        self.assertIn(b"012.67", open(os.path.join(base, "_CONFLICTS", "disc2", "SYSTEM.CNF"), "rb").read())
        self.assertEqual(verify_game(self.games, "driver2"), [])

    def test_already_added_and_force(self):
        cue, _ = write_disc(self.d, d1_tree())
        add_image(cue, self.games)
        with self.assertRaises(SetupError) as c:
            add_image(cue, self.games)
        self.assertIn("already set up", c.exception.what)
        add_image(cue, self.games, force=True)

    def test_unknown_disc(self):
        cue, _ = write_disc(self.d, {"README.TXT": b"x", "SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_000.01;1"})
        with self.assertRaises(SetupError) as c:
            add_image(cue, self.games)
        self.assertIn("not one JERICHO knows", c.exception.what)
        self.assertFalse(os.path.exists(os.path.join(self.games, "DRIVER")))

    def test_friendly_errors(self):
        def err(path):
            with self.assertRaises(SetupError) as c:
                open_image(path)
            return c.exception
        self.assertIn("was not found", err(os.path.join(self.d, "nope.cue")).what)
        self.assertIn("folder", err(self.d).what)
        chd = os.path.join(self.d, "x.chd"); open(chd, "wb").write(b"MComprHD")
        self.assertIn("chdman", err(chd).todo)
        cue = os.path.join(self.d, "y.cue")
        open(cue, "w").write('FILE "gone.bin" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n')
        self.assertIn("not found next to it", err(cue).what)
        junk = os.path.join(self.d, "junk.bin"); open(junk, "wb").write(os.urandom(5000))
        self.assertIn("does not look like", err(junk).what)

    def test_truncated_image(self):
        cue, _ = write_disc(self.d, d1_tree(), audio_secs=0)
        b = os.path.join(self.d, "game.bin")
        data = open(b, "rb").read()
        open(b, "wb").write(data[:2352 * 30])
        with self.assertRaises(SetupError):
            add_image(cue, self.games)
        self.assertFalse([n for n in os.listdir(self.games) if n.startswith(".")] if os.path.isdir(self.games) else [])

    def test_cue_path_tricks_use_only_the_basename(self):
        write_disc(self.d, d1_tree(), audio_secs=0, cue=False)
        cue = os.path.join(self.d, "z.cue")
        open(cue, "w").write('FILE "C:\\Users\\other\\..\\GAME.BIN" BINARY\n TRACK 01 MODE2/2352\n  INDEX 01 00:00:00\n')
        self.assertEqual(inspect(cue)["profile"], "driver1")       # found game.bin beside it, any case

    def test_cue_with_an_unquoted_name_that_has_spaces(self):
        write_disc(self.d, d1_tree(), name="Driver 2 (Disc 1)", audio_secs=0, cue=False)
        cue = os.path.join(self.d, "unquoted.cue")
        open(cue, "w").write("FILE Driver 2 (Disc 1).bin BINARY\n  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n")
        self.assertEqual(inspect(cue)["profile"], "driver1")

    def test_cue_saved_as_utf16_with_and_without_bom(self):
        write_disc(self.d, d1_tree(), audio_secs=0, cue=False)
        txt = 'FILE "game.bin" BINARY\r\n  TRACK 01 MODE2/2352\r\n    INDEX 01 00:00:00\r\n'
        for name, data in (("bom.cue", txt.encode("utf-16")), ("le.cue", txt.encode("utf-16-le")),
                           ("be.cue", txt.encode("utf-16-be"))):
            cue = os.path.join(self.d, name)
            open(cue, "wb").write(data)
            self.assertEqual(inspect(cue)["profile"], "driver1", name)

    def test_profiles(self):
        self.assertEqual(identify(["LEVELS/MIAMI.LEV"])[0].id, "driver1-euro43")
        self.assertEqual(identify(["DRIVER/LEVELS/MIAMI.LEV", "DRIVER/LEVELS/FRISCO.LEV", "DRIVER/LEVELS/NEWYORK.LEV",
                                   "DRIVER/LEVELS/LA.LEV"])[1], "DRIVER")
        self.assertIsNone(identify(["LEVELS/OTHER.LEV"])[0])
        self.assertEqual(serial_from_system_cnf(b"BOOT = cdrom:\\SCES_012.34;1"), "SCES-01234")

    def test_publish_link_and_refuse_existing(self):
        cue, _ = write_disc(self.d, d1_tree())
        g = add_image(cue, self.games)
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        self.assertEqual(publish_game(self.games, g, repo), "link")
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertEqual(publish_game(self.games, g, repo), "already")
        os.makedirs(os.path.join(repo, "DRIVER2"))
        g2 = dict(g, profile="driver2", id="driver2")
        with self.assertRaises(SetupError):
            publish_game(self.games, g2, repo)

    def test_publish_repoints_a_dangling_link(self):
        # a link from the old GAMES/<id>/files layout points at nothing: relink it
        cue, _ = write_disc(self.d, d1_tree())
        g = add_image(cue, self.games)
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        gone = os.path.join(self.d, "gone"); os.makedirs(gone)
        dst = os.path.join(repo, "DRIVER")
        if sys.platform == "win32":
            subprocess.run(["cmd", "/c", "mklink", "/J", dst, gone], capture_output=True, check=True)
        else:
            os.symlink(gone, dst, target_is_directory=True)
        os.rmdir(gone)
        self.assertFalse(os.path.exists(dst))
        self.assertEqual(publish_game(self.games, g, repo), "link")
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))

    def test_find_images_hides_bin_behind_cue(self):
        write_disc(self.d, d1_tree())
        open(os.path.join(self.d, "tiny.bin"), "wb").write(b"x" * 100)
        self.assertEqual([os.path.basename(p) for p in find_images([self.d])], ["game.cue"])

    def test_cli_end_to_end(self):
        cue, _ = write_disc(self.d, d1_tree())
        self.assertEqual(main(["--games-dir", self.games, "add", cue]), 0)
        self.assertEqual(main(["--games-dir", self.games, "verify"]), 0)
        self.assertEqual(main(["--games-dir", self.games, "add", cue]), 1)   # already there

    def _folder(self, name="DRIVER2"):
        f = os.path.join(self.d, "repo", name)
        os.makedirs(os.path.join(f, "LEVELS"))
        open(os.path.join(f, "LEVELS", "HAVANA.LEV"), "wb").write(b"h" * 500)
        open(os.path.join(f, "readme.txt"), "wb").write(b"r")
        return f

    def test_import_folder_copy_then_verify(self):
        f = self._folder()
        g = import_folder(f, self.games)
        self.assertEqual(g["id"], "driver2")
        self.assertTrue(os.path.isfile(os.path.join(f, "LEVELS", "HAVANA.LEV")))      # original kept
        self.assertEqual(verify_game(self.games, "driver2"), [])
        with self.assertRaises(SetupError):
            import_folder(f, self.games)

    def test_adopt_legacy_moves_and_links(self):
        f = self._folder()
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        got = adopt_legacy(repo, self.games)
        self.assertEqual([g["id"] for g in got], ["driver2"])
        self.assertTrue(os.path.isdir(os.path.join(self.games, "DRIVER2", "LEVELS")))
        self.assertFalse(os.path.exists(f))
        self.assertEqual(verify_game(self.games, "driver2"), [])

    def test_import_rejects_non_game_folder(self):
        os.makedirs(os.path.join(self.d, "x"))
        with self.assertRaises(SetupError):
            import_folder(os.path.join(self.d, "x"), self.games)

    def test_repo_root_is_found_from_where_the_tool_lives_not_the_cwd(self):
        repo = os.path.join(self.d, "repo")
        os.makedirs(os.path.join(repo, "JERICHO")); os.makedirs(os.path.join(repo, "tools", "x"))
        open(os.path.join(repo, "jericho_setup.py"), "w").close()
        self.assertEqual(find_repo_root(os.path.join(repo, "tools", "x")), repo)
        other = os.path.join(self.d, "elsewhere"); os.makedirs(other)
        self.assertIsNone(find_repo_root(other))

    def test_unwritable_games_folder_is_a_friendly_error(self):
        blocker = os.path.join(self.d, "file"); open(blocker, "w").close()
        cue, _ = write_disc(self.d, d1_tree())
        with self.assertRaises(SetupError) as c:
            add_image(cue, os.path.join(blocker, "GAMES"))
        self.assertIn("could not create the games folder", c.exception.what)

    def test_euro43_magazine_disc_with_the_demo_in_a_subfolder(self):
        # Euro Demo 43 holds many demos; the Driver demo is in its own folder, maybe without LEVELS/
        other = {"SYSTEM.CNF": b"BOOT = cdrom:\\SCED_011.53;1\r\n", "BUGSLIFE/BUG.EXE": b"x" * 3000}
        cases = [("DRIVER/" + n, n) for n in ("MIAMI.LEV", "BETAMIAMI.LEV")]
        cases += [("DRIVER/LEVELS/" + n, n) for n in ("MIAMI.LEV", "BETAMIAMI.LEV")]
        for src, lev in cases:
            d = tempfile.mkdtemp()
            games = os.path.join(d, "GAMES")
            cue, _ = write_disc(d, dict(other, **{src: b"m" * 5000, "DRIVER/DRIVER.EXE": b"e" * 3000, "DRIVER/SOUND.SBK": b"s" * 3000}))
            g = add_image(cue, games)
            self.assertEqual(g["id"], "driver1-euro43")
            self.assertEqual(g["game_root"], "")
            self.assertEqual(sorted(g["files"]), ["DRIVER.EXE", "LEVELS/" + lev, "SOUND/SOUND.SBK"])
            self.assertTrue(os.path.isfile(os.path.join(games, "EURO43", "LEVELS", lev)))
            self.assertFalse(os.path.isdir(os.path.join(games, "EURO43", "DRIVER")))
            self.assertEqual(g["audio"], [])
            self.assertEqual(resolve(d, games)["BETA"], "1")
            shutil.rmtree(d, ignore_errors=True)

    def test_euro43_folder_with_betamiami_and_driverpc_is_force_only(self):
        f = os.path.join(self.d, "EURO43"); os.makedirs(os.path.join(f, "LEVELS")); os.makedirs(os.path.join(f, "SOUND"))
        open(os.path.join(f, "LEVELS", "BETAMIAMI.LEV"), "wb").write(b"b")
        open(os.path.join(f, "SOUND", "SOUND.SBK"), "wb").write(b"s")
        self.assertEqual(import_folder(f, self.games)["id"], "driver1-euro43")
        pc = os.path.join(self.d, "PC"); os.makedirs(pc); open(os.path.join(pc, "DRIVER.EXE"), "wb").write(b"x")
        with self.assertRaises(SetupError):
            import_folder(pc, self.games)                      # never auto-detected
        g = import_folder(pc, self.games, force_game="driverpc")
        self.assertEqual(publish_game(self.games, g, self.d), "skipped")

    def test_ini_edit_in_place(self):
        p = os.path.join(self.d, "CONFIG", "jericho.ini")
        self.assertIsNone(get_value(p, "tabbed_pause"))
        set_value(p, "tabbed_pause", "0")
        self.assertEqual(open(p).read(), "tabbed_pause=0\n")
        open(p, "w", newline="").write("# note\r\nupdate_check=0\r\ntabbed_pause=1\r\n")
        set_value(p, "tabbed_pause", "0"); set_value(p, "other", "x")
        self.assertEqual(open(p, newline="").read(), "# note\r\nupdate_check=0\r\ntabbed_pause=0\r\nother=x\r\n")
        self.assertEqual(get_value(p, "tabbed_pause"), "0")

    def test_serials_and_wrong_game(self):
        tree = {"LEVELS/HAVANA.LEV": b"h" * 3000, "SYSTEM.CNF": b"BOOT = cdrom:\\SLUS_013.18;1\r\n"}
        cue, _ = write_disc(self.d, tree, audio_secs=0)
        with self.assertRaises(SetupError) as c:
            add_image(cue, self.games, force_game="driver1")
        self.assertIn("Driver 2 disc", c.exception.what)
        g = add_image(cue, self.games)
        self.assertEqual((g["discs"][0]["serial"], g["discs"][0]["disc_no"]), ("SLUS-01318", 2))
        self.assertEqual(profile_for_serial("SLUS-00842")[0].id, "driver1")
        self.assertEqual(profile_for_serial("SCED-01153")[0].id, "driver1-euro43")

    def _d2_disc(self, serial, level, name):
        cnf = ("BOOT = cdrom:\\%s_%s.%s;1\r\n" % (serial[:4], serial[5:8], serial[8:])).encode()
        return write_disc(self.d, {"LEVELS/%s.LEV" % level: level.encode() * 800, "SYSTEM.CNF": cnf}, name=name, audio_secs=0)[0]

    def test_every_driver2_language_is_accepted_and_recorded(self):
        langs = {"SLUS": "EN", "SLES-0299": None}
        for disc1, (no1, region, lang) in sorted((s, r) for s, r in D2_RELEASES.items() if r[0] == 1):
            disc2 = "SLES-1" + disc1[6:] if disc1.startswith("SLES") else "SLUS-01318"
            self.assertEqual(D2_RELEASES[disc2][1:], (region, lang))
            games = os.path.join(self.d, "G_" + disc1)
            g = add_image(self._d2_disc(disc1, "HAVANA", "a_" + disc1), games)
            self.assertEqual(g["release"], {"serial": disc1, "region": region, "language": lang,
                                            "language_id": {"EN": 0, "IT": 1, "GE": 2, "FR": 3, "SP": 4}[lang]})
            g = add_image(self._d2_disc(disc2, "VEGAS", "b_" + disc2), games)
            self.assertEqual([d["disc_no"] for d in g["discs"]], [1, 2])
            self.assertEqual({d["language"] for d in g["discs"]}, {lang})
            with self.assertRaises(SetupError):                  # a second run of the same disc is a clean no-op error
                add_image(self._d2_disc(disc1, "HAVANA", "c_" + disc1), games)
            saved = load_game(games, "driver2")                  # what is on disk, read back
            self.assertEqual((saved["release"]["language"], saved["release"]["region"]), (lang, region))
            self.assertEqual(verify_game(games, "driver2"), [])

    def test_mixing_two_driver2_languages_is_refused_unless_forced(self):
        add_image(self._d2_disc("SLES-02994", "HAVANA", "fr1"), self.games)             # French disc 1
        with self.assertRaises(SetupError) as c:
            add_image(self._d2_disc("SLES-12995", "VEGAS", "ge2"), self.games)          # German disc 2
        self.assertIn("German", c.exception.what)
        self.assertEqual(len(load_game(self.games, "driver2")["discs"]), 1)
        g = add_image(self._d2_disc("SLES-12995", "VEGAS", "ge2"), self.games, force=True)
        self.assertEqual(len(g["discs"]), 2)
        self.assertEqual(g["release"]["language"], "FR")                                # the first disc's release stays recorded

    def test_unknown_driver2_serial_is_still_accepted_without_a_release(self):
        g = add_image(self._d2_disc("SLPS-01234", "HAVANA", "jp"), self.games)
        self.assertEqual((g["id"], g["discs"][0]["serial"], g["discs"][0]["disc_no"], g["discs"][0]["language"]),
                         ("driver2", "SLPS-01234", 0, ""))
        self.assertNotIn("release", g)
        self.assertIsNone(release_of(g))
        g = add_image(self._d2_disc("SLES-12996", "VEGAS", "it2"), self.games)          # a known disc can follow an unknown one
        self.assertEqual(release_of(g)["language"], "IT")
        self.assertEqual(describe_release(release_of(g)), "PAL Italian (languageId 1)")

    def test_folder_import_reads_the_release_from_system_cnf_and_old_manifests_still_answer(self):
        f = os.path.join(self.d, "d2folder")
        os.makedirs(os.path.join(f, "LEVELS"))
        open(os.path.join(f, "LEVELS", "HAVANA.LEV"), "wb").write(b"h" * 100)
        open(os.path.join(f, "SYSTEM.CNF"), "wb").write(b"BOOT = cdrom:\\SLES_029.97;1\r\n")
        g = import_folder(f, self.games)
        self.assertEqual((g["release"]["language"], g["discs"][0]["serial"], g["discs"][0]["disc_no"]), ("SP", "SLES-02997", 1))
        self.assertEqual(load_game(self.games, "driver2")["release"]["language_id"], 4)
        old = {"discs": [{"serial": "SLES-02995"}]}                                     # a game.json from before the field existed
        self.assertEqual(release_of(old)["language"], "GE")
        self.assertIsNone(release_of({"discs": [{"serial": ""}]}))

    def test_folder_import_without_system_cnf_reads_the_release_from_the_boot_exe(self):
        f = os.path.join(self.d, "d2nocnf")
        os.makedirs(os.path.join(f, "LEVELS"))
        open(os.path.join(f, "LEVELS", "HAVANA.LEV"), "wb").write(b"h" * 100)
        open(os.path.join(f, "SLES_029.94"), "wb").write(b"exe")                       # French disc 1's boot file
        open(os.path.join(f, "SLUS_999.99"), "wb").write(b"x")                          # an unknown code loses to a known one
        g = import_folder(f, self.games)
        self.assertEqual((g["release"]["language"], g["discs"][0]["serial"], g["discs"][0]["disc_no"]), ("FR", "SLES-02994", 1))
        self.assertEqual(serial_from_paths(["DRIVER2/SLES_129.96;1", "LEVELS/RIO.LEV"]), "SLES-12996")
        self.assertEqual(serial_from_paths(["LEVELS/RIO.LEV"]), "")

    def test_import_move_removes_readonly_source(self):
        # Disc files often arrive read-only; the move must still remove the original.
        f = self._folder()
        for base, _, names in os.walk(f):
            for n in names:
                os.chmod(os.path.join(base, n), 0o444)
        g = import_folder(f, self.games, move=True)
        self.assertEqual(g["id"], "driver2")
        self.assertFalse(os.path.exists(f))
        self.assertTrue(os.path.isfile(os.path.join(self.games, "DRIVER2", "LEVELS", "HAVANA.LEV")))

    def _d1_folder(self, root, extra=None):
        names = ["LEVELS/MIAMI.LEV", "LEVELS/FRISCO.LEV", "LEVELS/NEWYORK.LEV", "LEVELS/LA.LEV", "LEVELS/FLAT.LEV", "SOUND/VOICES.BLK"]
        for n in names:
            p = os.path.join(root, *n.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(n.encode() * 50)
        return root

    def _leftover_case(self):
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        src = self._d1_folder(os.path.join(self.d, "src_d1"))
        g = import_folder(src, self.games)          # copy; GAMES/DRIVER now holds everything
        self.assertEqual(g["id"], "driver1")
        return repo, g

    def test_publish_replaces_incomplete_leftover(self):
        # A remnant DRIVER/ left after a failed move (only FLAT.LEV, read-only) is a verified
        # duplicate of GAMES/DRIVER: replace it with the link.
        repo, g = self._leftover_case()
        flat = os.path.join(repo, "DRIVER", "LEVELS", "FLAT.LEV")
        os.makedirs(os.path.dirname(flat))
        with open(flat, "wb") as f:
            f.write(("LEVELS/FLAT.LEV").encode() * 50)
        os.chmod(flat, 0o444)
        self.assertEqual(publish_game(self.games, g, repo), "link")
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertTrue(os.path.isfile(os.path.join(self.games, "DRIVER", "LEVELS", "FLAT.LEV")))

    def test_publish_never_deletes_a_complete_user_folder(self):
        repo, g = self._leftover_case()
        mine = self._d1_folder(os.path.join(repo, "DRIVER"))
        with self.assertRaises(SetupError):
            publish_game(self.games, g, repo)
        self.assertTrue(os.path.isfile(os.path.join(mine, "LEVELS", "MIAMI.LEV")))
        self.assertFalse(os.path.islink(mine))

    def test_publish_keeps_a_leftover_that_has_a_file_not_in_games(self):
        repo, g = self._leftover_case()
        base = os.path.join(repo, "DRIVER", "LEVELS"); os.makedirs(base)
        with open(os.path.join(base, "FLAT.LEV"), "wb") as f:
            f.write(("LEVELS/FLAT.LEV").encode() * 50)
        with open(os.path.join(base, "MYMOD.LEV"), "wb") as f:
            f.write(b"user file")
        with self.assertRaises(SetupError):
            publish_game(self.games, g, repo)
        self.assertTrue(os.path.isfile(os.path.join(base, "MYMOD.LEV")))

    def test_publish_keeps_a_leftover_whose_file_differs(self):
        repo, g = self._leftover_case()
        base = os.path.join(repo, "DRIVER", "LEVELS"); os.makedirs(base)
        with open(os.path.join(base, "FLAT.LEV"), "wb") as f:
            f.write(("LEVELS/FLAT.LEV").encode() * 50 + b"X")      # same name, different bytes
        with self.assertRaises(SetupError):
            publish_game(self.games, g, repo)
        self.assertTrue(os.path.isfile(os.path.join(base, "FLAT.LEV")))

    def test_move_with_readonly_files_leaves_no_root_folder_and_links(self):
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        src = self._d1_folder(os.path.join(repo, "DRIVER"))
        for base, _, names in os.walk(src):
            for n in names:
                os.chmod(os.path.join(base, n), 0o444)
        got = adopt_legacy(repo, self.games)
        self.assertEqual([x["id"] for x in got], ["driver1"])
        self.assertFalse(os.path.exists(src))
        self.assertEqual(publish_game(self.games, got[0], repo), "link")
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertEqual(verify_game(self.games, "driver1"), [])

    def _repo(self):
        repo = os.path.join(self.d, "install")
        os.makedirs(os.path.join(repo, "JERICHO"))
        open(os.path.join(repo, "jericho_setup.py"), "w").write("#\n")
        return repo

    def _put_d2(self, base, nested=""):
        root = os.path.join(base, *([p for p in nested.split("/") if p]))
        os.makedirs(os.path.join(root, "LEVELS"))
        os.makedirs(os.path.join(root, "MISSIONS"))
        open(os.path.join(root, "LEVELS", "HAVANA.LEV"), "wb").write(b"h" * 200)
        open(os.path.join(root, "MISSIONS", "MISSIONS.BLK"), "wb").write(b"m" * 50)
        return root

    def test_resolve_uses_games_when_the_root_folder_is_missing(self):
        # Fresh 0.14.2 layout: setup stored the game in GAMES/ and the root
        # DRIVER2 junction was never created (or could not be).
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._put_d2(os.path.join(games, "DRIVER2"))
        self.assertFalse(os.path.isdir(os.path.join(repo, "DRIVER2")))
        r = resolve(repo, games)
        self.assertEqual(r["HAVE_D2"], "1")
        self.assertTrue(os.path.samefile(r["D2"], os.path.join(games, "DRIVER2", "LEVELS")))
        self.assertTrue(os.path.samefile(r["D2ROOT"], os.path.join(games, "DRIVER2")))
        self.assertTrue(os.path.isfile(os.path.join(r["D2MISSIONS"], "MISSIONS.BLK")))
        self.assertTrue(os.path.samefile(find_game(repo, games, "driver2"), os.path.join(games, "DRIVER2")))

    def test_resolve_prefers_games_over_a_stub_root_folder(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._put_d2(os.path.join(games, "DRIVER2"))
        stub = os.path.join(repo, "DRIVER2", "LEVELS")
        os.makedirs(stub)
        open(os.path.join(stub, "FLAT.LEV"), "wb").write(b"leftover")
        r = resolve(repo, games)
        self.assertEqual(r["HAVE_D2"], "1")
        self.assertTrue(os.path.samefile(r["D2"], os.path.join(games, "DRIVER2", "LEVELS")))

    def test_resolve_follows_game_root_nesting(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        # Imported one folder too high: GAMES/DRIVER2/DRIVER2/LEVELS/HAVANA.LEV
        self._put_d2(os.path.join(games, "DRIVER2"), "DRIVER2")
        r = resolve(repo, games)
        self.assertEqual(r["HAVE_D2"], "1")
        self.assertTrue(os.path.samefile(r["D2"], os.path.join(games, "DRIVER2", "DRIVER2", "LEVELS")))

    def test_register_existing_games_folder_without_manifest(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._put_d2(os.path.join(games, "DRIVER2"))
        self.assertIsNone(load_game(games, "driver2"))
        got = register_existing(repo, games)
        self.assertEqual([g["id"] for g in got], ["driver2"])
        self.assertIsNone(got[0].get("external_path"))
        self.assertEqual(verify_game(games, "driver2"), [])
        # Files were not copied or moved.
        self.assertTrue(os.path.isfile(os.path.join(games, "DRIVER2", "LEVELS", "HAVANA.LEV")))
        # A second scan does not write again.
        self.assertEqual(register_existing(repo, games), [])

    def test_register_existing_legacy_root_without_reimport(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        src = self._put_d2(os.path.join(repo, "DRIVER2"))
        got = register_existing(repo, games)
        self.assertEqual([g["id"] for g in got], ["driver2"])
        self.assertTrue(os.path.samefile(got[0]["external_path"], src))
        self.assertEqual(verify_game(games, "driver2"), [])
        # Original files stay put; GAMES/DRIVER2 holds only the manifest.
        self.assertTrue(os.path.isfile(os.path.join(src, "LEVELS", "HAVANA.LEV")))
        self.assertFalse(os.path.isfile(os.path.join(games, "DRIVER2", "LEVELS", "HAVANA.LEV")))
        self.assertTrue(os.path.isfile(os.path.join(games, "DRIVER2", "game.json")))
        r = resolve(repo, games)
        self.assertEqual(r["HAVE_D2"], "1")
        self.assertTrue(os.path.samefile(r["D2"], os.path.join(src, "LEVELS")))

    def test_resolve_driver1_and_euro43_from_games(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._d1_folder(os.path.join(games, "DRIVER"))
        os.makedirs(os.path.join(games, "EURO43", "LEVELS"))
        open(os.path.join(games, "EURO43", "LEVELS", "BETAMIAMI.LEV"), "wb").write(b"b" * 50)
        r = resolve(repo, games)
        self.assertEqual(r["HAVE_D1"], "1")
        self.assertEqual(r["BETA"], "1")
        self.assertTrue(os.path.isfile(os.path.join(r["LEV"], "MIAMI.LEV")))
        self.assertTrue(os.path.isfile(os.path.join(r["EURO43LEV"], "BETAMIAMI.LEV")))
        # flat GAMES layout: the sound files are found beside LEVELS, with no root DRIVER/ or EURO43/
        self.assertFalse(os.path.isdir(os.path.join(repo, "DRIVER")))
        self.assertTrue(os.path.samefile(r["VOICES"], os.path.join(games, "DRIVER", "SOUND", "VOICES.BLK")))
        self.assertEqual(r["SBK"], "")          # this Euro 43 has no SOUND.SBK

    def test_resolve_sound_files_at_any_nesting(self):
        # The playtester's wizard import: GAMES/DRIVER/DRIVER/LEVELS and a nested Euro 43.
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._d1_folder(os.path.join(games, "DRIVER", "DRIVER"))
        euro = os.path.join(games, "EURO43", "EURO43")
        os.makedirs(os.path.join(euro, "LEVELS"))
        os.makedirs(os.path.join(euro, "SOUND"))
        open(os.path.join(euro, "LEVELS", "MIAMI.LEV"), "wb").write(b"b" * 50)
        open(os.path.join(euro, "SOUND", "SOUND.SBK"), "wb").write(b"s" * 50)
        r = resolve(repo, games)
        self.assertEqual((r["HAVE_D1"], r["BETA"]), ("1", "1"))
        self.assertTrue(os.path.samefile(r["LEV"], os.path.join(games, "DRIVER", "DRIVER", "LEVELS")))
        self.assertTrue(os.path.samefile(r["VOICES"], os.path.join(games, "DRIVER", "DRIVER", "SOUND", "VOICES.BLK")))
        self.assertTrue(os.path.samefile(r["SBK"], os.path.join(euro, "SOUND", "SOUND.SBK")))
        self.assertTrue(os.path.samefile(r["EURO43LEV"], os.path.join(euro, "LEVELS")))

    def test_resolve_sound_files_missing_are_empty(self):
        repo = self._repo()
        games = os.path.join(repo, "GAMES")
        self._d1_folder(os.path.join(games, "DRIVER"))
        os.remove(os.path.join(games, "DRIVER", "SOUND", "VOICES.BLK"))
        r = resolve(repo, games)
        self.assertEqual((r["HAVE_D1"], r["VOICES"], r["SBK"]), ("1", "", ""))



    @unittest.skipUnless(sys.platform == "win32", "BAKE_D1_CARS.bat is the Windows script")
    def test_failed_game_bake_asks_retry_or_skip(self):
        """A bake the game started that fails asks Retry or Skip: R reruns it, S
        ends it (the game would reopen) and leaves rebake.result=failed so the game
        does not ask again."""
        repo = self._repo()
        bat = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "BAKE_D1_CARS.bat")
        shutil.copy(bat, repo)      # no bake tools beside it: the bake always fails

        def run(answers):
            r = subprocess.run(["cmd", "/c", "BAKE_D1_CARS.bat", "--from-game", os.path.join(repo, "none.exe")], cwd=repo,
                               input=answers, capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout.count("BAKE_D1_CARS: FAILED")

        self.assertEqual(run("S\n"), (0, 1))           # Skip: one failure, then the game reopens
        self.assertEqual(run("R\nS\n"), (0, 2))       # Retry reran the bake, then Skip
        with open(os.path.join(repo, "JERICHO", "CONFIG", "rebake.result")) as f:
            self.assertIn("result=failed", f.read())

    @staticmethod
    def _bash():
        """A real bash for BAKE_D1_CARS.sh: Git for Windows' on Windows (System32's
        bash.exe is WSL and would not see this temp folder), else the one on PATH."""
        if sys.platform == "win32":
            for p in (r"C:\Program Files\Git\bin\bash.exe", r"C:\Program Files (x86)\Git\bin\bash.exe"):
                if os.path.isfile(p):
                    return p
            return None
        return shutil.which("bash")

    def test_failed_game_bake_sh_asks_retry_or_skip(self):
        """BAKE_D1_CARS.sh matches the .bat: a failed bake the game started asks
        Retry or Skip. R reruns it with the same arguments, S ends it (the game
        would reopen), no answer on a closed or empty stdin is Skip, and
        rebake.result stays result=failed."""
        bash = self._bash()
        if not bash:
            self.skipTest("no bash for BAKE_D1_CARS.sh")
        repo = self._repo()
        sh = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "BAKE_D1_CARS.sh")
        shutil.copy(sh, repo)       # no bake tools beside it: the bake always fails

        def run(answers):
            r = subprocess.run([bash, "BAKE_D1_CARS.sh", "--from-game", os.path.join(repo, "none.exe")], cwd=repo,
                               input=answers, stdin=None if answers is not None else subprocess.DEVNULL,
                               capture_output=True, text=True, timeout=60)
            return r.returncode, r.stdout.count("BAKE_D1_CARS: FAILED"), r.stdout

        code, fails, out = run("S\n")             # Skip: one failure, then the game reopens
        self.assertEqual((code, fails), (1, 1), out)
        self.assertIn("Retry or Skip?", out)
        code, fails, out = run("R\nS\n")         # Retry reran the bake, then Skip
        self.assertEqual((code, fails), (1, 2), out)
        code, fails, out = run(None)              # no terminal to answer on: Skip at once
        self.assertEqual((code, fails), (1, 1), out)
        with open(os.path.join(repo, "JERICHO", "CONFIG", "rebake.result")) as f:
            self.assertIn("result=failed", f.read())

        r = subprocess.run([bash, "BAKE_D1_CARS.sh"], cwd=repo, stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, timeout=60)
        self.assertNotIn("Retry or Skip?", r.stdout)   # a manual run just fails
        self.assertEqual(r.returncode, 1)


    def _d2_folder(self, root, with_engine=True):
        names = ["LEVELS/HAVANA.LEV", "LEVELS/CHICAGO.LEV", "SOUND/X.BLK"]
        if with_engine:
            names += ["DATA/FEFONT.BNK", "GFX/FONT2.FNT"]
        for n in names:
            p = os.path.join(root, *n.split("/"))
            os.makedirs(os.path.dirname(p), exist_ok=True)
            with open(p, "wb") as f:
                f.write(n.encode() * 50)
        return root

    def _mkrepo(self):
        repo = os.path.join(self.d, "repo"); os.makedirs(os.path.join(repo, "JERICHO"))
        return repo

    def test_cli_add_publishes_so_the_game_finds_it(self):
        # The text/CLI path used to extract into GAMES/ and stop: the game reads DRIVER/ and said "not set up" forever.
        cue, _ = write_disc(self.d, d1_tree())
        repo = self._mkrepo()
        self.assertEqual(main(["--games-dir", self.games, "add", "--repo", repo, cue]), 0)
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))

    def test_heal_relinks_an_installed_game_with_no_link(self):
        repo = self._mkrepo()
        import_folder(self._d1_folder(os.path.join(self.d, "src_d1")), self.games)
        self.assertFalse(os.path.exists(os.path.join(repo, "DRIVER")))
        got = heal_published(self.games, repo)
        self.assertEqual([r for _, r in got], ["link"])
        self.assertTrue(os.path.isfile(os.path.join(repo, "DRIVER", "LEVELS", "MIAMI.LEV")))
        self.assertEqual(heal_published(self.games, repo), [])      # nothing left to heal

    def test_link_to_a_folder_without_the_game_is_repointed(self):
        repo = self._mkrepo()
        g = import_folder(self._d1_folder(os.path.join(self.d, "src_d1")), self.games)
        other = os.path.join(self.d, "old_redriver2"); os.makedirs(other)
        dst = os.path.join(repo, "DRIVER")
        if sys.platform == "win32":
            subprocess.run(["cmd", "/c", "mklink", "/J", dst, other], capture_output=True, check=True)
        else:
            os.symlink(other, dst, target_is_directory=True)
        self.assertFalse(published_ok(repo, g))
        self.assertEqual(publish_game(self.games, g, repo), "link")
        self.assertTrue(published_ok(repo, g))
        self.assertTrue(os.path.isdir(other))                     # the old target is untouched

    def test_driver2_folder_without_data_and_gfx_is_replaced_but_a_full_one_is_kept(self):
        repo = self._mkrepo()
        g = import_folder(self._d2_folder(os.path.join(self.d, "src_d2")), self.games)
        part = self._d2_folder(os.path.join(repo, "DRIVER2"), with_engine=False)   # LEVELS only: hash-identical subset
        self.assertFalse(published_ok(repo, g))
        self.assertEqual(publish_game(self.games, g, repo), "link")
        self.assertTrue(published_ok(repo, g))
        # a complete hand-copied folder is never replaced
        os.unlink(os.path.join(repo, "DRIVER2")) if os.path.islink(os.path.join(repo, "DRIVER2")) else None
        self._d2_folder(os.path.join(repo, "DRIVER2"))
        self.assertTrue(published_ok(repo, g))
        with self.assertRaises(SetupError):
            publish_game(self.games, g, repo)

    def test_preflight_flags_zip_temp_and_onedrive_but_not_a_normal_folder(self):
        from jericho_setup.preflight import preflight
        self.assertTrue(any("zip file or a temporary" in p[0] for p in preflight(self.d)))   # test dirs live in temp
        od = os.path.join(self.d, "OneDrive", "JERICHO"); os.makedirs(od)
        self.assertTrue(any("OneDrive" in p[0] for p in preflight(od)))
        self.assertTrue(preflight(None))

if __name__ == "__main__":
    unittest.main()
