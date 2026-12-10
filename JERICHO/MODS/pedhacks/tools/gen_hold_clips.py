"""Generate the placeholder holdtype clips (pistol_*, rifle_*) into anims/.

Arm poses are solved by FK in motion space (y up, +z forward, +x = the ped's left, T-pose bind),
using the engine rotation convention (solved in draw space) (Rz*Ry*Rx(-rx), 4096 = turn): each pose is "where the upper arm
and forearm point". Only the arm bones are written; every other bone is null (= stock rotation).
Replace the output with authored clips of the same names.  Run: python gen_hold_clips.py [anims-dir]
"""
import json, math, os, sys
import numpy as np
from scipy.optimize import minimize

BONES = ["ROOT","LOWERBACK","JOINT_1","NECK","HEAD","LSHOULDER","LELBOW","LHAND","LFINGERS","RSHOULDER",
         "RELBOW","RHAND","RFINGERS","HIPS","LHIP","LKNEE","LFOOT","LTOE","RHIP","RKNEE","RFOOT","RTOE","JOINT"]
BIND = {"LSHOULDER":(28,64,-4),"LELBOW":(77,64,-11),"LHAND":(112,64,2),
        "RSHOULDER":(-28,64,-8),"RELBOW":(-77,64,-11),"RHAND":(-112,64,2)}

DR = np.array([1.0, -1.0, -1.0])   # motion (y up, +z forward) -> engine draw space

def S(r):
    a, b, c = (2*math.pi*v/4096 for v in (-r[0], r[1], r[2]))
    rx = np.array([[1,0,0],[0,math.cos(a),-math.sin(a)],[0,math.sin(a),math.cos(a)]])
    ry = np.array([[math.cos(b),0,math.sin(b)],[0,1,0],[-math.sin(b),0,math.cos(b)]])
    rz = np.array([[math.cos(c),-math.sin(c),0],[math.sin(c),math.cos(c),0],[0,0,1]])
    return rz @ ry @ rx

def off(side, i):
    p, c = ("%sSHOULDER" % side, "%sELBOW" % side) if i == 0 else ("%sELBOW" % side, "%sHAND" % side)
    # rotations act in engine DRAW space (+Y down, z flipped vs the motion block the BIND table is in)
    return DR * (np.array(BIND[c], float) - np.array(BIND[p], float))

def unit(v):
    v = np.array(v, float); return v / np.linalg.norm(v)

def solve(side, u, f, start=None):
    """shoulder + elbow rotations (engine units) so the upper arm points along u and the forearm along f"""
    u, f = unit(DR * np.array(u, float)), unit(DR * np.array(f, float))
    o1, o2 = unit(off(side, 0)), unit(off(side, 1))
    best = None
    rng = np.random.default_rng(1)
    for k in range(40):
        x0 = rng.uniform(-900, 900, 6) if k else np.zeros(6)
        def cost(x):
            Ss = S(x[:3]); Se = S(x[3:])
            e1 = Ss @ o1 - u
            e2 = Ss @ Se @ o2 - f
            return 10*(e1 @ e1) + 10*(e2 @ e2) + 1e-8*float(x @ x)
        r = minimize(cost, x0, method="Nelder-Mead", options={"xatol":0.5,"fatol":1e-10,"maxiter":4000})
        if best is None or r.fun < best.fun: best = r
    x = [int(round(v)) for v in best.x]
    return x[:3], x[3:], best.fun

def pitch(v, deg):
    a = math.radians(deg); v = np.array(v, float)
    return (v[0], v[1]*math.cos(a) + v[2]*math.sin(a), -v[1]*math.sin(a) + v[2]*math.cos(a))

def frame(arms):
    rot = [None]*23
    for side, (u, f) in arms.items():
        sh, el, err = solve(side, u, f)
        assert err < 0.06, (side, u, f, err)
        rot[BONES.index(side+"SHOULDER")] = sh
        rot[BONES.index(side+"ELBOW")] = el
        rot[BONES.index(side+"HAND")] = [0,0,0]
        rot[BONES.index(side+"FINGERS")] = [0,0,0]
    return {"root": [0,0,0], "rot": rot}

def clip(name, frames):
    return {"name": name, "fps": 30, "loop": 0, "units": "engine",
            "source": "placeholder from gen_hold_clips.py (replace with an authored clip)", "frames": frames}

# (upper arm dir, forearm dir) in body space
PISTOL_CENTER = {"R": ((-0.10, 0.02, 1.0), (-0.04, 0.10, 1.0))}
PISTOL_IDLE   = {"R": ((-0.25, -0.90, 0.30), (-0.10, -0.45, 0.90))}
RIFLE_CENTER  = {"R": ((-0.30, -0.90, 0.15), (0.05, 0.30, 0.95)),
                 "L": ((0.30, -0.45, 0.85), (-0.10, 0.10, 1.0))}
RIFLE_IDLE    = {"R": ((-0.20, -0.95, 0.15), (0.35, -0.25, 0.90)),
                 "L": ((0.25, -0.60, 0.75), (-0.55, -0.15, 0.80))}
DUAL_CENTER   = {"R": ((-0.06, -0.04, 1.0), ( 0.04, 0.04, 1.0)),
                 "L": (( 0.06, -0.04, 1.0), (-0.04, 0.04, 1.0))}
DUAL_IDLE     = {"R": ((-0.16, -0.93, 0.32), ( 0.06, -0.38, 0.92)),
                 "L": (( 0.16, -0.93, 0.32), (-0.06, -0.38, 0.92))}

def pitched(arms, deg):
    return {s: (pitch(u, deg), pitch(f, deg)) for s, (u, f) in arms.items()}

def kick(arms, deg, dfore):
    return {s: (pitch(u, deg), pitch(f, deg + dfore)) for s, (u, f) in arms.items()}

def build():
    out = {}
    for hold, c, idle, up, kd, kf in (("pistol", PISTOL_CENTER, PISTOL_IDLE, 35, 8, 22),
                                       ("rifle", RIFLE_CENTER, RIFLE_IDLE, 30, 5, 8)):
        out[hold+"_idle"] = clip(hold+"_idle", [frame(idle)])
        out[hold+"_aim_center"] = clip(hold+"_aim_center", [frame(c)])
        out[hold+"_aim_up"] = clip(hold+"_aim_up", [frame(pitched(c, up))])
        out[hold+"_aim_down"] = clip(hold+"_aim_down", [frame(pitched(c, -up))])
        # fire kick: rest, snap up, settle, back (additive-style: delta from frame 0)
        out[hold+"_fire_kick"] = clip(hold+"_fire_kick", [frame(c), frame(kick(c, kd, kf)),
                                                          frame(kick(c, kd/2, kf/2)), frame(c)])
    out["dualwield_idle"] = clip("dualwield_idle", [frame(DUAL_IDLE)])
    out["dualwield_aim"] = clip("dualwield_aim", [frame(DUAL_CENTER)])
    return out

if __name__ == "__main__":
    d = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), "..", "anims")
    for name, c in build().items():
        with open(os.path.join(d, name + ".json"), "w") as fh:
            json.dump(c, fh, separators=(",", ":"))
        print("wrote", name)
