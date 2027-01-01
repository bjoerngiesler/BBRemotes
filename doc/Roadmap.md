# BBRemotes roadmap

What is still open, and what was done for 1.0. The open tasks are written for whoever picks them up (people or
Claude Code): each names the files to start from, what to do and how to verify it. Keep the existing code style.

How the finished parts work is described in [Protocol.md](Protocol.md), [Safety.md](Safety.md) and
[Security.md](Security.md). The task numbers (S1..S12, V1..V3, T1, E1, A1, R1..R3, P1, P2, X1, W1) are kept so that older
commits and notes still make sense.

Wire-format changes go into **one** format change per protocol version, so compatibility breaks once, not once
per feature.

---

## Open

### E1. Encryption: the rest

Transport encryption and password pairing are done for ESP-NOW (see "Done in 1.0" below). Open:

- **XBee encryption: next version, no protocol change.** Code is in (`BBR_XBEE_ENCRYPTION`, off): EE=1 garbles
  frames in MM=0, ATCH times out in MM=2 on XBee 3 802.15.4 firmware 200D.
- BLE bonding.
- A droid of the remotes' link type shares "default", so a remote keeps one ESP-NOW droid at a time (the
  factory has one protocol per type); several would need a second ESP-NOW protocol on the same radio.
- Optional: a configurator changes a droid's password (NVS, overriding the compiled key).

### S6. Default timeout: measure false timeouts

The examples use 0.25 s (README, "A minimal droid", explains the trade-off) and `Protocol::linkStats(addr)` reports
link quality. Still open: before settling on 0.25 s, measure false timeouts on ESP-NOW and XBee in a busy 2.4 GHz
band (Björn).

Optional: switch the remotes' signal widgets ([UI.cpp](../apps/MonacoRemotes/src/UI/UI.cpp)) to `linkStats()`.

### S12. One active transmitter: check on the hardware

Done in the library and the apps (see below). Still to check on the hardware: the "Not active / Hold any button
2s" message on the remote's display, and that holding a button on the inactive remote doesn't trigger anything
unwanted on the remote itself.

### R3. Maintainability (no rush)

Large files: [src/MCS/BBRMProtocol.cpp](../src/MCS/BBRMProtocol.cpp) (~1500 lines), [host/ble_bluez.cpp](../host/ble_bluez.cpp) (~1200),
[apps/MonacoRemotes/src/RemoteSubsys.cpp](../apps/MonacoRemotes/src/RemoteSubsys.cpp) (~1400), [apps/MonacoDeck/src/main.cpp](../apps/MonacoDeck/src/main.cpp) (~1200).
Split along natural seams (pairing, config, telemetry; UI panels) when they next need larger changes, not as a
separate refactoring.

### P1. Spektrum satellite receiver

A Spektrum (or Orange/Lemon) satellite receiver is a small DSSS receiver with a one-way serial output. It is bound
to a Spektrum transmitter once, using a regular Spektrum receiver that can be unplugged afterwards, and then
streams the transmitter's channels to whatever reads its serial line. Wrapped as a receiver-only `Protocol`, it
lets a droid take a Spektrum transmitter with a small code change: the droid creates this protocol instead of (or
next to) its Monaco one, and its inputs and mixes stay the same.

- Start from future/SpektrumRC (an old, untested Arduino library from about 2010): frame parsing and sanity checks.
  To change: it syncs on the gap between frames by blocking in `delay(1)` loops (up to 30 ms), which `step()`
  can't do. Detect the gap without blocking (time stamps of arriving bytes, or the UART's idle/RX timeout on the
  ESP32). It also relies on pre-1.0 Arduino `flush()` discarding input (today it waits for output), and accepts
  only system byte 0x01 (DSM2, 1024 steps, 10-bit channel words); 2048-step and DSMX frames need the 11-bit
  layout as well.
- New `SpektrumProtocol` (+ `SpektrumReceiver`) for the reserved `SPEKTRUM_DSSS` type, under `src/Spektrum/`,
  behind a `BBR_HAS_SPEKTRUM` switch. Receiver only: `createTransmitter()` returns `nullptr`,
  `numTransmitterTypes()` 0. See "A protocol of its own" in [CONTRIBUTING.md](../CONTRIBUTING.md), especially the receiver
  requirements.
- Serial port and pins as protocol settings (`protocolSpecific`), or a setup callback like
  `MUDPProtocol::setNetworkSetupCallback()`. Frame format, check against a real satellite: 115200 8N1, a 16-byte
  frame every 11 or 22 ms, 2 bytes header (fades, system: DSM2 / DSMX, 1024 or 2048 steps), then 7 channel words
  with the channel number in the upper bits. Detect the resolution from the header.
- Map Spektrum channels to the Monaco axis IDs (throttle, aileron, elevator, rudder to the gimbal axes, the switches
  to buttons), so default mixes written for the Monaco remotes work unchanged. The mapping can be changed, and
  `neutralAxisValue()` gives "off" for the switch channels.
- Pairing: there's nothing to negotiate, because the bind lives in the satellite. Discovery offers one node for the
  serial port, and pairing records it. The usual safety still applies: `commHappened()` per valid frame, failsafe
  when the frames stop (a satellite stops sending as soon as it loses the signal, so the comm timeout catches a
  lost link without special handling), `deliver()` for re-arming at neutral.
- One-way link: no configurator, no telemetry, no parameters. Mixes come from the droid's defaults or its
  storage. Document that in [Safety.md](Safety.md) and [Security.md](Security.md).
- Optional: bind directly with the pulse sequence on the data line at power-up, as flight controllers do, so no
  Spektrum receiver is needed.

Verify: host test with recorded satellite frames (golden bytes for 1024 and 2048 resolution, failsafe when the
frames stop, arming at neutral); on hardware, drive examples/MCSReceiver or a droid with a Spektrum
transmitter through a satellite.

#### The other way round: a Monaco satellite

A small board (e.g. a XIAO ESP32-S3) that pairs with the Monaco remotes or the Deck like any receiver and writes
Spektrum satellite frames on its serial TX. It drops in where a real Spektrum satellite sits, so any flight
controller or droid board that reads a satellite takes Monaco remotes without a code change.

- Shares the frame code with the receiver side above (encode and decode of the same format), and is tested against it:
  frames our encoder writes must decode to the same channels.
- Settings: resolution (1024 / 2048 steps), frame period (11 / 22 ms), channel mapping (Monaco axes to Spektrum
  channels, buttons to switch channels), baud rate (115200 is standard; a lower rate as an option for hosts whose
  UART also drives slower devices, e.g. 9600 shared with a Sabertooth: a 16-byte frame takes 16.7 ms, so it fits a
  22 ms period).
- Safety: the format has no E-stop. On an E-stop or a lost link the satellite stops sending frames, as a real one
  does when it loses its transmitter; the host's failsafe takes over. Document that in Safety.md.
- Wiring: our 3.3 V TX into the host's RX; satellites are 3.3 V devices anyway.

Verify: host test with the receiver side; on hardware, a Monaco satellite into the Spektrum receiver protocol on a
second board, then into a flight controller or droid board that reads satellites.

### P2. Protocols from outside the library

**Done:** `ProtocolFactory::registerProtocol()` (type, name, create, optional describe-stored), refusing taken
and invalid types; `unregisterProtocol()`, `isProtocolTypeRegistered()`, `availableProtocolTypes()`; unknown
stored types stay in storage; host test `testProtocolRegistration()`; CONTRIBUTING.md "Outside the library".
The library's own protocols keep their `switch` in the factory instead of registering: that way a firmware that
never creates protocols through the factory doesn't link them all. **Open:** the apps (below) and API stability.

First expected user: CRSF / ExpressLRS, to be contributed as a plugin by someone outside the project
([future/CRSF.md](future/CRSF.md)). The Spektrum protocols (P1) stay in the library and are done by us.

Today every protocol is wired into the library: a `ProtocolType` value in [BBRTypes.h](../src/BBRTypes.h), a `case` in
`ProtocolFactory::getOrCreateProtocol()` and `describeStoredProtocol()`, and type switches in the apps. So someone
who implements a protocol for their own radio has to change BBRemotes or fork it. An abstract factory that
protocols register with at run time would let them keep it in their own code or library.

- A registration API on `ProtocolFactory`, called once at startup before anything is loaded from storage:
  `registerProtocol(type, name, create)`, where `create` makes a new instance, and optionally a function that
  describes stored settings (the job of `MProtocol::describeStored()` today). The built-in protocols register
  through the same path, so the `switch` statements go away.
- Type IDs: `ProtocolType` is a char that is stored on the boards. Reserve a range for protocols outside the
  library, check for collisions when a protocol registers, and document how to choose a value.
- Storage: a stored block whose type isn't registered in this build stays where it is. It isn't erased, isn't
  loaded, and is listed as unknown. The `protocolSpecific` block is free-form for registered protocols as it is
  now.
- Apps: Monaco Remotes and Monaco Deck switch on the type for menus, icons and connection handling. They should ask
  the protocol instead (name, `requiresConnection()`, `receiverSideMixing()`, maybe an icon hint), so that a
  registered protocol shows up without app changes. Until then, out-of-tree protocols are for droids and custom
  transmitters, not for the apps.
- API stability: once registration exists, `Protocol`, `Transmitter` and `Receiver` (including the protected parts
  a subclass uses: `commHappened()`, `noteIncoming()`, `deliver()`, ...) become public API that third-party code
  depends on. Decide what is stable, and mark it in the headers.
- [CONTRIBUTING.md](../CONTRIBUTING.md): describe the out-of-tree route in "A protocol of its own". The safety requirements for receivers
  apply all the same.

Verify: a host test registers a test protocol from outside [`src/`](../src/), stores and reloads it through
`ProtocolFactory`, and checks that a build without that registration keeps the stored block untouched and lists
it as unknown.

### X1. Extended telemetry: standard channels and 32-bit values

Other radios bring telemetry that the state packet has no room for: CRSF (P2) carries GPS, altitude, temperature
and the like. Rather than cramming more into the state packet (59 free bits) or paging through it, these go into
extended telemetry ([BBRTelemetry.h](../src/BBRTelemetry.h)), which is already a generic, named interface. What is
missing is a fixed set of names, and values wider than 16 bits.

- **Standard channel names.** A short list of group and channel names with a fixed unit, documented in
  [Protocol.md](Protocol.md), for example group `gps` (`lat`, `lon` in deg, `alt` in m, `speed` in m/s, `heading`
  in deg, `sats`, `fix`) and group `power` (`temp` in °C, `rotation` in Hz). A CRSF receiver protocol on the droid
  fills them from the CRSF frames; the CRSF plugin on the transmitter side turns them back into CRSF frames. A
  Monaco droid that has a GPS or a temperature sensor uses the same names, so Deck and the remotes can show them
  without knowing the radio.
- **Rotation in Hz**, the SI unit; displays convert to rpm. No rpm unit in `TelemetryUnit`.
- **Resolution:** channels stay int16 fixed point (value = raw × scale, scale chosen per channel). 0.05 Hz steps
  reach 1638 Hz (98,000 rpm), 0.1 m steps ±3.2 km, 0.01 °C steps ±327 °C. Only latitude and longitude need more.
- **32-bit channels.** A 32-bit channel takes two consecutive slots in the stream frames (high half first), so the
  frames stay as they are. `TelemInfoPacket` gets a `flags` byte after `streamIndex` (it fills 8 of the config
  payload's 15 bytes), bit 0 = "32 bits, together with the next slot". Old droids answer with 0 there (the reply is
  the zeroed request, filled in place), old configurators ignore it, so no protocol version change. The second
  slot is also listed as a channel of its own (`lat.lo`): an old Deck shows two raw halves, a new one combines
  them and hides it. Latitude and longitude at 1e-7 deg (CRSF's resolution) are about 1 cm.
- [BBRTelemetry.h](../src/BBRTelemetry.h): a 32-bit `TelemetryChannel` (getter returns double or int32), encoding
  into two slots; `RemoteTelemetryChannel` and the decoder in the configurator combine them.

Verify: host test with a droid that publishes a 32-bit channel, read by a new configurator (one value, exact to
1e-7 deg) and by one that ignores the flag (two 16-bit channels, nothing else shifted); an old droid's channel
info has flags 0.

### W1. Next wire-format change

Collected here so that they go out together, with a protocol version bump and decoding by version:

- Control packet: all 11 analog axes with 10 bits (today axes 0-4 have 10, 5-9 have 8, axis 10 has 5). Costs 15
  of the 18 free bits; 3 stay free for flags.
- State packet: wider battery fields. Current 8 bits instead of 6 (0.1 A, up to 25.5 A instead of 6.3 A),
  voltage 10 bits instead of 8 (0.05 V from 0 V, up to 51 V, or 0.1 V up to 102 V). Takes 4 of the 59 free bits.

### Won't fix

- Mix outputs aren't clamped to ±1. Turning a curve up past 100 % to overdrive is by design (Björn). Droid code
  should clamp to its own limits.

---

## Done in 1.0

Short notes on what was done and where it lives; git history has the original task descriptions.

### Safety

Background: a droid that keeps driving when it no longer hears its remote is the most common real-world hazard
with large droids (100 kg R2 units driving off stage edges). Before 1.0 the library did nothing on a lost link
unless the droid's code asked it to.

- **S1. No failsafe callback, no operation.** `Protocol::failsafeMissing()`, checked first in every `step()`: a
  receiver without `setCommTimeoutWatchdog()` prints an error (rate-limited) and refuses to operate. A timeout of
  0 or less is rejected.
- **S2. The library sets inputs to failsafe values itself.** `Receiver::applyFailsafe()`, called from
  `Protocol::step()` before the watchdog callback; default is the mix with all axes neutral. `setFailsafe()`,
  `setFailsafeHold()`, `setFailsafeNeutral()`. Inputs without a mix are left alone.
- **S3. Re-arm only after neutral.** `setRequiresNeutralToArm()` (on by default for the standard drive input
  names), `isArmed()`, `setArmingDeadband()` (default 0.05). Disarmed on boot, timeout and when a transmitter is
  paired; also after an E-stop or a lost link.
- **S4. Emergency stop bit.** Control packet bit 104 (`estop`), state packet bit 11 (`estopLatched`),
  `CONFIG_RESET_ESTOP`. `Receiver::setEstopCallback()`, `triggerEstop()`, `resetEstop()`, `setRemoteEstopReset()`;
  `Transmitter::setEstop()` (sent for at least 500 ms); `Protocol::requestEstopReset()`. Remotes: both top buttons
  + Confirm on either remote (Confirm opens the menu only when pressed alone, since 1.2.0); "Clear E-Stop" in the
  droid's menu where the droid allows it. Deck: E-STOP button, L1+R1+Start, banner and reset.
- **S5. Transmitter heartbeat.** Control packet bits 105 (`heartbeatActive`) and 106..109 (`heartbeat`).
  `Transmitter::heartbeat()` marks the loop alive; the wire counter steps once per packet if it was called since
  the last one. Remotes: `Input::updateTransmitter()`; Deck: while its UI delivers input.
- **S6. Shorter default timeout, link quality.** Examples use 0.25 s; `Protocol::linkStats(addr)`; Deck warns
  "weak link". Open part above.
- **S7. Mix sanity check.** `AxisMix::restValue()`, `mixMovesAtRest()`, `isDriveInputName()`; droid console, Deck
  and the remotes' mix editor warn when a drive input's mix moves at rest. "Neutral" means 0: a drive input whose
  mix gives 0.5 at rest would use 0.5 as its failsafe value.
- **S8. Tests.** [`test/host`](../test/host/) (`make -C test/host check`, in CI); the loopback failsafe check is in
  apps/MonacoHostTools `make check`.
- **S9. Examples and docs.** Failsafe callbacks in all examples; README states what is guaranteed;
  [Safety.md](Safety.md) covers what the library can and can't do.
- **S10. Supervise the secondary remote.** Secondary packets feed the inputs only while the primary link is up
  (`Protocol::controlLinkUp()`); a separate secondary timeout calls `Receiver::applyFailsafeSecondary()`. Host test
  `testSecondary()`.
- **S11. A changed mix disarms.** `Receiver::setMix()` sets an armed drive input to failsafe and disarms it when
  its mix actually changes. Host test `testMixChange()`.
- **S12. One active transmitter.** `Protocol::activeTransmitter()`: the first transmitter heard after boot;
  another takes over by holding any button for `setTakeoverHoldTime()` (default 2 s). State packet bit 12; Deck's
  "NOT ACTIVE" banner, the remote's "Not active" message. Host test `testActiveTransmitter()`. Hardware check open
  (above).

### Protocol, tests, encryption, release

- **V1. Protocol version.** `MONACO_PROTOCOL_VERSION` = 1 in discovery, pairing request and reply;
  `PAIRING_REPLY_INCOMPATIBLE_VERSION`, `MProtocol::lastPairingError()` / `versionError()`; Deck and remotes say
  which side to update. `CONFIG_GET_VERSION` / `retrieveVersion()` (library, protocol and firmware version). The
  host tests check that `BBR_VERSION_*` in [BBRConfig.h](../src/BBRConfig.h) matches library.json and
  [library.properties](../library.properties), so bump all three together.
- **V2. Wire format independent of the compiler.** `BBR_PACKED` with `gcc_struct` where available, size and
  offset `static_assert`s in [BBRMPacket.h](../src/MCS/BBRMPacket.h), `wireFormatOK()` checked in every protocol's
  init(); MSVC refused with an #error. CI runs the golden-byte tests on Linux, macOS and Windows (MinGW-w64).
- **V3. Protocol specification.** [Protocol.md](Protocol.md), with the golden packets as worked examples.
- **T1. Host tests for the library core.** [`test/host`](../test/host/): golden bytes, Sat lines, mixes, pairing
  (with a simulated bus that can drop or change packets), parameters, storage, safety.
- **E1. Transport encryption and password pairing.** BBRCrypto (SHA-256, HMAC, PBKDF2, PairingKey); 4-packet
  handshake; link keys per pairing; encrypted ESP-NOW peers; the droid's key from `bbr_password.txt` at build time
  ([scripts/bbr_pairing_key.py](../scripts/bbr_pairing_key.py)); password on the remotes and in Deck. See
  [Security.md](Security.md). Open part above.
- **A1. Actions.** Groups of named actions, trigger / toggle / hold, owned by the receiver (`receiver->actions()`
  since 1.2.0). Deck pins them as buttons; the remotes have an Actions menu and put actions on buttons (1.2.0).
  Holds stop without renewal within 300 ms, on link loss, E-stop and takeover; renewals get no reply.
- **R1. Release cleanup.** The old `Todo` folder in Monaco Remotes removed; library.json and library.properties
  filled in; builder ID filter in discovery; README images.
- **R2. Stability matrix** in the README.
