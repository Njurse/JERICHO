"""A small ISO 9660 reader (PlayStation discs use the plain, non-Joliet tree)."""

import re
import struct

from .errors import SetupError


class Entry:
    def __init__(self, path, extent, size):
        self.path = path      # "LEVELS/MIAMI.LEV"
        self.extent = extent
        self.size = size


def _unsafe(name):
    return (not name or name in (".", "..") or any(c in name for c in '/\\:*?"<>|\x00')
            or any(ord(c) < 32 for c in name) or name != name.rstrip(" ."))


def read_tree(img, track):
    """(volume_id, files, skipped_names) for the disc's data track."""
    pvd, _ = img.user_data(track, 16)
    if pvd[1:6] != b"CD001" or pvd[0] != 1:
        raise SetupError("the disc has no ISO 9660 file system.",
                         "this is not a game data disc, or the image is damaged or encrypted.",
                         "pick the image of the game disc itself (the .cue or .iso with the game's data).")
    volume = pvd[40:72].decode("latin-1").strip()
    root_extent, root_size = struct.unpack_from("<I", pvd, 158)[0], struct.unpack_from("<I", pvd, 166)[0]
    files, skipped, seen = [], [], set()

    def walk(extent, size, prefix, depth):
        if depth > 16 or extent in seen:
            return
        seen.add(extent)
        if size > 64 * 1024 * 1024:
            raise SetupError("a folder on the disc claims to be %d MB." % (size >> 20), "the image is damaged.",
                             "re-dump the disc.")
        n = (size + 2047) // 2048
        raw = b"".join(img.user_data(track, extent + i)[0] for i in range(n))[:size]
        pos = 0
        while pos < len(raw):
            ln = raw[pos]
            if ln == 0:                       # records never straddle sectors
                pos = (pos // 2048 + 1) * 2048
                continue
            rec = raw[pos:pos + ln]
            pos += ln
            if len(rec) < 34:
                break
            ext, fsize = struct.unpack_from("<I", rec, 2)[0], struct.unpack_from("<I", rec, 10)[0]
            flags, nlen = rec[25], rec[32]
            nb = rec[33:33 + nlen]
            if nb in (b"\x00", b"\x01"):
                continue
            name = re.sub(r";\d+$", "", nb.decode("latin-1"))
            if not flags & 2 and name.endswith(".") and not name.endswith(".."):
                name = name[:-1]          # ISO 9660 writes a file with no extension as "NAME."
            if _unsafe(name):
                skipped.append(prefix + name)
                continue
            if flags & 2:
                walk(ext, fsize, prefix + name + "/", depth + 1)
            else:
                files.append(Entry(prefix + name, ext, fsize))

    walk(root_extent, root_size, "", 0)
    return volume, files, skipped
