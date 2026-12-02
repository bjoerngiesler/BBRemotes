#!/usr/bin/env python3
"""Builds a D-O model folder from CAD STLs (the builder's own -- they stay out of this repository):

    python3 make_from_cad.py [--simplify] <folder with the STLs> <output folder, e.g. ~/Library/Application Support/Bavarian Builders/MonacoDeck/models/DO>

Needs numpy. The meshes stay at full CAD resolution (about 320,000 triangles for D-O; Monaco Deck draws up to
400,000); --simplify reduces them to about 120,000 for slow machines (needs fast-simplification:
pip install fast-simplification). Expects chassis.stl, tyre.stl (one tyre; mirrored for the other side), neck.stl, headbox.stl,
head.stl, antenna.stl in millimetres, z up, forward = -y, the droid's left = +x (as exported from the CAD).
Writes the meshes in the links' frames, the head cut into white body and green nose, and model.urdf.

Kinematics (ROS REP-103 in the URDF: x forward, y left, z up, metres, radians):
    base joints as in the mock model (base_x, base_y, base_yaw, base_roll, base_pitch = chassis / IMU)
    chassis          passive, between the wheels; its frame is the axle centre
    wheel_l, wheel_r relative to the chassis, about the axle
    neck             pivots about the axle (its lower horizontal axis, in the chassis centre); the shafts come
                     out on the left side
    headbox          pivots about the neck's upper horizontal axis; the second shaft makes a parallel linkage,
                     so the headbox stays parallel to the chassis: <mimic joint="neck" multiplier="-1"/>
    head_heading, head_roll, head_pitch   one 3 DOF rotation at a point on the headbox (heading, then roll,
                     then pitch -- the order the simulation uses)
"""
import os, struct, sys
import numpy as np

# ---- geometry of this CAD model (mm, CAD frame), measured from the meshes
CX = 55.55                       # chassis centre across (mirror plane for the tyre)
AXLE = (CX, -54.8, 0.0)          # wheel centre = neck's lower pivot
WHEEL_R = 115.5
NECK_UPPER = (CX, -54.8, 157.0)  # the neck's upper horizontal axis (headbox pivot)
HEAD_PIVOT = (CX, -57.1, 185.0)  # the head's 3 DOF rotation centre, in the servo stack
NOSE_Y = -160.0                  # head triangles forward of this (y below) are the green nose
# antenna.stl is the top left one of the three on the back plate; the top right one is its mirror image, the third
# sits at the bottom in the middle and points down as steeply as the top ones point up (mirrored about its base)
ANTENNA_LOW = (20.5, -76.3)      # the bottom one's base: this much further back (y) and lower (z) than the top ones

def load(path):
    d = np.fromfile(path, dtype=np.uint8)
    n = int(np.frombuffer(d[80:84].tobytes(), dtype="<u4")[0])
    rec = np.frombuffer(d[84:84 + n * 50].tobytes(), dtype=np.dtype([("n", "<3f4"), ("v", "<9f4"), ("a", "<u2")]))
    return rec["v"].reshape(-1, 3, 3).astype(np.float64)

def to_urdf(tris, origin):
    """CAD mm -> URDF m, relative to `origin` (a CAD point): x = -y, y = x, z = z."""
    o = np.array(origin)
    p = tris - o
    return np.stack([-p[..., 1], p[..., 0], p[..., 2]], axis=-1) / 1000.0

def weld(tris, tol=1e-6):
    """Triangle soup -> (points, faces), merging vertices closer than tol."""
    v = tris.reshape(-1, 3)
    _, first, inv = np.unique(np.round(v / tol).astype(np.int64), axis=0, return_index=True, return_inverse=True)
    return v[first], inv.reshape(-1, 3)

SIMPLIFY = False                 # --simplify

def simplify(tris, target):
    """Down to about `target` triangles by quadric edge collapse (fast-simplification), which keeps the surfaces
    smooth -- vertex clustering crumples them, and flat shading shows every crease. Falls back to clustering."""
    if not SIMPLIFY or len(tris) <= target: return tris
    try:
        import fast_simplification
    except ImportError:
        print("  (fast-simplification not installed: pip install fast-simplification -- using vertex clustering)")
        return cluster(tris, 0.0025)
    pts, faces = weld(tris)
    p2, f2 = fast_simplification.simplify(pts.astype(np.float32), faces.astype(np.int32), target_reduction=1 - target / len(faces))
    return p2.astype(np.float64)[f2]

def clip(tris, axis, value):
    """Splits triangles along the plane coordinate[axis] = value: returns (below, above), crossing triangles cut."""
    d = tris[..., axis] - value
    below, above = [tris[(d <= 0).all(axis=1)]], [tris[(d >= 0).all(axis=1)]]
    for t, dt in zip(tris[(d.min(axis=1) < 0) & (d.max(axis=1) > 0)], d[(d.min(axis=1) < 0) & (d.max(axis=1) > 0)]):
        # rotate so the lone vertex (on its own side) comes first
        lone = 0 if (dt[0] < 0) != (dt[1] < 0) and (dt[0] < 0) != (dt[2] < 0) else 1 if (dt[1] < 0) != (dt[0] < 0) else 2
        a, b, c = t[lone], t[(lone + 1) % 3], t[(lone + 2) % 3]
        da, db, dc = dt[lone], dt[(lone + 1) % 3], dt[(lone + 2) % 3]
        ab = a + (b - a) * (da / (da - db)); ac = a + (c - a) * (da / (da - dc))
        lone_side, other_side = (below, above) if da < 0 else (above, below)
        lone_side.append(np.array([[a, ab, ac]]))
        other_side.append(np.array([[ab, b, c], [ab, c, ac]]))
    return np.concatenate(below), np.concatenate(above)

def cluster(tris, cell):
    """Vertex clustering: snap vertices to a grid of `cell` metres, drop triangles that collapse."""
    v = tris.reshape(-1, 3)
    key = np.round(v / cell).astype(np.int64)
    _, inv = np.unique(key, axis=0, return_inverse=True)
    inv = inv.reshape(-1)
    # each cluster: the mean of its vertices
    cnt = np.bincount(inv)
    mean = np.stack([np.bincount(inv, weights=v[:, k]) / cnt for k in range(3)], axis=1)
    idx = inv.reshape(-1, 3)
    keep = (idx[:, 0] != idx[:, 1]) & (idx[:, 1] != idx[:, 2]) & (idx[:, 0] != idx[:, 2])
    idx = idx[keep]
    # drop duplicates (same three clusters)
    srt = np.sort(idx, axis=1)
    _, first = np.unique(srt, axis=0, return_index=True)
    idx = idx[np.sort(first)]
    return mean[idx]

def write_stl(path, tris):
    tris = tris.astype(np.float32)
    n = np.cross(tris[:, 1] - tris[:, 0], tris[:, 2] - tris[:, 0])
    l = np.linalg.norm(n, axis=1, keepdims=True)
    n = np.where(l > 0, n / np.maximum(l, 1e-12), 0).astype(np.float32)
    rec = np.zeros(len(tris), dtype=np.dtype([("n", "<3f4"), ("v", "<9f4"), ("a", "<u2")]))
    rec["n"] = n
    rec["v"] = tris.reshape(-1, 9)
    with open(path, "wb") as f:
        f.write(b"BBRemotes D-O model".ljust(80, b" "))
        f.write(struct.pack("<I", len(tris)))
        f.write(rec.tobytes())

def main():
    global SIMPLIFY
    args = sys.argv[1:]
    if args and args[0] == "--simplify": SIMPLIFY = True; args = args[1:]
    if len(args) != 2: sys.exit(__doc__)
    src, out = args[0], os.path.expanduser(args[1])
    os.makedirs(out, exist_ok=True)
    S = lambda n: load(os.path.join(src, n))
    meshes = {}
    chassis = S("chassis.stl")
    meshes["chassis"] = simplify(to_urdf(chassis, AXLE), 12000)
    tyre = S("tyre.stl")
    mirrored = tyre.copy(); mirrored[..., 0] = 2 * CX - mirrored[..., 0]
    meshes["tyre_r"] = simplify(to_urdf(tyre, AXLE), 9000)        # the CAD tyre is at -x: the droid's right
    meshes["tyre_l"] = simplify(to_urdf(mirrored, AXLE), 9000)
    meshes["neck"] = simplify(to_urdf(S("neck.stl"), AXLE), 12000)
    meshes["headbox"] = simplify(to_urdf(S("headbox.stl"), NECK_UPPER), 45000)
    nose, body = clip(S("head.stl"), 1, NOSE_Y)                    # the nose: forward of the plane y = NOSE_Y
    meshes["head_body"] = simplify(to_urdf(body, HEAD_PIVOT), 26000)
    meshes["head_nose"] = simplify(to_urdf(nose, HEAD_PIVOT), 4000)
    ant = S("antenna.stl")
    right = ant.copy(); right[..., 0] = 2 * CX - right[..., 0]
    low = ant.copy(); low[..., 0] += CX - (ant[..., 0].min() + ant[..., 0].max()) / 2
    v = ant.reshape(-1, 3)
    baseZ = v[v[:, 1] < v[:, 1].min() + 5, 2].mean()            # the base: its front end (forward = -y)
    low[..., 2] = 2 * baseZ - low[..., 2]                          # mirrored: points down, not up
    low[..., 1] += ANTENNA_LOW[0]; low[..., 2] += ANTENNA_LOW[1]
    meshes["antenna"] = simplify(to_urdf(np.concatenate([ant, right, low]), HEAD_PIVOT), 4500)
    total = 0
    for name, t in meshes.items():
        write_stl(os.path.join(out, name + ".stl"), t)
        total += len(t)
        print(f"{name}.stl: {len(t)} triangles")
    print(f"total {total} triangles")

    m = lambda p: tuple((np.array([-(p[1] - AXLE[1]), p[0] - AXLE[0], p[2] - AXLE[2]]) / 1000).round(5))
    upper = m(NECK_UPPER)
    hp = np.array([-(HEAD_PIVOT[1] - NECK_UPPER[1]), HEAD_PIVOT[0] - NECK_UPPER[0], HEAD_PIVOT[2] - NECK_UPPER[2]]) / 1000
    WHITE, GREEN, LIGHT, GREY, DARK = "0.94 0.94 0.92 1", "0.24 0.58 0.33 1", "0.82 0.84 0.86 1", "0.55 0.57 0.60 1", "0.22 0.23 0.25 1"
    names = {WHITE: "white", GREEN: "green", LIGHT: "light", GREY: "grey", DARK: "dark"}
    vis = lambda mesh, col: f'    <visual><geometry><mesh filename="{mesh}.stl"/></geometry><material name="{names[col]}"><color rgba="{col}"/></material></visual>\n'
    link = lambda name, v="": f'  <link name="{name}">\n{v}  </link>\n'
    def joint(name, t, parent, child, sources=(), xyz=(0, 0, 0), axis="0 0 1", limit=None, mimic=None):
        s = f'  <joint name="{name}" type="{t}">\n    <parent link="{parent}"/><child link="{child}"/>\n'
        s += f'    <origin xyz="{xyz[0]:.5f} {xyz[1]:.5f} {xyz[2]:.5f}" rpy="0 0 0"/>'
        if t != "fixed": s += f'<axis xyz="{axis}"/>'
        if limit: s += f'<limit lower="{limit[0]}" upper="{limit[1]}" effort="10" velocity="10"/>'
        if mimic: s += f'<mimic joint="{mimic[0]}" multiplier="{mimic[1]}" offset="0"/>'
        s += "\n" + "".join(f"    <bbr:source {x}/>\n" for x in sources)
        return s + "  </joint>\n"
    DEG = np.pi / 180
    u = ['<?xml version="1.0"?>\n<!-- D-O from CAD STLs, written by make_from_cad.py (BBRemotes apps/models/DO). Not for public repositories. -->\n'
         '<robot name="DO" xmlns:bbr="https://github.com/bjoerngiesler/BBRemotes">\n']
    for l in ("base_footprint", "base_x_link", "base_y_link", "yaw_link", "roll_link"): u.append(link(l))
    u.append(joint("base_x", "prismatic", "base_footprint", "base_x_link", ['telemetry="base.x"', 'odometry="x"'], axis="1 0 0", limit=(-1000, 1000)))
    u.append(joint("base_y", "prismatic", "base_x_link", "base_y_link", ['telemetry="base.y"', 'odometry="y"'], axis="0 1 0", limit=(-1000, 1000)))
    u.append(joint("base_yaw", "continuous", "base_y_link", "yaw_link", ['telemetry="base.yaw"', f'state="heading" scale="{-DEG:.8f}"']))
    u.append(joint("base_roll", "revolute", "yaw_link", "roll_link", ['telemetry="base.roll"', f'state="roll" scale="{DEG:.8f}"'],
                   xyz=(0, 0, WHEEL_R / 1000), axis="1 0 0", limit=(-0.5, 0.5)))
    u.append(link("chassis", vis("chassis", LIGHT)))
    u.append(joint("base_pitch", "revolute", "roll_link", "chassis", ['telemetry="body.pitch"', f'state="pitch" scale="{DEG:.8f}"'], axis="0 1 0", limit=(-1.5, 1.5)))
    for side in ("l", "r"):
        u.append(link(f"wheel_{side}", vis(f"tyre_{side}", WHITE)))
        u.append(joint(f"wheel_{side}", "continuous", "chassis", f"wheel_{side}",
                       [f'telemetry="drive.wheel{side.upper()}_ang"', f'integrate="state.speed" scale="{1000 / WHEEL_R:.5f}"'], axis="0 1 0"))
    u.append(link("neck", vis("neck", GREY)))
    u.append(joint("neck", "revolute", "chassis", "neck", ['telemetry="body.neck_rel"'], axis="0 1 0", limit=(-0.8, 0.8)))
    u.append(link("headbox", vis("headbox", LIGHT)))
    u.append(joint("headbox", "revolute", "neck", "headbox", xyz=upper, axis="0 1 0", limit=(-0.8, 0.8), mimic=("neck", -1)))
    u.append(link("head_heading_link") + link("head_roll_link"))
    u.append(joint("head_heading", "revolute", "headbox", "head_heading_link", ['telemetry="head.heading"'], xyz=tuple(hp), axis="0 0 1", limit=(-3.14, 3.14)))
    u.append(joint("head_roll", "revolute", "head_heading_link", "head_roll_link", ['telemetry="head.roll"'], axis="1 0 0", limit=(-0.8, 0.8)))
    u.append(link("head", vis("head_body", WHITE) + vis("head_nose", GREEN) + vis("antenna", DARK)))
    u.append(joint("head_pitch", "revolute", "head_roll_link", "head", ['telemetry="head.pitch"'], axis="0 1 0", limit=(-0.8, 0.8)))
    u.append("</robot>\n")
    with open(os.path.join(out, "model.urdf"), "w") as f: f.write("".join(u))
    print("model.urdf written to", out)

if __name__ == "__main__":
    main()
