"""Set one key=value in a JERICHO/CONFIG/<mod>.ini in place (other lines and comments stay)."""

import os
import re


def get_value(path, key):
    try:
        with open(path, "r", encoding="utf-8", errors="replace") as f:
            for line in f:
                m = re.match(r"^\s*" + re.escape(key) + r"\s*=\s*(.*?)\s*$", line, re.I)
                if m and not line.lstrip().startswith(("#", ";")):
                    return m.group(1)
    except OSError:
        pass
    return None


def set_value(path, key, value):
    try:
        with open(path, "r", encoding="utf-8", newline="") as f:
            text = f.read()
    except FileNotFoundError:
        text = ""
    nl = "\r\n" if "\r\n" in text else "\n"
    lines, hit = (text.split(nl) if text else []), False
    for i, line in enumerate(lines):
        if not line.lstrip().startswith(("#", ";")) and re.match(r"^\s*" + re.escape(key) + r"\s*=", line, re.I):
            lines[i], hit = "%s=%s" % (key, value), True
            break
    if not hit:
        if lines and lines[-1] == "":
            lines.pop()
        lines += ["%s=%s" % (key, value), ""]
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="") as f:
        f.write(nl.join(lines))
    os.replace(tmp, path)
