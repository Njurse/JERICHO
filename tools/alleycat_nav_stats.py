#!/usr/bin/env python3
"""alleycat_nav_stats.py -- turn an Alleycat nav log into navigation-precision numbers.

Input: a JERICHO game log (or any text) containing the dev instrumentation lines of
alleycat_nav.c (Release_dev only):

    [AcNav] cols t,rt,x,z,dir,spd,whl,...        header
    [AcNav] 1234,2,5000,-300,...                 one row per sample
    [AcNavEvt] t=.. rt=.. type=route_end ...     events (stuck, recover, noprogress, contact, route_*)

Output: one line per route and a total, with

    arrived/timeout, frames, time_s   from the route_end event (time-to-target)
    path_ratio                        distance driven / straight-line distance
    v_mean                            mean speed over the rows (engine speed units)
    head_rms, head_p95, head_max      |heading error| in degrees (rows with speed >= --vmin)
    xtk_rms, xtk_max                  cross-track error: how far off the planned line (world units)
    flips_per_s                       steering-direction reversals per second of the front wheel
                                      (a wheel that saws left-right scores high)
    wall_frames_pct                   % of rows whose grid sample is blocked/at 0 clearance
    contacts, stuck, recover, noprog  event counts

Usage:
    alleycat_nav_stats.py LOG [LOG...]            table
    alleycat_nav_stats.py LOG --json              machine-readable
    alleycat_nav_stats.py BEFORE.log --vs AFTER.log   side-by-side totals and the deltas
"""
import argparse
import json
import math
import re
import sys

ROW = re.compile(r"\[AcNav\] (?!cols)([-0-9a-fx,]+)\s*$")
COLS = re.compile(r"\[AcNav\] cols (\S+)")
EVT = re.compile(r"\[AcNavEvt\] (.*)$")
KV = re.compile(r"(\w+)=(\S+)")


def deg(units):
    return abs(units) * 360.0 / 4096.0


def rms(vals):
    return math.sqrt(sum(v * v for v in vals) / len(vals)) if vals else 0.0


def pct(vals, p):
    if not vals:
        return 0.0
    s = sorted(vals)
    return s[min(len(s) - 1, int(len(s) * p))]


def parse(path):
    cols = None
    rows = []
    events = []
    with open(path, "r", errors="replace") as f:
        for line in f:
            m = COLS.search(line)
            if m:
                cols = m.group(1).split(",")
                continue
            m = ROW.search(line)
            if m and cols:
                parts = m.group(1).split(",")
                if len(parts) != len(cols):
                    continue
                r = {}
                for k, v in zip(cols, parts):
                    r[k] = int(v, 16) if k == "pad" else int(v)
                rows.append(r)
                continue
            m = EVT.search(line)
            if m:
                d = dict(KV.findall(m.group(1)))
                events.append(d)
    return rows, events


def wheel_flips(rows, dead=24):
    """reversals of the front wheel's sign, ignoring the dead band around centre"""
    flips = 0
    last = 0
    for r in rows:
        w = r["whl"]
        s = 1 if w > dead else (-1 if w < -dead else 0)
        if s != 0:
            if last != 0 and s != last:
                flips += 1
            last = s
    return flips


def route_stats(rt, rows, events, vmin):
    mine = [r for r in rows if r["rt"] == rt]
    moving = [r for r in mine if r["spd"] >= vmin]
    evs = [e for e in events if e.get("rt") == str(rt)]
    end = next((e for e in evs if e.get("type") == "route_end"), None)
    start = next((e for e in evs if e.get("type") == "route_start"), None)
    out = {"rt": rt, "rows": len(mine)}
    if end:
        out["result"] = end.get("result", "?")
        out["frames"] = int(end.get("frames", 0))
        out["time_s"] = round(out["frames"] / 30.0, 1)
        odo = int(end.get("odo", 0))
        if start and "straight" in start:
            out["straight"] = int(start["straight"])
            out["path_ratio"] = round(odo / max(1, int(start["straight"])), 2)
    else:
        out["result"] = "open"
    out["v_mean"] = round(sum(r["spd"] for r in mine) / len(mine), 1) if mine else 0
    h = [deg(r["diff"]) for r in moving]
    x = [abs(r["off"]) for r in moving]
    out["head_rms"] = round(rms(h), 2)
    out["head_p95"] = round(pct(h, 0.95), 2)
    out["head_max"] = round(max(h), 1) if h else 0
    out["xtk_rms"] = round(rms(x), 0)
    out["xtk_max"] = max(x) if x else 0
    secs = max(1.0, len(mine)) / 30.0 if mine else 1.0
    # rows are every nav_log frames; recover the real step from the t column
    if len(mine) > 1:
        step = (mine[-1]["t"] - mine[0]["t"]) / max(1, len(mine) - 1)
        secs = len(mine) * step / 30.0
    out["flips_per_s"] = round(wheel_flips(mine) / secs, 2) if mine else 0
    wall = [r for r in mine if 0 <= r["clr"] <= 0]
    out["wall_frames_pct"] = round(100.0 * len(wall) / len(mine), 1) if mine else 0
    cnt = lambda t: sum(1 for e in evs if e.get("type") == t)
    out["contacts"] = cnt("contact")
    out["stuck"] = cnt("stuck")
    out["recover"] = cnt("recover")
    out["noprog"] = cnt("noprogress")
    return out


def analyse(path, vmin):
    rows, events = parse(path)
    rts = sorted({r["rt"] for r in rows if r["rt"] > 0} |
                 {int(e.get("rt", "0")) for e in events if e.get("rt", "0").isdigit() and int(e.get("rt", "0")) > 0})
    per = [route_stats(rt, rows, events, vmin) for rt in rts]
    fell = [p for p in per if p["result"] == "fell"]
    per_all = per
    per = [p for p in per if p["result"] != "fell"]	# a teleport that landed in a void says nothing about driving
    valid = {p["rt"] for p in per}
    tot = {"routes": len(per), "fell_excluded": len(fell)}
    if per:
        tot["arrived"] = sum(1 for p in per if p["result"] == "arrived")
        done = [p for p in per if p["result"] == "arrived"]
        tot["time_s_mean"] = round(sum(p["time_s"] for p in done) / len(done), 1) if done else None
        allr = [r for r in rows if r["rt"] in valid and r["spd"] >= vmin]
        tot["head_rms"] = round(rms([deg(r["diff"]) for r in allr]), 2)
        tot["xtk_rms"] = round(rms([abs(r["off"]) for r in allr]), 0)
        tot["xtk_max"] = max((abs(r["off"]) for r in allr), default=0)
        tot["flips_per_s"] = round(sum(p["flips_per_s"] for p in per) / len(per), 2)
        for k in ("contacts", "stuck", "recover", "noprog"):
            tot[k] = sum(p[k] for p in per)
        tot["v_mean"] = round(sum(p["v_mean"] for p in per) / len(per), 1)
        tot["wall_frames_pct"] = round(sum(p["wall_frames_pct"] for p in per) / len(per), 1)
    return per_all, tot


COLS_OUT = ["rt", "result", "time_s", "path_ratio", "v_mean", "head_rms", "head_p95", "head_max",
            "xtk_rms", "xtk_max", "flips_per_s", "wall_frames_pct", "contacts", "stuck", "recover", "noprog"]


def table(per, tot):
    print(" ".join(f"{c:>12}" for c in COLS_OUT))
    for p in per:
        print(" ".join(f"{str(p.get(c, '-')):>12}" for c in COLS_OUT))
    print("TOTAL", json.dumps(tot))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--vs", help="a second log to compare the totals against")
    ap.add_argument("--vmin", type=int, default=30, help="ignore rows slower than this (engine speed units)")
    ap.add_argument("--json", action="store_true")
    ap.add_argument("--quiet", action="store_true", help="only the combined line")
    a = ap.parse_args()

    if a.vs:
        _, t0 = analyse(a.logs[0], a.vmin)
        _, t1 = analyse(a.vs, a.vmin)
        keys = sorted(set(t0) | set(t1))
        print(f"{'metric':>16} {'before':>12} {'after':>12} {'delta':>12}")
        for k in keys:
            b, c = t0.get(k), t1.get(k)
            d = round(c - b, 2) if isinstance(b, (int, float)) and isinstance(c, (int, float)) else "-"
            print(f"{k:>16} {str(b):>12} {str(c):>12} {str(d):>12}")
        return 0

    allper = []
    for path in a.logs:
        per, tot = analyse(path, a.vmin)
        allper += per
        if a.json:
            print(json.dumps({"log": path, "routes": per, "total": tot}))
        elif not a.quiet:
            print(f"== {path}")
            table(per, tot)
    if len(a.logs) > 1 or a.quiet:
        v = [p for p in allper if p["result"] != "fell"]
        done = [p for p in v if p["result"] == "arrived"]
        n = max(1, len(v))
        comb = {
            "logs": len(a.logs), "routes": len(v), "fell_excluded": len(allper) - len(v),
            "arrived": len(done), "arrive_pct": round(100.0 * len(done) / n, 1),
            "time_s_mean_arrived": round(sum(p["time_s"] for p in done) / len(done), 1) if done else None,
            "head_rms_mean": round(sum(p["head_rms"] for p in v) / n, 2),
            "xtk_rms_mean": round(sum(p["xtk_rms"] for p in v) / n, 0),
            "xtk_max": max((p["xtk_max"] for p in v), default=0),
            "flips_per_s_mean": round(sum(p["flips_per_s"] for p in v) / n, 2),
            "v_mean": round(sum(p["v_mean"] for p in v) / n, 1),
            "wall_frames_pct_mean": round(sum(p["wall_frames_pct"] for p in v) / n, 1),
            "contacts_per_route": round(sum(p["contacts"] for p in v) / n, 2),
            "stuck_per_route": round(sum(p["stuck"] for p in v) / n, 2),
            "noprog_per_route": round(sum(p["noprog"] for p in v) / n, 2),
        }
        print("ALL", json.dumps(comb))
    return 0


if __name__ == "__main__":
    sys.exit(main())
