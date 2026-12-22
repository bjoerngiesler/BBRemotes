# Contributing to BBRemotes

Thanks for helping! Bug fixes, new droids, new transports, documentation and test reports from real droids are
all welcome. For anything larger than a fix, say hello on [Discord](https://discord.gg/wEAYUV2dQq) or open an
issue first, so we can agree on the approach before you spend an evening on it.

Contributions are accepted under the project's license, the [Apache License 2.0](LICENSE) (section 5: what you
submit in a pull request is licensed under the same terms).

## Building

The library ([`src/`](src/)) builds two ways: as a PlatformIO / Arduino library for the boards, and on macOS, Linux and
Windows through the Arduino compatibility layer in [`host/`](host/) (`-DBBR_HOST=1`), which the apps, tools and tests
use. What differs between the three PC systems is in [`host/platform.mk`](host/platform.mk) and, for sockets,
[`host/include/HostNet.h`](host/include/HostNet.h).

On Windows, build in an [MSYS2](https://www.msys2.org) UCRT64 shell
(`pacman -S make git vim mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-sdl3 mingw-w64-ucrt-x86_64-pkgconf`), with the
same `make` commands as below. MSVC can't build the library: it can't lay out the packets the way the protocol needs. A MinGW
cross-compiler works too: `make CXX=x86_64-w64-mingw32-g++`.

| What | How | Needs |
|---|---|---|
| Host tests | `make -C test/host check` | a C++17 compiler |
| Host tools (`monaco_rx`, `monaco_tx`, `monaco_simbridge`) | `make -C apps/MonacoHostTools` | a C++17 compiler |
| Monaco Deck | `make -C apps/MonacoDeck` | SDL3 (`brew install sdl3`, or your distribution's SDL3 development package); libsystemd on Linux for BLE |
| Monaco Remotes firmware | `pio run -d apps/MonacoRemotes` | PlatformIO; the libraries go to `~/.platformio/libdeps/MonacoRemotes` |
| SatBridge firmware | `pio run -d apps/SatBridge` | PlatformIO |

Details per app: [Monaco Deck](apps/MonacoDeck/README.md), [host tools](apps/MonacoHostTools/README.md). The
Simulator is in BBDroids ([`Simulator`](https://github.com/bjoerngiesler/BBDroids/tree/main/Simulator)) and builds against a BBRemotes checkout next to it. The remotes compile in a default password from
`apps/MonacoRemotes/bbr_password.txt` if it exists (git ignores it; see [`scripts/bbr_pairing_key.py`](scripts/bbr_pairing_key.py)).

To try things without a droid: `monaco_rx` is a receiver that behaves like a small droid; pair Monaco Deck with it
over loopback (`MonacoDeck --loopback`), see [Monaco Deck: trying it out without a droid](apps/MonacoDeck/README.md#trying-it-out-without-a-droid).

## Tests

CI ([.github/workflows/build.yml](.github/workflows/build.yml)) runs on every push and pull request; run the same
checks locally before you open one:

```
make -C test/host check                       # library core: wire format (golden bytes), mixes, failsafe, pairing, storage, ...
make -C apps/MonacoHostTools check        # receiver and transmitter over UDP loopback
make -C apps/MonacoDeck check                 # Monaco Deck (headless) pairs with, configures and drives monaco_rx
```

The host tests run with AddressSanitizer and UBSan, on Linux/GCC x86_64, macOS/Clang arm64 and Windows/MinGW-w64 GCC in CI. They use an
in-memory transport and a `Bus` that connects several nodes, so pairing, configuration and safety behaviour can be
tested without radios: add your test as a `static void testSomething()` in
[test/host/test_main.cpp](test/host/test_main.cpp) and call it from `main()`.

[test/hardware](test/hardware/README.md) has tests that run on a real board (currently NVS storage on an
ESP32-S3). They are not in CI; run them when you change storage or board-specific code.

If you tested on a real droid or remote, say so in the pull request, with the board and transport.

## Code style

Keep the style of the file you're in. Mostly:

- C++17, 4 spaces, `if(cond) {` without a space after the keyword, braces on the same line.
- Library code lives in `namespace bb { namespace rmt {`; classes in `CamelCase`, methods in `camelCase`, members
  with a trailing underscore (`localPort_`). Header guards as `#if !defined(BBRMUDPPROTOCOL_H)`.
- Doc comments with `//!` or `/** */` on public API, saying what the caller needs to know (units, when to call,
  what happens on failure). Comments explain why, not what.
- The library must stay small enough for microcontrollers: no exceptions, no RTTI-dependent code, careful with
  heap allocation in `step()` and with large stack objects.
- Platform-specific code behind the `BBR_HAS_*` switches in [src/BBRConfig.h](src/BBRConfig.h).

## Adding a protocol

The Monaco transports (XBee, ESP-NOW, UDP, Bluetooth LE, satellite) cover the links between BBRemotes nodes
pretty completely. What's most useful now is a **protocol for something else**: an RC radio such as Spektrum
DSSS, a long-range link such as LoRa, a serial RC protocol, another commercial droid. The first question decides
how much work it is:

**Does BBRemotes run on both ends?** Then don't design a protocol; carry Monaco packets over the new link (see
[Monaco over a new link](#monaco-over-a-new-link) below). Pairing with passwords, failsafe, re-arming, E-stop,
configuration and telemetry then all work unchanged, and Monaco Deck and the remotes can already configure the
droid. A LoRa link between your own remote and your own droid is this case.

**Does the other end speak its own protocol?** For example a Spektrum receiver in the droid, a commercial droid,
or an RC transmitter whose receiver module sits on the droid. Then you write a protocol of its own: a subclass
of `Protocol` ([src/BBRProtocol.h](src/BBRProtocol.h)) with a transmitter, a receiver, or both.
[src/CommercialBLE/DroidDepot](src/CommercialBLE/DroidDepot) is the smallest complete example (transmitter
side); Sphero is the larger one.

Talk to us on Discord before you start: we can tell you what exists already and where it should go.

### A protocol of its own

**The pieces.** Put them in a folder under [`src/`](src/) (e.g. `src/Spektrum/`), behind a new `BBR_HAS_*` switch in
[src/BBRConfig.h](src/BBRConfig.h) if they don't build on every target (the host builds compile all of
[`src/`](src/)):

- `XProtocol: public Protocol`: the link itself, discovery, pairing, storage.
- `XTransmitter: public TransmitterBase<XProtocol>`, if a BBRemotes node can send to the other end: it turns
  the remote's axes into the protocol's frames.
- `XReceiver: public Receiver`, if a BBRemotes droid can receive from the other end: it turns frames into the
  droid's inputs.

A side the protocol can't do returns `nullptr` from `createTransmitter()` / `createReceiver()` (as Droid Depot
does for the receiver: that code is inside the droid).

**The protocol class** implements:

- `protocolType()`: for a protocol in the library, a new letter in `ProtocolType` ([src/BBRTypes.h](src/BBRTypes.h))
  and its name in `builtInProtocolName()` ([src/BBRProtocolRegistry.cpp](src/BBRProtocolRegistry.cpp)); for one
  outside it, the value it registers with (see "Outside the library" below). The value is stored on the boards,
  so never reuse or change one. `SPEKTRUM_DSSS` is reserved already.
- `init()` / `deinit()` (call `Protocol::deinit()`): bring the radio up and down.
- `numTransmitterTypes()`, `numChannels()`, `createTransmitter()`, `createReceiver()`.
- `discoverNodes()`: fill `discoveredNodes_`. A protocol without discovery (bind by button, fixed ID) can offer
  one node, or nodes from a configured list.
- `acceptsPairingRequests()` and `pairWith()`: do the protocol's own bind or handshake, then call
  `Protocol::pairWith()` to record the node. Only paired nodes may control a droid.
- `requiresConnection()`, `isConnected()`, `connect()` for connection-oriented links (BLE); the apps connect
  before they transmit.
- `step()`: read what came in and handle it, then call `Protocol::step()`. That runs the comm timeout and the
  failsafe, saves stored state, and calls the transmitter's `transmit()` at the transmit frequency
  (`Protocol::setTransmitFrequencyHz()`, 25 Hz by default, the same for all protocols).
- `serialize()` / `deserialize()`, if the protocol has settings to keep (channel, bind ID): call the base
  first, then use the 100 bytes of `StorageBlock::protocolSpecific`, with a `static_assert` on the size.
- `describe()`: call the base, then add your settings to `details`, for the apps' info screens.
- `receiverSideMixing()`: `false` unless the other end can store and apply BBRemotes mixes (only Monaco can).

**A transmitter for a foreign receiver.** The other end knows nothing about BBRemotes mixes, so mixing happens
in the transmitter:

- The protocol has a fixed list of the other end's inputs (speed, turn, dome, ... or the receiver's servo
  channels): override `numInputs()`, `inputName()` and `inputWithName()`.
- `pairWith()` gives a newly paired node default mixes in `mixManager(addr)`, so it can be driven straight
  away. The user changes them in the apps, which edit them locally when `receiverSideMixing()` is false.
- `transmit()` computes each input with `computeMix(mixManager().mixForInput(i))` (a value in -1..1) and
  encodes the frame. See `DroidDepotTransmitter::transmit()`.
- Send the E-stop if the protocol has one (`estopToSend()`); if not, the other end's own failsafe is all there
  is, so say so in the docs.

**A receiver for a foreign transmitter.** Here your code feeds a droid's inputs, so it carries the safety
behaviour that [doc/Safety.md](doc/Safety.md) promises:

- Accept frames only from a paired (bound) transmitter. A protocol with no addresses at all lets anyone's
  transmitter on the same setting drive the droid; avoid it, or at least document it plainly.
- For every valid control frame from a paired transmitter, the protocol calls `noteIncoming(addr)` (link
  statistics) and `commHappened()` (resets the comm timeout), then hands the frame to the receiver. Frames the transmitter marks as failsafe or "no signal" (many RC
  receivers have such a flag) count as no frame at all.
- Compute each input's mix from the frame's axes and pass the result to `deliver(input, value)`. Never set
  inputs directly: `deliver()` keeps the drive inputs disarmed until they've seen neutral.
- Override `neutralAxisValue()` if the protocol has buttons or switches (their neutral is "off", not centre).
- Map the protocol's kill switch, if it has one, to `triggerEstop()`.
- `MReceiver::incomingControlPacket()` ([src/MCS/BBRMReceiver.cpp](src/MCS/BBRMReceiver.cpp)) does all this
  for Monaco.

**Factory and apps.** In the library, create the protocol in `createBuiltIn()` and list it in
`builtInAvailable()`; if it stores settings, decode them in `describeStoredProtocol()`
([src/BBRProtocolFactory.cpp](src/BBRProtocolFactory.cpp)). Monaco
Remotes and Monaco Deck list their transports by type: grep [`apps/MonacoRemotes/src`](apps/MonacoRemotes/src/) and
[`apps/MonacoDeck/src`](apps/MonacoDeck/src/) for `DROIDDEPOT_BLE` to find the menus, setup dialogs and status icons to extend. For a
first pull request, the library side plus an example in [`examples/`](examples/) is fine; the apps can follow.

**Outside the library.** A protocol can also live in your own code or library, without changing BBRemotes:
register it once at startup, before anything is loaded from storage.

```cpp
ProtocolFactory::registerProtocol(ProtocolType('7'), "My radio", []() -> Protocol* { return new MyProtocol; },
                                  MyProtocol::describeStored);   // optional: decodes your protocolSpecific bytes
```

Pick a digit '0'..'9' or punctuation for the type: the library's own types are letters. The factory refuses a
type that is taken (the library's own, also those your target can't build, or another registered protocol), and
an instance whose `protocolType()` differs from the type it was registered under. A stored protocol whose type
the running firmware hasn't registered stays in storage untouched: it can't be loaded, and it is listed as
"Unknown". Monaco Remotes and Monaco Deck don't offer registered protocols in their menus yet, so this route is
for droids and your own transmitters for now. The test `testProtocolRegistration()` in
[test/host/test_main.cpp](test/host/test_main.cpp) shows the whole round trip.

**Tests.** Golden bytes for your frame encoding and decoding in the host tests, like `testWireFormat()`. For a
receiver also the safety behaviour: no failsafe watchdog means refusal, timeout means failsafe values, arming
at neutral, unpaired senders ignored. The in-memory `TestProtocol` and `Bus` in
[test/host/test_main.cpp](test/host/test_main.cpp) show how to drive a protocol without a radio. Test on the
real hardware too, and say what you tested in the pull request.

**Docs.** A line in the README's feature list and status table (new protocols start as *Experimental*), what
the protocol does and doesn't cover in [doc/Safety.md](doc/Safety.md) and [doc/Security.md](doc/Security.md)
(most RC protocols have no authentication at all), and, for a reverse-engineered protocol, where the knowledge
comes from.

Libraries: a radio driver from the Arduino or PlatformIO ecosystem is fine, but every dependency becomes one
for all library users, so ask first. The library must build without it on targets that don't use the protocol
(the `BBR_HAS_*` switch).

### Monaco over a new link

A Monaco transport is a subclass of `MProtocol` ([src/MCS/BBRMProtocol.h](src/MCS/BBRMProtocol.h)) that moves
18-byte `MPacket`s; pairing, configuration, telemetry and the safety logic are already in `MProtocol`. The UDP
transport ([src/MCS/UDP](src/MCS/UDP)) is the easiest one to read.

1. Add a folder under [`src/MCS/`](src/MCS/) with your class. Implement at least `protocolType()`, `init()` / `deinit()`,
   `step()` (read incoming packets and hand them to `incomingPacket()`), `transmitRaw()`,
   `transmitRawBroadcast()`, `waitForPacket()` and `describe()`. Optional: channels (`supportsChannelChange()`,
   `setChannel()`, ...), link encryption (`maxEncryptedPeers()`, `linkKeysChanged()`), and whether the link
   can carry extended telemetry streams (`supportsExtendedTelemetry()`).
2. Add the `ProtocolType` value, create it in the factory, and list it with the other Monaco types in
   `describeStoredProtocol()`, as above.
3. Make it usable: the transport options of the host tools
   ([apps/MonacoHostTools/Transport.h](apps/MonacoHostTools/Transport.h)), Monaco Deck's links
   ([apps/MonacoDeck/src/Link.cpp](apps/MonacoDeck/src/Link.cpp): one `setup...()` per transport) and the remotes' menus
   ([`apps/MonacoRemotes/src`](apps/MonacoRemotes/src/), grep for `MONACO_UDP`), as far as they apply.
4. Document it: the transport section of [doc/Protocol.md](doc/Protocol.md) (addressing, broadcast, framing),
   and [doc/Security.md](doc/Security.md) (whether the link is encrypted).

Check the airtime first. Every control packet carries the remote's full state at 25 Hz, so the link must get
an 18-byte packet (plus its own framing) through in well under 40 ms, both ways, with room for telemetry and
replies. On slow links such as LoRa this rules out the long-range settings and is a question of bandwidth and
spreading factor, and of duty-cycle rules on sub-GHz bands. A lower transmit frequency is possible, but it
applies to all protocols and lengthens the time until a lost link is noticed.

## Adding a droid

A droid shows up in three places, and you can do any of them on its own:

- **On the droid:** link the library, add inputs, parameters, actions and telemetry, and name its type and
  model with `setDroidType()` (`DroidType` in `BBRTypes.h`; new types are appended, never inserted) and `setModelName()` (see the README's example; [examples/MCSReceiver](examples/MCSReceiver) is a minimal receiver). A receiver
  needs a comm timeout watchdog; read [doc/Safety.md](doc/Safety.md) before you choose the timeout.
- **A model for Monaco Deck and the Simulator:** a folder in [apps/models](apps/models/README.md) with
  `model.urdf` and a `make_model.py` that writes it and its meshes (helpers in [`meshgen.py`](apps/models/meshgen.py)). The joints'
  `bbr:source` bindings must match the droid's telemetry channel names; see
  [doc/Droid Models and Telemetry.md](doc/Droid%20Models%20and%20Telemetry.md). Preview it with
  `MonacoDeck --model apps/models/<name>/model.urdf`. **Simple shapes only:** the droids are other people's
  designs, so no CAD geometry goes into the repository (detailed models belong in your app's model folder).
- **A simulated droid:** a plugin in BBDroids' [Simulator](https://github.com/bjoerngiesler/BBDroids/tree/main/Simulator) (`plugins/<name>`, against the C interface
  in `include/BBSimPlugin.h`); start from the D-O, BB-8 or BoxDroid plugin. Add a check with scripted inputs and
  expected output to its `make check`. A change here that touches Monaco Deck's 3D view, the host layer or the
  models: build and check the Simulator there too.

## Changes that need extra care

- **Wire format.** Changing a packet changes what other nodes, and other people's clients, understand. Talk to us
  first. Within a protocol version only free bits may be used, in a way older nodes can ignore; an incompatible
  change bumps `MONACO_PROTOCOL_VERSION`. Update [doc/Protocol.md](doc/Protocol.md), the golden bytes
  (`./test/host/build/bbr_tests --print-golden`) and the `static_assert`s in
  [src/MCS/BBRMPacket.h](src/MCS/BBRMPacket.h) in the same pull request.
- **Safety.** Failsafe, re-arm at neutral, E-stop, heartbeat, active transmitter: these keep heavy droids from
  driving into people. Changes here need a host test that shows the behaviour, and an update to
  [doc/Safety.md](doc/Safety.md).
- **Pairing and encryption.** Update [doc/Security.md](doc/Security.md).
- **Storage layout.** Stored protocols survive firmware updates; a layout change must not turn old data into
  garbage: bump `StorageDirectory::STORAGE_VERSION` ([src/BBRTypes.h](src/BBRTypes.h)), so old data is discarded cleanly.
- **Library API.** The parts marked stable in the README change only with a new major version.
- **Version numbers.** `BBR_VERSION_*` in [src/BBRConfig.h](src/BBRConfig.h), [`library.json`](library.json) and
  [`library.properties`](library.properties) move together (the host tests check it). Version bumps are done by the maintainer at
  release time; don't include one in your pull request.

## Pull requests

- One topic per pull request; a fix and a refactoring are two.
- CI must pass. New behaviour comes with a test where the host tests can reach it.
- Update the documentation that describes what you changed (README, the app's README, [`doc/`](doc/)).
- Commit messages: a short summary of what changed, in the style of the existing history
  (`Monaco Deck: droid setups and a Droids tab`), with details in the body if needed.
- Don't commit build output, local state (`*.bin`, `*.par` from the host tools), passwords or CAD files that
  aren't yours to share.
