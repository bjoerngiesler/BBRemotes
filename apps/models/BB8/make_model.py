#!/usr/bin/env python3
"""Writes the mock BB-8 model: model.urdf and its STLs, as in the BB-8 browser simulation (BBDroids
Arduino/BB8Droid/sim): a ball with orange rings and a hemispherical dome with an orange band and the eye. The
colours are regions of the surfaces (the renderer's depth sort can't draw decals on top of a surface).

    python3 make_model.py        (in this folder)

Two bodies, each with its meshes in its own frame (REP-103: x forward, y left, z up, metres):
    ball       ball.stl (white), ball_rings.stl (orange), ball_rings_inner.stl (grey)   origin: the ball's centre
    dome       dome.stl (white), dome_band.stl (orange), dome_eye.stl (black)           origin: where the dome sits
                                                                                        on the ball, on top
Kinematic tree:
    base_footprint -> base_x, base_y (odometry), base_yaw (heading) -> yaw_link
      ball           continuous about y at the ball's centre: rolling, speed / radius (a shell: cut open in the
                     simulator's side and front views)
      frame_roll     revolute about x at the ball's centre: the axle's lean (base.roll)
        frame_pitch  revolute about y: the frame and counterweight swinging about the axle (body.pitch)
          weight_roll  revolute about x: the counterweight tilted sideways by the roll servo (body.roll_servo)
                     frame and counterweight are inside the ball: shown only in the side and front views
      dome_pitch     revolute about y at the ball's centre  \\  the dome's tilt on the ball (BB-8's head pitch and
      dome_roll      revolute about x at the ball's centre  /   roll, relative to the vertical)
        dome_heading continuous about the dome's own axis, at the top of the ball
Materials: white, orange, grey, black (colors.txt can recolour them by name).
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import (write_stl, sphere_regions, disc_z, urdf_header, materials, visual, link,
                     joint, base_joints, DEG)

R = 0.253          # m: ball radius (BB8Config, as in the simulation)
DOME_R = 0.15      # m: dome radius
DOME_SINK = 0.004  # m: how far the dome sits into the ball
L_PEND = 0.155     # m: the counterweight's centre below the ball's centre (the simulation's l)

def prim(geometry, material, xyz="0 0 0", rpy="0 0 0"):
    """a visual with a URDF primitive (<box size=...>, <cylinder radius=... length=...>, <sphere radius=...>)"""
    return f'    <visual><origin xyz="{xyz}" rpy="{rpy}"/><geometry>{geometry}</geometry><material name="{material}"/></visual>\n'

def main():
    here = os.path.dirname(os.path.abspath(__file__))
    W = lambda name, tris: write_stl(os.path.join(here, name + ".stl"), tris, "BBRemotes mock BB-8")
    # the simulation's ball texture, as regions of the surface: four rings around the equator (angular radius
    # 32 deg, 45 deg apart from the front, grey rings inside) and two around the poles (21 deg)
    centres = [(math.cos(math.radians(45 + 90 * i)), math.sin(math.radians(45 + 90 * i)), 0) for i in range(4)]
    def ball_region(d):
        for c in centres:
            ang = math.degrees(math.acos(max(-1, min(1, sum(d[k] * c[k] for k in range(3))))))
            if abs(ang - 32) < 4.5: return "ball_rings"
            if abs(ang - 14.5) < 1.5: return "ball_rings_inner"
        if abs(math.degrees(math.acos(abs(d[2]))) - 21) < 3: return "ball_rings"
        return "ball"
    for name, tris in sphere_regions(R, ball_region, n=96, m=48).items(): W(name, tris)
    # dome: hemisphere with a bottom; the band near its rim and the eye in front, as regions of the surface
    eye = (math.cos(math.radians(27)), 0, math.sin(math.radians(27)))      # the eye: 27 deg up from the front
    def dome_region(d):
        if math.degrees(math.acos(max(-1, min(1, sum(d[k] * eye[k] for k in range(3)))))) < 13: return "dome_eye"
        if 9 < math.degrees(math.asin(d[2])) < 18: return "dome_band"
        return "dome"
    dome = sphere_regions(DOME_R, dome_region, 0, math.pi / 2, n=64, m=16)
    dome["dome"] += disc_z(0, DOME_R, 0, n=96, up=False)
    for name, tris in dome.items(): W(name, tris)

    colours = {"white": "0.96 0.95 0.93 1", "orange": "0.91 0.45 0.16 1", "grey": "0.60 0.64 0.68 1", "black": "0.08 0.09 0.11 1"}
    u = urdf_header("BB8", "Mock BB-8 for Monaco Deck and the Simulator, after the BB-8 browser simulation. Written by make_model.py.")
    u += materials(colours)
    u += base_joints(roll=False)
    u += link("ball", visual("ball.stl", "white") + visual("ball_rings.stl", "orange") + visual("ball_rings_inner.stl", "grey"),
              inertial=(4.0, "0 0 0", 0.17, 0.17, 0.17), cutaway="shell")
    u += joint("ball", "continuous", "yaw_link", "ball", ['telemetry="drive.ball_ang"', f'integrate="state.speed" scale="{1 / R:.5f}"'],
               xyz=(0, 0, R), axis="0 1 0")
    # the drive inside: axle, mast and counterweight (cutaway views only)
    u += link("frame_roll_link")
    u += joint("frame_roll", "revolute", "yaw_link", "frame_roll_link", ['telemetry="base.roll"'], xyz=(0, 0, R), axis="1 0 0", limit=(-0.8, 0.8))
    u += link("frame", prim(f'<cylinder radius="0.014" length="{2 * 0.93 * R:.4f}"/>', "grey", rpy="1.5708 0 0")
                       + prim(f'<cylinder radius="0.010" length="{0.80 * R:.4f}"/>', "grey", xyz=f"0 0 {0.40 * R:.4f}")
                       + prim('<box size="0.05 0.20 0.012"/>', "grey", xyz=f"0 0 {0.80 * R:.4f}")
                       + prim(f'<cylinder radius="0.032" length="0.07"/>', "black", xyz=f"0 {0.70 * R:.4f} 0", rpy="1.5708 0 0")
                       + prim(f'<cylinder radius="0.032" length="0.07"/>', "black", xyz=f"0 {-0.70 * R:.4f} 0", rpy="1.5708 0 0"),
              cutaway="inside")
    u += joint("frame_pitch", "revolute", "frame_roll_link", "frame", ['telemetry="body.pitch"'], axis="0 1 0", limit=(-1.5, 1.5))
    u += link("weight", prim(f'<cylinder radius="0.008" length="{L_PEND:.4f}"/>', "black", xyz=f"0 0 {-L_PEND / 2:.4f}")
                        + prim('<box size="0.10 0.16 0.07"/>', "orange", xyz=f"0 0 {-L_PEND:.4f}"),
              inertial=(4.5, f"0 0 {-L_PEND}", 0.01, 0.01, 0.01), cutaway="inside")
    # the roll servo's angle is the counterweight's angle to the frame (servo degrees, reduction 1); + = weight
    # to the right, which turns it about -x
    u += joint("weight_roll", "revolute", "frame", "weight", ['telemetry="body.roll_servo" scale="-0.0174533"'], axis="1 0 0", limit=(-0.8, 0.8))
    u += link("dome_pitch_link") + link("dome_roll_link")
    u += joint("dome_pitch", "revolute", "yaw_link", "dome_pitch_link", ['telemetry="dome.pitch"'], xyz=(0, 0, R), axis="0 1 0", limit=(-0.8, 0.8))
    u += joint("dome_roll", "revolute", "dome_pitch_link", "dome_roll_link", ['telemetry="dome.roll"'], axis="1 0 0", limit=(-0.8, 0.8))
    u += link("dome", visual("dome.stl", "white") + visual("dome_band.stl", "orange") + visual("dome_eye.stl", "black"),
              inertial=(0.8, "0 0 0.05", 0.006, 0.006, 0.008))
    u += joint("dome_heading", "continuous", "dome_roll_link", "dome", ['telemetry="dome.heading"'], xyz=(0, 0, R - DOME_SINK), axis="0 0 1")
    u += "</robot>\n"
    with open(os.path.join(here, "model.urdf"), "w") as f: f.write(u)
    print("BB-8: model.urdf and 6 STL files written")

if __name__ == "__main__":
    main()
