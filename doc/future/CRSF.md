# Future: CRSF / ExpressLRS as a top-level protocol

Status: to be contributed as a plugin (a protocol from outside the library, see P2 in [the roadmap](../Roadmap.md)) by
someone outside the project (decided 2026-12-24). Not implemented in BBRemotes itself. The notes below are
background for that work.

## Summary

[ExpressLRS](https://www.expresslrs.org) (ELRS) is a widely used open-source RC link: cheap receivers, long range
(especially on 900 MHz), and support in standard RC handsets running EdgeTX/OpenTX. Its receivers and TX modules
speak CRSF, the serial protocol from TBS Crossfire.

ELRS does not fit as a Monaco transport, but it fits well as a separate top-level `Protocol`, next to
`CommercialBLE`. The protocol would really be **CRSF**, so it would cover TBS Crossfire and Tracer hardware as
well.

## Why not a Monaco transport

A Monaco transport (`MProtocol` subclass) has to carry addressed 18-byte `MPacket`s between several nodes (two
remotes, the droid, Monaco Deck), with broadcasts for discovery and pairing. ELRS doesn't offer that:

- **Point to point.** A receiver is bound to one TX module by a binding phrase. There are no node addresses and no
  broadcast, so two remotes plus a configurator can't share a link, and Monaco discovery/pairing has nothing to run
  on.
- **Little downlink.** The droid-to-transmitter direction is the telemetry slot, by default 1 packet in 32 (ratio is
  configurable). Monaco configuration needs one round trip per item (parameters, inputs, mixes, telemetry channel
  names). Loading a droid's configuration that way would take a very long time.
- **AirPort is too slow and lossy.** AirPort, ELRS's transparent serial mode, carries roughly 62 B/s (25 Hz) to
  ~1665 B/s (333 Hz full-res), drops its whole 64-byte buffer on overflow, and is reported as unreliable. Two
  remotes sending 18-byte packets at 50 Hz are already ~1800 B/s before any configuration traffic. At best it could
  carry Monaco like the Sat bridge at much reduced rates; not worth it.

## Proposal: a CRSF protocol

Follow the `CommercialBLE` pattern: the outside system has fixed channels, BBRemotes maps onto them.

### Receiver side (first)

The droid reads an ELRS receiver on a UART:

- 420000 baud 8N1, frames `[sync/addr][len][type][payload][crc8]`, at most 64 bytes, CRC8 poly 0xD5 (DVB-S2).
- `RC_CHANNELS_PACKED` (0x16): 16 channels × 11 bit. These become the receiver's inputs; the existing mix
  machinery maps them to the droid's axes, as with any other protocol.
- `LINK_STATISTICS` (0x14): RSSI, link quality, SNR. Feeds the comm-timeout watchdog and can show up as telemetry.
- Failsafe: ELRS stops sending channel frames on link loss (or sends failsafe values, depending on receiver
  config). Treat missing frames for > N ms as a comm timeout, same as other protocols.
- Telemetry back to the handset: `BATTERY_SENSOR` (0x08) and similar standard frames, sent from the droid to the
  receiver on the same UART. Only standard sensor types are shown by handsets out of the box.

Mapping to the `Protocol` interface, roughly:

| `Protocol` method | CRSF |
|---|---|
| `init()` | open the UART at 420000 baud |
| `step()` | parse frames, update channel values, handle timeout |
| `discoverNodes()` / `pairWith()` | trivial: one node, "the receiver on the UART"; binding is done in ELRS with the binding phrase |
| `acceptsPairingRequests()` | false |
| `numTransmitterTypes()` | 0 at first (receiver only) |
| `createReceiver()` | a receiver with 16 inputs named `CH1`…`CH16` |
| `receiverSideMixing()` | true; mixes are stored on the droid |
| `sendTelemetry()` | map to CRSF battery / custom frames |
| `retrieveMixes()`, `retrieveInputs()`, parameters, actions | not supported |

Needs a free hardware UART on the droid. On boards where that UART is shared (see the DanubeFanfare + Sat
discussion), it competes for the same port.

### Transmitter side (maybe, later)

A remote or Monaco Deck could drive an ELRS TX module by sending `RC_CHANNELS_PACKED` over CRSF (half-duplex on
the module bay's S.Port pin, or full-duplex on external modules). The Monaco Remotes have no hardware for that,
and XBee/ESP-NOW already cover the use case, so this has low priority.

### Parameters

CRSF has parameter frames (0x2B `PARAMETER_SETTINGS_ENTRY`, 0x2C `PARAMETER_READ`, 0x2D `PARAMETER_WRITE`, extended
frames with destination/origin addresses), used by the ELRS Lua script on the handset. A droid could in principle
expose its parameters this way, so they could be edited from the handset. Over the telemetry slot that is slow.
Leave it out of a first version.

## What it would give us

- Builders can drive a BBRemotes droid with an RC handset they already own, without Monaco Remotes.
- Long range and a mature, robust link with failsafe.
- Receivers around €10.

## License

ELRS is GPL-3.0, BBRemotes is Apache-2.0. Don't copy ELRS code. Implement CRSF from the published specification
(TBS document, [CRSF working group](https://github.com/crsf-wg/crsf/wiki)) and use off-the-shelf ELRS modules over
UART.

## Sources

- [ExpressLRS AirPort](https://www.expresslrs.org/software/airport/)
- [ExpressLRS MAVLink](https://www.expresslrs.org/software/mavlink/)
- [ExpressLRS serial protocols](https://www.expresslrs.org/software/serial-protocols)
- [ExpressLRS releases](https://github.com/expresslrs/expresslrs/releases)
- [CRSF protocol and router (DeepWiki)](https://deepwiki.com/ExpressLRS/ExpressLRS/3.1-crsf-protocol-and-router)
- [CRSF working group wiki](https://github.com/crsf-wg/crsf/wiki)
- [CRSF frame notes (gist)](https://gist.github.com/GOROman/9c7eadf78eb522bbb801beb9162a8db5)
- [mwptools discussion on AirPort reliability](https://www.github.com/stronnag/mwptools/discussions/175)
