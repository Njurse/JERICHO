"""Read PlayStation CD images: .cue/.bin, bare .bin/.img, and .iso.

A PlayStation disc is 2352-byte raw sectors (sync, header, optional XA
subheader, 2048 bytes of user data, error codes). A plain .iso keeps only the
2048 user bytes. Both are handled, and so are the rarer 2336-byte dumps.

LBAs given to read_* are relative to the start of the track (INDEX 01), which
is how ISO 9660 addresses a PlayStation disc: the PVD is at LBA 16.
"""

import os
import re

from .errors import SetupError

SYNC = b"\x00" + b"\xff" * 10 + b"\x00"
RAW = 2352

# extension -> (what it is, what to do about it)
UNSUPPORTED = {
    ".chd": ("a compressed CHD image",
             "convert it first with chdman, which comes with MAME: chdman extractcd -i game.chd -o game.cue -ob game.bin"),
    ".ecm": ("an ECM-compressed image", "decode it first with the ecm tool (unecm game.bin.ecm), then pick the .bin or .cue"),
    ".pbp": ("a PSP/PS3 EBOOT image", "this is a repackaged copy. Re-dump your disc as .bin/.cue or .iso instead"),
    ".mdf": ("an Alcohol 120% image", "convert it to .iso or .bin/.cue with a tool such as AnyToISO, then pick that file"),
    ".mds": ("an Alcohol 120% descriptor", "convert it to .iso or .bin/.cue with a tool such as AnyToISO, then pick that file"),
    ".nrg": ("a Nero image", "convert it to .iso or .bin/.cue with a tool such as AnyToISO, then pick that file"),
    ".cdi": ("a DiscJuggler image", "convert it to .iso or .bin/.cue with a tool such as AnyToISO, then pick that file"),
    ".zip": ("an archive", "unzip it first (right-click, Extract All), then pick the .cue or .iso inside"),
    ".7z": ("an archive", "unpack it first with 7-Zip, then pick the .cue or .iso inside"),
    ".rar": ("an archive", "unpack it first with 7-Zip or WinRAR, then pick the .cue or .iso inside"),
    ".gz": ("an archive", "unpack it first, then pick the .cue or .iso inside"),
}

MODE_SECTOR = {"MODE1/2048": 2048, "MODE1/2352": 2352, "MODE2/2352": 2352,
               "MODE2/2336": 2336, "AUDIO": 2352}


class Track:
    def __init__(self, number, kind, path, sector_size, start, end):
        self.number = number
        self.kind = kind            # "data" or "audio"
        self.path = path
        self.sector_size = sector_size
        self.start = start          # first sector in the file (INDEX 01)
        self.end = end              # one past the last sector

    @property
    def sectors(self):
        return max(0, self.end - self.start)

    def __repr__(self):
        return "<Track %02d %s %d sectors>" % (self.number, self.kind, self.sectors)


def _msf(m, s, f):
    return (int(m) * 60 + int(s)) * 75 + int(f)


def _find_ci(directory, name):
    """Case-insensitive file lookup (cues written on Windows meet Linux)."""
    exact = os.path.join(directory, name)
    if os.path.isfile(exact):
        return exact
    try:
        for entry in os.listdir(directory):
            if entry.lower() == name.lower() and os.path.isfile(os.path.join(directory, entry)):
                return os.path.join(directory, entry)
    except OSError:
        pass
    return None


def _cue_file_path(cue_path, ref):
    base = os.path.dirname(os.path.abspath(cue_path))
    ref = ref.replace("\\", "/")
    parts = [p for p in ref.split("/") if p not in ("", ".")]
    # absolute paths and ".." come from the person who made the cue, not from
    # this machine: only trust the part that can live beside the cue.
    if ref.startswith("/") or ".." in parts or (parts and re.match(r"^[A-Za-z]:$", parts[0])):
        parts = parts[-1:]
    if not parts:
        return None
    found = _find_ci(os.path.join(base, *parts[:-1]), parts[-1]) if len(parts) > 1 else _find_ci(base, parts[0])
    return found or _find_ci(base, parts[-1])


def _detect_bare(path):
    """Sector size of a headerless .bin/.img/.iso, or raise."""
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        head = f.read(16)
        if head[:12] == SYNC and size % RAW == 0:
            return RAW
        if size % 2048 == 0:
            f.seek(16 * 2048)
            if f.read(6)[1:6] == b"CD001":
                return 2048
        if size % 2336 == 0:
            f.seek(16 * 2336 + 8)
            if f.read(6)[1:6] == b"CD001":
                return 2336
    raise SetupError(
        "\"%s\" does not look like a PlayStation CD image." % os.path.basename(path),
        "it is not a disc dump, it is only part of one, or it is a different kind of disc (Driver 1 and 2 are PlayStation discs).",
        "pick the .cue file that came with your disc dump, or the .iso. If you only have a .bin, pick that, and make sure it is the big data file (hundreds of MB), not a tiny extra track.")


def _decode_cue(raw):
    """Cue sheet text. Windows tools (Notepad's "Unicode", some rippers) save cues as
    UTF-16, with or without a BOM; read as UTF-8 those are NUL-interleaved and no line
    matched, so the cue looked empty."""
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        return raw.decode("utf-16", "replace")
    if len(raw) >= 4 and raw[1:2] == b"\0" and raw[3:4] == b"\0" and raw[0:1] != b"\0":
        return raw.decode("utf-16-le", "replace")
    if len(raw) >= 4 and raw[0:1] == b"\0" and raw[2:3] == b"\0" and raw[1:2] != b"\0":
        return raw.decode("utf-16-be", "replace")
    try:
        return raw.decode("utf-8-sig")
    except UnicodeDecodeError:
        return raw.decode("latin-1")


def parse_cue(path):
    try:
        with open(path, "rb") as fh:
            raw = fh.read()
    except OSError as e:
        raise SetupError("could not read \"%s\" (%s)." % (path, e.strerror or e),
                         "the file is open in another program or you do not have permission to read it.",
                         "close anything that is using it, or copy it to your Documents folder and pick it there.")
    text = _decode_cue(raw)
    files, cur = [], None
    for line in text.splitlines():
        # the file name is quoted, or it is everything between FILE and the type word:
        # some tools write FILE Driver 2 (Disc 1).bin BINARY with no quotes at all
        m = re.match(r'^\s*FILE\s+(?:"([^"]+)"|(.+?))\s+(\w+)\s*$', line, re.I)
        if m:
            cur = {"ref": m.group(1) or m.group(2), "type": m.group(3).upper(), "tracks": []}
            files.append(cur)
            continue
        m = re.match(r"^\s*TRACK\s+(\d+)\s+(\S+)", line, re.I)
        if m and cur is not None:
            cur["tracks"].append({"n": int(m.group(1)), "mode": m.group(2).upper(), "idx": {}})
            continue
        m = re.match(r"^\s*INDEX\s+(\d+)\s+(\d+):(\d+):(\d+)", line, re.I)
        if m and cur is not None and cur["tracks"]:
            cur["tracks"][-1]["idx"][int(m.group(1))] = _msf(*m.groups()[1:])
    if not files or not any(f["tracks"] for f in files):
        raise SetupError("\"%s\" has no tracks in it." % os.path.basename(path),
                         "it is not a cue sheet, or it is empty or damaged.",
                         "pick a different .cue, or pick the .bin/.iso file directly.")
    tracks = []
    for f in files:
        if f["type"] != "BINARY":
            raise SetupError("the cue sheet points at %s audio files (\"%s\")." % (f["type"], f["ref"]),
                             "this dump stores its music as separate WAV/MP3 files instead of one .bin.",
                             "JERICHO needs the .bin form of the disc. Re-dump it as .bin/.cue, or convert it with a tool like IsoBuster.")
        fpath = _cue_file_path(path, f["ref"])
        if not fpath:
            d = os.path.dirname(os.path.abspath(path))
            bins = sorted(x for x in os.listdir(d) if x.lower().endswith((".bin", ".img")))
            hint = ("There is %s in the same folder. Open the .cue in Notepad and make the FILE line say exactly that name."
                    % bins[0]) if len(bins) == 1 else "Make sure the .bin is in the same folder as the .cue and has the exact name written in the .cue."
            raise SetupError("the cue sheet needs \"%s\" but it was not found next to it." % f["ref"],
                             "the .bin was renamed or moved, or only the .cue was copied.", hint)
        fsize = os.path.getsize(fpath)
        n = len(f["tracks"])
        for i, t in enumerate(f["tracks"]):
            ssize = MODE_SECTOR.get(t["mode"])
            if ssize is None:
                raise SetupError("track %d uses the unknown mode \"%s\"." % (t["n"], t["mode"]),
                                 "this is not a PlayStation disc cue.", "pick a PlayStation (Driver) disc image.")
            start = t["idx"].get(1, t["idx"].get(0))
            if start is None:
                raise SetupError("track %d in the cue sheet has no INDEX 01 line." % t["n"], "the cue is damaged.",
                                 "pick the .bin or .iso directly instead.")
            if i + 1 < n:
                nxt = f["tracks"][i + 1]
                end = nxt["idx"].get(0, nxt["idx"].get(1))
            else:
                end = fsize // ssize
            tracks.append(Track(t["n"], "audio" if t["mode"] == "AUDIO" else "data", fpath, ssize, start, end))
    return tracks


class DiscImage:
    def __init__(self, source, tracks):
        self.source = source
        self.tracks = tracks
        self._fh = {}

    @property
    def data_track(self):
        for t in self.tracks:
            if t.kind == "data":
                return t
        raise SetupError("this disc image has no data track.", "it only holds music.",
                         "pick the image of the game disc itself.")

    @property
    def audio_tracks(self):
        return [t for t in self.tracks if t.kind == "audio"]

    def _handle(self, track):
        h = self._fh.get(track.path)
        if h is None:
            try:
                h = self._fh[track.path] = open(track.path, "rb")
            except OSError as e:
                raise SetupError("could not open \"%s\" (%s)." % (track.path, e.strerror or e),
                                 "another program has it locked (a virtual drive or antivirus scan), or permission was denied.",
                                 "close the other program, or copy the image to your Documents folder and try again.")
        return h

    def close(self):
        for h in self._fh.values():
            h.close()
        self._fh.clear()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def read_sectors(self, track, lba, count):
        """count whole sectors starting at track-relative lba, as stored."""
        if lba < 0 or lba + count > track.sectors:
            raise SetupError("the disc image ends too early (it wants sector %d of %d)." % (lba + count, track.sectors),
                             "the file is truncated: the dump or the download did not finish.",
                             "re-dump or re-download the image and compare its size with the original.")
        h = self._handle(track)
        h.seek((track.start + lba) * track.sector_size)
        data = h.read(count * track.sector_size)
        if len(data) != count * track.sector_size:
            raise SetupError("the disc image ended unexpectedly.", "the file is truncated.",
                             "re-dump or re-download the image.")
        return data

    @staticmethod
    def split(track, sector):
        """(user_data, form) of one stored sector. form is 1 or 2."""
        ss = track.sector_size
        if ss == 2048:
            return sector, 1
        if ss == 2352:
            if sector[:12] != SYNC:
                raise SetupError("a sector in the image has no sync pattern.",
                                 "the image is damaged, or the cue sheet's MODE does not match the file.",
                                 "re-dump the disc, or try opening the .bin without the .cue.")
            if sector[15] == 1:
                return sector[16:2064], 1
            sub = sector[18]
            return (sector[24:2348], 2) if sub & 0x20 else (sector[24:2072], 1)
        sub = sector[2]
        return (sector[8:2332], 2) if sub & 0x20 else (sector[8:2056], 1)

    def user_data(self, track, lba):
        return self.split(track, self.read_sectors(track, lba, 1))


def open_image(path):
    path = os.path.abspath(os.path.expanduser(path.strip().strip('"')))
    if os.path.isdir(path):
        cues = sorted(x for x in os.listdir(path) if x.lower().endswith((".cue", ".iso")))
        hint = ("It holds %s. Pick that file." % cues[0]) if cues else "Open the folder and pick the .cue or .iso file inside it."
        raise SetupError("\"%s\" is a folder, not a disc image." % path, "a folder was chosen instead of a file.", hint)
    if not os.path.isfile(path):
        raise SetupError("\"%s\" was not found." % path,
                         "the path has a typo, the drive is not plugged in, or the file was moved.",
                         "drag the .cue or .iso file onto this window to paste its path, or use the Browse button.")
    ext = os.path.splitext(path)[1].lower()
    if ext in UNSUPPORTED:
        what, todo = UNSUPPORTED[ext]
        raise SetupError("\"%s\" is %s, which JERICHO cannot read directly." % (os.path.basename(path), what),
                         "this format hides the disc inside another file.", todo)
    if ext == ".cue":
        return DiscImage(path, parse_cue(path))
    if ext == ".ccd":
        img = _find_ci(os.path.dirname(path), os.path.splitext(os.path.basename(path))[0] + ".img")
        if not img:
            raise SetupError("the CloneCD descriptor has no .img beside it.", "the .img was not copied with it.",
                             "put the .img in the same folder, or pick the .img directly.")
        path = img
    ss = _detect_bare(path)
    t = Track(1, "data", path, ss, 0, os.path.getsize(path) // ss)
    return DiscImage(path, [t])
