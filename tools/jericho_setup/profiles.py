"""Which game is this disc? Decided by the files on it, not by its filename.

A profile lists the level files that must exist. `legacy_dir` is the folder
name the existing bake scripts and the game itself expect beside the exe.
File names marked (repo) are ones the repo's own scripts already rely on; the
Driver 2 city names other than HAVANA are from the REDRIVER2 project and are
only used as "any of", so a wrong guess cannot reject a good disc.
"""

import re


def leaf_root(upper_path, names):
    """Game root for a path whose file name is in names: the folder that holds LEVELS/ when the
    file sits in one, else the folder the file is in. None if the name does not match."""
    folder, _, leaf = upper_path.rpartition("/")
    if leaf not in names:
        return None
    if folder.rpartition("/")[2] == "LEVELS":
        return folder.rpartition("/")[0]
    return folder


class Profile:
    def __init__(self, id, title, legacy_dir, required=(), any_of=(), forbidden=(), note="", serials=None, force_only=False, leaf_any_of=()):
        self.id, self.title, self.legacy_dir = id, title, legacy_dir
        self.folder = legacy_dir or id.upper()       # its folder under GAMES/, capitalised like the game's own
        self.force_only = force_only          # never auto-detected; only when the user picks this game
        self.serials = serials or {}          # product code -> disc number (0 = single disc)
        self.required, self.any_of, self.forbidden, self.note = tuple(required), tuple(any_of), tuple(forbidden), note
        self.leaf_any_of = tuple(leaf_any_of)  # file names accepted in ANY folder (a demo disc keeps its game in a subfolder)

    def match(self, paths):
        """game root (a folder prefix, maybe "") if the disc is this game, else None."""
        if self.force_only:
            return "" if paths else None
        up = {p.upper(): p for p in paths}

        def find(rel):
            for u in up:
                if u == rel or u.endswith("/" + rel):
                    return u[:len(u) - len(rel)].rstrip("/")
            return None

        if any(find(f) is not None for f in self.forbidden):
            return None
        roots = [find(f) for f in self.required]
        if any(r is None for r in roots):
            return None
        if self.any_of:
            hit = [find(f) for f in self.any_of if find(f) is not None]
            if not hit:
                return None
            roots.append(hit[0])
        if self.leaf_any_of:
            hit = [leaf_root(u, self.leaf_any_of) for u in sorted(up)]
            hit = [h for h in hit if h is not None]
            if not hit:
                return None
            roots.append(hit[0])
        return roots[0] if roots else None


# Driver 2 PlayStation releases: product code on the disc (SYSTEM.CNF) -> (disc number, region, language).
# The language is the game's own code: LanguageNames in src_rebuild/Game/dr2locale.c:20, which the game
# loads as LANG/<code>_GAME.LTXT; its index is `[game] languageId` in config.ini (redriver2_psxpc.cpp:663).
# Codes from Redump / PSXDataCenter: SLES-0299x and SLES-1299x are discs 1 and 2 of the PAL releases.
# A disc not listed here is still accepted (it is recognised by its level files); it is just recorded
# without a region or language.
LANGUAGE_IDS = {"EN": 0, "IT": 1, "GE": 2, "FR": 3, "SP": 4}

D2_RELEASES = {
    "SLUS-01161": (1, "NTSC-U", "EN"), "SLUS-01318": (2, "NTSC-U", "EN"),
    "SLES-02993": (1, "PAL", "EN"), "SLES-12993": (2, "PAL", "EN"),
    "SLES-02994": (1, "PAL", "FR"), "SLES-12994": (2, "PAL", "FR"),
    "SLES-02995": (1, "PAL", "GE"), "SLES-12995": (2, "PAL", "GE"),
    "SLES-02996": (1, "PAL", "IT"), "SLES-12996": (2, "PAL", "IT"),
    "SLES-02997": (1, "PAL", "SP"), "SLES-12997": (2, "PAL", "SP"),
}

# Order matters: the most specific profile first.
PROFILES = [
    Profile("driver1-euro43", "Driver 1 Euro Demo 43", "EURO43",
            # MIAMI.LEV (repo, BAKE_D1_CARS); BETAMIAMI.LEV seen in a real folder. The real disc is a
            # multi-demo magazine disc (Mode 2, 315 MB) whose Driver demo is NOT at the disc root, so the
            # file is accepted in any folder, with or without a LEVELS/ folder around it.
            leaf_any_of=["MIAMI.LEV", "BETAMIAMI.LEV"],
            forbidden=["FRISCO.LEV"],
            note="the Beta Miami source", serials={"SCED-01153": 0}),
    Profile("driver1", "Driver 1", "DRIVER",
            required=["LEVELS/MIAMI.LEV", "LEVELS/FRISCO.LEV", "LEVELS/NEWYORK.LEV", "LEVELS/LA.LEV"],  # (repo)
            # SLUS-00842 NTSC-U; SLES-01816 PAL English, SLES-01975..01978 other PAL languages;
            # SLPS-02613 Japan, SLPS-03273 Spike Library reprint. (SLUS-00279 is not a Driver disc.)
            serials={"SLUS-00842": 0, "SLES-01816": 0, "SLES-01975": 0, "SLES-01976": 0,
                     "SLES-01977": 0, "SLES-01978": 0, "SLPS-02613": 0, "SLPS-03273": 0}),
    Profile("driver2", "Driver 2", "DRIVER2",
            any_of=["LEVELS/HAVANA.LEV", "LEVELS/CHICAGO.LEV", "LEVELS/VEGAS.LEV", "LEVELS/RIO.LEV"],
            note="two discs; install both, they merge into one folder",
            serials={s: r[0] for s, r in D2_RELEASES.items()}),
]

# The 1999 PC release has no PlayStation serial and its layout is not known here,
# so it is only ever added by choice (folder or disc), never auto-detected, and it
# is not linked back into DRIVER/. Hide its card with SHOW_DRIVER_PC in gui.py.
PROFILES.append(Profile("driverpc", "Driver (PC)", None, force_only=True, note="the 1999 PC release; stored, not used yet"))

BY_ID = {p.id: p for p in PROFILES}


def profile_for_serial(serial):
    """(profile, disc number) for a known PlayStation product code, else (None, 0)."""
    for p in PROFILES:
        if serial in p.serials:
            return p, p.serials[serial]
    return None, 0


def release_for_serial(serial):
    """{"serial", "region", "language", "language_id"} for a known Driver 2 disc, else None."""
    r = D2_RELEASES.get(serial)
    if not r:
        return None
    return {"serial": serial, "region": r[1], "language": r[2], "language_id": LANGUAGE_IDS[r[2]]}


def release_of(game):
    """What was installed: the recorded release, or one worked out from the discs' serials
    (so a game.json written before this field existed still answers). None if unknown."""
    if game.get("release"):
        return game["release"]
    for d in game.get("discs", []):
        r = release_for_serial(d.get("serial", ""))
        if r:
            return r
    return None


def describe_release(rel):
    """"PAL French (languageId 3)" style text for messages, '' when unknown."""
    if not rel:
        return ""
    names = {"EN": "English", "FR": "French", "GE": "German", "IT": "Italian", "SP": "Spanish"}
    return "%s %s (languageId %d)" % (rel["region"], names[rel["language"]], rel["language_id"])


def identify(paths, force=None):
    """(profile, game_root) or (None, None)."""
    for p in PROFILES:
        if (force and p.id != force) or (p.force_only and p.id != force):
            continue
        root = p.match(paths)
        if root is not None:
            return p, root
    return None, None


def serial_from_system_cnf(data):
    """"SLUS-01161"-style product code from SYSTEM.CNF bytes, or ''."""
    m = re.search(rb"BOOT\s*=\s*cdrom:\\*/*([A-Za-z]{4})[_\-]?(\d{3})\.?(\d{2})", data, re.I)
    return ("%s-%s%s" % (m.group(1).decode().upper(), m.group(2).decode(), m.group(3).decode())) if m else ""


_BOOT_EXE = re.compile(r"^([A-Z]{4})_(\d{3})\.(\d{2})(?:;1)?$")


def serial_from_paths(paths):
    """Product code from the boot executable's FILE NAME (SLES_029.94 -> "SLES-02994"), or ''.

    A PlayStation disc boots the file SYSTEM.CNF names, and that file is named after
    the product code, so a folder copied off a disc without SYSTEM.CNF (or a
    REDRIVER2 folder that kept the exe) still says which release it is. A code
    this file knows wins over an unknown one."""
    found = []
    for p in sorted(paths):
        m = _BOOT_EXE.match(p.replace("\\", "/").rpartition("/")[2].upper())
        if m:
            found.append("%s-%s%s" % m.groups())
    for s in found:
        if profile_for_serial(s)[0] is not None:
            return s
    return found[0] if found else ""


def paths_under_root(paths, root):
    """{original: stored} with the disc's wrapper folder (DRIVER/, DRIVER2/) removed.

    A retail or demo disc sometimes keeps its files in a folder of the same name as the
    game. Extracting that as-is produced GAMES/DRIVER/DRIVER/LEVELS, which the bake then
    used as the base for a relative EURO43/ path that pointed at the wrong place.
    SYSTEM.CNF at the disc root is kept so the serial is still recorded. Other files
    outside the wrapper are dropped when a wrapper is set.
    """
    if not root:
        return {p: p for p in paths}
    pre = root.upper() + "/"
    out = {}
    for p in paths:
        u = p.upper()
        if u.startswith(pre):
            out[p] = p[len(root) + 1:]
        elif u == "SYSTEM.CNF" or u.endswith("/SYSTEM.CNF"):
            out[p] = "SYSTEM.CNF"
    return out


def euro43_layout(paths, root):
    """{disc path: stored path} for the Driver demo on a Euro Demo 43 disc.

    The demo shares the disc with other demos (Soul Reaver, Rollcage, ...), so only the
    folder `root` is taken, and its level and sound files are put where the bake looks:
    LEVELS/<x>.LEV and SOUND/<x>.SBK. With root "" (the demo owns the disc root) every
    file is kept as it is.
    """
    if not root:
        return {p: p for p in paths}
    pre = root.upper() + "/"
    taken = {p[len(pre):]: p for p in paths if p.upper().startswith(pre)}
    out = {}
    for rel, p in taken.items():
        folder, _, leaf = rel.rpartition("/")
        want = {"LEV": "LEVELS", "SBK": "SOUND"}.get(leaf.rpartition(".")[2].upper())
        dest = rel
        if want and folder.rpartition("/")[2].upper() != want and (want + "/" + leaf) not in taken:
            dest = want + "/" + leaf
        out[p] = dest
    return out
