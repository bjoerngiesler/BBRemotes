# Droid models

URDF models for Monaco Deck and the Simulator, one folder per model: `<name>/model.urdf` plus its meshes. A droid names its model in the model query (e.g. `DO`); the apps look in their own model folder first (`<settings>/models/<name>/`), then here (or in `models/` next to the program, in packages).

The format is a URDF subset with one extension, `bbr:source`, per joint: where the joint's value comes from -- an extended telemetry channel, a base telemetry field, an integral of one, or the odometry position. See `Documentation/Droid Models and Telemetry.md`.

- **DO** -- a mock D-O: solid shapes that look roughly like D-O, no CAD geometry. `make_model.py` writes the STLs and `model.urdf`. Joints: `base_x`, `base_y`, `base_yaw`, `base_roll`, `base_pitch` (chassis = IMU), `wheel_l`, `wheel_r` (relative to the chassis), `neck` (relative to the chassis), `head_heading`, `head_roll`, `head_pitch`. Conventions: ROS REP-103 (x forward, y left, z up, radians, metres).

## Your own, detailed model

The models here are deliberately simple: the droids they show are other people's designs, so no CAD geometry ships with BBRemotes. Builders make detailed models from their own CAD files, for their own use, in their app's model folder:

- Monaco Deck: `~/Library/Application Support/Bavarian Builders/MonacoDeck/models/<name>/` (macOS), `~/.local/share/Bavarian Builders/MonacoDeck/models/<name>/` (Linux)
- Simulator: the same under `BBRSimulator`

A model there wins over the one here with the same name. **Keep CAD models that aren't yours to share out of public repositories.**

**Simplest way: keep the joints, swap the meshes.** Copy the folder (e.g. `DO`) into the model folder and replace the STLs with your own of the same names, or point the `mesh` elements at your files. Each mesh must be in its link's frame (origin and axes as in `make_model.py`); the joints, their axes and the `bbr:source` bindings stay as they are.

**From a CAD assembly** (what `DO/make_from_cad.py` does for D-O -- use it as a template):

1. **Export one STL per moving part** (and per colour, if a part has several): chassis, each wheel, neck, head, ... -- all in one coordinate system, straight from the assembly. Binary STL, any unit (the script converts).
2. **Measure the joint positions** in that coordinate system: wheel axle, neck pivot, head rotation centre. A slicer or CAD measuring tool will do; the script keeps them as constants at the top.
3. **Move each mesh into its link's frame** (subtract the joint position, rotate the axes to URDF's x forward, y left, z up, scale to metres) and write it out.
4. **Write `model.urdf`**: the links with their meshes and colours (`material`), the joints with their origins, axes and limits, and per joint the `bbr:source` that drives it (a telemetry channel, a base telemetry field, an integral, odometry -- see `Documentation/Droid Models and Telemetry.md`). Copy the joint names and bindings from the model here, so the droid's telemetry drives yours unchanged.
5. **Check it:** open it in Monaco Deck (Settings, Display) or the Simulator and move each joint -- with telemetry from the droid, or the sticks without one. Wrong sign: flip the joint's `axis`. Part swings about the wrong point: the joint origin or the mesh offset is off.

Parts a mesh copy can't express (a mirrored wheel, a second antenna) are easiest in the script: mirror or move the triangles before writing.

**Size.** The apps draw on the CPU: about 300,000 triangles run smoothly on a current Mac, 400,000 is the limit. If a model is too slow on your machine, reduce it in your CAD export settings, or with a decimate tool (Blender, MeshLab; `make_from_cad.py --simplify`).
