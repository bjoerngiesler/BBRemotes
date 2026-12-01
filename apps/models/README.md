# Droid models

URDF models for the Transmitter and the Simulator, one folder per model: `<name>/model.urdf` plus its meshes. A droid names its model in the model query (e.g. `DO`); the apps look in their own model folder first (`<settings>/models/<name>/`), then here (or in `models/` next to the program, in packages).

The format is a URDF subset with one extension, `bbr:source`, per joint: where the joint's value comes from -- an extended telemetry channel, a base telemetry field, an integral of one, or the odometry position. See `Documentation/Droid Models and Telemetry.md`.

- **DO** -- a mock D-O: solid shapes that look roughly like D-O, no CAD geometry. `make_model.py` writes the STLs and `model.urdf`. Joints: `base_x`, `base_y`, `base_yaw`, `base_roll`, `base_pitch` (chassis = IMU), `wheel_l`, `wheel_r` (relative to the chassis), `neck` (relative to the chassis), `head_heading`, `head_roll`, `head_pitch`. Conventions: ROS REP-103 (x forward, y left, z up, radians, metres).

**Real meshes:** copy the folder into the app's model folder and replace the STLs with ones of the same names, each in its link's frame (origin and axes as in `make_model.py`), or change the `mesh` elements to your file names. Keep CAD models that aren't yours to share out of public repositories.
