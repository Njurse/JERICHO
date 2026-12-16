"""Checks for the mistakes players make before setup even starts. Returns plain-English problems."""

import os
import shutil
import sys
import tempfile


def preflight(repo_root, games_dir=None):
    """[(problem, what to do)] - empty when the install folder looks fine."""
    out = []
    if not repo_root:
        return [("Setup cannot find the JERICHO folder.", "Keep SETUP_JERICHO next to the JERICHO folder and run it from there.")]
    r = os.path.abspath(repo_root)
    low = r.lower().replace("\\", "/")
    tmp = os.path.abspath(tempfile.gettempdir()).lower().replace("\\", "/")
    if low.startswith(tmp) or "/temp/" in low or ".zip" in low or "/appdata/local/temp" in low:
        out.append(("JERICHO is running from inside a zip file or a temporary folder.",
                    "Close this, extract the whole zip to a normal folder such as Documents\\JERICHO, then run setup from there."))
    if "program files" in low or low.startswith("c:/windows"):
        out.append(("JERICHO is in Program Files, where Windows blocks it from saving files.",
                    "Move the whole JERICHO folder somewhere normal, such as Documents\\JERICHO."))
    if "onedrive" in low:
        out.append(("JERICHO is inside OneDrive, which can lock or upload large game files while they are written.",
                    "Move the JERICHO folder out of OneDrive (for example C:\\JERICHO)."))
    if len(r) > 90:
        out.append(("The JERICHO folder path is very long (%d characters), and Windows can fail on long game paths." % len(r),
                    "Move the JERICHO folder somewhere shorter, such as C:\\JERICHO."))
    try:
        r.encode("ascii")
    except UnicodeEncodeError:
        out.append(("The JERICHO folder path has non-English characters, which some tools cannot read.",
                    "Move the JERICHO folder to a plain path such as C:\\JERICHO."))
    try:
        probe = tempfile.NamedTemporaryFile(dir=r, prefix=".jericho_write_test", delete=True)
        probe.close()
    except OSError:
        out.append(("Setup is not allowed to write in the JERICHO folder.",
                    "Move it out of protected folders, or right-click the JERICHO folder > Properties and untick Read-only."))
    try:
        free = shutil.disk_usage(games_dir if games_dir and os.path.isdir(games_dir) else r).free
        if free < (3 << 30):
            out.append(("Only %d GB is free on this drive; the game discs need about 3 GB." % (free >> 30),
                        "Free some space, or move JERICHO to a bigger drive."))
    except OSError:
        pass
    return out
