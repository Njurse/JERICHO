"""Which game is this disc? Decided by the files on it, not by its filename.

A profile lists the level files that must exist. `legacy_dir` is the folder
name the existing bake scripts and the game itself expect beside the exe.
File names marked (repo) are ones the repo's own scripts already rely on; the
Driver 2 city names other than HAVANA are from the REDRIVER2 project and are
only used as "any of", so a wrong guess cannot reject a good disc.
"""

import re


class Profile:
    def __init__(self, id, title, legacy_dir, required=(), any_of=(), forbidden=(), note="", serials=None):
        self.id, self.title, self.legacy_dir = id, title, legacy_dir
        self.serials = serials or {}          # product code -> disc number (0 = single disc)
        self.required, self.any_of, self.forbidden, self.note = tuple(required), tuple(any_of), tuple(forbidden), note

    def match(self, paths):
        """game root (a folder prefix, maybe "") if the disc is this game, else None."""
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
        return roots[0] if roots else None


# Order matters: the most specific profile first.
PROFILES = [
    Profile("driver1-euro43", "Driver 1 Euro Demo 43", "EURO43",
            required=["LEVELS/MIAMI.LEV"], forbidden=["LEVELS/FRISCO.LEV"],      # (repo) BAKE_D1_CARS
            note="the Beta Miami source", serials={"SCED-01153": 0}),
    Profile("driver1", "Driver 1", "DRIVER",
            required=["LEVELS/MIAMI.LEV", "LEVELS/FRISCO.LEV", "LEVELS/NEWYORK.LEV", "LEVELS/LA.LEV"],  # (repo)
            serials={"SLUS-00842": 0}),
    Profile("driver2", "Driver 2", "DRIVER2",
            any_of=["LEVELS/HAVANA.LEV", "LEVELS/CHICAGO.LEV", "LEVELS/VEGAS.LEV", "LEVELS/RIO.LEV"],
            note="two discs; install both, they merge into one folder",
            serials={"SLUS-01161": 1, "SLUS-01318": 2}),
]

BY_ID = {p.id: p for p in PROFILES}


def profile_for_serial(serial):
    """(profile, disc number) for a known PlayStation product code, else (None, 0)."""
    for p in PROFILES:
        if serial in p.serials:
            return p, p.serials[serial]
    return None, 0


def identify(paths, force=None):
    """(profile, game_root) or (None, None)."""
    for p in PROFILES:
        if force and p.id != force:
            continue
        root = p.match(paths)
        if root is not None:
            return p, root
    return None, None


def serial_from_system_cnf(data):
    """"SLUS-01161"-style product code from SYSTEM.CNF bytes, or ''."""
    m = re.search(rb"BOOT\s*=\s*cdrom:\\*/*([A-Za-z]{4})[_\-]?(\d{3})\.?(\d{2})", data, re.I)
    return ("%s-%s%s" % (m.group(1).decode().upper(), m.group(2).decode(), m.group(3).decode())) if m else ""
