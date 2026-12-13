# TODO for 1.0: protocol, tests, encryption, release

Tasks for Claude Code that are not safety-related; the safety tasks are in [TODO-Safety.md](TODO-Safety.md). Each task names the
files to start from, what to do and how to verify it. Keep the existing code style.

The wire-format changes (V1 here, S4 and S5 in [TODO-Safety.md](TODO-Safety.md)) go into **one** format change, so 1.0 breaks
compatibility once, not three times. Do V1 together with S4/S5.

---

## V1. Protocol version (wire format) (done)

Today neither the packet header nor the pairing packets carry a version, while the README says the protocol can
still change between versions. A remote with old firmware and a droid with new firmware fail silently.

- Add a protocol version byte to the pairing discovery and pairing request/reply packets
  (`MPairingPacket`, [src/MCS/BBRMPacket.h](../src/MCS/BBRMPacket.h)).
- On mismatch: pairing reply with a new result `PAIRING_REPLY_INCOMPATIBLE_VERSION`; Deck and remotes show
  "Droid firmware too old/new" instead of failing silently.
- Bump [`library.json`](../library.json) / [`library.properties`](../library.properties) to 1.0.0 with the release. Define in the README what 1.0 promises
  (API, wire format, or both) and how future versions handle compatibility. Remove or reword "the protocol can
  still change between versions".

Verify: host test pairing two nodes with different versions gets `PAIRING_REPLY_INCOMPATIBLE_VERSION`; Deck shows
the message.

Done: `MONACO_PROTOCOL_VERSION` = 1 (5 bits in discovery byte 4 and request byte 5, a byte in the reply). Old
nodes (version 0) say OK without checking, so the requester checks the reply's version too.
`MProtocol::lastPairingError()` / `pairingErrorText()`; Deck and remotes show "Droid firmware too old/new". README:
"Compatibility" paragraph. Version 1.0.0 in library.json, [library.properties](../library.properties) and [BBRConfig.h](../src/BBRConfig.h).

Added: paired nodes compare the protocol version the other announces (came-alive, discovery, pairing reply);
on a mismatch its packets are ignored, except pairing, until the versions match (`MProtocol::versionError()`;
Deck's status line and the remote say which side to update). `CONFIG_GET_VERSION` (26) /
`retrieveVersion()`: library version (`BBR_VERSION_*` in [BBRConfig.h](../src/BBRConfig.h)), protocol version and the firmware
version set with `setFirmwareVersion()`; Deck shows it in the model panel, the remotes on the Info screen. The
host tests check that `BBR_VERSION_*` matches library.json and [library.properties](../library.properties), so bump all three together.

## V2. Wire format independent of the compiler (done)

The packets are packed bitfield structs, some with enum bitfields. Their layout is implementation-defined; it
works with GCC/Clang on little-endian targets (ESP32, SAMD, x86, ARM Macs), but MSVC (Windows is announced)
ignores `__attribute__((packed))` and lays out bitfields differently: it would silently produce incompatible
packets.

- Either serialize explicitly (byte/bit packing functions per packet type, the structs stay as the in-memory
  representation), or at least
- add golden-byte tests (T1) that run on every compiler in CI, plus a `static_assert` per compiler where possible.
- Decide before the Windows port, ideally before 1.0.

Done (the structs stay; no explicit serializer): `BBR_PACKED` ([BBRConfig.h](../src/BBRConfig.h)) asks for GCC bit field layout with
`gcc_struct` where the compiler knows it (GCC for MinGW); Clang for MinGW needs `-mno-ms-bitfields`, MSVC is
refused with an #error. Size and offset `static_assert`s in [BBRMPacket.h](../src/MCS/BBRMPacket.h) name the fix when they fail (checked by
simulating `ms_struct`). `wireFormatOK()` checks the bit positions of every packet type against known bytes;
every protocol's init() runs it and fails if it fails, so a wrong layout can't go unnoticed on any platform. CI
runs the host tests (golden bytes) on Linux/GCC x86_64 and macOS/Clang arm64. Open: try a MinGW build when the
Windows port starts.

## V3. Protocol specification (done)

- Write [doc/Protocol.md](Protocol.md): the wire format as a standalone spec, so others can implement clients (Python, ROS, ...)
  without reading the headers:
  - packet layout byte by byte and bit by bit, for every packet type,
  - pairing flow (discovery, request, reply, introduction, unpair) as a sequence,
  - configuration and parameter packets, string chunking,
  - telemetry and extended telemetry,
  - the satellite line format,
  - versioning rules (V1), and the safety behaviour from [TODO-Safety.md](TODO-Safety.md) (timeout, re-arm, E-stop, heartbeat).
- [src/MCS/BBRMPacket.h](../src/MCS/BBRMPacket.h) currently points to the old `bjoerngiesler/Droids` wiki: point to [doc/Protocol.md](Protocol.md) instead.

Done: [doc/Protocol.md](Protocol.md), with the golden packets as worked examples; the CRC and bit layout descriptions are
checked against them. [BBRMPacket.h](../src/MCS/BBRMPacket.h) points to it.

## T1. Host tests for the library core (done)

The core is covered only indirectly today (Deck loopback `make check`, the simulator test); test/hardware only
has the NVS storage test. Add [`test/host`](../test/host/), built and run in CI next to the existing checks
([.github/workflows/build.yml](../.github/workflows/build.yml), "Tests" step):

- Golden bytes: known `MPacket`s (control, state, config, pairing, telemetry) serialize to exactly these 18 bytes,
  and deserialize back. Also `serializeSatLine()` / `deserializeSatLine()` and `SatLineReader` resync after garbage.
- Mixes: 5-point curve evaluation, add/multiply of two axes, inverted curves, edge values, deadband.
- Pairing state machine: discovery, request with right/wrong secret, already paired, unpair info, re-pair.
- Parameters: typed values with bounds, string chunking (reassembly, checksum mismatch, a value changing between
  chunks), secret parameters never sent back.
- Storage round trip on the host storage backend (pairing and mixes survive a restart).

The safety tests (S8 in [TODO-Safety.md](TODO-Safety.md)) go into the same [`test/host`](../test/host/).

Done: test/host runs in CI (golden bytes, Sat lines, mixes, safety, builder ID, link stats). A `Bus` connects
in-memory nodes so they answer each other, with a tap to drop or change packets on the way. Pairing (discovery,
roles, already paired, unpair, wrong secret, not in pairing mode, lost reply, re-pair), parameters (types, bounds,
secret never sent, configurator-only writes, string chunks: corrupted chunk, lost chunk reply, value changing
while read) and storage (round trip, other inputs, damaged block, file storage).

## E1. Transport encryption and password pairing (done, except XBee encryption)

Status (2026-12-06): done in the library, the remotes, Monaco Deck and the simulator; see [doc/Security.md](Security.md) and
[doc/Protocol.md](Protocol.md) (Keys, the pairing sequence, Sat `~key` lines). BBRCrypto (SHA-256, HMAC, PBKDF2, PairingKey);
4-packet handshake (request, challenge, proof, reply), protocol version stays 1; link keys per pairing;
ESP-NOW encrypted peers (hardware-verified: paired control at 25 Hz, a node with another key is dropped,
re-pairing persists across reboots, Deck through two SatBridges); [scripts/bbr_pairing_key.py](../scripts/bbr_pairing_key.py) as the library's
PlatformIO extraScript (droids need no platformio.ini change; the remotes set `custom_bbr_password = optional`);
the remotes' link was ESP-NOW (encrypted) in 1.0.0 and is XBee again since (most ESP32s have no external
antenna; unencrypted until XBee encryption comes, -DINTERREMOTE_TYPE='E' brings ESP-NOW back); password on the
remote (Remotes > Password..., and a prompt when a droid uses another one), passed on to the right remote.
Host tests cover the handshake and that Python and C++ derive the same key.

Open:
- **XBee encryption: next version, no protocol change.** Code is in (BBR_XBEE_ENCRYPTION, off): EE=1 garbles
  frames in MM=0, ATCH times out in MM=2 on XBee 3 802.15.4 firmware 200D.
- BLE bonding.
- A droid of the remotes' link type shares "default", so a remote keeps one ESP-NOW droid at a time (the
  factory has one protocol per type); several would need a second ESP-NOW protocol on the same radio.
- Optional: a configurator changes a droid's password (NVS, overriding the compiled key).

The original plan:

Use the encryption the transports already have; the Monaco packets stay unchanged. Keys come from a password,
because many droids have no free pin for a pairing button: everything must work without a button on the droid
and without a computer at the remote.

**Password and key**

- Each droid has one key, derived from a password with PBKDF2-HMAC-SHA256 (fixed BBRemotes salt, enough
  iterations to take about a second on an ESP32). 128 bits, so it can serve as the ESP-NOW LMK directly. Devices
  store the key, never the password. A 32-bit key or hash is not enough: a recorded pairing would let anyone try
  all 2^32 keys in seconds.
- The key is only as strong as the password: warn when a password is short (under 10 characters).
- Key ID: a short, non-secret value derived from the key (e.g. the first 4 bytes of HMAC(key, "id")), so a
  remote can tell which of its keys a droid uses. It reveals nothing a recorded pairing doesn't.
- Replaces the fixed default `pairingSecret_ = 0xbabeface` ([src/MCS/BBRMProtocol.cpp](../src/MCS/BBRMProtocol.cpp) ~line 22).

**On the droid: the password at build time**

- The droid's key is compiled in, passed to the compiler on the command line: a Python script reads the
  password, derives the key and hands it over as a define (`-DBBR_PAIRING_KEY=...`). No generated header, so the
  key is never stored in clear text in the source tree. (It does end up in the build output under `.pio/build`
  and in the firmware itself, as any compiled-in key does.)
  - PlatformIO: a pre-build script (`extra_scripts`) that appends the define to the build flags.
  - Arduino IDE: no pre-build scripts; the same Python script calls `arduino-cli compile` with
    `--build-property build.extra_flags=-DBBR_PAIRING_KEY=...`.
- The password comes from `bbr_password.txt` in the project folder (in .gitignore). If it is missing, the build
  stops with a message saying what to put where; it never falls back to a public default. Builds are not
  interactive (the VS Code button, CI), so the script doesn't prompt. Deleting the file means choosing a new
  password.
- The droid knows only its own key; it doesn't know about defaults or other droids.
- Optional, later: a configurator changes the password, stored in NVS, overriding the compiled key.

**On remotes and Deck: a default password and per-connection passwords**

- Each remote and Deck stores a default key: the builder enters the default password once (on a Monaco remote
  with its buttons, tedious but once; in Deck in the settings). A builder with a handful of droids uses the same
  password for all of them and never enters it again.
- Pairing: the droid announces its key ID in discovery. The remote offers "Use default password" (preselected
  when the IDs match: one press pairs) or "Enter password for this droid" (when they don't, say "This droid
  uses a different password"). That's how one remote drives another builder's droid.
- The key used is stored with the pairing (the setup), as a copy: changing the default later doesn't break
  existing pairings (the droids still run their old key until rebuilt); re-pair to switch.
- Pairing proves the key without sending it: challenge and response with HMAC over nonces from both sides.
  Neither the password nor the key goes over the air.

**Transports**

- ESP-NOW: peers are added with `encrypt = false` ([src/MCS/ESP/BBRMESPProtocol.cpp](../src/MCS/ESP/BBRMESPProtocol.cpp), ~lines 28, 86, 360). Add
  paired peers encrypted, with the pairing's key as LMK; set the PMK to a fixed BBRemotes value. Check the limit
  of encrypted peers (default 7, configurable) against the number of remotes and droids a node pairs with, and
  check what ESP-NOW does against replayed packets.
- XBee: AES via the `EE`/`KY` AT commands, with the same key.
- BLE (Monaco over BLE): bonding with encryption.
- UDP: no encryption; the pairing proof still applies. Document "use your own WPA2 network".
- Satellite: the SatBridge forwards to ESP-NOW/XBee, so it needs the per-peer keys; check how keys reach the
  bridge.

**Costs, accepted**

- One key per droid for every link and every pairing, until the password changes and the droid is rebuilt.
- Anyone holding the droid can read the key from flash (no ESP32 flash encryption). Someone with the droid in
  their hands doesn't need the radio.
- Everyone who knows a password has full access to every droid using it, like a Wi-Fi password.

Verify: two ESP32 nodes pair with the default password and drive with encryption on; a remote pairs with a
second droid using a per-connection password and keeps both pairings; a third node with a different password
can neither pair, drive nor configure the droid; a recorded pairing contains neither password nor key; a
missing `bbr_password.txt` stops the build.

---

## A1. Actions (done in the library and Deck; remotes open)

R2-type droids have more functions than the remotes have buttons, and most are simple: open a door, extend an
arm. Done: `ActionRegistry` ([BBRActions.h](../src/BBRActions.h)): groups of named actions, trigger / toggle / hold. Config types
27..31: list (any paired node), perform (only the active transmitter, link up, no E-stop). Holds stop without
renewal within 300 ms, on link loss, E-stop and takeover. Monaco Deck lists them and pins them as buttons on
its main screen. No button bindings in 1.0 (byte 4 of the action info packet stays reserved for them). Host
test `testActions()`; wireFormatOK() covers the new packets. Open: an actions menu on Monaco Remotes (renew
holds every ~100 ms while held); check everything on the hardware.

## R1. Release cleanup

- (done) apps/MonacoRemotes/src/Todo/RRemote.cpp describes itself as "Main subsystem for the BB8 remote": rename/clean
  up or remove if unused; the `Todo` directory name should not ship in 1.0. (Björn: being removed; the .cpp is
  gone, include/Todo/RRemote.h and its includes in src/UI are still there.)
- (done) library.json: renamed to "BBRemotes", new description and keywords; [library.properties](../library.properties) (was empty)
  filled in for the Arduino Library Manager.
- (done) FIXME builder ID: discovery ignores nodes whose builder ID is set and differs from ours (0 = any).
- (done) README images: links checked; real photos of the remotes (doc/images/remotes-pair-real*.jpg, resized,
  without metadata) in the header table and the Monaco Remotes section, the CAD render next to the one in hand.

## R2. Stability matrix in the README (done)

Add a short table: which parts are stable for 1.0 (library API, Monaco protocol over ESP-NOW/XBee/UDP, Deck,
remotes) and which are experimental (e.g. Monaco over BLE, the reverse-engineered Sphero and Droid Depot
protocols, which can break with a vendor firmware update; the simulator; Windows when it comes). Sets
expectations and keeps bug reports focused.

## R3. Maintainability (after 1.0, no rush)

- Large files: [src/MCS/BBRMProtocol.cpp](../src/MCS/BBRMProtocol.cpp) (~1500 lines), [host/ble_bluez.cpp](../host/ble_bluez.cpp) (~1200), apps/MonacoRemotes/src/
  [RemoteSubsys.cpp](../apps/MonacoRemotes/src/RemoteSubsys.cpp) (~1400), [apps/MonacoDeck/src/main.cpp](../apps/MonacoDeck/src/main.cpp) (~1200). Split along natural seams (pairing, config,
  telemetry; UI panels) when they next need larger changes, not as a separate refactoring.
- [CONTRIBUTING.md](../CONTRIBUTING.md): how to build, run the tests, add a transport or a droid model, and the PR expectations. (done)

## P1. Spektrum satellite receiver (after 1.0)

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

## P2. Protocols from outside the library (after 1.0)

**Done:** `ProtocolFactory::registerProtocol()` (type, name, create, optional describe-stored), refusing taken
and invalid types; `unregisterProtocol()`, `isProtocolTypeRegistered()`, `availableProtocolTypes()`; unknown
stored types stay in storage; host test `testProtocolRegistration()`; CONTRIBUTING.md "Outside the library".
The library's own protocols keep their `switch` in the factory instead of registering: that way a firmware that
never creates protocols through the factory doesn't link them all. **Open:** the apps (below) and API stability.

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
