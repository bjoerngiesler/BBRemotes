# Droid models and telemetry

Design, 2026-12-01. The first version is built (see "Implementation" at the end); the decisions taken are marked.

## Why

Two things we want next need the same foundation:

1. **An animated droid in Monaco Deck.** Today Monaco Deck shows the D-O model with moving head, neck, chassis and wheels only because that knowledge is hard-coded; any other droid, loaded from an STL or OBJ file, is a rigid block. An STL holds triangles and nothing else -- no parts, no axes, no hierarchy -- so no interface can animate it.
2. **Sim-to-real alignment.** The simulation should drive a real droid with the same inputs, record what the droid does, and fit the simulation's parameters (masses, friction, motor and servo figures) until both behave alike. That needs telemetry at joint level, at higher rates, with a clear assignment of every value to a joint.

Both need (a) a description of a droid's kinematics that is data, not code, and (b) telemetry that says what each value is.

## Where we are

- **DroidView** (3D view shared by Monaco Deck and Simulator) recognises fixed part names -- `wheelL/R`, `tyreL/R`, `chassis`, `neck`, `head` -- and moves each in code: wheels about the axle, chassis and neck about the axle, the head with YXZ Euler angles about a pivot. The only value from the model file is the head pivot. `DroidView::Pose` has named D-O fields (`headPitch`, `neckTilt`, `bodyTilt`, ...), not joints.
- **The Simulator** maps its state variables to that pose by hand.
- **Telemetry** is the state packet (`MStatePacket`, 9 of the packet's 16 payload bytes): status of battery, drive, servos and droid; drive mode; speed over ground (mm/s); IMU pitch, roll and heading (10 bit each); battery current and voltage. 59 bits are unused. It goes to the paired nodes, at 25 Hz from D-O (BBDroids `DODroid`) and the native simulator (10 Hz from the browser simulations). Since BBRemotes d377a12 it goes out without acknowledgement on XBee (acknowledged traffic in both directions stalled the control stream).
- **Configuration over Monaco** already has two self-describing registries a configurator can query: the receiver's inputs and mixes, and the parameter registry (groups, typed values, ranges, help).

## Two tiers of telemetry

**Base telemetry -- every transport, including XBee.** The state packet as it is: speed over ground, IMU pitch, roll and heading, drive mode, status, battery. About 25 Hz, best effort. This is enough for a game-controller interface for D-O, BB-8 and simpler convention droids: the model turns with the heading, tilts with pitch and roll, the wheels turn with the speed, an arrow shows the speed, status and battery show in the corner. It stays the only telemetry on "weak" links. Extended telemetry on XBee was not a goal at first (superseded, see **Decided** below): its 250 kbit/s are shared with the control packets, and acknowledged traffic in both directions already proved fragile there.

**Extended telemetry -- ESP-NOW, UDP, USB/serial.** Self-describing channels (below) at higher rates, with time stamps from the droid's clock. ESP-NOW is the radio of choice; UDP for droids on Wi-Fi and for the Simulator; a serial/USB link or on-droid logging for identification runs that need more than the radio carries. A transport says whether it supports extended telemetry; on others a droid only sends base telemetry.

One optional addition to base telemetry, cheap enough for XBee: echo something that identifies the last control packet received, in some of the 59 unused bits. Monaco Deck could then show the real round-trip latency of every link, and recordings could align inputs and responses exactly. Open: the control packets' own sequence number has only 3 bits, too coarse; this needs its own counter or a time reference (see open questions).

**Decided:** base telemetry stays as it is (attitude, speed over ground, battery, status). Extended telemetry isn't blocked on XBee: a stream there competes with the control packets for 250 kbit/s (low frame rate, possibly stuttering control), and Monaco Deck warns, but it's the user's call. (`Protocol::supportsExtendedTelemetry()` lets a transport refuse streams; all Monaco transports accept them.)

## Droid model: a URDF subset with bindings

A droid model is a URDF file plus its mesh files. Why URDF rather than a format of our own:

- **CAD exporters exist** (Onshape-to-robot, Fusion 360 and SolidWorks exporters, Blender/Phobos): builders get from their CAD to a model without writing it by hand.
- **It carries what sim-to-real needs:** mass, centre of mass and inertia per link. The file that animates the droid in Monaco Deck is also the starting point for the Simulator's physics parameters.
- **It has primitive geometry** (box, cylinder, sphere): a simple droid needs no mesh files at all. The models that come with the apps (D-O, BB-8, R2-D2) are simple shapes; a builder's CAD D-O is a URDF with the builder's meshes and the same structure (which stay out of the public repository).

Supported subset: `link` (`visual` with `origin`, `geometry` -- `mesh` (STL, OBJ), `box`, `cylinder`, `sphere` -- and `material` colour; `inertial`), `joint` of type `fixed`, `revolute`, `continuous` and `prismatic` (`parent`, `child`, `origin` xyz/rpy, `axis`, `limit`). Coordinates as URDF defines them (x forward, y left, z up, metres, radians); DroidView converts to its own frame.

What URDF lacks is where a joint's value comes from. That is a small extension element per joint; standard URDF parsers ignore unknown elements (as ROS does with `<gazebo>`):

```xml
<joint name="neck" type="revolute">
  <parent link="axle"/> <child link="neck"/>
  <origin xyz="0 0 0"/> <axis xyz="0 1 0"/>
  <limit lower="-0.8" upper="0.8"/>
  <bbr:source telemetry="neck.pos"/>
  <bbr:source input="nod" scale="-0.46"/>      <!-- fallback: commanded value through the droid's mix; 45 deg neck range / gear 1.69 -->
</joint>

<joint name="wheelL" type="continuous">
  <parent link="axle"/> <child link="wheelL"/>
  <axis xyz="0 1 0"/>
  <bbr:source telemetry="wheelL.angle"/>
  <bbr:source integrate="state.speed" scale="7.94"/>   <!-- fallback: speed over ground / wheel radius -->
</joint>
```

Sources of a joint value, tried in order until one has data:

| Source | Meaning |
|---|---|
| `telemetry="<channel>"` | an extended telemetry channel (by name) |
| `state="speed\|pitch\|roll\|heading"` | a base telemetry field |
| `integrate="<source>"` | the integral of a source (e.g. wheel angle from speed) |
| `odometry="x\|y"` | position over ground, integrated from speed and heading |
| `input="<input>"` | the droid's input as computed from what Monaco Deck sends, through the droid's mix -- "what I command" (not built yet, see open question 4) |
| (none) | the joint stays at its zero position |

**Cutaway views.** A link can say how it appears in the side and front views (orthographic elevations fixed to
the droid, in the Simulator; Monaco Deck can use the same): `<bbr:cutaway role="shell"/>` cuts away its half
towards the viewer (BB-8's ball), `<bbr:cutaway role="inside"/>` shows it only in those views (the mechanism
inside a shell: BB-8's frame and counterweight, which the normal view would show through the depth sort's
seams). Links without it look the same in every view.

```xml
<link name="ball"> ...visuals... <bbr:cutaway role="shell"/></link>
<link name="weight"> ...visuals... <bbr:cutaway role="inside"/></link>
```

The root link's attitude comes from base telemetry (heading, pitch, roll) unless the model binds it otherwise; for D-O, `state.pitch` binds to the chassis joint, since the IMU sits in the chassis, not on the whole droid.

DroidView then becomes generic: parse the model, compute forward kinematics every frame, draw. The D-O-specific part names and the named pose fields go away; the Simulator writes joint values by name.

## Extended telemetry: a channel registry

The same pattern as inputs and parameters, a third registry next to them:

- **On the droid:** channels are declared once, in groups, like parameters -- group and name (`body.neck_rel`, `drive.wheelL_vel`, ...; the characters of packed names, so `_` instead of `.` inside a name), unit and scale (value per integer step on the wire):
  ```cpp
  TelemetryGroup& drive = TelemetryRegistry::global().group("drive");
  drive.add("wheelL_ang", TELEM_UNIT_RAD, 0.001f, [&]{ return encL.angle(); })
       .add("wheelL_vel", TELEM_UNIT_RAD_S, 0.001f, [&]{ return encL.rate(); });
  ```
- **Conventions (decided):** ROS REP-103 -- x forward, y left, z up, angles counter-clockwise about the axis, radians, metres -- in channels and models alike, so a model's bindings take channel values as they are.
- **Discovery:** a configurator asks for the number of channels and each channel's description with config requests, as for inputs and parameters. Channel names use the same packed 6-bit names (up to 17 characters).
- **Data (decided):** the fixed 18-byte Monaco packet, several per frame. A telemetry packet is an MPacket of type STATE with the header's `extended` bit (old nodes never ask for a stream, so they never get one). Payload (16 bytes): 16-bit time stamp (sender's clock, ms; wraps every 65.5 s, enough for a receiver that locks onto it with a PLL), 8-bit frame counter, 4-bit packet number and 4-bit packet count, six 16-bit values -- up to 16 packets, i.e. 96 channels, per frame.
- **Subscription (decided, for now):** the droid streams all its channels; the configurator picks only the rate (CONFIG_TELEM_STREAM). The stream goes to the requester, stops after 5 s unless renewed, and a droid serves up to 4 subscribers. Picking channels can come later.
- **The Simulator gets the same registry.** As with parameters, Monaco Deck then can't tell simulation and droid apart, and a sim-to-real comparison works on the same channel names on both sides.

Rough budget on ESP-NOW: 12 channels at 100 Hz are 200 packets/s of 18 bytes, on a link that carries the 50 control packets/s with lots of room. For identification runs at higher rates, the droid logs to its own storage and transfers the log afterwards; the log uses the same channel definitions.

## Which model belongs to which droid

**Decided:** two ways, the second as the fallback.

- **Model query** (CONFIG_GET_MODEL): the droid answers its droid type and a model name (17 characters, e.g. `DO`); Monaco Deck looks for `<name>/model.urdf` in the app's model folder (a builder's own models, e.g. with real meshes), then in the models that come with the app ([`apps/models`](../apps/models/)).
- **Droid type** (`DroidType`): R2 type differential, D-O type 1-axis balancing, BB-8 type 2-axis balancing, 2-legged, 4-legged, humanoid, virtual (simulator/supervisor), mouse droid type steered (car-like steering, added 2026-12-08: older apps show it as "unknown"). It goes out in discovery, in the `stationDetail` byte (which was meant for this but got lost: `NodeDescription` doesn't store it -- the protocol keeps it per discovered node, `Protocol::discoveredDroidType()`), and comes with the model query. A display can pick a generic model by type when the droid names none. Monaco Deck does (`genericDroidModel()`): the droid's model if it names one and the Deck has it, else differential R2, 1-axis balancing DO, 2-axis balancing BB8, steered MSE6, D-O for the other types.

The builder can still choose a model by hand, **per droid** (Monaco Deck: Settings, Display, or "Choose model..." in the Telemetry tab; kept in the droid's setup), which then wins over what the droid names -- for droids without a generic model (Chopper, ...) or a builder's own, detailed one. A model from the model folders is kept by its name (looked up like an announced name: the builder's folder first), a single OBJ/STL file by its path. Models of public droids ship with the apps; builders' own CAD models stay local.

## In Monaco Deck

- **Joints** take their values through the source chain above. A droid on XBee, with base telemetry only, still drives an animated model: attitude from pitch/roll/heading, wheels from speed, head and neck from the commanded inputs.
- **Ghost pose:** where a joint has both a reported and a commanded value, the commanded pose can be drawn translucent over the reported one -- shows lag and what the droid can't follow.
- **Driving display:** speed arrow, heading, status and battery from base telemetry, independent of the model.

## In the Simulator, and sim-to-real

- The Simulator loads the same model for drawing and serves the channel registry with its simulated values.
  Besides the 3D view it draws the model in side and front cutaway views (V toggles them), driven by the same
  channels -- so Monaco Deck could show the same views from the real droid's telemetry.
- The URDF's inertial data seeds the simulation's physics parameters. The D-O simulation is a reduced planar model with its own parameters (chassis pendulum, neck, wheels), so this is a mapping per droid, not a generic multibody simulation. A generic engine that reads URDF or MJCF (e.g. MuJoCo) is a possible later step, not part of this.
- **Sim-to-real loop:** the Simulator acts as the transmitter for the real droid and runs its own simulated droid on the same inputs; both record the same channels (droid over ESP-NOW or its log; the echoed control sequence number aligns inputs and responses); a fit adjusts the physics parameters to minimise the difference; the Simulator's Physics tab shows and keeps the result.

## Where it lives

Following the planned repository split: the generic parts -- URDF loader and generic DroidView, the channel registry and its protocol, Monaco Deck's use of both -- belong to BBRemotes (or Monaco Deck's repository). Droid-specific models, channel definitions in the firmware and the simulations belong to BBDroids.

## Open questions

1. **Control echo:** how to identify the last control packet in base telemetry with few bits (the packets' 3-bit sequence number is too coarse) -- an own counter, or time-based?
2. **Time sync:** built for display in Monaco Deck (`TelemetryPlayback`, a jitter buffer). Frames play back on the sender's clock, behind the least-delayed frame by one period plus the worst recent jitter, interpolated between frames; the playback clock may run up to 3 % fast or slow to follow, but never jumps; over a lost frame it carries on along the last two frames for one interval. Base telemetry has no time stamp: a regular sender clock is rebuilt from its arrivals (period and phase tracked slowly), which in tests smooths as well as a real clock. Mapping to simulation time (sim-to-real fitting) is still open.
3. **Channel selection:** subscribing to a subset of channels, for droids with many.
4. **Commanded fallback:** the `input` binding source (a joint following what the transmitter commands, through the droid's mix) isn't built yet.
5. **Format details:** whether to also accept glTF (good for visuals, but no inertia) next to URDF.

## Suggested steps

1. Generic DroidView with a URDF subset; the simple D-O and the CAD D-O as the first two models; Monaco Deck and Simulator use it (no visible change, but no hard-coded parts).
2. Base telemetry bindings in Monaco Deck (attitude, wheel speed, speed arrow) and `info.model` -- animated models for every droid with base telemetry, XBee included.
3. Optional: control sequence echo in the state packet (latency display).
4. Channel registry and extended telemetry protocol in BBRemotes, the Simulator as the first sender, Monaco Deck as the first viewer (live plots).
5. D-O (BBDroids `DODroid`) as the first real sender, over ESP-NOW.
6. Sim-to-real recording and parameter fit.

## Implementation (2026-12-01)

- **BBRemotes library:** [`BBRTelemetry.h`](../src/BBRTelemetry.h) (TelemetryRegistry, groups, channels, units, `RemoteTelemetryChannel`, `TelemetryFrame`); `DroidType` in [`BBRTypes.h`](../src/BBRTypes.h); config types 18-24 and `MTelemetryPacket` in [`BBRMPacket.h`](../src/MCS/BBRMPacket.h); in `MProtocol`: serving the queries, sending streams from `step()` with leases, assembling received frames (`setTelemetryFrameCallback()`), and the client calls `retrieveTelemetryChannels()`, `retrieveModel()`, `requestTelemetryStream()`. `make check` in [`apps/MonacoHostTools`](../apps/MonacoHostTools/) tests model query, channel list and stream (monaco_rx as sender, monaco_tx as receiver).
- **Model:** [`apps/models/DO`](../apps/models/DO/) -- a mock D-O (solid shapes, no CAD geometry) written by `make_model.py`: one STL per coloured part in its link's frame, and `model.urdf` with the base joints (`base_x`, `base_y`, `base_yaw`, `base_roll`, `base_pitch`) and all joints of the simulation (`wheel_l/r`, `neck`, `head_heading/roll/pitch`), each with bindings to the simulator's channels and to base telemetry. For real meshes: a copy of the folder in the app's model folder, with STLs of the same names in the same frames.
- **DroidView** (shared by Monaco Deck and Simulator): loads the URDF subset (`UrdfModel`), draws it with joint values by name (forward kinematics). `ModelAnimator` turns telemetry into joint values through the bindings (telemetry channel, base telemetry, integral, odometry).
- **Simulator:** 26 channels in groups `base`, `body`, `drive`, `head`, `ctrl` (REP-103); droid type D-O, model `DO`; draws itself through the same model and animator from its own channels -- exactly what a transmitter does with the stream.
- **Monaco Deck:** after pairing it asks for model and channels; keeps the stream up at the rate chosen in the new Telemetry tab (off, 10, 25, 50, 100 Hz; saved), which also shows droid type, model, base telemetry, stream statistics and all channel values; the stage shows the droid's URDF model, animated from extended telemetry, else from base telemetry, else as a preview from the sticks. With several paired nodes it talks to the one that sends telemetry.
- **D-O** (BBDroids `DODroid/src/DODroidTelemetry.cpp`): the Simulator's 26 channels with the same names, units and signs, plus `ctrl.rot_setpoint`, `ctrl.heading_err` and `ctrl.gyro_bias` (29 in all), droid type D-O, model `DO`. Wheel angles from the encoders, head and neck from the servos' present positions (neck through an assumed gear of 1.69, `NECK_GEAR`), base x/y integrated from encoder speed along the IMU heading. Over XBee: 5 packets per frame, so keep the rate low (10-25 Hz).
- **Measured** (Simulator to Monaco Deck over UDP loopback): 26 channels in 5 packets per frame, 25 frames/s, 100 % complete, 125 packets/s, 2.2 kB/s payload.

### Adding telemetry to a droid (e.g. D-O)

```cpp
protocol->setDroidType(bb::rmt::DROID_TYPE_BALANCING_1AXIS);
protocol->setModelName("DO");                       // apps/models/DO/model.urdf
TelemetryGroup& body = TelemetryRegistry::global().group("body");
body.add("pitch", TELEM_UNIT_RAD, 0.001f, [] { return imuPitchDeg * DEG_TO_RAD; })   // + = nose down
    .add("neck_rel", TELEM_UNIT_RAD, 0.001f, [] { return neckRelativeRad; });       // + = forward
TelemetryGroup& drive = TelemetryRegistry::global().group("drive");
drive.add("wheelL_ang", TELEM_UNIT_RAD, 0.001f, [] { return wrapPi(encoderL.angleRad()); })
     .add("wheelR_ang", TELEM_UNIT_RAD, 0.001f, [] { return wrapPi(encoderR.angleRad()); });
```

The names must match the model's bindings ([`apps/models/DO/model.urdf`](../apps/models/DO/model.urdf)); channels a model doesn't bind are still shown in Monaco Deck's Telemetry tab. The protocol does the rest (queries, stream, leases) in `step()`. Over XBee a stream works but competes with the control packets; ESP-NOW, UDP or a serial link are the better choice.
