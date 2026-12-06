#!/usr/bin/env python3
"""Dump the stock ped motion lumps of a Driver 2 .LEV to clip JSON, without the game.

Same output as the in-game dumper (numpad /), for when the game is not running:
    python dump_stock_offline.py HAVANA.LEV [outdir]
Default outdir: ../anims/_stock . Lump order = level stream order (data1 then data2),
which is the order the engine loads them into MotionCaptureData[].
"""
import json
import os
import struct
import sys

BONES = ["ROOT", "LOWERBACK", "JOINT_1", "NECK", "HEAD", "LSHOULDER", "LELBOW", "LHAND", "LFINGERS",
         "RSHOULDER", "RELBOW", "RHAND", "RFINGERS", "HIPS", "LHIP", "LKNEE", "LFOOT", "LTOE",
         "RHIP", "RKNEE", "RFOOT", "RTOE", "JOINT"]
ACTIONS = ["WALK", "RUN", "BACK", "GETINCAR", "GETOUTCAR", "TIME", "PRESSBUTTON", "SIT",
           "CIVWALK", "CIVRUN", "JUMP", "CIVSIT", "COPSTAND", "COPCROUCH", "TALK", "STOPPING"]


def lumps(body, want):
    off = 0
    while off + 8 <= len(body):
        kind, size = struct.unpack_from("<ii", body, off)
        if size < 0 or off + 8 + size > len(body):
            return
        if kind == want:
            yield body[off + 8:off + 8 + size]
        off += 8 + ((size + 3) & ~3)


def read_motion_lumps(path):
    data = open(path, "rb").read()
    table = struct.unpack_from("<8I", data, 8)
    data1 = data[table[0]:table[0] + table[1]]
    data2 = data[table[4]:table[4] + table[5]]
    out = []
    for body in (data1, data2):
        out.extend(lumps(body[8:], 22))
    return out


def clip_from_lump(i, lump):
    size = len(lump)
    name = "stock_%02d_%s" % (i, ACTIONS[i] if i < len(ACTIONS) else "X")
    if size < 146 + 144 or (size - 146) % 144:
        return {"name": name, "fps": 30, "units": "engine", "source": "lump %d, %d bytes" % (i, size),
                "note": "not a 23-bone Tanner clip; frames not dumped", "frames": []}
    n = (size - 146) // 144
    frames = []
    for f in range(n):
        v = struct.unpack_from("<72h", lump, 146 + f * 144)
        frames.append({"root": list(v[0:3]), "rot": [list(v[3 + b * 3:6 + b * 3]) for b in range(23)]})
    bind = [list(struct.unpack_from("<3h", lump, 14 + b * 6)) for b in range(22)]
    return {"name": name, "fps": 30, "units": "engine", "source": "lump %d, %d bytes" % (i, size),
            "bones": BONES, "bind": bind, "frames": frames}


def write_clip(path, clip):
    with open(path, "w") as f:
        head = {k: v for k, v in clip.items() if k != "frames"}
        f.write(json.dumps(head, separators=(",", ": "))[:-1])
        f.write(',\n "frames": [\n')
        for i, fr in enumerate(clip["frames"]):
            f.write("  " + json.dumps(fr, separators=(",", ":")) + (",\n" if i + 1 < len(clip["frames"]) else "\n"))
        f.write(" ]\n}\n")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    outdir = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "anims", "_stock")
    os.makedirs(outdir, exist_ok=True)
    ls = read_motion_lumps(sys.argv[1])
    for i, lump in enumerate(ls):
        c = clip_from_lump(i, lump)
        write_clip(os.path.join(outdir, "clip_%02d.json" % i), c)
        print(i, len(lump), c["name"], len(c["frames"]), "frames")
