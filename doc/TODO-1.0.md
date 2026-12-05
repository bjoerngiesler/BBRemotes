# TODO for 1.0: protocol, tests, encryption, release

Tasks for Claude Code that are not safety-related; the safety tasks are in TODO-Safety.md. Each task names the
files to start from, what to do and how to verify it. Keep the existing code style.

The wire-format changes (V1 here, S4 and S5 in TODO-Safety.md) go into **one** format change, so 1.0 breaks
compatibility once, not three times. Do V1 together with S4/S5.

---

## V1. Protocol version (wire format) (done, except the 1.0.0 version bump at release)

Today neither the packet header nor the pairing packets carry a version, while the README says the protocol can
still change between versions. A remote with old firmware and a droid with new firmware fail silently.

- Add a protocol version byte to the pairing discovery and pairing request/reply packets
  (`MPairingPacket`, src/MCS/BBRMPacket.h).
- On mismatch: pairing reply with a new result `PAIRING_REPLY_INCOMPATIBLE_VERSION`; Deck and remotes show
  "Droid firmware too old/new" instead of failing silently.
- Bump `library.json` / `library.properties` to 1.0.0 with the release. Define in the README what 1.0 promises
  (API, wire format, or both) and how future versions handle compatibility. Remove or reword "the protocol can
  still change between versions".

Verify: host test pairing two nodes with different versions gets `PAIRING_REPLY_INCOMPATIBLE_VERSION`; Deck shows
the message.

Done: `MONACO_PROTOCOL_VERSION` = 1 (5 bits in discovery byte 4 and request byte 5, a byte in the reply). Old
nodes (version 0) say OK without checking, so the requester checks the reply's version too.
`MProtocol::lastPairingError()` / `pairingErrorText()`; Deck and remotes show "Droid firmware too old/new". README:
"Compatibility" paragraph. Open: library.json / library.properties to 1.0.0 with the release.

## V2. Wire format independent of the compiler

The packets are packed bitfield structs, some with enum bitfields. Their layout is implementation-defined; it
works with GCC/Clang on little-endian targets (ESP32, SAMD, x86, ARM Macs), but MSVC (Windows is announced)
ignores `__attribute__((packed))` and lays out bitfields differently: it would silently produce incompatible
packets.

- Either serialize explicitly (byte/bit packing functions per packet type, the structs stay as the in-memory
  representation), or at least
- add golden-byte tests (T1) that run on every compiler in CI, plus a `static_assert` per compiler where possible.
- Decide before the Windows port, ideally before 1.0.

## V3. Protocol specification

- Write doc/Protocol.md: the wire format as a standalone spec, so others can implement clients (Python, ROS, ...)
  without reading the headers:
  - packet layout byte by byte and bit by bit, for every packet type,
  - pairing flow (discovery, request, reply, introduction, unpair) as a sequence,
  - configuration and parameter packets, string chunking,
  - telemetry and extended telemetry,
  - the satellite line format,
  - versioning rules (V1), and the safety behaviour from TODO-Safety.md (timeout, re-arm, E-stop, heartbeat).
- src/MCS/BBRMPacket.h currently points to the old `bjoerngiesler/Droids` wiki: point to doc/Protocol.md instead.

## T1. Host tests for the library core

The core is covered only indirectly today (Deck loopback `make check`, the simulator test); test/hardware only
has the NVS storage test. Add `test/host`, built and run in CI next to the existing checks
(.github/workflows/build.yml, "Tests" step):

- Golden bytes: known `MPacket`s (control, state, config, pairing, telemetry) serialize to exactly these 18 bytes,
  and deserialize back. Also `serializeSatLine()` / `deserializeSatLine()` and `SatLineReader` resync after garbage.
- Mixes: 5-point curve evaluation, add/multiply of two axes, inverted curves, edge values, deadband.
- Pairing state machine: discovery, request with right/wrong secret, already paired, unpair info, re-pair.
- Parameters: typed values with bounds, string chunking (reassembly, checksum mismatch, a value changing between
  chunks), secret parameters never sent back.
- Storage round trip on the host storage backend (pairing and mixes survive a restart).

The safety tests (S8 in TODO-Safety.md) go into the same `test/host`.

Partly done: test/host exists and runs in CI (golden bytes, Sat lines, mixes, safety, builder ID, link stats).
Open: pairing state machine, parameters and string chunking, storage round trip. They need two nodes talking;
the in-memory TestProtocol answers nothing yet (its waitForPacket() returns false at once).

## E1. Transport encryption

Use the encryption the transports already have; the Monaco packets stay unchanged.

- ESP-NOW: peers are added with `encrypt = false` (src/MCS/ESP/BBRMESPProtocol.cpp, ~lines 28, 86, 360). Encrypt
  paired peers with a local master key (LMK) derived from a per-droid secret. Check the limit of encrypted peers
  (default 7, configurable) against the number of remotes and droids a node pairs with.
- Per-droid secret: generated by the droid on first boot (`esp_random()`, 128 bit), stored in NVS, handed to the
  transmitter during pairing, stored per setup. A reset on the droid generates a new secret. Replaces the fixed
  default `pairingSecret_ = 0xbabeface` (src/MCS/BBRMProtocol.cpp ~line 22) as the key source.
  Optional (low priority, hijacking is not a realistic threat at conventions): accept pairing only while the
  droid is in pairing mode (button on the droid, or a time window after power-on).
- XBee: AES via the `EE`/`KY` AT commands, key derived from the same secret.
- BLE (Monaco over BLE): bonding with encryption.
- UDP: no encryption; document "use your own WPA2 network".
- Satellite: the SatBridge forwards to ESP-NOW/XBee, so it needs the per-peer keys; check how keys reach the
  bridge.

Verify: two ESP32 nodes pair and drive with encryption on; a third node with the same firmware but a different
secret can neither drive nor configure the droid.

---

## R1. Release cleanup

- apps/MonacoRemotes/src/Todo/RRemote.cpp describes itself as "Main subsystem for the BB8 remote": rename/clean
  up or remove if unused; the `Todo` directory name should not ship in 1.0. (Björn: being removed; the .cpp is
  gone, include/Todo/RRemote.h and its includes in src/UI are still there.)
- (done) library.json: renamed to "BBRemotes", new description and keywords; library.properties (was empty)
  filled in for the Arduino Library Manager.
- (done) FIXME builder ID: discovery ignores nodes whose builder ID is set and differs from ours (0 = any).
- (links checked: all resolve) README images: the remotes still need real photos (Björn, see the TODO comment in
  README.md).

## R2. Stability matrix in the README (done)

Add a short table: which parts are stable for 1.0 (library API, Monaco protocol over ESP-NOW/XBee/UDP, Deck,
remotes) and which are experimental (e.g. Monaco over BLE, the reverse-engineered Sphero and Droid Depot
protocols, which can break with a vendor firmware update; the simulator; Windows when it comes). Sets
expectations and keeps bug reports focused.

## R3. Maintainability (after 1.0, no rush)

- Large files: src/MCS/BBRMProtocol.cpp (~1500 lines), host/ble_bluez.cpp (~1200), apps/MonacoRemotes/src/
  RemoteSubsys.cpp (~1400), apps/MonacoDeck/src/main.cpp (~1200). Split along natural seams (pairing, config,
  telemetry; UI panels) when they next need larger changes, not as a separate refactoring.
- CONTRIBUTING.md: how to build, run the tests, add a transport or a droid model, and the PR expectations.
