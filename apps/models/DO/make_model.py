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
          neck               revolute    neck relative to the chassis
            head_heading, head_roll, head_pitch   revolute   the head servos
"""
import math, os, struct

R_WHEEL = 0.126         # m, as in the simulation
HEAD_PIVOT = 0.215      # m above the axle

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

def ring_z(r, z0, z1, n=40):
    pt = lambda a, z: (r * math.cos(a), r * math.sin(a), z)
    tris = []
    for i in range(n):
        a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        tris += [(pt(a, z0), pt(b, z0), pt(b, z1)), (pt(a, z0), pt(b, z1), pt(a, z1))]
    return tris

# ---- meshes (left wheel; the right one is the same mesh turned about z by 180 degrees in the URDF)
write_stl("wheel.stl", cylinder_y(0.118, 0.004, 0.050))
write_stl("wheel_marks.stl", disc_segment_y(0.105, 0.0515, 0, 0.9) + disc_segment_y(0.105, 0.0515, math.pi, math.pi + 0.9))
write_stl("tyre.stl", cylinder_y(R_WHEEL, 0.033, 0.067, caps=False))
write_stl("chassis.stl", box(-0.035, 0.035, -0.03, 0.03, -0.095, 0.01))
write_stl("neck.stl", box(-0.012, 0.012, -0.012, 0.012, 0.03, HEAD_PIVOT - 0.01))
write_stl("head_dome.stl", dome(0.085, 0.075))
write_stl("head_band.stl", ring_z(0.0855, 0.004, 0.018))
write_stl("head_eye.stl", box(0.060, 0.084, -0.016, 0.016, 0.022, 0.050))
write_stl("head_antenna.stl", box(-0.030, -0.026, -0.002, 0.002, 0.065, 0.135))

# ---- URDF
CREAM, ORANGE, DARK, GREY, BLACK = "0.90 0.88 0.83 1", "0.93 0.50 0.18 1", "0.19 0.21 0.23 1", "0.55 0.57 0.60 1", "0.06 0.06 0.07 1"
COLOR_NAMES = {CREAM: "cream", ORANGE: "orange", DARK: "tyre", GREY: "grey", BLACK: "black"}

def visual(mesh, color, xyz="0 0 0", rpy="0 0 0"):
    return f'''    <visual><origin xyz="{xyz}" rpy="{rpy}"/><geometry><mesh filename="{mesh}"/></geometry>
      <material name="{COLOR_NAMES[color]}"><color rgba="{color}"/></material></visual>\n'''

def link(name, visuals="", inertial=None):
    s = f'  <link name="{name}">\n' + visuals
    if inertial:
        m, xyz, ixx, iyy, izz = inertial
        s += f'    <inertial><origin xyz="{xyz}"/><mass value="{m}"/><inertia ixx="{ixx}" iyy="{iyy}" izz="{izz}" ixy="0" ixz="0" iyz="0"/></inertial>\n'
    return s + "  </link>\n"

def joint(name, jtype, parent, child, sources, xyz="0 0 0", axis="0 0 1", limit=None):
    s = f'  <joint name="{name}" type="{jtype}">\n    <parent link="{parent}"/><child link="{child}"/>\n    <origin xyz="{xyz}" rpy="0 0 0"/>'
    if jtype != "fixed": s += f'<axis xyz="{axis}"/>'
    if limit: s += f'<limit lower="{limit[0]}" upper="{limit[1]}" effort="10" velocity="10"/>'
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
    vis = visual("wheel.stl", CREAM, rpy=rpy) + visual("wheel_marks.stl", ORANGE, rpy=rpy) + visual("tyre.stl", DARK, rpy=rpy)
    urdf += link(name, vis, inertial=(0.225, f"0 {0.03 * y} 0", 0.0018, 0.0036, 0.0018))
    urdf += joint(name, "continuous", "chassis", name, [f'telemetry="drive.wheel{side.upper()}_ang"', f'integrate="state.speed" scale="{1 / R_WHEEL:.5f}"'],
                  axis="0 1 0")
urdf += link("neck", visual("neck.stl", GREY))
urdf += joint("neck", "revolute", "chassis", "neck", ['telemetry="body.neck_rel"'], axis="0 1 0", limit=(-0.8, 0.8))
urdf += link("head_heading_link") + link("head_roll_link")
urdf += joint("head_heading", "revolute", "neck", "head_heading_link", ['telemetry="head.heading"'], xyz=f"0 0 {HEAD_PIVOT}", axis="0 0 1", limit=(-3.14, 3.14))
urdf += joint("head_roll", "revolute", "head_heading_link", "head_roll_link", ['telemetry="head.roll"'], axis="1 0 0", limit=(-0.8, 0.8))
head = visual("head_dome.stl", CREAM) + visual("head_band.stl", ORANGE) + visual("head_eye.stl", BLACK) + visual("head_antenna.stl", GREY)
urdf += link("head", head, inertial=(1.2, "0 0 0.03", 0.004, 0.004, 0.004))
urdf += joint("head_pitch", "revolute", "head_roll_link", "head", ['telemetry="head.pitch"'], axis="0 1 0", limit=(-0.8, 0.8))
urdf += "</robot>\n"
with open("model.urdf", "w") as f: f.write(urdf)
print("model.urdf and", len([n for n in os.listdir(".") if n.endswith(".stl")]), "STL files written")
