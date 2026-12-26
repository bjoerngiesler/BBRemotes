#!/usr/bin/env python3
"""Writes the mock D-O model: model.urdf (see do_urdf.py) and one STL per part, in the link's own frame.

Solid shapes that look roughly like D-O -- no CAD geometry -- with the proportions of a CAD D-O. A builder's own
meshes replace them file by file (same names, same frames: see do_urdf.py and ../README.md), or all at once with
make_from_cad.py.

    python3 make_model.py        (in this folder)

Kinematic tree (ROS REP-103: x forward, y left, z up, metres and radians, positive angles counter-clockwise
about the axis):

    base_footprint  (on the ground, where the droid started)
      base_x, base_y      prismatic   position over ground (odometry)
      base_yaw            continuous  heading
      base_roll           revolute    roll (D-O has none, but the IMU reports it)
      base_pitch          revolute    chassis pitch = IMU pitch, about the axle (at wheel radius height)
        chassis
          wheel_l, wheel_r   continuous  wheel angle relative to the chassis (what the encoders measure)
          neck               revolute    neck relative to the chassis, about the axle; shaft on the left side
            headbox          revolute    about the neck's upper axis: the head pitch servo (no parallel linkage)
              head_heading, head_roll   revolute   the head's heading and roll, above the headbox
                head_mount     fixed       the head on the roll servo (the pitch is the headbox's)
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import write_stl, box, lathe_z, disc_z, cylinder_z, to_y, to_x, mirror_y, flip, rod
import do_urdf

R_WHEEL = 0.1155                # m: the CAD tyre (NewDODroid's WHEEL_CIRCUMFERENCE, 722.6 mm, gives 115.0)
NECK_UPPER = 0.157              # m above the axle: the neck's upper horizontal axis, where the headbox pivots
HEAD_PIVOT = (0.0023, 0, 0.028) # m from the neck's upper axis: the head's 3 DOF rotation centre
NECK_SIDE = 0.080               # m to the left: the neck's shaft, outside the left tyre

def ring_y(r_in, r_out, y0, y1, n=64, notches=0):
    """A wheel ring about the y axis from y0 to y1: tread (with `notches` shallow grooves, so the wheel visibly
    turns), inner surface and both side faces."""
    steps = []
    for i in range(n):
        a = 2 * math.pi * i / n
        groove = notches and (i * notches // n) != ((i + 1) * notches // n) if notches else False
        steps.append((a, r_out - (0.004 if groove else 0.0)))
    tris = []
    for i in range(n):
        (a, ra), (b, rb) = steps[i], steps[(i + 1) % n]
        b = b if i + 1 < n else 2 * math.pi
        P = lambda r, t, y: (r * math.cos(t), y, r * math.sin(t))
        tris += [(P(ra, a, y0), P(ra, b, y0), P(ra, b, y1)), (P(ra, a, y0), P(ra, b, y1), P(ra, a, y1))]   # tread
        if ra != rb:   # the groove's wall
            tris += [(P(ra, b, y0), P(rb, b, y0), P(rb, b, y1)), (P(ra, b, y0), P(rb, b, y1), P(ra, b, y1))]
        tris += [(P(r_in, a, y0), P(r_in, b, y1), P(r_in, b, y0)), (P(r_in, a, y0), P(r_in, a, y1), P(r_in, b, y1))]   # inside
        for y, s in ((y1, 1), (y0, -1)):   # side faces, in two rings
            rm = (r_in + ra) / 2
            for r0, r1 in ((r_in, rm), (rm, ra)):
                q = [P(r0, a, y), P(r1, a, y), P(r1, b, y), P(r0, b, y)]
                t = [(q[0], q[1], q[2]), (q[0], q[2], q[3])]
                tris += t if s < 0 else flip(t)
    return tris

def head_cone(x0, x1, r0, r1, z0, z1, n=48, slices=8, cap0=False, cap1=False, recess=0.0):
    """A cone lying along x whose axis may slope: radius r0 and axis height z0 at x0, r1 and z1 at x1. The caps are
    split into rings; `recess` pushes the front cap's centre back (the eye)."""
    tris = []
    P = lambda x, r, z, a: (x, r * math.cos(a), z + r * math.sin(a))
    L = lambda f, a0, a1: a0 + (a1 - a0) * f
    for k in range(slices):
        xa, xb = L(k / slices, x0, x1), L((k + 1) / slices, x0, x1)
        ra, rb = L(k / slices, r0, r1), L((k + 1) / slices, r0, r1)
        za, zb = L(k / slices, z0, z1), L((k + 1) / slices, z0, z1)
        for i in range(n):
            a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
            tris += [(P(xa, ra, za, a), P(xb, rb, zb, a), P(xb, rb, zb, b)), (P(xa, ra, za, a), P(xb, rb, zb, b), P(xa, ra, za, b))]
    def cap(x, r, z, front, dx=0.0):
        rings = 3
        for k in range(rings):
            fa, fb = k / rings, (k + 1) / rings
            xa, xb = x - dx * (1 - fa), x - dx * (1 - fb)
            for i in range(n):
                a, b = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
                q = [P(xa, r * fa, z, a), P(xb, r * fb, z, a), P(xb, r * fb, z, b), P(xa, r * fa, z, b)]
                t = [(q[0], q[1], q[2]), (q[0], q[2], q[3])]
                tris.extend(flip(t) if front else t)
    if cap0: cap(x0, r0, z0, False)
    if cap1: cap(x1, r1, z1, True, recess)
    return tris

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    W = lambda name, tris: write_stl(os.path.join(here, name + ".stl"), tris, "BBRemotes mock D-O")
    # chassis: the round body between the tyres, with hubs inside the tyre rings
    body = to_y(cylinder_z(0.110, -0.036, 0.036, n=64, slices=2))
    hub = to_y(cylinder_z(0.086, 0.036, 0.062, n=64))
    W("chassis", body + hub + mirror_y(hub))
    # tyres: rings with grooves, so their turning shows
    tyre = ring_y(0.089, R_WHEEL, 0.037, 0.066, n=96, notches=12)
    W("tyre_l", tyre)
    W("tyre_r", mirror_y(tyre))
    # neck: hub on the axle beside the left tyre, the shaft up to the upper axis, and the upper hub
    neck = (to_y(cylinder_z(0.020, 0.066, 0.094, n=32)) +
            box(-0.010, 0.010, NECK_SIDE - 0.010, NECK_SIDE + 0.010, 0.0, NECK_UPPER, splits=12) +
            [tuple((p[0], p[1], p[2] + NECK_UPPER) for p in t) for t in to_y(cylinder_z(0.016, 0.066, 0.094, n=32))])
    W("neck", neck)
    # headbox: the bar across, from the neck's upper hub on the left to the right side (origin: the upper axis)
    W("headbox", box(-0.040, 0.045, -0.066, 0.066, -0.0145, 0.0136, splits=4))
    # head (origin: its rotation centre): a cone lying forward, wide at the back, its axis sloping down to the
    # front, a socket underneath; the green nose in front with the recessed eye
    W("head_body", head_cone(-0.084, 0.103, 0.064, 0.035, 0.083, 0.049, cap0=True) +
                   cylinder_z(0.022, -0.0125, 0.022, n=32))
    W("head_nose", head_cone(0.103, 0.153, 0.035, 0.031, 0.049, 0.045, slices=3, cap1=True, recess=0.008))
    # antennas out of the back plate: two on top, pointing back and up, one at the bottom pointing back and down
    # as steeply (positions measured on a CAD D-O)
    W("antenna", rod((-0.052, 0.028, 0.109), (-0.244, 0.028, 0.145), 0.0025) +
                 rod((-0.052, -0.028, 0.109), (-0.244, -0.028, 0.145), 0.0025) +
                 rod((-0.073, 0.0, 0.032), (-0.265, 0.0, -0.004), 0.0025))
    for old in ("wheel.stl", "wheel_marks.stl", "tyre.stl", "head_shell.stl", "head_stripe.stl", "head_ring.stl",
                "head_eye.stl", "head_antenna.stl"):
        if os.path.exists(os.path.join(here, old)): os.remove(os.path.join(here, old))
    do_urdf.write(here, R_WHEEL, NECK_UPPER, HEAD_PIVOT,
                  "Mock D-O for Monaco Deck and the Simulator: solid shapes, no CAD geometry. Written by make_model.py.")
    print("model.urdf and", len(do_urdf.MESHES), "STL files written")

if __name__ == "__main__":
    main()
