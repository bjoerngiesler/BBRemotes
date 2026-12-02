#!/usr/bin/env python3
"""Writes a simple R2-D2 model: model.urdf and its STLs. Solid shapes with roughly R2's proportions (about 1.1 m
tall), in 2-leg and 3-leg stance: in 3-leg stance the outer legs lean forward 18 degrees on their ankles, the body
leans back 18 degrees (36 degrees between body and legs), and the centre leg continues the body's line down to
the floor, in front.

    python3 make_model.py        (in this folder)

Links, their meshes (each in the link's frame; REP-103: x forward, y left, z up, metres) and joints:
    feet          feet.stl (grey)                              fixed on the ground: the outer feet
    legs          legs.stl (white)                             leg_tilt: revolute about y at the ankles (origin)
    body          body.stl (white), body_panels.stl (blue)     body_tilt: revolute about y at the shoulders,
                                                               relative to the legs
    center_leg    center_leg.stl (white)                       center_leg: prismatic, down along the body's axis
    center_foot   center_foot.stl (grey)                       center_foot: revolute, mimics body_tilt * -0.5 (stays
                                                               flat while the legs tilt half as far as the body)
    dome          dome.stl (silver), dome_panels.stl (blue),   dome: continuous about the body's axis
                  dome_eye.stl (black)

2-leg and 3-leg stance: the joints follow one telemetry channel, legs.mode (0 = 2-leg: legs and body upright,
centre leg up; 1 = 3-leg; values in between while it changes) -- unless the droid sends the joints themselves
(legs.leg_tilt and legs.body_tilt in radians, legs.center_ext in metres).
Materials: white, blue, silver, grey, black (colors.txt can recolour them by name).
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import (write_stl, box, lathe_z, disc_z, cylinder_z, to_y, mirror_y, sphere_regions, urdf_header,
                     materials, visual, link, joint, base_joints, DEG)

SHOULDER = 0.74            # m: height of the shoulder axis in 2-leg stance (where the body pivots between the legs)
ANKLE = 0.10               # m: height of the outer legs' ankle axis (where they pivot on the feet)
BODY_R = 0.232             # m: body and dome radius (18.25 inch diameter)
BODY_TOP, BODY_BOT = 0.13, -0.37   # m: body cylinder relative to the shoulder axis
SKIRT_BOT, SKIRT_R = -0.44, 0.16   # m: the skirt below the body, narrowing to this radius
LEG_Y = BODY_R + 0.042     # m: outer legs' centre plane, either side
FOOT_H = 0.08              # m: height of the centre foot (ankle above its sole)
SHAFT = 0.12               # m: centre leg below the skirt when up
LEG_3 = 18 * DEG           # 3-leg: outer legs lean forward (shoulders ahead of the feet) ...
BODY_3 = -36 * DEG         # ... and the body back relative to them: 18 degrees back from the vertical (dome to the rear)
# 3-leg: how far the centre leg extends so its foot stands on the ground: the shoulders sink as the legs lean
SHOULDER_3 = ANKLE + (SHOULDER - ANKLE) * math.cos(LEG_3)
EXT_3 = (SHOULDER_3 - FOOT_H) / math.cos(LEG_3 + BODY_3) - (-SKIRT_BOT + SHAFT)

def cylinder_regions(r, z0, z1, classify, n=96, dz=0.01):
    """The side of a cylinder about z, split into meshes by region: classify(angle in degrees, -180..180, 0 =
    forward; z) for each grid cell's centre. Region edges on the grid lines come out straight."""
    out = {}
    steps = max(1, round((z1 - z0) / dz))
    P = lambda a, z: (r * math.cos(a), r * math.sin(a), z)
    for j in range(steps):
        za, zb = z0 + (z1 - z0) * j / steps, z0 + (z1 - z0) * (j + 1) / steps
        for i in range(n):
            a, b = 2 * math.pi * i / n - math.pi, 2 * math.pi * (i + 1) / n - math.pi
            name = classify(math.degrees((a + b) / 2), (za + zb) / 2)
            out.setdefault(name, []).extend([(P(a, za), P(b, za), P(b, zb)), (P(a, za), P(b, zb), P(a, zb))])
    return out

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    W = lambda name, tris: write_stl(os.path.join(here, name + ".stl"), tris, "BBRemotes simple R2-D2")
    # ---- outer legs (frame on the ankle axis): leg and shoulder hub on each side; the feet on the ground
    top = SHOULDER - ANKLE
    leg = (box(-0.065, 0.065, LEG_Y - 0.025, LEG_Y + 0.025, 0.02, top, splits=8) +
           [tuple((p[0], p[1], p[2] + top) for p in t) for t in to_y(cylinder_z(0.075, BODY_R, LEG_Y + 0.03, n=40))])
    W("legs", leg + mirror_y(leg))
    foot = box(-0.16, 0.16, LEG_Y - 0.055, LEG_Y + 0.055, 0.0, 0.12, splits=4)
    W("feet", foot + mirror_y(foot))
    # ---- body (frame on the shoulder axis): cylinder with blue panels in front, top lid, skirt
    def panel(a, z):
        if -12 < a < 12 and 0.00 < z < 0.10: return "body_panels"                # data port panel
        if 18 < abs(a) < 40 and -0.30 < z < -0.02: return "body_panels"          # side panels
        if -12 < a < 12 and -0.30 < z < -0.10: return "body_panels"              # coin slots
        if 150 < abs(a) and -0.20 < z < 0.05: return "body_panels"               # rear vents
        return "body"
    body = cylinder_regions(BODY_R, BODY_BOT, BODY_TOP, panel)
    body["body"] += disc_z(0, BODY_R, BODY_TOP, n=96, rings=4)
    body["body"] += lathe_z([(SKIRT_R, SKIRT_BOT), (BODY_R, BODY_BOT)], n=96) + disc_z(0, SKIRT_R, SKIRT_BOT, n=96, up=False)
    for name, tris in body.items(): W(name, tris)
    # ---- centre leg (frame at the skirt's bottom, on the body axis): the shaft reaches up into the body, so no gap
    # opens when it extends; its foot (frame at the ankle) stays flat on the ground
    W("center_leg", box(-0.045, 0.045, -0.035, 0.035, -SHAFT, 0.15, splits=6))
    W("center_foot", box(-0.11, 0.11, -0.07, 0.07, -FOOT_H, 0.0, splits=4))
    # ---- dome (frame on the body's top, on its axis): silver, blue panels, the radar eye in front
    eye = (math.cos(math.radians(32)), 0, math.sin(math.radians(32)))
    def dome_region(d):
        el = math.degrees(math.asin(max(-1, min(1, d[2]))))
        az = math.degrees(math.atan2(d[1], d[0]))
        if math.degrees(math.acos(max(-1, min(1, sum(d[k] * eye[k] for k in range(3)))))) < 9: return "dome_eye"
        if 6 < el < 24 and any(abs((az - c + 180) % 360 - 180) < 9 for c in (-50, 50, 130, -130, 180)): return "dome_panels"
        if 44 < el < 58 and any(abs((az - c + 180) % 360 - 180) < 11 for c in (0, 60, -60, 120, -120, 180)): return "dome_panels"
        return "dome"
    dome = sphere_regions(BODY_R, dome_region, 0, math.pi / 2, n=96, m=24)
    for name, tris in dome.items(): W(name, tris)

    colours = {"white": "0.93 0.94 0.95 1", "blue": "0.16 0.33 0.70 1", "silver": "0.76 0.78 0.81 1",
               "grey": "0.42 0.45 0.49 1", "black": "0.07 0.08 0.10 1"}
    u = urdf_header("R2", "Simple R2-D2 for Monaco Deck and the Simulator: solid shapes, 2-leg and 3-leg stance. Written by make_model.py.")
    u += materials(colours)
    u += base_joints(roll=False)
    u += link("feet", visual("feet.stl", "grey"))
    u += joint("feet", "fixed", "yaw_link", "feet")
    u += link("legs", visual("legs.stl", "white"))
    u += joint("leg_tilt", "revolute", "feet", "legs", ['telemetry="legs.leg_tilt"', f'telemetry="legs.mode" scale="{LEG_3:.5f}"'],
               xyz=(0, 0, ANKLE), axis="0 1 0", limit=(-0.1, 0.5))
    u += link("body", visual("body.stl", "white") + visual("body_panels.stl", "blue"), inertial=(25, "0 0 -0.15", 1.2, 1.2, 0.7))
    u += joint("body_tilt", "revolute", "legs", "body", ['telemetry="legs.body_tilt"', f'telemetry="legs.mode" scale="{BODY_3:.5f}"'],
               xyz=(0, 0, SHOULDER - ANKLE), axis="0 1 0", limit=(-0.8, 0.1))
    u += link("center_leg", visual("center_leg.stl", "white"))
    u += joint("center_leg", "prismatic", "body", "center_leg", ['telemetry="legs.center_ext"', f'telemetry="legs.mode" scale="{EXT_3:.5f}"'],
               xyz=(0, 0, SKIRT_BOT), axis="0 0 -1", limit=(0, 0.2))
    u += link("center_foot", visual("center_foot.stl", "grey"))
    u += joint("center_foot", "revolute", "center_leg", "center_foot", xyz=(0, 0, -SHAFT), axis="0 1 0", limit=(-0.5, 0.5),
               mimic=("body_tilt", -0.5))
    u += link("dome", visual("dome.stl", "silver") + visual("dome_panels.stl", "blue") + visual("dome_eye.stl", "black"),
              inertial=(3, "0 0 0.08", 0.06, 0.06, 0.08))
    u += joint("dome", "continuous", "body", "dome", ['telemetry="dome.heading"'], xyz=(0, 0, BODY_TOP), axis="0 0 1")
    u += "</robot>\n"
    with open(os.path.join(here, "model.urdf"), "w") as f: f.write(u)
    print(f"R2-D2: model.urdf and 10 STL files written (3-leg: legs {math.degrees(LEG_3):.0f} deg, body {math.degrees(LEG_3 + BODY_3):+.0f} deg "
          f"from the vertical, centre leg {EXT_3 * 1000:.0f} mm)")

if __name__ == "__main__":
    main()
