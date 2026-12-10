"""JERICHO ped rig + clip tools for Blender (3.x - 5.x).  Shared code of build_rig.py,
import_clip.py and export_clip.py; also usable as an add-on-style script (Scripting tab ->
Open -> Run Script gives a JERICHO panel in the 3D view sidebar, N key).

What it knows (all read from the engine source, see docs/ANIM_CLIPS.md section 'Conventions'):
  * the 23-bone Tanner/Jericho ped skeleton and its bind positions;
  * the engine's bone maths (motion_c.c newRotateBones): per bone, rotation shorts
    (4096 = one turn) -> S = Rz(rz) * Ry(ry) * Rx(-rx); frame F_i = F_parent * S_i;
    the offset of a child is rotated by its parent's F; joint positions accumulate along
    the DRAW route (HIPS hangs off LOWERBACK, not ROOT - an engine quirk kept as is);
  * engine draw space is +Y down; Blender space is (x, z, -y) like the bake tools use.
Rotation of bone i therefore turns bone i's CHILDREN (and the mesh part bound to them).
"""
import json
import math
import os

# ---------------------------------------------------------------- constants
SCALE = 1.0 / 160.0   # Blender metres per engine unit: ~1.8 m tall (the bake tools' OBJ copy uses 1/1024)
FPS = 30

BONES = ["ROOT", "LOWERBACK", "JOINT_1", "NECK", "HEAD", "LSHOULDER", "LELBOW", "LHAND", "LFINGERS",
         "RSHOULDER", "RELBOW", "RHAND", "RFINGERS", "HIPS", "LHIP", "LKNEE", "LFOOT", "LTOE",
         "RHIP", "RKNEE", "RFOOT", "RTOE", "JOINT"]
# engine tree (Skel[].pParent): whose rotation frame orients this bone's offset
PARENT = [-1, 0, 1, 2, 3, 2, 5, 6, 7, 2, 9, 10, 11, 0, 13, 14, 15, 16, 13, 18, 19, 20, 1]
# draw route: whose JOINT POSITION this bone's offset is added to (only HIPS differs)
ROUTE = [-1, 0, 1, 2, 3, 2, 5, 6, 7, 2, 9, 10, 11, 1, 13, 14, 15, 16, 13, 18, 19, 20, 1]
# bind joint positions, motion block (+Y up) - skeleton.json "motion_raw"
BIND_RAW = [(0, 0, 0), (0, 11, 0), (0, 71, -8), (0, 84, -1), (0, 120, 3), (28, 64, -4), (77, 64, -11),
            (112, 64, 2), (140, 64, -4), (-28, 64, -8), (-77, 64, -11), (-112, 64, 2), (-140, 64, -4),
            (0, 0, 0), (14, -5, 2), (21, -75, 9), (28, -152, -17), (28, -166, 23), (-14, -5, 2),
            (-21, -75, 9), (-28, -152, -18), (-28, -166, 23), (0, -19, 16)]
BIND = [(x, -y, -z) for (x, y, z) in BIND_RAW]          # engine draw space (+Y down)
OFF = [(0, 0, 0)] + [tuple(BIND[i][k] - BIND[PARENT[i]][k] for k in range(3)) for i in range(1, 23)]

# mesh part -> limb binding (skeleton.json); the part is rigid on the limb's PARENT bone
BIND_PARTS = {
    "tanner": {'JOINT_1': 'TORSO', 'NECK': 'NECK', 'HEAD': 'HEAD', 'LELBOW': 'U_ARM_LEFT', 'LHAND': 'L_ARM_LEFT',
               'LFINGERS': 'HAND_LEFT', 'RELBOW': 'U_ARM_RIGHT', 'RHAND': 'L_ARM_RIGHT', 'RFINGERS': 'HAND_RIGHT',
               'LHIP': 'HIPS', 'LKNEE': 'THIGH_LEFT', 'LFOOT': 'CALF_LEFT', 'RKNEE': 'THIGH_RIGHT',
               'RFOOT': 'CALF_RIGHT', 'LTOE': 'FOOT_LEFT', 'RTOE': 'FOOT_RIGHT'},
    "jericho": {'JOINT_1': 'JERI_TORSO', 'HEAD': 'JERI_HEAD', 'LELBOW': 'JERI_U_ARM_LEFT', 'LHAND': 'JERI_L_ARM_LEFT',
                'RELBOW': 'JERI_U_ARM_RIGHT', 'RHAND': 'JERI_L_ARM_RIGHT', 'LHIP': 'HIPS', 'LKNEE': 'THIGH_LEFT',
                'LFOOT': 'CALF_LEFT', 'RKNEE': 'THIGH_RIGHT', 'RFOOT': 'CALF_RIGHT', 'LFINGERS': 'HAND_LEFT',
                'RFINGERS': 'HAND_RIGHT', 'LTOE': 'FOOT_LEFT', 'RTOE': 'FOOT_RIGHT'},
}


# ---------------------------------------------------------------- tiny matrix maths (lists)
def mmul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]


def mT(a):
    return [[a[j][i] for j in range(3)] for i in range(3)]


def mvec(a, v):
    return tuple(sum(a[i][k] * v[k] for k in range(3)) for i in range(3))


IDENT = [[1, 0, 0], [0, 1, 0], [0, 0, 1]]
# engine draw (x,y,z) -> blender (x, z, -y)
CMAT = [[1, 0, 0], [0, 0, 1], [0, -1, 0]]


def ang(v):
    return 2.0 * math.pi * v / 4096.0


def engine_S(rx, ry, rz):
    """RotMatrixZYX_gte(-rx, ry, rz): Rz * Ry * Rx, rx negated (newRotateBones)."""
    a, b, c = -ang(rx), ang(ry), ang(rz)
    ca, sa, cb, sb, cc, sc = math.cos(a), math.sin(a), math.cos(b), math.sin(b), math.cos(c), math.sin(c)
    rxm = [[1, 0, 0], [0, ca, -sa], [0, sa, ca]]
    rym = [[cb, 0, sb], [0, 1, 0], [-sb, 0, cb]]
    rzm = [[cc, -sc, 0], [sc, cc, 0], [0, 0, 1]]
    return mmul(rzm, mmul(rym, rxm))


def engine_angles(S, ref=None):
    """Inverse of engine_S -> (rx, ry, rz) in 4096 units, wrapped to the representative nearest `ref`."""
    s20 = max(-1.0, min(1.0, S[2][0]))
    b = math.asin(-s20)
    if abs(s20) < 0.999999:
        a = math.atan2(S[2][1], S[2][2])
        c = math.atan2(S[1][0], S[0][0])
    else:  # gimbal: put everything in c
        a = 0.0
        c = math.atan2(-S[0][1], S[1][1])
    out = []
    for k, rad in enumerate((-a, b, c)):
        v = rad * 4096.0 / (2.0 * math.pi)
        if ref is not None:
            v = ref[k] + ((v - ref[k] + 2048.0) % 4096.0) - 2048.0
        else:
            v = ((v + 2048.0) % 4096.0) - 2048.0
        out.append(int(round(v)))
    return tuple(out)


def forward_kinematics(rot, root=(0, 0, 0)):
    """rot: 23 x (rx,ry,rz) engine units. Returns (F, pos): per-bone frame F_i (3x3, engine draw
    space, includes bone i's own rotation) and joint position pos_i (engine draw space)."""
    F = [None] * 23
    pos = [None] * 23
    for i in range(23):
        S = engine_S(*rot[i])
        F[i] = S if PARENT[i] < 0 else mmul(F[PARENT[i]], S)
        if i == 0:
            pos[0] = (float(root[0]), -float(root[1]), float(root[2]))     # vJPos[ROOT] = (x, -y, z)
        else:
            o = mvec(F[PARENT[i]], OFF[i])
            r = pos[ROUTE[i]]
            pos[i] = (r[0] + o[0], r[1] + o[1], r[2] + o[2])
    return F, pos


REST_POS = forward_kinematics([(0, 0, 0)] * 23)[1]      # where the engine really draws each joint at rest


# ---------------------------------------------------------------- clip JSON
def read_clip(path):
    with open(path, "r") as f:
        c = json.load(f)
    scale = 4096.0 / 360.0 if c.get("units") == "deg" else 1.0
    names = c.get("bones") or BONES
    frames = []
    for fr in c["frames"]:
        rot = [(0, 0, 0)] * 23
        r = fr.get("rot")
        if isinstance(r, dict):
            rot = [tuple(r.get(n, (0, 0, 0))) for n in BONES]
        elif isinstance(r, list):
            rot = [tuple(v) if v is not None else (0, 0, 0) for v in r] + [(0, 0, 0)] * (23 - len(r))
        rot = [tuple(int(round(x * scale)) for x in v) for v in rot[:23]]
        root = fr.get("root") or [0, 0, 0]
        frames.append((tuple(root), rot))
    return {"name": c.get("name", os.path.splitext(os.path.basename(path))[0]), "fps": c.get("fps", 30),
            "frames": frames, "loop": c.get("loop", 0)}


def write_clip(path, name, frames, loop=0):
    with open(path, "w") as f:
        f.write('{\n "name": %s,\n "fps": 30,\n "units": "engine",\n "loop": %d,\n "bones": %s,\n "frames": [\n'
                % (json.dumps(name), loop, json.dumps(BONES)))
        for i, (root, rot) in enumerate(frames):
            f.write('  {"root": %s, "rot": %s}%s\n' % (json.dumps(list(root), separators=(",", ":")),
                    json.dumps([list(r) for r in rot], separators=(",", ":")), "," if i + 1 < len(frames) else ""))
        f.write(" ]\n}\n")


# ---------------------------------------------------------------- Blender side
try:
    import bpy
    import mathutils
    from mathutils import Matrix, Vector
    HAVE_BPY = True
except ImportError:  # plain python: only the maths above is available
    HAVE_BPY = False


def _bm3(m):
    return Matrix([list(r) for r in m])


def _to_list3(m):
    return [[m[i][j] for j in range(3)] for i in range(3)]


def build_armature(name="JERICHO_Ped"):
    """Create the 23-bone armature at the engine's effective rest pose. Bone hierarchy follows the
    DRAW route, so a bone's pose position always equals the engine's joint position."""
    arm = bpy.data.armatures.new(name)
    obj = bpy.data.objects.new(name, arm)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    obj.select_set(True)
    arm["jericho_scale"] = SCALE
    arm["jericho_note"] = "bones: ROOT..JOINT in engine order; see docs/ANIM_CLIPS.md"
    bpy.ops.object.mode_set(mode="EDIT")

    def bpos(i):
        e = REST_POS[i]
        v = mvec(CMAT, e)
        return Vector((v[0] * SCALE, v[1] * SCALE, v[2] * SCALE))

    children = {i: [] for i in range(23)}
    for i in range(1, 23):
        children[ROUTE[i]].append(i)

    # Tidy layout: heads are the engine joints (never moved). Each bone's tail sits exactly on its
    # MAIN child's head and that child is connected, so the chains read as one skeleton:
    #   ROOT>LOWERBACK>JOINT_1>NECK>HEAD, LSHOULDER>LELBOW>LHAND>LFINGERS, LHIP>LKNEE>LFOOT>LTOE (+ R).
    # Bones with several children (JOINT_1 -> shoulders, HIPS -> hips, LOWERBACK -> HIPS/JOINT) keep the
    # side branches as unconnected children, which is how the engine tree really is.
    MAIN = {"ROOT": "LOWERBACK", "LOWERBACK": "JOINT_1", "JOINT_1": "NECK", "NECK": "HEAD"}
    for s_ in ("L", "R"):
        for a_, b_ in (("SHOULDER", "ELBOW"), ("ELBOW", "HAND"), ("HAND", "FINGERS"),
                       ("HIP", "KNEE"), ("KNEE", "FOOT"), ("FOOT", "TOE")):
            MAIN[s_ + a_] = s_ + b_
    TIP = {"HEAD": 28, "LFINGERS": 14, "RFINGERS": 14, "LTOE": 10, "RTOE": 10, "JOINT": 7}   # leaf lengths, engine units
    ebs = []
    for i in range(23):
        eb = arm.edit_bones.new(BONES[i])
        eb.head = bpos(i)
        m = MAIN.get(BONES[i])
        if m is not None:
            eb.tail = bpos(BONES.index(m))
        elif BONES[i] == "HIPS":      # pelvis: short bar between the two hip sockets
            eb.tail = (bpos(BONES.index("LHIP")) + bpos(BONES.index("RHIP"))) * 0.5
        else:
            if ROUTE[i] >= 0 and (bpos(i) - bpos(ROUTE[i])).length > 1e-6:
                d = (bpos(i) - bpos(ROUTE[i])).normalized()
            else:
                d = Vector((0, 0, 1))
            eb.tail = bpos(i) + d * TIP.get(BONES[i], 8) * SCALE
        ebs.append(eb)

    # Hands: the engine's wrist and finger joints zigzag against the forearm (z 11 -> -2 -> 4), so a hand
    # bone tailed onto the finger joint looked crooked. Point HAND and FINGERS along the forearm instead;
    # the FINGERS head stays on its engine joint (just no longer connected), so poses are unchanged:
    # clips are engine rotations and every import/export goes through each bone's rest orientation.
    for s_ in ("L", "R"):
        el, ha, fi = (ebs[BONES.index(s_ + n_)] for n_ in ("ELBOW", "HAND", "FINGERS"))
        fdir = (ha.head - el.head).normalized()
        ha.tail = ha.head + fdir * (fi.head - ha.head).length
        fi.tail = fi.head + fdir * TIP[s_ + "FINGERS"] * SCALE

    # Same local-axis convention on every bone (so rotation values read alike on all of them and on
    # both rigs): +Y along the bone, +Z up for bones that run sideways/forward, +Z forward for
    # bones that run up or down (spine, legs, neck, head). Left/right bones therefore mirror.
    for eb in ebs:
        d = (eb.tail - eb.head).normalized()
        eb.align_roll(Vector((0, -1, 0)) if abs(d.z) > 0.7 else Vector((0, 0, 1)))
    for i in range(1, 23):
        ebs[i].parent = ebs[ROUTE[i]]
        ebs[i].use_connect = MAIN.get(BONES[ROUTE[i]]) == BONES[i] and not BONES[i].endswith("FINGERS")
    bpy.ops.object.mode_set(mode="OBJECT")
    for pb in obj.pose.bones:
        pb.rotation_mode = "QUATERNION"
    arm.display_type = "OCTAHEDRAL"
    obj.show_in_front = True
    return obj


def _rest_rot(obj):
    out = []
    for i in range(23):
        out.append(obj.data.bones[BONES[i]].matrix_local.to_3x3())
    return out


def _rest_full(obj):
    return [obj.data.bones[BONES[i]].matrix_local.copy() for i in range(23)]


def pose_from_frame(obj, root, rot, frame=None):
    """Pose the rig to one clip frame (engine rotations) and optionally key it at `frame`."""
    Frames, pos = forward_kinematics(rot, root)
    Qs = _rest_rot(obj)
    rest = _rest_full(obj)
    Cm = _bm3(CMAT)
    poses = [None] * 23
    for i in range(23):
        A = Cm @ _bm3(Frames[i]) @ Cm.transposed() @ Qs[i]
        t = mvec(CMAT, pos[i])
        M = A.to_4x4()
        M.translation = Vector((t[0] * SCALE, t[1] * SCALE, t[2] * SCALE))
        poses[i] = M
        pb = obj.pose.bones[BONES[i]]
        if ROUTE[i] < 0:
            basis = rest[i].inverted() @ M
        else:
            rel = rest[ROUTE[i]].inverted() @ rest[i]
            basis = rel.inverted() @ poses[ROUTE[i]].inverted() @ M
        loc, quat, _s = basis.decompose()
        pb.location = loc
        pb.rotation_quaternion = quat
        if frame is not None:
            pb.keyframe_insert("location", frame=frame)
            pb.keyframe_insert("rotation_quaternion", frame=frame)


def import_clip(obj, path):
    clip = read_clip(path)
    sc = bpy.context.scene
    sc.render.fps = FPS
    if obj.animation_data is None:
        obj.animation_data_create()
    act = bpy.data.actions.new(clip["name"])
    obj.animation_data.action = act
    n = len(clip["frames"])
    for f, (root, rot) in enumerate(clip["frames"]):
        pose_from_frame(obj, root, rot, frame=1 + f)
    sc.frame_start, sc.frame_end = 1, n
    sc.frame_set(1)
    act.use_fake_user = True
    act["jericho_loop"] = int(clip["loop"])
    return act


def export_clip(obj, path, name=None, frame_start=None, frame_end=None):
    sc = bpy.context.scene
    if sc.render.fps != FPS:
        print("[jericho] WARNING: scene fps is %d, clips are sampled at %d fps (resampled)" % (sc.render.fps, FPS))
    f0 = sc.frame_start if frame_start is None else frame_start
    f1 = sc.frame_end if frame_end is None else frame_end
    step = (sc.render.fps / sc.render.fps_base) / FPS
    count = int(round((f1 - f0) / step)) + 1
    Qs = _rest_rot(obj)
    Cm = _bm3(CMAT)
    frames = []
    prev = [None] * 23
    for k in range(count):
        fr = f0 + k * step
        sc.frame_set(int(math.floor(fr)), subframe=fr - math.floor(fr))
        dg = bpy.context.evaluated_depsgraph_get()
        oe = obj.evaluated_get(dg)
        Fs = []
        rot = []
        for i in range(23):
            M = oe.pose.bones[BONES[i]].matrix
            A = M.to_quaternion().to_matrix()
            F = Cm.transposed() @ A @ Qs[i].transposed() @ Cm
            Fs.append(_to_list3(F))
        for i in range(23):
            S = Fs[i] if PARENT[i] < 0 else mmul(mT(Fs[PARENT[i]]), Fs[i])
            r = engine_angles(S, prev[i])
            prev[i] = r
            rot.append(r)
        t = oe.pose.bones["ROOT"].matrix.translation
        e = mvec(mT(CMAT), (t[0] / SCALE, t[1] / SCALE, t[2] / SCALE))   # engine draw coords of ROOT
        root = (int(round(e[0])), int(round(-e[1])), int(round(e[2])))
        frames.append((root, rot))
    write_clip(path, name or (obj.animation_data.action.name if obj.animation_data and obj.animation_data.action else "clip"),
               frames, int(obj.animation_data.action.get("jericho_loop", 0)) if obj.animation_data and obj.animation_data.action else 0)
    return frames


# ---------------------------------------------------------------- optional skinned mesh
def _parse_obj(path):
    verts, uvs, parts, cur = [], [], {}, None
    with open(path, "r") as f:
        for line in f:
            t = line.split()
            if not t:
                continue
            if t[0] == "v":
                verts.append(tuple(float(x) for x in t[1:4]))
            elif t[0] == "vt":
                uvs.append((float(t[1]), float(t[2])))
            elif t[0] == "o":
                cur = t[1]
                parts.setdefault(cur, [])
            elif t[0] == "f" and cur is not None:
                face = []
                for tok in t[1:]:
                    p = tok.split("/")
                    vi = int(p[0])
                    ti = int(p[1]) if len(p) > 1 and p[1] else 0
                    face.append((vi - 1 if vi > 0 else len(verts) + vi, ti - 1 if ti > 0 else -1))
                parts[cur].append(face)
    return verts, uvs, parts


def add_mesh(rig, obj_path, variant, name):
    """Skin the bake tools' assembled model.obj onto the rig, one rigid vertex group per part."""
    verts, uvs, parts = _parse_obj(obj_path)
    table = BIND_PARTS[variant]
    k = 1024.0 * SCALE   # model.obj is in the bake tools' 1/1024 metre copy
    bv, bf, vgroup, uvl = [], [], [], []
    for limb, partname in table.items():
        if partname not in parts:
            continue
        li = BONES.index(limb)
        bone = BONES[PARENT[li]]                    # the part turns with the limb's parent bone
        pi = PARENT[li]
        d = mvec(CMAT, tuple(REST_POS[pi][a] - BIND[pi][a] for a in range(3)))   # engine rest quirk (legs)
        remap = {}
        for face in parts[partname]:
            idxs = []
            for vi, _ti in face:
                if vi not in remap:
                    remap[vi] = len(bv)
                    x, y, z = verts[vi]
                    bv.append((x * k + d[0] * SCALE, y * k + d[1] * SCALE, z * k + d[2] * SCALE))
                    vgroup.append(bone)
                idxs.append(remap[vi])
            bf.append(idxs)
            uvl.append([uvs[ti] if 0 <= ti < len(uvs) else (0.0, 0.0) for _vi, ti in face])
    me = bpy.data.meshes.new(name)
    me.from_pydata(bv, [], bf)
    me.update()
    uv = me.uv_layers.new(name="UVMap")
    li_ = 0
    for fi, poly in enumerate(me.polygons):
        for lo in range(poly.loop_start, poly.loop_start + poly.loop_total):
            uv.data[lo].uv = uvl[fi][lo - poly.loop_start]
    ob = bpy.data.objects.new(name, me)
    bpy.context.scene.collection.objects.link(ob)
    for b in BONES:
        ob.vertex_groups.new(name=b)
    for vi, b in enumerate(vgroup):
        ob.vertex_groups[b].add([vi], 1.0, "REPLACE")
    ob.parent = rig
    mod = ob.modifiers.new("Armature", "ARMATURE")
    mod.object = rig
    return ob


# ---------------------------------------------------------------- GUI (script-run) operators
def register_gui():
    from bpy_extras.io_utils import ImportHelper, ExportHelper

    class JER_OT_build(bpy.types.Operator):
        bl_idname = "jericho.build_rig"
        bl_label = "JERICHO: build ped rig"

        def execute(self, ctx):
            build_armature()
            return {"FINISHED"}

    class JER_OT_import(bpy.types.Operator, ImportHelper):
        bl_idname = "jericho.import_clip"
        bl_label = "JERICHO: import clip JSON"
        filename_ext = ".json"
        filter_glob: bpy.props.StringProperty(default="*.json", options={"HIDDEN"})

        def execute(self, ctx):
            ob = ctx.active_object
            if ob is None or ob.type != "ARMATURE":
                self.report({"ERROR"}, "select the JERICHO rig first")
                return {"CANCELLED"}
            import_clip(ob, self.filepath)
            return {"FINISHED"}

    class JER_OT_export(bpy.types.Operator, ExportHelper):
        bl_idname = "jericho.export_clip"
        bl_label = "JERICHO: export clip JSON"
        filename_ext = ".json"
        filter_glob: bpy.props.StringProperty(default="*.json", options={"HIDDEN"})

        def execute(self, ctx):
            ob = ctx.active_object
            if ob is None or ob.type != "ARMATURE":
                self.report({"ERROR"}, "select the JERICHO rig first")
                return {"CANCELLED"}
            fr = export_clip(ob, self.filepath, name=os.path.splitext(os.path.basename(self.filepath))[0])
            self.report({"INFO"}, "exported %d frames" % len(fr))
            return {"FINISHED"}

    class JER_OT_character(bpy.types.Operator):
        bl_idname = "jericho.show_character"
        bl_label = "Show character"
        name: bpy.props.StringProperty()

        def execute(self, ctx):
            for ob in bpy.data.objects:
                if ob.type == "MESH" and ob.parent is not None and ob.parent.type == "ARMATURE":
                    hide = ob.name != self.name
                    ob.hide_viewport = hide
                    ob.hide_render = hide
            return {"FINISHED"}

    class JER_PT_panel(bpy.types.Panel):
        bl_label = "JERICHO clips"
        bl_idname = "JER_PT_panel"
        bl_space_type = "VIEW_3D"
        bl_region_type = "UI"
        bl_category = "JERICHO"

        def draw(self, ctx):
            self.layout.operator("jericho.build_rig")
            self.layout.operator("jericho.import_clip")
            self.layout.operator("jericho.export_clip")
            box = self.layout.box()
            box.label(text="Preview mesh (same skeleton)")
            for ob in bpy.data.objects:
                if ob.type == "MESH" and ob.parent is not None and ob.parent.type == "ARMATURE":
                    box.operator("jericho.show_character", text=ob.name).name = ob.name

    global _GUI_CLASSES
    unregister_gui()
    _GUI_CLASSES = (JER_OT_build, JER_OT_import, JER_OT_export, JER_OT_character, JER_PT_panel)
    for c in _GUI_CLASSES:
        bpy.utils.register_class(c)


_GUI_CLASSES = ()


def unregister_gui():
    global _GUI_CLASSES
    for c in reversed(_GUI_CLASSES):
        try:
            bpy.utils.unregister_class(c)
        except Exception:
            pass
    _GUI_CLASSES = ()


def script_dir():
    try:
        return os.path.dirname(os.path.abspath(__file__))
    except NameError:
        return os.getcwd()
