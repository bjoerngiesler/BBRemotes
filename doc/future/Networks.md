# Idea: networks separate from protocols

Status: idea, parked (2026-12-03). Not planned for the release. The Monaco Remotes work around the problem in
the UI (see the end of this document).

## Problem

A `Protocol` today is two things at once:

- **the radio**: transport, our own address, station ID, sequence numbers, channel, discovery, the wire format;
- **a network**: the nodes we are paired with, their roles, their mixes and input names, cached remote
  parameters, the transmitter and receiver, the storage name, and the pairing callbacks.

`ProtocolFactory` keeps one `Protocol` instance per type (`getOrCreateProtocol()`), so only one network can be
live per transport. Usually that's fine. It isn't for things that quietly talk to a second partner over the same
radio, such as the Monaco Remotes:

- The interremote link ("default") is fixed at compile time and must never be deleted.
- If the droid uses the same transport, `RemoteSubsys` refuses to create a second protocol of that type. The droid
  is paired into "default", next to the partner remote. Unpairing or "deleting" the droid then has to spare the
  partner.
- `LeftSubsys` creates the receiver only on the interremote protocol, and `nodeCameAlive()` checks both protocols.
  Those are workarounds for the missing separation.

The stored data already has the right shape: a `StorageBlock` holds one storage name, the paired nodes, the mixes,
the protocol type and the channel (in `protocolSpecific`). Each stored slot is a network in all but name. Only the
runtime model is missing.

## Proposal

```
Protocol (one per radio)  <---- Network (one per stored slot; several may share a protocol)
```

**`Network`** owns:

- the paired nodes and their roles; `pairWith()`, `unpairFrom()`, `pairedNodes()`, `isPaired()`;
- per-node state: mix managers, input names, the remote parameter cache, telemetry channel lists;
- the transmitter and the receiver. On the left remote, the receiver belongs to the interremote network and the
  transmitter to the droid network;
- the storage name, `serialize()` / `deserialize()` of its part of the block, and the pairing, unpairing and
  timeout callbacks.

**`Protocol`** keeps:

- the transport, our address, station ID / builder ID, sequence numbers and pairing secret;
- discovery (the results go to whichever network asked) and the wire-level request/reply plumbing
  (`configRequest()`, `waitForPacket()`), plus forwarding;
- the channel. It belongs to the radio, not to a network;
- a list of the networks attached to it, and the routing of incoming packets to them.

`ProtocolFactory` keeps one protocol instance per type, as now, plus a list of loaded networks. Loading a slot
creates (or reuses) the protocol for its type and attaches a new network to it.

## Rules

1. **One address, one network per protocol.** A packet from a paired node goes to the network that node is paired
   in. Packets from unpaired nodes (discovery replies, pairing requests) go to the network that is currently
   discovering or accepting pairing; if there is none, they are dropped as today.
2. **The channel is radio-wide.** `changeChannel()` moves the nodes of every network on that protocol, then the
   radio. If two networks stored different channels, the one loaded first (on the remotes, the interremote
   network) wins, and the other is told about the change.
3. **Roles stay per network.** The `isPaired()` / `isPairedAsConfigurator()` checks in `MProtocol` (about 20
   places) ask the network that owns the sender.
4. **Commercial BLE** (Droid Depot, Sphero) is a protocol with one network bound to its single connection.

## Compatibility

- **Droid firmwares:** `Protocol` keeps forwarding methods (`pairedNodes()`, `isPaired()`, `mixManager()`,
  `createReceiver()`, ...) to a default network, so receivers compile unchanged. They only ever have one network.
- **Storage:** the block format barely changes; the channel stays in `protocolSpecific`. Remotes that have the
  droid paired into "default" get migrated on first boot: the partner remote stays in "default", and everything
  else (nodes and mixes) moves into a new slot named after the droid.
- **Monaco Deck, Simulator, host tools:** `Link` holds a network instead of the protocol. Small change.

## What this does not do

It doesn't split the transport from the application protocol (`MProtocol` vs. the XBee / ESP-NOW / UDP / BLE
subclasses). That would be a separate and bigger refactor, and it isn't needed for this.

## Effort (estimate, 2026-12)

| Part | Size |
|---|---|
| Library: `Network`, moving the state, routing, multi-network channel change, factory, migration | 2–3 days |
| Monaco Remotes: `RemoteSubsys`, Left/Right subsystems, menus, console commands | 1–2 days |
| Monaco Deck, Simulator, host tools | half a day |
| Droid firmwares (with the forwarding methods) | build checks only |
| Hardware tests | most of the real cost |

The hardware tests:

- both remotes plus a droid, on XBee and on ESP-NOW, with the droid on the same and on a different transport than
  the remotes;
- pairing, unpairing, deleting the droid's network;
- a channel change with two networks on one radio;
- migrating a stored remote; rebooting each remote.

## Until then: the UI workaround

The Monaco Remotes present the droid side as its own setup even when it lives in "default". The partner remote is
never shown among the droid's nodes. "Delete" on such a setup unpairs the droid and keeps the partner. A second
droid on the remotes' own transport has to replace the first: there is only one live network per transport.
