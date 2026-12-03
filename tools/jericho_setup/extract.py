"""Copy everything useful off a disc image into a game folder.

We take the WHOLE file system, not just the levels the bake reads today:
sounds, soundfonts (VAB/VH/VB), music, FMV. "Prime it once" is the point, so
a later feature that wants something new does not send the user back to the
disc. Audio tracks (CD-DA) become WAV files.

Mode 2 Form 2 files (XA audio, FMV video) cannot be stored as 2048-byte user
data without losing the audio sectors, so those come out as raw 2352-byte
sectors under the same name, flagged "raw" in the manifest. Tools such as
jpsxdec and xa2wav read that form.
"""

import hashlib
import os
import wave

from .errors import SetupError

CHUNK = 32  # sectors per read


def safe_join(root, rel):
    """root/rel, refusing anything that would land outside root."""
    full = os.path.abspath(os.path.join(root, *rel.split("/")))
    if os.path.commonpath([os.path.abspath(root), full]) != os.path.abspath(root):
        raise SetupError("the disc has a file that would be written outside the game folder (\"%s\")." % rel,
                         "the disc image was tampered with.", "do not use this image; re-dump your own disc.")
    return full


def _write_file(img, track, entry, out, tick):
    """Returns (written_size, sha1, raw)."""
    nsec = (entry.size + 2047) // 2048
    for raw in (False, True):
        h, written, form2 = hashlib.sha1(), 0, False
        with open(out, "wb") as f:
            lba = entry.extent
            end = entry.extent + nsec
            while lba < end and not form2:
                n = min(CHUNK, end - lba)
                blob = img.read_sectors(track, lba, n)
                ss = track.sector_size
                for i in range(n):
                    sector = blob[i * ss:(i + 1) * ss]
                    if raw:
                        piece = sector
                    else:
                        piece, form = img.split(track, sector)
                        if form == 2 and ss != 2048:
                            form2 = True
                            break
                        piece = piece[:2048]
                    if not raw:
                        piece = piece[:max(0, entry.size - written)]
                    h.update(piece)
                    f.write(piece)
                    written += len(piece)
                lba += n
                tick(n * 2048)
        if not form2:
            return written, h.hexdigest(), raw
    raise AssertionError("unreachable")


def extract_files(img, track, files, dest_files, tick):
    out = {}
    for e in files:
        path = safe_join(dest_files, e.path)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        try:
            size, sha, raw = _write_file(img, track, e, path, tick)
        except OSError as err:
            raise SetupError("could not write \"%s\" (%s)." % (path, err.strerror or err),
                             "the disk is full, the folder is read-only, or the path is too long for Windows.",
                             "free some space or pick a shorter games folder (for example C:\\JERICHO\\GAMES), then run this again.")
        out[e.path] = {"size": size, "sha1": sha}
        if raw:
            out[e.path]["raw"] = True
    return out


def extract_audio(img, dest_audio, tick):
    """CD-DA tracks to WAV. Returns [{track, file, seconds}]."""
    res = []
    for t in img.audio_tracks:
        os.makedirs(dest_audio, exist_ok=True)
        name = "track%02d.wav" % t.number
        with wave.open(os.path.join(dest_audio, name), "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(44100)
            lba = 0
            while lba < t.sectors:
                n = min(CHUNK, t.sectors - lba)
                w.writeframesraw(img.read_sectors(t, lba, n))
                lba += n
                tick(n * 2352)
        res.append({"track": t.number, "file": "audio/" + name, "seconds": round(t.sectors / 75.0, 1)})
    return res


def plan_bytes(files, img, want_audio):
    n = sum(((e.size + 2047) // 2048) * 2048 for e in files)
    if want_audio:
        n += sum(t.sectors * 2352 for t in img.audio_tracks)
    return n
