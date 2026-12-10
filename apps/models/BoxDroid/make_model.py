#!/usr/bin/env python3
"""Writes the BoxDroid model (BBDroids BoxDroid): model.urdf and its STLs. A cube with rounded edges and corners,
a square panel in a second colour on each face -- all six faces alike, so the cube looks the same after any
quarter turn: the simulator shows its orientation reduced by the cube's symmetry (pose.* channels, below), which
keeps roll and pitch within +-55 degrees, clear of the Euler angles' singularity at roll +-90 degrees.

    python3 make_model.py        (in this folder)

Links, their meshes (each in the link's frame; REP-103: x forward, y left, z up, metres) and joints:
    yaw_link      --          base_x, base_y: the cube's centre over ground (base.x, base.y; odometry without
                              them); base_yaw: about z, from pose.yaw (the gyro heading without it)
    lift_link     --          base_z: prismatic along z, the centre's height above edge/2 (pose.z: 0 lying on a
                              face, ~0.11 m on an edge, ~0.16 m on a corner)
    roll_link     --          base_roll: about x through the centre (pose.roll)
    box           shell.stl   base_pitch: about y through the centre (pose.pitch); R = Rz(yaw) Rx(roll) Ry(pitch)
                  (dark grey),
                  panels.stl
                  (orange)
The flywheels aren't shown: they would jump with the symmetry reduction.
Materials: shell, panel (colors.txt can recolour them by name).
Size: the simulation's default (edge 0.55 m, edge radius 71.5 mm); the model doesn't follow the physics
parameters -- run this with other values (EDGE, RADIUS below) for a differently sized droid.
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import write_stl, urdf_header, materials, visual, link, joint, DEG

EDGE = 0.55                # m: edge length
RADIUS = 0.0715            # m: radius of the rounded edges and corners
PANEL = 0.30               # m: the panel's side on each face (within the flat part, EDGE - 2 RADIUS = 0.407)
ARC = 5                    # segments per quarter round

def face_coords():
    """Grid coordinates along one face's axis, -h..h: the flat part split at the panel's edges, the rounded
    band in ARC steps (by angle, mapped to the cube's surface: tan)"""
    h, c, p = EDGE / 2, EDGE / 2 - RADIUS, PANEL / 2
    flat = [-c, -p - (c - p) / 2, -p, -p / 2, 0, p / 2, p, p + (c - p) / 2, c]
    band = [c + RADIUS * math.tan(math.pi / 4 * i / ARC) for i in range(1, ARC + 1)]   # up to h at 45 degrees
    return [-x for x in reversed(band)] + flat + band

def rounded_cube():
    """The rounded cube's surface, as (shell, panels): every face of a cube with half edge h gridded, each point P
    moved onto the Minkowski sum of the inner cube (half edge c) and a sphere of radius r: C = clamp(P, -c, c),
    P' = C + r (P - C) / |P - C|"""
    h, c, r, p = EDGE / 2, EDGE / 2 - RADIUS, RADIUS, PANEL / 2
    g = face_coords()
    def surf(q):
        cc = [max(-c, min(c, x)) for x in q]
        d = [q[i] - cc[i] for i in range(3)]
        n = math.sqrt(sum(x * x for x in d))
        return tuple(cc[i] + r * d[i] / n for i in range(3))
    shell, panels = [], []
    for axis in range(3):
        for sign in (-1, 1):
            u, v = (axis + 1) % 3, (axis + 2) % 3
            if sign < 0: u, v = v, u          # keep the faces pointing outwards
            for i in range(len(g) - 1):
                for j in range(len(g) - 1):
                    def pt(a, b):
                        q = [0.0, 0.0, 0.0]
                        q[axis] = sign * h; q[u] = g[a]; q[v] = g[b]
                        return surf(q)
                    a, b, cc, d = pt(i, j), pt(i + 1, j), pt(i + 1, j + 1), pt(i, j + 1)
                    mid_u, mid_v = (g[i] + g[i + 1]) / 2, (g[j] + g[j + 1]) / 2
                    dest = panels if abs(mid_u) < p and abs(mid_v) < p else shell
                    dest.extend([(a, b, cc), (a, cc, d)])
    return shell, panels

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    W = lambda name, tris: write_stl(os.path.join(here, name + ".stl"), tris, "BBRemotes BoxDroid")
    shell, panels = rounded_cube()
    W("shell", shell)
    W("panels", panels)

    colours = {"shell": "0.20 0.22 0.25 1", "panel": "0.90 0.45 0.12 1"}
    h = EDGE / 2
    u = urdf_header("BoxDroid", "BoxDroid (BBDroids BoxDroid) for Monaco Deck and the Simulator: a cube with rounded "
                                "edges that tumbles on flywheels. Written by make_model.py.")
    u += materials(colours)
    u += link("base_footprint") + link("base_x_link") + link("base_y_link") + link("yaw_link")
    u += joint("base_x", "prismatic", "base_footprint", "base_x_link", ['telemetry="base.x"', 'odometry="x"'], axis="1 0 0", limit=(-1000, 1000))
    u += joint("base_y", "prismatic", "base_x_link", "base_y_link", ['telemetry="base.y"', 'odometry="y"'], axis="0 1 0", limit=(-1000, 1000))
    u += joint("base_yaw", "continuous", "base_y_link", "yaw_link", ['telemetry="pose.yaw"', f'state="heading" scale="{-DEG:.8f}"'])
    u += link("lift_link")
    u += joint("base_z", "prismatic", "yaw_link", "lift_link", ['telemetry="pose.z"'], xyz=(0, 0, h), axis="0 0 1", limit=(-1, 2))
    u += link("roll_link")
    u += joint("base_roll", "continuous", "lift_link", "roll_link", ['telemetry="pose.roll"'], axis="1 0 0")
    m = 21.0
    i = m * EDGE * EDGE / 6
    u += link("box", visual("shell.stl", "shell") + visual("panels.stl", "panel"), inertial=(m, "0 0 0", i, i, i))
    u += joint("base_pitch", "continuous", "roll_link", "box", ['telemetry="pose.pitch"'], axis="0 1 0")
    u += "</robot>\n"
    with open(os.path.join(here, "model.urdf"), "w") as f: f.write(u)
    print(f"BoxDroid: model.urdf and 2 STL files written ({len(shell) + len(panels)} triangles)")

if __name__ == "__main__":
    main()
