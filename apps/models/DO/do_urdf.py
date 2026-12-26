"""D-O's model.urdf, shared by make_model.py (the mock D-O in this folder) and make_from_cad.py (a builder's D-O from
CAD STLs): both write the same links, joints, mesh names and materials, so a builder's meshes can replace the mock's
one by one.

Meshes (one per part and colour, each in its link's frame -- REP-103: x forward, y left, z up, metres):
    chassis.stl      chassis   origin on the axle
    tyre_l.stl       wheel_l   origin on the axle
    tyre_r.stl       wheel_r   origin on the axle
    neck.stl         neck      origin on the axle (the neck pivots about it)
    headbox.stl      headbox   origin on the neck's upper axis
    head_body.stl    head      origin in the head's 3 DOF rotation centre
    head_nose.stl    head
    antenna.stl      head      all three antennas
Materials: white, green, light, grey, dark (colors.txt can recolour them by name).

Cutaway views (the Simulator's side and front views): chassis and tyres are shells, cut open; the pendulum --
the chassis' mass below the axle, swinging with it (body.pitch, the IMU pitch) -- is drawn inside, in those views
only. It is a link of its own with primitive shapes, fixed to the chassis, so it needs no mesh of its own. So is
the neck's counterweight, fixed to the neck opposite the head (write(counterweight=False) for droids without).
"""
import math, os, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from meshgen import urdf_header, materials, visual, link, joint, base_joints, DEG

MESHES = ["chassis", "tyre_l", "tyre_r", "neck", "headbox", "head_body", "head_nose", "antenna"]
COLOURS = {"white": "0.94 0.94 0.92 1", "green": "0.24 0.58 0.33 1", "light": "0.82 0.84 0.86 1",
           "grey": "0.55 0.57 0.60 1", "dark": "0.22 0.23 0.25 1"}

def prim(geometry, material, xyz="0 0 0", rpy="0 0 0"):
    """a visual with a URDF primitive (<box size=...>, <cylinder radius=... length=...>)"""
    return f'    <visual><origin xyz="{xyz}" rpy="{rpy}"/><geometry>{geometry}</geometry><material name="{material}"/></visual>\n'

PEND_L = 0.057   # m: the chassis' centre of mass below the axle (its inertial)
CW_DIST = 0.1    # m: the neck's counterweight below the axle (the D-O plugin's default cwDist)

def write(out, wheel_r, neck_upper, head_pivot, comment, counterweight=True):
    """`wheel_r`: wheel radius; `neck_upper`: the neck's upper axis above the axle; `head_pivot`: (x, y, z) of the
    head's rotation centre from the neck's upper axis. Metres."""
    u = urdf_header("DO", comment) + materials(COLOURS)
    u += base_joints(height=wheel_r)
    u += link("chassis", visual("chassis.stl", "light"), inertial=(3.9, f"0 0 {-PEND_L}", 0.012, 0.012, 0.012), cutaway="shell")
    u += joint("base_pitch", "revolute", "roll_link", "chassis", ['telemetry="body.pitch"', f'state="pitch" scale="{DEG:.8f}"'],
               axis="0 1 0", limit=(-1.5, 1.5))
    # the pendulum inside (cutaway views only): axle, arm and the mass below it, rigid with the chassis
    u += link("pendulum", prim('<cylinder radius="0.010" length="0.13"/>', "grey", rpy="1.5708 0 0")
                          + prim(f'<cylinder radius="0.006" length="{PEND_L:.4f}"/>', "dark", xyz=f"0 0 {-PEND_L / 2:.4f}")
                          + prim('<box size="0.07 0.044 0.035"/>', "green", xyz=f"0 0 {-PEND_L:.4f}"), cutaway="inside")
    u += joint("pendulum", "fixed", "chassis", "pendulum")
    for side, y in (("l", 1), ("r", -1)):
        u += link(f"wheel_{side}", visual(f"tyre_{side}.stl", "white"), inertial=(0.225, f"0 {0.05 * y} 0", 0.0018, 0.0036, 0.0018),
                  cutaway="shell")
        u += joint(f"wheel_{side}", "continuous", "chassis", f"wheel_{side}",
                   [f'telemetry="drive.wheel{side.upper()}_ang"', f'integrate="state.speed" scale="{1 / wheel_r:.5f}"'], axis="0 1 0")
    u += link("neck", visual("neck.stl", "grey"))
    u += joint("neck", "revolute", "chassis", "neck", ['telemetry="body.neck_rel"'], axis="0 1 0", limit=(-0.8, 0.8))
    if counterweight:
        # the neck's counterweight: below the axle, swinging opposite the head (cutaway views only); drawn to the
        # neck's side of the pendulum (the neck is on the left), so both show
        u += link("counterweight", prim(f'<cylinder radius="0.005" length="{CW_DIST:.4f}"/>', "grey", xyz=f"0 0.032 {-CW_DIST / 2:.4f}")
                                   + prim('<box size="0.05 0.018 0.022"/>', "dark", xyz=f"0 0.032 {-CW_DIST:.4f}"), cutaway="inside")
        u += joint("counterweight", "fixed", "neck", "counterweight")
    # No parallel linkage (checked on the real D-O, 2026-12-26): the headbox would tilt with the neck, but its own
    # servo (the firmware's head pitch, which counters the nod) pitches it about the neck's upper axis. The
    # heading and roll servos sit above it.
    u += link("headbox", visual("headbox.stl", "light"))
    u += joint("headbox", "revolute", "neck", "headbox", ['telemetry="head.pitch"'], xyz=(0, 0, neck_upper), axis="0 1 0",
               limit=(-0.8, 0.8))
    u += link("head_heading_link") + link("head_roll_link")
    u += joint("head_heading", "revolute", "headbox", "head_heading_link", ['telemetry="head.heading"'], xyz=head_pivot,
               axis="0 0 1", limit=(-3.14, 3.14))
    u += joint("head_roll", "revolute", "head_heading_link", "head_roll_link", ['telemetry="head.roll"'], axis="1 0 0", limit=(-0.8, 0.8))
    u += link("head", visual("head_body.stl", "white") + visual("head_nose.stl", "green") + visual("antenna.stl", "dark"),
              inertial=(1.2, "0 0 0.06", 0.004, 0.004, 0.004))
    u += joint("head_mount", "fixed", "head_roll_link", "head")   # the head on the roll servo (the pitch is the headbox's)
    u += "</robot>\n"
    with open(os.path.join(out, "model.urdf"), "w") as f: f.write(u)
