# Droid models

URDF models for Monaco Deck and the Simulator, one folder per model: `<name>/model.urdf` plus its meshes. A droid names its model in the model query (e.g. [`DO`](DO/)); the apps look in their own model folder first (`<settings>/models/<name>/`), then here (or in `models/` next to the program, in packages).

The format is a URDF subset with one extension, `bbr:source`, per joint: where the joint's value comes from -- an extended telemetry channel, a base telemetry field, an integral of one, or the odometry position. See [doc/Droid Models and Telemetry.md](../../doc/Droid%20Models%20and%20Telemetry.md).

Conventions: ROS REP-103 (x forward, y left, z up, radians, metres). Every model has `base_x`, `base_y` (position over ground, from odometry) and `base_yaw` (heading). Each folder's `make_model.py` writes its STLs and `model.urdf`; the shared helpers are in [`meshgen.py`](meshgen.py).

| Model | What | Joints (beyond the base ones) and their telemetry |
|---|---|---|
| **DO** | mock D-O with a CAD D-O's proportions | `base_roll`, `base_pitch` (chassis = IMU), `pendulum` (fixed to the chassis: its mass below the axle, shown only in the cutaway views; chassis and tyres are cutaway shells), `counterweight` (fixed to the neck, below the axle, cutaway views only; `do_urdf.write(counterweight=False)` leaves it out), `wheel_l`, `wheel_r`, `neck`, `headbox` (`head.pitch`: the head pitch servo, about the neck's upper axis), `head_heading`, `head_roll`, `head_mount` (fixed: the head on the roll servo) -- D-O's channels (BBDroids `DODroid`: `body.pitch`, `drive.wheelL_ang`, `body.neck_rel`, `head.*`), base telemetry as fallback |
| **BB8** | BB-8 after the browser simulation (BBDroids `BB8Droid/sim`) | `ball` (rolling: `drive.ball_ang`, else speed / radius; a cutaway shell), `frame_roll` (axle lean: `base.roll`), `frame_pitch` (frame and counterweight about the axle: `body.pitch`), `weight_roll` (counterweight sideways: `body.roll_servo`; frame and weight are shown only in the cutaway views), `dome_pitch`, `dome_roll` (tilt on the ball: `dome.pitch`, `dome.roll`), `dome_heading` (`dome.heading`) |
| **R2** | simple R2-D2, 2-leg and 3-leg stance | `leg_tilt` (outer legs on their ankles), `body_tilt` (at the shoulders, relative to the legs), `center_leg` (prismatic, along the body), `center_foot` (mimics half the body tilt: stays flat), `dome` (`dome.heading`). The stance: `legs.mode` (0 = 2-leg: all upright; 1 = 3-leg: legs 18 degrees forward, body 36 degrees to them = 18 degrees back, centre leg down on the floor in front), or `legs.leg_tilt` / `legs.body_tilt` / `legs.center_ext` directly |
| **BoxDroid** | BoxDroid (BBDroids `BoxDroid`): a cube with rounded edges, a panel on each face | `base_z` (prismatic: the centre's height above edge/2, `pose.z`), `base_roll`, `base_pitch` (through the centre, `pose.roll`, `pose.pitch`); `base_yaw` from `pose.yaw`. The `pose` channels give the orientation reduced by the cube's symmetry (the face nearest the top up), so the Euler joints stay clear of their singularity; all faces look alike, so the reduction doesn't show |
| **MSE6** | generic MSE-6 mouse droid (BBDroids `MouseDroid`), about 30 cm long | `wheel_fl`, `wheel_fr`, `wheel_rl`, `wheel_rr` (speed / wheel radius, integrated), `steer_l`, `steer_r` (front wheels: `drive.steer`, rad, + = left; straight without it). The long, low shape is framed by its length on Monaco Deck's stage |

To see a model without its droid: Settings, Display, or `MonacoDeck --model <folder>/model.urdf`; `--channel legs.mode=1` sets a telemetry value for the preview (here: R2-D2 in 3-leg stance).

**D-O's meshes** (one per part and colour, each in its link's frame -- [`DO/do_urdf.py`](DO/do_urdf.py) writes the URDF for both the mock and [`make_from_cad.py`](DO/make_from_cad.py), so their files are interchangeable):

| File | Link | Frame origin | Material |
|---|---|---|---|
| [`chassis.stl`](DO/chassis.stl) | chassis | the axle | light |
| [`tyre_l.stl`](DO/tyre_l.stl), [`tyre_r.stl`](DO/tyre_r.stl) | wheel_l, wheel_r | the axle | white |
| [`neck.stl`](DO/neck.stl) | neck | the axle (the neck pivots about it); shaft on the left | grey |
| [`headbox.stl`](DO/headbox.stl) | headbox | the neck's upper axis, 157 mm above the axle | light |
| [`head_body.stl`](DO/head_body.stl), [`head_nose.stl`](DO/head_nose.stl), [`antenna.stl`](DO/antenna.stl) | head | the head's rotation centre, 28 mm above the headbox axis | white, green, dark |

Wheel radius 115.5 mm (the CAD tyre).

## Colours

Colours belong to material names, not to meshes: each visual names its material (`<material name="green"/>`), the URDF defines the default colours once at the top. To recolour a droid (yours is orange, not green):

- `colors.txt` in the model's folder, or -- to recolour a model that comes with the app without copying it -- `<name>-colors.txt` in the app's model folder (e.g. `DO-colors.txt`), with lines `green = #e07020` or `green = 0.88 0.44 0.13`. Later files win.

A part with several colours: split it into one mesh per colour (STL), or use an **OBJ with material groups** -- each `usemtl` group becomes its own part, coloured by `colors.txt` under the group's material name, else by the `.mtl` file's colour. Colours on a surface (BB-8's rings, R2-D2's panels) must be part of the surface -- separate triangles of the same shape -- not decals on top: the renderer sorts triangles by depth and can't keep a decal above the surface it lies on (see `meshgen.sphere_regions()`).

## Your own, detailed model

The models here are deliberately simple: the droids they show are other people's designs, so no CAD geometry ships with BBRemotes. Builders make detailed models from their own CAD files, for their own use, in their app's model folder:

- Monaco Deck: `~/Library/Application Support/Bavarian Builders/MonacoDeck/models/<name>/` (macOS), `~/.local/share/Bavarian Builders/MonacoDeck/models/<name>/` (Linux)
- Simulator: the same under `BBRSimulator`

A model there hides the one of the same name that comes with the app, also after an update. When the models here change (joints, sources), make yours again -- e.g. `make_from_cad.py` for D-O: it writes `model.urdf` with the current [`do_urdf.py`](DO/do_urdf.py). The apps print or show which file they loaded (the Simulator: `Model: <path>` at startup).

A model there wins over the one here with the same name. A droid that doesn't name your model (a Chopper, a droid with a generic model): choose it for that droid in Monaco Deck, Settings, Display -- the choice is kept with the droid's setup and overrides what the droid names. **Keep CAD models that aren't yours to share out of public repositories.**

**Simplest way: keep the joints, swap the meshes.** Copy the folder (e.g. [`DO`](DO/)) into the model folder and replace the STLs with your own **of the same names, in the same frames** (the tables above), or point the `mesh` elements at your files. The joints, their axes and the `bbr:source` bindings stay as they are -- and so must the joint positions: if your droid's are different (wheel radius, neck length), change them in the URDF too.

**From a CAD assembly** (what [`DO/make_from_cad.py`](DO/make_from_cad.py) does for D-O -- use it as a template):

1. **Export one STL per moving part** (and per colour, if a part has several): chassis, each wheel, neck, head, ... -- all in one coordinate system, straight from the assembly. Binary STL, any unit (the script converts).
2. **Measure the joint positions** in that coordinate system: wheel axle, neck pivot, head rotation centre. A slicer or CAD measuring tool will do; the script keeps them as constants at the top.
3. **Move each mesh into its link's frame** (subtract the joint position, rotate the axes to URDF's x forward, y left, z up, scale to metres) and write it out.
4. **Write `model.urdf`**: the links with their meshes and colours (`material`), the joints with their origins, axes and limits, and per joint the `bbr:source` that drives it (a telemetry channel, a base telemetry field, an integral, odometry -- see [doc/Droid Models and Telemetry.md](../../doc/Droid%20Models%20and%20Telemetry.md)). Copy the joint names and bindings from the model here, so the droid's telemetry drives yours unchanged.
5. **Check it:** open it in Monaco Deck (Settings, Display) or the Simulator and move each joint -- with telemetry from the droid, or the sticks without one. Wrong sign: flip the joint's `axis`. Part swings about the wrong point: the joint origin or the mesh offset is off.

Parts a mesh copy can't express (a mirrored wheel, a second antenna) are easiest in the script: mirror or move the triangles before writing.

**Size.** The apps draw on the CPU: about 300,000 triangles run smoothly on a current Mac, 400,000 is the limit. If a model is too slow on your machine, reduce it in your CAD export settings, or with a decimate tool (Blender, MeshLab; `make_from_cad.py --simplify`).
