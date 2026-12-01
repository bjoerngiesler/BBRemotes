# Droid models and telemetry

Design draft, 2026-12-01. Nothing of this is built yet; this document is for agreeing on the approach first.

## Why

Two things we want next need the same foundation:

1. **An animated droid in the Transmitter.** Today the Transmitter shows the D-O model with moving head, neck, chassis and wheels only because that knowledge is hard-coded; any other droid, loaded from an STL or OBJ file, is a rigid block. An STL holds triangles and nothing else -- no parts, no axes, no hierarchy -- so no interface can animate it.
2. **Sim-to-real alignment.** The simulation should drive a real droid with the same inputs, record what the droid does, and fit the simulation's parameters (masses, friction, motor and servo figures) until both behave alike. That needs telemetry at joint level, at higher rates, with a clear assignment of every value to a joint.

Both need (a) a description of a droid's kinematics that is data, not code, and (b) telemetry that says what each value is.

## Where we are

- **DroidView** (3D view shared by Transmitter and Simulator) recognises fixed part names -- `wheelL/R`, `tyreL/R`, `chassis`, `neck`, `head` -- and moves each in code: wheels about the axle, chassis and neck about the axle, the head with YXZ Euler angles about a pivot. The only value from the model file is the head pivot. `DroidView::Pose` has named D-O fields (`headPitch`, `neckTilt`, `bodyTilt`, ...), not joints.
- **The Simulator** maps its state variables to that pose by hand.
- **Telemetry** is the state packet (`MStatePacket`, 16 bytes payload): status of battery, drive, servos and droid; drive mode; speed over ground (mm/s); IMU pitch, roll and heading (10 bit each); battery current and voltage. 37 bits are unused. It goes to the paired nodes, at 10 Hz in the simulations. Since BBRemotes d377a12 it goes out without acknowledgement on XBee (acknowledged traffic in both directions stalled the control stream).
- **Configuration over Monaco** already has two self-describing registries a configurator can query: the receiver's inputs and mixes, and the parameter registry (groups, typed values, ranges, help).

## Two tiers of telemetry

**Base telemetry -- every transport, including XBee.** The state packet as it is: speed over ground, IMU pitch, roll and heading, drive mode, status, battery. About 10 Hz, best effort. This is enough for a game-controller interface for D-O, BB-8 and simpler convention droids: the model turns with the heading, tilts with pitch and roll, the wheels turn with the speed, an arrow shows the speed, status and battery show in the corner. It stays the only telemetry on "weak" links. Extended telemetry on XBee is not a goal: its 250 kbit/s are shared with the control packets, and acknowledged traffic in both directions already proved fragile there.

**Extended telemetry -- ESP-NOW, UDP, USB/serial.** Self-describing channels (below) at higher rates, with time stamps from the droid's clock. ESP-NOW is the radio of choice; UDP for droids on Wi-Fi and for the Simulator; a serial/USB link or on-droid logging for identification runs that need more than the radio carries. A transport says whether it supports extended telemetry; on others a droid only sends base telemetry.

One optional addition to base telemetry, cheap enough for XBee: echo the sequence number of the last control packet received (8 bits of the unused 37). The Transmitter could then show the real round-trip latency of every link, and recordings could align inputs and responses exactly.

## Droid model: a URDF subset with bindings

A droid model is a URDF file plus its mesh files. Why URDF rather than a format of our own:

- **CAD exporters exist** (Onshape-to-robot, Fusion 360 and SolidWorks exporters, Blender/Phobos): builders get from their CAD to a model without writing it by hand.
- **It carries what sim-to-real needs:** mass, centre of mass and inertia per link. The file that animates the droid in the Transmitter is also the starting point for the Simulator's physics parameters.
- **It has primitive geometry** (box, cylinder, sphere): a simple droid needs no mesh files at all -- the simple built-in D-O becomes a URDF of primitives, the CAD D-O a URDF with the builder's meshes (which stay out of the public repository, as today).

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
| `input="<input>"` | the droid's input as computed from what the Transmitter sends, through the droid's mix -- "what I command" |
| (none) | the joint stays at its zero position |

The root link's attitude comes from base telemetry (heading, pitch, roll) unless the model binds it otherwise; for D-O, `state.pitch` binds to the chassis joint, since the IMU sits in the chassis, not on the whole droid.

DroidView then becomes generic: parse the model, compute forward kinematics every frame, draw. The D-O-specific part names and the named pose fields go away; the Simulator writes joint values by name.

## Extended telemetry: a channel registry

The same pattern as inputs and parameters, a third registry next to them:

- **On the droid:** channels are declared once, like parameters -- name (`neck.pos`, `wheelL.vel`, `motorL.current`, `motorL.pwm`, `imu.pitch`, ...), unit, scale (value per integer step) and nominal rate:
  ```cpp
  TelemetryRegistry& tel = TelemetryRegistry::global();
  tel.add("neck.pos", "rad", 0.001f, [&]{ return neck.presentPosition(); });
  tel.add("wheelL.vel", "m/s", 0.001f, [&]{ return encL.speed(); });
  ```
- **Discovery:** a configurator asks for the number of channels and each channel's description with config requests, as for inputs and parameters. Channel names use the same packed 6-bit names (up to 17 characters).
- **Data:** the configurator subscribes to a set of channels at a rate; the droid sends data packets with a time stamp (droid clock, ms) and the values as scaled 16-bit integers. In the fixed 18-byte Monaco packet that is a 4-byte time stamp plus 6 values per packet; more channels take several packets per sample. Whether ESP-NOW and UDP should get a longer frame for this (ESP-NOW frames carry up to 250 bytes) is an open question below.
- **The Simulator gets the same registry.** As with parameters, the Transmitter then can't tell simulation and droid apart, and a sim-to-real comparison works on the same channel names on both sides.

Rough budget on ESP-NOW: 12 channels at 100 Hz are 200 packets/s of 18 bytes, on a link that carries the 50 control packets/s with lots of room. For identification runs at higher rates, the droid logs to its own storage and transfers the log afterwards; the log uses the same channel definitions.

## Which model belongs to which droid

No protocol change needed: droids publish a read-only string parameter `info.model` (e.g. `DO_JamesB_Evo3`), and the Transmitter looks for a model of that name in its model folder (`<settings>/models/<name>/model.urdf`). The user can still choose a model by hand, as today. Models of public droids can ship with the Transmitter; builders' own CAD models stay local.

## In the Transmitter

- **Joints** take their values through the source chain above. A droid on XBee, with base telemetry only, still drives an animated model: attitude from pitch/roll/heading, wheels from speed, head and neck from the commanded inputs.
- **Ghost pose:** where a joint has both a reported and a commanded value, the commanded pose can be drawn translucent over the reported one -- shows lag and what the droid can't follow.
- **Driving display:** speed arrow, heading, status and battery from base telemetry, independent of the model.

## In the Simulator, and sim-to-real

- The Simulator loads the same model for drawing and serves the channel registry with its simulated values.
- The URDF's inertial data seeds the simulation's physics parameters. The D-O simulation is a reduced planar model with its own parameters (chassis pendulum, neck, wheels), so this is a mapping per droid, not a generic multibody simulation. A generic engine that reads URDF or MJCF (e.g. MuJoCo) is a possible later step, not part of this.
- **Sim-to-real loop:** the Simulator acts as the transmitter for the real droid and runs its own simulated droid on the same inputs; both record the same channels (droid over ESP-NOW or its log; the echoed control sequence number aligns inputs and responses); a fit adjusts the physics parameters to minimise the difference; the Simulator's Physics tab shows and keeps the result.

## Where it lives

Following the planned repository split: the generic parts -- URDF loader and generic DroidView, the channel registry and its protocol, the Transmitter's use of both -- belong to BBRemotes (or the Transmitter's repository). Droid-specific models, channel definitions in the firmware and the simulations belong to BBDroids.

## Open questions

1. **Frame size for extended telemetry:** stay with the fixed 18-byte packet (simple, every transport the same; 6 values per packet) or allow longer frames on ESP-NOW and UDP (fewer packets, but a second packet format)?
2. **Subscription model:** the configurator picks channels and rate, or the droid streams a fixed set it declares? Picking is more flexible; a fixed set is simpler on small controllers.
3. **Time base:** is the droid's millisecond clock enough for identification, or do we need a sync exchange to map it to the receiver's clock?
4. **Model distribution:** model folder plus `info.model` only, or also a way for a droid to point at a URL?
5. **Format details:** XML namespace and attribute names of `bbr:source`; whether to also accept glTF (good for visuals, but no inertia) next to URDF.

## Suggested steps

1. Generic DroidView with a URDF subset; the simple D-O and the CAD D-O as the first two models; the Transmitter and Simulator use it (no visible change, but no hard-coded parts).
2. Base telemetry bindings in the Transmitter (attitude, wheel speed, speed arrow) and `info.model` -- animated models for every droid with base telemetry, XBee included.
3. Optional: control sequence echo in the state packet (latency display).
4. Channel registry and extended telemetry protocol in BBRemotes, the Simulator as the first sender, the Transmitter as the first viewer (live plots).
5. NewDODroid as the first real sender, over ESP-NOW.
6. Sim-to-real recording and parameter fit.
