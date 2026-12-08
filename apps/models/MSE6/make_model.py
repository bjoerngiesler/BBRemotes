#!/usr/bin/env python3
"""Writes a generic MSE-6 ("mouse droid") model: model.urdf and its STLs. Solid shapes, about 30 cm long: a low
hull with a sloped front, raised panels on top, vents on the sides, a sensor bar in front, an antenna at the
back, and four small wheels under the hull, the front ones steered (like BBDroids' MouseDroid: a steering servo
and a drive servo).

    python3 make_model.py        (in this folder)

Links, their meshes (each in the link's frame; REP-103: x forward, y left, z up, metres) and joints:
    body          body.stl (black), panels.stl (grey),     fixed on yaw_link (the hull's frame on the ground,
                  sensor.stl (silver)                      below the middle between the axles)
    steer_l/r     --                                       steer_l, steer_r: revolute about z at the front
                                                           wheels, from drive.steer (rad, + = left); without it
                                                           they stay straight
    wheel_fl/fr   wheel_l.stl / wheel_r.stl (grey)         continuous about y (the axle): speed over ground /
    wheel_rl/rr                                            wheel radius, integrated
Materials: black, grey, silver (colors.txt can recolour them by name).
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import (write_stl, box, cylinder_z, to_y, mirror_y, rod, urdf_header, materials, visual, link, joint,
                     base_joints, DEG)

WHEEL_R = 0.022            # m: wheel radius
WHEEL_W = 0.014            # m: wheel width
AXLE_X = 0.095             # m: front and rear axle, ahead of / behind the middle
WHEEL_Y = 0.058            # m: wheels' centre planes, either side
HULL_Y = 0.075             # m: half the hull's width
# The hull's side profile (x forward, z up), convex, counter-clockwise seen from the left (+y): low at the back,
# a sloped nose in front
HULL_TOP = 0.104           # m: the flat deck the hatches sit on
PROFILE = [(-0.150, 0.026), (0.128, 0.026), (0.152, 0.050), (0.120, HULL_TOP), (-0.128, HULL_TOP), (-0.150, 0.082)]

def extrude_y(profile, y0, y1, slices=6, rings=3):
    """A prism: the convex polygon `profile` [(x, z), ...] from y0 to y1. Sides cut into `slices` strips across, end
    faces as fans from the centre cut into `rings` (the renderer sorts whole triangles). Each triangle is turned to
    face outwards (the polygon is convex)."""
    cx = sum(p[0] for p in profile) / len(profile); cz = sum(p[1] for p in profile) / len(profile)
    fine = []   # the outline resampled every 2 cm or less: no long triangles on the sides or the ends
    for i in range(len(profile)):
        (xa, za), (xb, zb) = profile[i], profile[(i + 1) % len(profile)]
        m = max(1, math.ceil(math.hypot(xb - xa, zb - za) / 0.02))
        fine += [(xa + (xb - xa) * k / m, za + (zb - za) * k / m) for k in range(m)]
    profile, n = fine, len(fine)
    centre = (cx, (y0 + y1) / 2, cz)
    def out(t, d=None):   # turned to face away from the centre (sides) or along d (ends)
        a, b, c = t
        u = [b[i] - a[i] for i in range(3)]; v = [c[i] - a[i] for i in range(3)]
        nrm = (u[1]*v[2] - u[2]*v[1], u[2]*v[0] - u[0]*v[2], u[0]*v[1] - u[1]*v[0])
        d = d or [a[i] - centre[i] for i in range(3)]
        return t if sum(nrm[i] * d[i] for i in range(3)) > 0 else (a, c, b)
    tris = []
    for i in range(n):
        (xa, za), (xb, zb) = profile[i], profile[(i + 1) % n]
        for k in range(slices):
            ya, yb = y0 + (y1 - y0) * k / slices, y0 + (y1 - y0) * (k + 1) / slices
            tris += [out(((xa, ya, za), (xa, yb, za), (xb, yb, zb))), out(((xa, ya, za), (xb, yb, zb), (xb, ya, zb)))]
        L = lambda x, z, f: (cx + (x - cx) * f, cz + (z - cz) * f)
        for r in range(rings):
            f0, f1 = r / rings, (r + 1) / rings
            a0, b0, a1, b1 = L(xa, za, f0), L(xb, zb, f0), L(xa, za, f1), L(xb, zb, f1)
            for y, d in ((y1, (0, 1, 0)), (y0, (0, -1, 0))):
                P = lambda q: (q[0], y, q[1])
                if r == 0: tris.append(out((P(a0), P(a1), P(b1)), d))   # a0 == b0: the centre
                else: tris += [out((P(a0), P(a1), P(b1)), d), out((P(a0), P(b1), P(b0)), d)]
    return tris

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    W = lambda name, tris: write_stl(os.path.join(here, name + ".stl"), tris, "BBRemotes generic MSE-6")
    # ---- body (frame on the ground, in the middle between the axles)
    W("body", extrude_y(PROFILE, -HULL_Y, HULL_Y))
    panels = (box(-0.105, -0.015, -0.052, 0.052, HULL_TOP - 0.002, HULL_TOP + 0.009, splits=4) +   # rear hatch
              box(0.000, 0.075, -0.045, 0.045, HULL_TOP - 0.002, HULL_TOP + 0.006, splits=4))         # front hatch
    vent = box(-0.090, 0.050, HULL_Y, HULL_Y + 0.006, 0.042, 0.078, splits=4)   # side vents
    W("panels", panels + vent + mirror_y(vent))
    sensor = box(0.118, 0.142, -0.050, 0.050, 0.070, 0.090, splits=4)           # sensor bar on the nose
    sensor += rod((-0.120, 0.045, HULL_TOP), (-0.135, 0.045, 0.200), w=0.0025)     # antenna
    W("sensor", sensor)
    # ---- wheels (frame on the axle): a cylinder about y, outer side left (+y) for the left wheels
    wheel = to_y(cylinder_z(WHEEL_R, -WHEEL_W / 2, WHEEL_W / 2, n=32))
    W("wheel_l", wheel)
    W("wheel_r", mirror_y(wheel))

    colours = {"black": "0.11 0.12 0.13 1", "grey": "0.38 0.40 0.43 1", "silver": "0.74 0.76 0.79 1"}
    spin = [f'integrate="state.speed" scale="{1 / WHEEL_R:.5f}"']   # m/s over ground -> rad/s
    u = urdf_header("MSE6", "Generic MSE-6 mouse droid for Monaco Deck and the Simulator: solid shapes, four wheels, "
                            "the front ones steered. Written by make_model.py.")
    u += materials(colours)
    u += base_joints(roll=False)
    u += link("body", visual("body.stl", "black") + visual("panels.stl", "grey") + visual("sensor.stl", "silver"),
              inertial=(0.9, "0 0 0.06", 0.002, 0.007, 0.008))
    u += joint("body", "fixed", "yaw_link", "body")
    for side, y in (("l", WHEEL_Y), ("r", -WHEEL_Y)):
        u += link(f"steer_{side}")
        u += joint(f"steer_{side}", "revolute", "body", f"steer_{side}", ['telemetry="drive.steer"'],
                   xyz=(AXLE_X, y, WHEEL_R), axis="0 0 1", limit=(-0.6, 0.6))
        u += link(f"wheel_f{side}", visual(f"wheel_{side}.stl", "grey"))
        u += joint(f"wheel_f{side}", "continuous", f"steer_{side}", f"wheel_f{side}", spin, axis="0 1 0")
        u += link(f"wheel_r{side}", visual(f"wheel_{side}.stl", "grey"))
        u += joint(f"wheel_r{side}", "continuous", "body", f"wheel_r{side}", spin, xyz=(-AXLE_X, y, WHEEL_R), axis="0 1 0")
    u += "</robot>\n"
    with open(os.path.join(here, "model.urdf"), "w") as f: f.write(u)
    print("MSE-6: model.urdf and 5 STL files written")

if __name__ == "__main__":
    main()
