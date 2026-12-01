#!/usr/bin/env python3
"""Writes the mock D-O model: model.urdf and one STL per coloured part, in the link's own frame.

Solid shapes that look roughly like D-O -- no CAD geometry. To use real meshes, put STL files with the same
names (and the same frames, see below) into a copy of this folder in the app's model folder.

    python3 make_model.py        (in this folder)

Frames and joints follow ROS REP-103: x forward, y left, z up, metres and radians, positive angles
counter-clockwise about the axis. The simulator's telemetry channels use the same convention, so the
bbr:source bindings need no sign changes. Kinematic tree:

    base_footprint  (on the ground, where the droid started)
      base_x, base_y      prismatic   position over ground (odometry)
      base_yaw            continuous  heading
      base_roll           revolute    roll (D-O has none, but the IMU reports it)
      base_pitch          revolute    chassis pitch = IMU pitch, about the axle (at wheel radius height)
        chassis
          wheel_l, wheel_r   continuous  wheel angle relative to the chassis (what the encoders measure)
          neck               revolute    neck relative to the chassis, about the axle; shaft on the left side
            headbox          revolute    about the neck's upper axis; mimics -neck (parallel linkage: stays
                                         parallel to the chassis)
              head_heading, head_roll, head_pitch   revolute   the head: one 3 DOF rotation on the headbox
"""
import math, os, struct

R_WHEEL = 0.126         # m, as in the simulation
NECK_UPPER = 0.157      # m above the axle: the neck's upper horizontal axis, where the headbox pivots
NECK_SIDE = 0.075       # m to the left: where the neck's shaft comes out (beside the left wheel)
HEAD_PIVOT = 0.028      # m above the neck's upper axis: the head's 3 DOF rotation centre on the headbox

def write_stl(name, tris):
    with open(name, "wb") as f:
        f.write(b"BBRemotes mock D-O".ljust(80, b" "))
        f.write(struct.pack("<I", len(tris)))
        for a, b, c in tris:
            u = [b[i] - a[i] for i in range(3)]; v = [c[i] - a[i] for i in range(3)]
            n = [u[1]*v[2] - u[2]*v[1], u[2]*v[0] - u[0]*v[2], u[0]*v[1] - u[1]*v[0]]
            l = math.sqrt(sum(x*x for x in n)) or 1
            f.write(struct.pack("<3f", *[x / l for x in n]))
            for p in (a, b, c): f.write(struct.pack("<3f", *p))
            f.write(b"\0\0")

def box(x0, x1, y0, y1, z0, z1):
    p = lambda i: (x1 if i & 1 else x0, y1 if i & 2 else y0, z1 if i & 4 else z0)
    faces = [(0,2,3,1), (4,5,7,6), (0,1,5,4), (2,6,7,3), (0,4,6,2), (1,3,7,5)]   # outward winding
    tris = []
    for a, b, c, d in faces:
        tris += [(p(a), p(b), p(c)), (p(a), p(c), p(d))]
    return tris

def cylinder_y(r, y0, y1, n=48, caps=True, a0=0.0, a1=2*math.pi):
    """Cylinder about the y axis (the wheel axis), from y0 to y1."""
    pt = lambda a, y: (r * math.cos(a), y, r * math.sin(a))
    tris = []
    for i in range(n):
        a, b = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
        tris += [(pt(a, y0), pt(b, y0), pt(b, y1)), (pt(a, y0), pt(b, y1), pt(a, y1))]
        if caps:
            tris += [((0, y0, 0), pt(b, y0), pt(a, y0)), ((0, y1, 0), pt(a, y1), pt(b, y1))]
    return tris

def disc_y(r0, r1, y, a0, a1, n=8, rings=3, facing=1):
    """A flat ring sector in the plane y (radii r0..r1, angles a0..a1), split into small triangles (the renderer
    sorts whole triangles by depth: big ones next to other surfaces get drawn in the wrong order).
    facing: +1 = normal towards +y."""
    pt = lambda r, a: (r * math.cos(a), y, r * math.sin(a))
    tris = []
    for k in range(rings):
        ra, rb = r0 + (r1 - r0) * k / rings, r0 + (r1 - r0) * (k + 1) / rings
        for i in range(n):
            a, b = a0 + (a1 - a0) * i / n, a0 + (a1 - a0) * (i + 1) / n
            t = [(pt(ra, a), pt(rb, a), pt(rb, b)), (pt(ra, a), pt(rb, b), pt(ra, b))]
            tris += t if facing < 0 else [(x, z, y_) for x, y_, z in t]
    return tris

def disc_segment_y(r, y, a0, a1, n=10):
    pt = lambda a: (r * math.cos(a), y, r * math.sin(a))
    return [((0, y, 0), pt(a0 + (a1 - a0) * i / n), pt(a0 + (a1 - a0) * (i + 1) / n)) for i in range(n)]

def dome(rx, h, na=40, nb=10):
    """Half ellipsoid on z = 0, radius rx, height h, with a bottom."""
    pt = lambda e, a: (rx * math.cos(e) * math.cos(a), rx * math.cos(e) * math.sin(a), h * math.sin(e))
    tris = []
    for j in range(nb):
        e0, e1 = (math.pi / 2) * j / nb, (math.pi / 2) * (j + 1) / nb
        for i in range(na):
            a0, a1 = 2 * math.pi * i / na, 2 * math.pi * (i + 1) / na
            tris += [(pt(e0, a0), pt(e0, a1), pt(e1, a1)), (pt(e0, a0), pt(e1, a1), pt(e1, a0))]
    for i in range(na):
        a0, a1 = 2 * math.pi * i / na, 2 * math.pi * (i + 1) / na
        tris.append(((0, 0, 0), pt(0, a1), pt(0, a0)))
    return tris

def cone_x(r0, r1, x0, x1, zc=0.0, n=40, cap0=True, cap1=True, slices=1):
    """Truncated cone along x (the droid's forward axis): radius r0 at x0, r1 at x1, axis at height zc; `slices`
    rings along x keep the triangles small."""
    pt = lambda x, r, a: (x, r * math.cos(a), zc + r * math.sin(a))
    tris = []
    for k in range(slices):
        xa, xb = x0 + (x1 - x0) * k / slices, x0 + (x1 - x0) * (k + 1) / slices
        ra, rb = r0 + (r1 - r0) * k / slices, r0 + (r1 - r0) * (k + 1) / slices
        for i in range(n):
            a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
            tris += [(pt(xa, ra, a), pt(xb, rb, a), pt(xb, rb, b)), (pt(xa, ra, a), pt(xb, rb, b), pt(xa, ra, b))]
    for i in range(n):
        a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        if cap0: tris.append(((x0, 0, zc), pt(x0, r0, b), pt(x0, r0, a)))
        if cap1: tris.append(((x1, 0, zc), pt(x1, r1, a), pt(x1, r1, b)))
    return tris

def rod(p0, p1, w=0.003):
    """A thin square rod from p0 to p1 (antennas)."""
    d = [p1[i] - p0[i] for i in range(3)]
    l = math.sqrt(sum(x * x for x in d)) or 1
    d = [x / l for x in d]
    u = [0, 1, 0] if abs(d[1]) < 0.9 else [1, 0, 0]
    a = [d[1]*u[2] - d[2]*u[1], d[2]*u[0] - d[0]*u[2], d[0]*u[1] - d[1]*u[0]]
    la = math.sqrt(sum(x * x for x in a)); a = [x / la * w for x in a]
    b = [d[1]*a[2] - d[2]*a[1], d[2]*a[0] - d[0]*a[2], d[0]*a[1] - d[1]*a[0]]
    lb = math.sqrt(sum(x * x for x in b)) or 1; b = [x / lb * w for x in b]
    corner = lambda p, i: tuple(p[k] + (a[k] if i & 1 else -a[k]) + (b[k] if i & 2 else -b[k]) for k in range(3))
    c0 = [corner(p0, i) for i in range(4)]; c1 = [corner(p1, i) for i in range(4)]
    tris = []
    for i, j in ((0, 1), (1, 3), (3, 2), (2, 0)):
        tris += [(c0[i], c0[j], c1[j]), (c0[i], c1[j], c1[i])]
    return tris

def ring_z(r, z0, z1, n=40):
    pt = lambda a, z: (r * math.cos(a), r * math.sin(a), z)
    tris = []
    for i in range(n):
        a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        tris += [(pt(a, z0), pt(b, z0), pt(b, z1)), (pt(a, z0), pt(b, z1), pt(a, z1))]
    return tris

# ---- meshes (left wheel; the right one is the same mesh turned about z by 180 degrees in the URDF)
# wheel half: rim and inner face white; the outer face in sectors -- four green ones (marks) between white ones
Q = math.pi / 2
marks = [(a, a + 0.75) for a in (0, Q, 2 * Q, 3 * Q)]
whites = [(a + 0.75, a + Q) for a in (0, Q, 2 * Q, 3 * Q)]
write_stl("wheel.stl", cylinder_y(0.118, 0.004, 0.050, caps=False) + disc_y(0.0, 0.118, 0.004, 0, 2 * math.pi, n=48, facing=-1) +
          sum((disc_y(0.0, 0.118, 0.050, a, b, n=4) for a, b in whites), []) + disc_y(0.110, 0.118, 0.050, 0, 2 * math.pi, n=48, rings=1))
write_stl("wheel_marks.stl", sum((disc_y(0.0, 0.110, 0.050, a, b, n=6) for a, b in marks), []))
write_stl("tyre.stl", cylinder_y(R_WHEEL, 0.033, 0.067, caps=False))
write_stl("chassis.stl", box(-0.035, 0.035, -0.03, 0.03, -0.095, 0.01))
# neck: a stub along the axle from the chassis centre out to the left, the shaft up on the left side, and the upper
# joint housing (the neck pivots about the axle; the headbox about the upper axis)
write_stl("neck.stl", box(-0.012, 0.012, 0.0, NECK_SIDE + 0.012, -0.012, 0.012) +
                      box(-0.008, 0.008, NECK_SIDE - 0.008, NECK_SIDE + 0.008, 0.0, NECK_UPPER) +
                      box(-0.014, 0.014, NECK_SIDE - 0.012, NECK_SIDE + 0.014, NECK_UPPER - 0.014, NECK_UPPER + 0.014))
# headbox: a bar across, from the neck's upper joint on the left over to the right, carrying the head (in the
# headbox frame: origin on the neck's upper axis)
write_stl("headbox.stl", box(-0.045, 0.035, -0.065, NECK_SIDE - 0.014, -0.012, 0.016))
# D-O's head: a cone lying forward (wide end at the back, where the neck holds it; the eye in the narrow front end),
# a green stripe around it, a dark ring with the black eye at the front, three antennas out of the rear plate
HZ = 0.065                                       # cone axis above the head pivot
X0, X1, R0, R1 = -0.075, 0.110, 0.072, 0.034                   # the cone: back and front end, their radii
r_at = lambda x: R0 + (R1 - R0) * (x - X0) / (X1 - X0)          # its radius along x
S0, S1 = -0.005, 0.020                                          # the stripe
write_stl("head_shell.stl", cone_x(R0, r_at(S0), X0, S0, HZ, cap1=False, slices=4) +
                            cone_x(r_at(S1), R1, S1, X1, HZ, cap0=False, cap1=False, slices=6))
write_stl("head_stripe.stl", cone_x(r_at(S0), r_at(S1), S0, S1, HZ, cap0=False, cap1=False, slices=2))
write_stl("head_ring.stl", cone_x(R1, R1 - 0.003, X1, X1 + 0.010, HZ, cap0=False, cap1=False))
write_stl("head_eye.stl", cone_x(R1 - 0.003, R1 - 0.003, X1 + 0.010, X1 + 0.0101, HZ, cap0=False))
# antennas: a triangle on the rear plate (two on top, the tip at the bottom), pointing back and up
def antenna(y, z, length):
    p0 = (X0 + 0.002, y, HZ + z)
    d = (-0.80, 0.25 * y / 0.022 if y else 0.0, 0.55)
    n = math.sqrt(sum(c * c for c in d))
    return rod((X0 - 0.004, y, HZ + z), tuple(p0[i] + d[i] / n * length for i in range(3)), w=0.0025)
write_stl("head_antenna.stl", antenna(0.022, 0.032, 0.095) + antenna(-0.022, 0.032, 0.095) + antenna(0.0, -0.010, 0.075))
for old in ("head_dome.stl", "head_band.stl"):
    if os.path.exists(old): os.remove(old)

# ---- URDF
CREAM, ACCENT, DARK, GREY, BLACK = "0.95 0.94 0.91 1", "0.20 0.62 0.33 1", "0.19 0.21 0.23 1", "0.55 0.57 0.60 1", "0.06 0.06 0.07 1"
COLOR_NAMES = {CREAM: "white", ACCENT: "green", DARK: "tyre", GREY: "grey", BLACK: "black"}

def visual(mesh, color, xyz="0 0 0", rpy="0 0 0"):
    return f'''    <visual><origin xyz="{xyz}" rpy="{rpy}"/><geometry><mesh filename="{mesh}"/></geometry>
      <material name="{COLOR_NAMES[color]}"><color rgba="{color}"/></material></visual>\n'''

def link(name, visuals="", inertial=None):
    s = f'  <link name="{name}">\n' + visuals
    if inertial:
        m, xyz, ixx, iyy, izz = inertial
        s += f'    <inertial><origin xyz="{xyz}"/><mass value="{m}"/><inertia ixx="{ixx}" iyy="{iyy}" izz="{izz}" ixy="0" ixz="0" iyz="0"/></inertial>\n'
    return s + "  </link>\n"

def joint(name, jtype, parent, child, sources, xyz="0 0 0", axis="0 0 1", limit=None, mimic=None):
    s = f'  <joint name="{name}" type="{jtype}">\n    <parent link="{parent}"/><child link="{child}"/>\n    <origin xyz="{xyz}" rpy="0 0 0"/>'
    if jtype != "fixed": s += f'<axis xyz="{axis}"/>'
    if limit: s += f'<limit lower="{limit[0]}" upper="{limit[1]}" effort="10" velocity="10"/>'
    if mimic: s += f'<mimic joint="{mimic[0]}" multiplier="{mimic[1]}" offset="0"/>'
    s += "\n" + "".join(f"    <bbr:source {src}/>\n" for src in sources)
    return s + "  </joint>\n"

DEG = math.pi / 180
urdf = '''<?xml version="1.0"?>
<!-- Mock D-O for the BBRemotes Transmitter and Simulator: solid shapes, no CAD geometry. Written by make_model.py.
     bbr:source says where a joint's value comes from, tried in order until one has data:
       telemetry="<group>.<channel>"      an extended telemetry channel
       state="speed|pitch|roll|heading"   base telemetry (the state packet; degrees and m/s as sent)
       integrate="state.speed"            the integral of a source over time
       odometry="x|y"                     position from speed over ground and base_yaw
     scale and offset map the source's value to the joint (value * scale + offset). -->
<robot name="DO" xmlns:bbr="https://github.com/bjoerngiesler/BBRemotes">
'''
urdf += link("base_footprint")
urdf += link("base_x_link") + link("base_y_link") + link("yaw_link") + link("roll_link")
urdf += joint("base_x", "prismatic", "base_footprint", "base_x_link", ['telemetry="base.x"', 'odometry="x"'], axis="1 0 0", limit=(-1000, 1000))
urdf += joint("base_y", "prismatic", "base_x_link", "base_y_link", ['telemetry="base.y"', 'odometry="y"'], axis="0 1 0", limit=(-1000, 1000))
urdf += joint("base_yaw", "continuous", "base_y_link", "yaw_link", ['telemetry="base.yaw"', f'state="heading" scale="{-DEG:.8f}"'])
urdf += joint("base_roll", "revolute", "yaw_link", "roll_link", ['telemetry="base.roll"', f'state="roll" scale="{DEG:.8f}"'],
              xyz=f"0 0 {R_WHEEL}", axis="1 0 0", limit=(-0.5, 0.5))
urdf += link("chassis", visual("chassis.stl", GREY), inertial=(3.9, "0 0 -0.057", 0.012, 0.012, 0.012))
urdf += joint("base_pitch", "revolute", "roll_link", "chassis", ['telemetry="body.pitch"', f'state="pitch" scale="{DEG:.8f}"'],
              axis="0 1 0", limit=(-1.5, 1.5))
for side, y, rpy in (("l", 1, "0 0 0"), ("r", -1, f"0 0 {math.pi:.6f}")):
    name = f"wheel_{side}"
    vis = visual("wheel.stl", CREAM, rpy=rpy) + visual("wheel_marks.stl", ACCENT, rpy=rpy) + visual("tyre.stl", DARK, rpy=rpy)
    urdf += link(name, vis, inertial=(0.225, f"0 {0.03 * y} 0", 0.0018, 0.0036, 0.0018))
    urdf += joint(name, "continuous", "chassis", name, [f'telemetry="drive.wheel{side.upper()}_ang"', f'integrate="state.speed" scale="{1 / R_WHEEL:.5f}"'],
                  axis="0 1 0")
urdf += link("neck", visual("neck.stl", GREY))
urdf += joint("neck", "revolute", "chassis", "neck", ['telemetry="body.neck_rel"'], axis="0 1 0", limit=(-0.8, 0.8))
# the second shaft makes a parallel linkage: the headbox stays parallel to the chassis
urdf += link("headbox", visual("headbox.stl", GREY))
urdf += joint("headbox", "revolute", "neck", "headbox", [], xyz=f"0 0 {NECK_UPPER}", axis="0 1 0", limit=(-0.8, 0.8), mimic=("neck", -1))
urdf += link("head_heading_link") + link("head_roll_link")
urdf += joint("head_heading", "revolute", "headbox", "head_heading_link", ['telemetry="head.heading"'], xyz=f"0 0 {HEAD_PIVOT}", axis="0 0 1", limit=(-3.14, 3.14))
urdf += joint("head_roll", "revolute", "head_heading_link", "head_roll_link", ['telemetry="head.roll"'], axis="1 0 0", limit=(-0.8, 0.8))
head = (visual("head_shell.stl", CREAM) + visual("head_stripe.stl", ACCENT) + visual("head_ring.stl", DARK) +
        visual("head_eye.stl", BLACK) + visual("head_antenna.stl", DARK))
urdf += link("head", head, inertial=(1.2, "0 0 0.03", 0.004, 0.004, 0.004))
urdf += joint("head_pitch", "revolute", "head_roll_link", "head", ['telemetry="head.pitch"'], axis="0 1 0", limit=(-0.8, 0.8))
urdf += "</robot>\n"
with open("model.urdf", "w") as f: f.write(urdf)
print("model.urdf and", len([n for n in os.listdir(".") if n.endswith(".stl")]), "STL files written")
