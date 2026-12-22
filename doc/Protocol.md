# The Monaco wire protocol

This document describes the Monaco protocol at byte level: enough to write a compatible implementation,
for example in Python or on another microcontroller, or to read packet dumps. The reference
implementation is [`src/MCS/`](../src/MCS/) (packet definitions in [BBRMPacket.h](../src/MCS/BBRMPacket.h), behaviour in
[BBRMProtocol.cpp](../src/MCS/BBRMProtocol.cpp)). When this document and the code disagree, the code
wins, and this document has a bug.

This describes **protocol version 1** (BBRemotes 1.0 and later, unchanged up to 1.2). See [Versioning](#versioning).

What the protocol guarantees, and what it doesn't, is described in [Safety.md](Safety.md) and
[Security.md](Security.md). In short: Monaco has no encryption and no authentication. Anyone in radio
range who knows this document can talk to your droid.

## Overview

- Every message is one **packet of 18 bytes**: 1 header byte, 16 payload bytes, 1 CRC byte.
- There are four packet types: **control** (remote → droid, the stick values), **state** (droid → remote,
  telemetry), **config** (request/reply: parameters, mixes, channel changes, ...) and **pairing**.
- Nodes are addressed by a **node address** that depends on the transport (MAC, XBee address, IP and
  port, ...). Addresses are not part of the packet; the transport delivers them.
- Nodes only act on packets from nodes they are **paired** with (except pairing packets themselves).
  Pairing is stored on both sides.
- The same packets travel over ESP-NOW, XBee, UDP, Bluetooth LE and a serial line (Sat). See
  [Transports](#transports).

## Conventions

**Byte offsets** in this document count from the start of the 18-byte packet: byte 0 is the header, bytes
1..16 the payload, byte 17 the CRC. (The comments in [BBRMPacket.h](../src/MCS/BBRMPacket.h) count from the start of each payload
struct instead, so they are one less.)

**Bit fields** are packed **LSB first**: the first field of a struct starts at bit 0 of its first byte,
the next field follows at the next bit, and fields cross byte boundaries freely. Bit *n* of a struct is
bit *n* mod 8 (0 = least significant) of the struct's byte *n* / 8. A multi-bit field stores its least
significant bit at the lowest bit number. This is how GCC and Clang lay out bit fields on little-endian
machines, which is what the reference implementation relies on (see [Portability](#portability)).

**Multi-byte integers and floats** that are not bit fields are **little-endian**; floats are IEEE 754
single precision.

**Unused bytes and bits** are sent as 0 and ignored on receipt. Fields marked "since version 1" are 0 in
packets from older firmware.

To extract a field of width *w* at struct bit *n* from a byte array `b`:

```python
def field(b, n, w):
    v = int.from_bytes(b, "little")    # the whole struct as one little-endian number
    return (v >> n) & ((1 << w) - 1)
```

## The packet

| Byte | Bits | Field | Meaning |
|---|---|---|---|
| 0 | 0..1 | type | 0 control, 1 state, 2 config, 3 pairing |
| 0 | 2..3 | source | 0 left remote, 1 right remote, 2 droid, 3 test only |
| 0 | 4..6 | seqnum | sequence number, 0..7, wraps |
| 0 | 7 | extended | with type state: an extended telemetry packet |
| 1..16 | | payload | depends on type |
| 17 | | crc | CRC over bytes 0..16 |

**Source** says what kind of device sent the packet. It is informational; receivers don't filter on it.

**Seqnum** counts packets per sender, modulo 8. A transmitter uses the same sequence number for the
control packet of one frame to all its receivers. Receivers don't rely on it (it is too short to detect
anything but short gaps).

### CRC

The CRC is CRC-7 with polynomial x⁷ + x³ + 1 (0x09), initial value 0, computed MSB first over bytes
0..16, and stored **shifted left by one**: the 7 CRC bits are bits 1..7 of byte 17, bit 0 is 0. Packets
with a wrong CRC are dropped.

```python
def crc(packet17):
    c = 0
    for b in packet17:
        c ^= b
        for _ in range(8):
            c = ((c << 1) ^ 0x12) & 0xff if c & 0x80 else (c << 1) & 0xff
    return c
```

The CRC detects transmission errors on transports that don't check frames themselves (the serial line).
It is not a security measure.

## Control packets (type 0)

Sent by transmitters (remotes) to every paired node that is paired as a receiver, typically 25 times a
second (`Protocol::setTransmitFrequencyHz()`). The payload is 14 bytes (packet bytes 1..14) of bit
fields; bytes 15 and 16 are unused. Bit numbers below are within the payload, so bit *n* is in packet
byte 1 + *n* / 8.

| Bits | Field | Width | Default meaning (see below) |
|---|---|---|---|
| 0..9 | axis 0 | 10 | stick horizontal |
| 10..19 | axis 1 | 10 | stick vertical |
| 20..29 | axis 2 | 10 | remote roll |
| 30..39 | axis 3 | 10 | remote pitch |
| 40..49 | axis 4 | 10 | remote heading |
| 50..57 | axis 5 | 8 | acceleration x |
| 58..65 | axis 6 | 8 | acceleration y |
| 66..73 | axis 7 | 8 | acceleration z |
| 74..81 | axis 8 | 8 | potentiometer 1 |
| 82..89 | axis 9 | 8 | potentiometer 2 |
| 90..94 | axis 10 | 5 | remote battery |
| 95 | axis 11 | 1 | button 1 |
| 96 | axis 12 | 1 | button 2 |
| 97 | axis 13 | 1 | button 3 |
| 98 | axis 14 | 1 | button 4 |
| 99 | axis 15 | 1 | stick button |
| 100 | axis 16 | 1 | left top button |
| 101 | axis 17 | 1 | right top button |
| 102 | axis 18 | 1 | confirm button |
| 103 | primary | 1 | 1: primary packet, 0: secondary packet |
| 104 | estop | 1 | emergency stop (since version 1) |
| 105 | heartbeatActive | 1 | the transmitter supplies a heartbeat (since version 1) |
| 106..109 | heartbeat | 4 | heartbeat counter (since version 1) |
| 110..111 | | 2 | unused, 0 |

**Axis values** are unsigned integers from 0 to 2^width − 1. A value *v* in the range −1..1 (a centered
axis like a stick) is sent as ⌊(*v* + 1) / 2 · (2^width − 1)⌋, so a centered stick is 511 on a 10-bit
axis and 127 on an 8-bit axis. A value in 0..1 is sent as ⌊*v* · (2^width − 1)⌋. Buttons are 0 or 1.

**The axis meanings** in the table are the layout of the Monaco Remotes and Monaco Deck
(`AXIS_JOY_H` ... in [BBRTypes.h](../src/BBRTypes.h)). They are advisory: the protocol doesn't fix
which control sits on which axis. A droid maps axes to its inputs through *mixes* that the remote can
read and change (config packets, below).

**Primary and secondary.** A pair of remotes sends as one transmitter: the primary remote's axes go
in the primary packet, the secondary remote's in a secondary packet right after it, with `primary` =
0. Which of a Monaco pair is primary is a setting on the left remote (by default the left one): the
left remote sends both packets -- its own and the right remote's, which it forwards -- and sets the
`primary` bit on each by that setting. The `source` field still says which remote a packet comes from. Receivers see the secondary packet's axes as axis IDs 19..37 (axis *n* + 19,
`SECONDARY_ADD`). The primary packets carry the link: the link timeout watches them, and secondary
packets reach the inputs only while it is up. Secondary packets have a timeout of their own: if they
stop while the primary ones keep coming, only the inputs mixed from secondary axes go to their failsafe
values.

**E-stop** (bit 104). While set, the receiver latches its emergency stop: all inputs go to their
failsafe values, independent of the mixes, and stay there until the droid resets it (locally, or on a
`CONFIG_RESET_ESTOP` request if the droid allows that). A transmitter sends the bit for at least 500 ms
once it is set, so a short press reaches the droid even if packets are lost. Both primary and
secondary packets carry it, and it is honoured from either.

**Heartbeat** (bits 105..109). If `heartbeatActive` is 1, the transmitter's control loop advances the
4-bit counter; the counter steps at most once per packet. If the counter in a sender's primary packets
doesn't change for longer than the receiver's link timeout, the receiver treats the link as lost (its
radio is still sending, but the program behind it has hung) and ignores the packets, except for the
E-stop bit. Secondary packets are checked the same way, apart from the primary ones (a left remote
forwards the right remote's packets with the right remote's own counter); a stalled counter there counts
as silent secondary packets. If `heartbeatActive` is 0, the receiver doesn't check the counter.

Control packets from nodes that are not paired with the receiver are ignored.

**One active transmitter.** Several transmitters may be paired with a receiver, but it takes control packets
from one only, its *active* transmitter: the first one it hears after boot. It stays active through a lost
link (the receiver waits for it, inputs at failsafe). Another paired transmitter takes over by holding any
button (axes 11..18, in its primary or its secondary packets) for 2 s; packets with the E-stop bit set don't
count. On a takeover all inputs go to their failsafe values, and the new active transmitter's packets reach
the inputs only once all buttons in them are released. Inactive transmitters' packets are ignored, except for
the E-stop bit. The receiver tells each node in its state packets whether it is the active transmitter
(`activeTransmitter`), so a remote can show that it isn't and how to take over. Unpairing the active
transmitter makes the next one heard active.

## State packets (type 1)

### Telemetry (extended = 0)

Sent by a droid to every node paired with it as a configurator (every remote that paired with it), at a
rate the droid chooses. Payload bits, within packet bytes 1..9:

| Bits | Field | Width | Meaning |
|---|---|---|---|
| 0..1 | battStatus | 2 | 0 OK, 1 degraded, 2 error, 3 not applicable |
| 2..3 | driveStatus | 2 | as above |
| 4..5 | servoStatus | 2 | as above |
| 6..7 | droidStatus | 2 | as above (overall) |
| 8..10 | driveMode | 3 | 0 off, 1 velocity, 2 auto position, 3 position, 4 autonomous, 5..7 custom |
| 11 | estopLatched | 1 | the droid's E-stop is latched (since version 1) |
| 12 | activeTransmitter | 1 | the node this packet is sent to is the droid's active transmitter (since version 1; see below) |
| 13..15 | | 3 | unused |
| 16..27 | speed | 12 | signed (two's complement), mm/s, −2048..2047 |
| 28..37 | pitch | 10 | 360/1024° steps, 0..1023; values above 180° mean negative angles |
| 38..47 | roll | 10 | as pitch |
| 48..57 | heading | 10 | 360/1024° steps, 0..360° |
| 58..63 | battCurrent | 6 | 0.1 A steps, 0..6.3 A |
| 64..71 | battVoltage | 8 | 3 V + 0.1 V steps, 3..28.5 V |

Packet bytes 10..16 are unused. State packets from unpaired nodes are ignored.

### Extended telemetry frames (extended = 1)

A droid can publish any number of named telemetry channels (see [BBRTelemetry.h](../src/BBRTelemetry.h)).
A paired node discovers them with config requests 18..22 and asks for a stream with
`CONFIG_TELEM_STREAM`. The droid then sends *frames* to that node at the requested rate; a frame holds the
value of every channel, six per packet:

| Byte | Field | Meaning |
|---|---|---|
| 1..2 | timestamp | the droid's clock in ms, uint16, wraps |
| 3 | frame | frame counter, wraps |
| 4 bits 0..3 | part | packet number within the frame, 0..15 |
| 4 bits 4..7 | parts | packets per frame **minus 1** (0..15 means 1..16) |
| 5..16 | values | six int16, channels part·6 .. part·6+5; unused slots 0 |

A channel's value is its int16 times its `scale` (from `CONFIG_GET_TELEM_CHANNEL_INFO`). At most 96
channels fit into a frame. The stream stops if the requester doesn't renew it (send
`CONFIG_TELEM_STREAM` again) within 5 seconds, so a remote that goes away doesn't leave a droid
sending forever.

## Config packets (type 2)

Config packets are request/reply. Byte 1 holds the request type and the reply state:

| Byte | Bits | Field | Meaning |
|---|---|---|---|
| 1 | 0..5 | type | request type, see the table below |
| 1 | 6..7 | reply | 0 no reply wanted, 1 reply wanted, 2 reply: OK, 3 reply: error |
| 2..16 | | payload | depends on type |

The **reply** is the request packet sent back with `reply` set to 2 or 3 and the payload filled in where
the request asks for data. A requester matches a reply by sender, type and the identifying fields
(group, index, offset). Requests are idempotent; the reference requester tries three times, waiting
300 ms for a reply each time.

Who may send what:

- **Inputs and mixes** (4..7): only nodes paired as configurators.
- **Parameters** (8..15): every paired node may read; only configurators may set and save.
- **Telemetry and model** (18..24): every paired node.
- **Channel change** (16, 17): configurators.
- **E-stop reset** (25): paired transmitters and configurators, and only if the droid allows remote reset.

| Type | Name | Payload (from byte 2) |
|---|---|---|
| 4 | GET_NUM_INPUTS | reply: count (1) |
| 5 | GET_INPUT_NAME | index (1), name (packed name, 10 bytes = 13 chars) |
| 6 | GET_MIX | mix packet, request: input only |
| 7 | SET_MIX | mix packet |
| 8 | GET_NUM_PARAMS | group (1), reply: count (1) |
| 9 | GET_PARAM_NAME | group (1), index (1), reply: name (packed name, 13 bytes = 17 chars) |
| 10 | GET_PARAM_VALUE | value packet, or string chunk packet for string parameters |
| 11 | SET_PARAM_VALUE | value packet, or string chunk packet |
| 12 | GET_NUM_PARAM_GROUPS | reply: count (1) |
| 13 | GET_PARAM_GROUP_NAME | group (1), reply: name (packed name, 14 bytes = 18 chars) |
| 14 | GET_PARAM_INFO | info packet |
| 15 | SAVE_PARAMS | none |
| 16 | SET_CHANNEL | channel (1), timeout in 0.1 s (1) |
| 17 | CONFIRM_CHANNEL | channel (1) |
| 18 | GET_NUM_TELEM_GROUPS | reply: count (1) |
| 19 | GET_TELEM_GROUP_NAME | group (1), reply: name (packed name, 14 bytes) |
| 20 | GET_NUM_TELEM_CHANNELS | group (1), reply: count (1) |
| 21 | GET_TELEM_CHANNEL_NAME | group (1), index (1), reply: name (packed name, 13 bytes) |
| 22 | GET_TELEM_CHANNEL_INFO | group (1), index (1), reply: unit (1), scale (float, 4), stream index (1) |
| 23 | TELEM_STREAM | request: rate in Hz (1, 0 = stop); reply: rate, channels per frame (1), packets per frame (1) |
| 24 | GET_MODEL | reply: droid type (1), model name (packed name, 13 bytes) |
| 25 | RESET_ESTOP | none (since version 1) |
| 26 | GET_VERSION | reply: library version major, minor, patch (1 each), protocol version (1), firmware version (string, 10 bytes, any characters, 0-padded; may be empty) (since version 1) |
| 27 | GET_NUM_ACTION_GROUPS | reply: count (1) (since version 1) |
| 28 | GET_ACTION_GROUP_NAME | group (1), reply: name (packed name, 14 bytes = 18 chars) |
| 29 | GET_NUM_ACTIONS | group (1), reply: count (1) |
| 30 | GET_ACTION_INFO | action info packet |
| 31 | DO_ACTION | action packet |
| 63 | FACTORY_RESET | reserved, not implemented |

Types 0..3 and 32..62 are unused.

### Mix packet

| Byte | Field |
|---|---|
| 2 | input ID |
| 3..7 | interpolation 1: five int8 at 0, 25, 50, 75, 100 % |
| 8..12 | interpolation 2: five int8 |
| 13..14 | bits 0..6: axis 1, bits 7..13: axis 2, bits 14..15: mix type (bit field over both bytes) |

Axis 127 means "no axis". See `AxisMix` in [BBRTypes.h](../src/BBRTypes.h) for how a mix computes an input
value.

### Parameter packets

Parameters are organized in groups; groups and parameters are addressed by index. Types
(`Parameter::Type`): 0 bool, 1 int, 2 float, 3 string.

**Value packet** (types 10 and 11, non-string parameters):

| Byte | Field |
|---|---|
| 2 | group |
| 3 | index |
| 4 | type; a SET with the wrong type is refused |
| 5..8 | value: int32 for bool (0/1) and int, float for float, little-endian |

Reading a *secret* parameter (for example a Wi-Fi password) is refused with an error reply.

**Info packet** (type 14):

| Byte | Bits | Field |
|---|---|---|
| 2 | | group |
| 3 | | index |
| 4 | 0..2 | type |
| 4 | 3 | has minimum |
| 4 | 4 | has maximum |
| 4 | 5 | read-only |
| 4 | 6 | secret: can be set, never read |
| 4 | 7 | unused |
| 5..8 | | minimum (raw value, in the parameter's type) |
| 9..12 | | maximum; for strings the maximum length |
| 13..16 | | step |

**String chunk packet** (types 10 and 11, string parameters). Strings travel in chunks of up to 9
characters:

| Byte | Field |
|---|---|
| 2 | group |
| 3 | index |
| 4 | type (3) |
| 5 | offset of this chunk in the string |
| 6 | total length of the string |
| 7 | checksum: low byte of the CRC-32 (IEEE, as in zlib) of the whole string |
| 8..16 | up to 9 characters from offset, zero-padded |

To *read*, request offset 0, 9, 18, ... until the total length is covered. If the total length or the
checksum changes between chunks, the value changed while reading: start again. To *write*, send all
chunks; the droid collects them and applies the value only after the last one arrives, and only if the
checksum matches. A parameter never holds half a string.

### Action packets

Actions are a droid's named functions besides driving (open a door, extend an arm), in named groups. A
**trigger** fires once, a **toggle** is on or off (the droid keeps the state), a **hold** runs while held.

**Action info packet** (type 30), bytes after the config header:

| Byte | Bits | Field |
|---|---|---|
| 1 | | group |
| 2 | | index |
| 3 | 0..1 | type: 0 trigger, 1 toggle, 2 hold |
| 3 | 2 | state: toggle on / hold active |
| 4 | | reserved, 0 |
| 5..15 | | name (packed name, 11 bytes = 14 chars) |

**Action packet** (type 31): group (1), index (1), value (1: 0 off/stop, 1 on/start/renew/fire, 2 flip/fire),
then in the reply byte 4 bit 0: the state after the request. Only the receiver's active transmitter may
perform actions, while its link is up and the E-stop isn't latched; others get an ERROR reply. A hold started
this way stops unless renewed (value 1 again) within 300 ms. Renewals are sent with reply = 0 (no reply
wanted), and the receiver then sends none; nodes up to 1.1 answer anyway.

A droid evaluates no buttons for actions: remotes fire them over config packets (Monaco Remotes from a menu,
Monaco Deck from buttons on its screen).

### Channel change

Changing the radio channel of a remote and its droids is two-phase, so that no node gets lost on a
channel the others never reach:

1. The configurator sends `SET_CHANNEL` (channel, timeout) to each node. Each node replies OK, switches
   to the new channel and broadcasts a come-alive packet there every 200 ms.
2. The configurator, now on the new channel too, sends `CONFIRM_CHANNEL` to each node. A node that gets
   it stores the new channel. A node that doesn't get it within the timeout falls back to its old
   channel and broadcasts a come-alive packet there.

Channel numbers depend on the transport (ESP-NOW: Wi-Fi channels 1..13; XBee: 0x0B..0x1A).

## Pairing packets (type 3)

Byte 1 is the pairing type:

| Type | Name | Sent by | Payload |
|---|---|---|---|
| 0 | DISCOVERY_BROADCAST | the node that searches (a remote) | node info |
| 1 | DISCOVERY_REPLY | nodes in pairing mode | node info |
| 2 | REQUEST | the searching node, to one node | request |
| 3 | REPLY | the requested node | reply |
| 4 | INTRODUCTION | reserved, not used | |
| 5 | COMEALIVE | any node after boot or a channel change | node info |
| 6 | UNPAIR_INFO | a node that unpairs, to its partner | unpair info |
| 7 | CHALLENGE | the requested node, in answer to a request | challenge |
| 8 | PROOF | the requester, in answer to a challenge | proof |

**Node info** (discovery broadcast, discovery reply, come-alive):

| Byte | Bits | Field |
|---|---|---|
| 2 | | builder ID (0 = any) |
| 3 | | station ID |
| 4 | | station detail (for droids: the droid type) |
| 5 | 0 | is transmitter |
| 5 | 1 | is receiver |
| 5 | 2 | is configurator |
| 5 | 3..7 | protocol version (since version 1; 0 before) |
| 6..15 | | name: up to 10 characters, zero-padded, no terminator needed |

**Target.** Request, challenge, proof and reply carry the first 3 bytes of the SHA-256 of the receiving
node's 8-byte address (as in [Node addresses](#node-addresses)). On transports where they go out as broadcasts
(ESP-NOW, see below), a node ignores those whose target isn't its own address's.

**Request:**

| Byte | Bits | Field |
|---|---|---|
| 2..4 | | target |
| 5 | | reserved, 0 |
| 6 | 0 | pair as configurator |
| 6 | 1 | pair as transmitter |
| 6 | 2 | pair as receiver |
| 6 | 3..7 | protocol version |
| 7..16 | | name of the requesting node, as above |

The role bits are the *requester's* roles: the requested node stores the requester with these roles.

**Challenge:**

| Byte | Field |
|---|---|
| 2..4 | target (the requester's) |
| 5..8 | key ID of the node's pairing key, uint32 little-endian |
| 9..16 | node nonce: 8 random bytes |

**Proof:**

| Byte | Field |
|---|---|
| 2..4 | target |
| 5..8 | requester nonce: 4 random bytes |
| 9..16 | the first 8 bytes of HMAC(K, "BBRp" &#124; node nonce &#124; requester nonce &#124; request byte 6 &#124; request bytes 7..16) |

**Reply:**

| Byte | Field |
|---|---|
| 2 | result (below) |
| 3 | protocol version of the replying node |
| 4..6 | target |
| 7..14 | result OK or already paired: the first 8 bytes of HMAC(K, "BBRr" &#124; node nonce &#124; requester nonce &#124; result byte); otherwise 0 |

Results: 0 OK, 1 wrong key (another password), 2 invalid argument, 3 unknown node, 4 already paired, 5 other
error, 6 incompatible version, 7 no key (the node has no password), 8 too many (the node can't take another
encrypted peer).

**Unpair info:** byte 2, bits 0..2: the sender's roles to lift (configurator, transmitter, receiver), as
in the request.

### Keys

Every node has a **pairing key** K: 16 bytes, PBKDF2-HMAC-SHA256 of a password with the salt
`BBRemotes pairing key v1` and 4096 iterations. A droid gets it at build time ([scripts/bbr_pairing_key.py](../scripts/bbr_pairing_key.py)
passes it to the compiler as `BBR_PAIRING_KEY`); remotes, Monaco Deck and the simulator derive it from a
password the builder enters. The **key ID** is the first 4 bytes of HMAC-SHA256(K, "id"), read
little-endian: a non-secret fingerprint that tells a remote which password a droid uses. All HMACs are
HMAC-SHA256; "BBRp", "BBRr" and "BBRl" are the 4 ASCII bytes.

A successful pairing also gives the two nodes a **link key** for transport encryption:
HMAC(K, "BBRl" | node nonce | requester nonce), first 16 bytes. A new one with every pairing, also when the
node was already paired. Transports that use one key for the whole radio (XBee, once it encrypts) take K
itself. Both sides store the link key with the pairing.

### The pairing sequence

1. The droid is put into pairing mode (it *accepts pairing requests*). Nodes not in pairing mode ignore
   discovery broadcasts and pairing requests.
2. The remote broadcasts `DISCOVERY_BROADCAST` three times, then once a second while it searches (on
   transports with channels, on every channel in turn).
3. Each node in pairing mode whose builder ID matches (either side 0, or equal) answers with
   `DISCOVERY_REPLY`, both broadcast and straight to the asker, since broadcasts are unreliable. The
   remote collects the replies, ignoring duplicates.
4. The user picks a node; the remote sends it a `REQUEST` with its own roles. A remote always pairs as
   configurator, and as transmitter if it is one.
5. The node checks the protocol version (reply 6 if it differs) and whether it has a key (reply 7), and
   answers with a `CHALLENGE`: its key ID and a fresh node nonce. The challenge is valid for 5 seconds and
   for one proof.
6. The requester picks the key: the one given for this pairing (another builder's droid), else its own
   default key. If the key ID differs from the key's, it stops: the droid uses another password, and the
   remote asks for it. Otherwise it answers with a `PROOF`.
7. The node checks the proof (reply 1 if it is wrong), the roles and whether it already has the requester
   paired, stores the requester with the link key, and replies with its own MAC. "Already paired" counts as
   success.
8. The requester checks the reply's MAC and protocol version; if both are right, it stores the node with
   the link key and the roles from its discovery reply.

Neither the password nor the key goes over the air, and a recorded pairing doesn't help with the next one
(fresh nonces). Someone who records a pairing can try passwords offline against the MACs, though: hence
PBKDF2, and the advice to choose a long password. The **builder ID** keeps other builders' droids out of
the discovery list at a meeting; it is not a security feature. See [Security.md](Security.md).

After boot, a node broadcasts `COMEALIVE` (and sends it to each paired node), so that partners that kept
running know it is back. A receiver that has nothing paired since it started repeats the broadcast after 2, 4, 8 ...
seconds, at most every 30 s, until a node pairs with it; after an unpairing it stays quiet. Before unpairing, a node sends `UNPAIR_INFO` to the partner three times, without
waiting for a reply (the partner may be switched off).

## Names

**Short names** (node names in pairing packets): up to 10 bytes of plain characters, zero-padded. A name
of exactly 10 characters has no terminator.

**Packed names** (input, parameter, group, channel and model names in config packets) use 6 bits per
character, so *N* bytes hold *N*·8/6 characters. The characters are written MSB first: the first
character's most significant bit is the most significant bit of the first byte. Codes:

| Code | Character |
|---|---|
| 0 | end of name |
| 1..10 | `0`..`9` |
| 11..36 | `A`..`Z` |
| 37..62 | `a`..`z` |
| 63 | `_` |

Other characters can't be sent.

## Node addresses

Node addresses are 8 bytes. They don't appear in packets, except in Sat lines, but they are how the
library stores pairings:

| Transport | Bytes 0..5 | Bytes 6..7 |
|---|---|---|
| ESP-NOW, Bluetooth LE | MAC address (BLE: the node's Monaco ID) | 0, 0 |
| XBee | bytes 0..3: low 32 bits of the 64-bit address, little-endian; bytes 4..7: high 32 bits, little-endian | |
| UDP | bytes 0..3: IPv4 address in network order; bytes 4..5: port, big-endian | 0x55, 0xff |

## Transports

All transports carry the 18-byte packet unchanged.

**ESP-NOW.** One packet per ESP-NOW frame. Broadcasts go to ff:ff:ff:ff:ff:ff. Channel: the Wi-Fi
channel, 1..13. Paired peers are encrypted: ESP-NOW's CCMP with the pairing's link key as the peer's LMK and
the PMK `BBRemotes PMK v1` (16 ASCII bytes). An encrypted peer's unencrypted frames are dropped by the
radio, so the pairing packets 2, 3, 7 and 8 go out as broadcasts, with the target saying whom they are for.
Discovery, come-alive and unpair info are broadcasts anyway. ESP-NOW limits the number of encrypted peers
(ESP-IDF default 7, at most 17); a node that has no room left replies 8.

**XBee** (802.15.4, API mode 2). Packets go out as 64-bit-address transmit requests (frame type 0x00)
with the packet as RF data; received packets arrive as RX frames (16 or 64-bit addresses). Broadcasts go
to the 802.15.4 broadcast address 0xFFFF, without acknowledgement. Unicasts are
acknowledged and retried by the XBee itself, except telemetry and some control packets: after 3 missed
acknowledgements in a row, control packets to that node go out without one, except one every 0.5 s to see
whether it is back. E-stop packets are always acknowledged. `MXBProtocol::setControlAcks(false)` sends all control
packets except E-stops without acknowledgement. Not encrypted: pairing is authenticated by the handshake, the
traffic is plain. XBee AES (one key per radio, the droid's K) is built in but off (`BBR_XBEE_ENCRYPTION`) until a
problem with the XBee 3 modules is solved; switching it on doesn't change the wire protocol.

**UDP.** One packet per datagram. Each node has its own unicast socket (default port 7710, or the next
free one). Broadcasts go to the multicast group 239.255.66.82, port 7701, with multicast loopback, so
several nodes can run on one computer. Every node that should see the others must use the same group and
port.

**Bluetooth LE** (experimental in 1.0). GATT service `6d6f6e61-636f-0001-8b8b-5242424d5254` with the
characteristics RX (`…0002…`, write: peers write packets here), TX (`…0003…`, notify: packets to the
peer) and ID (`…0004…`, read: the node's 6-byte Monaco ID; a central writes its own ID here). A node
advertises the 128-bit service UUID `6d6f6e61-636f-0005-RRBB-IIIIIIIIIIII`: RR = roles (bit 0 transmitter,
1 receiver, 2 configurator, 7 accepts pairing requests), BB = builder ID, I = the 6-byte ID, all in hex.
Broadcasts go to every linked node.

**Sat** (serial line, between a computer or remote and a SatBridge that forwards to a radio). One packet
per line:

```
[<address, 16 hex digits>/<packet, 36 hex digits>]
```

55 characters. Towards the radio side the address is the destination, or `ffffffffffffffff` for a
broadcast; from the radio side it is the sender's address. `[` always starts a new line, characters
outside brackets are ignored (log output from the other end), and lines with a wrong length, invalid hex
or a wrong CRC are dropped.

Lines starting with `~` are commands between the host and the SatBridge, for encryption on the radio
side (the host does the pairing, the bridge the radio):

| Line | From | Meaning |
|---|---|---|
| `~key <address> <32 hex digits>` | host | the link key for a node the host has paired with: the bridge sets it up as an encrypted peer |
| `~key <address> -` | host | the node is no longer paired: drop its key |
| `~key * -` | host | drop all keys (the host sends it when it starts) |
| `~radiokey <32 hex digits>` / `none` / `-` | host | radios with one key (XBee): use this key / no encryption / the bridge's own setting |
| `~radiokey ok` | bridge | the radio key is set |
| `~addr <address> <type> [<channel>] [spectrum]` | bridge | in answer to `~key * -`: the bridge's radio address, protocol type letter (`E`, `X`, ...), if it can change it its radio channel, and `spectrum` if it answers `~spectrum` (1.1.1 and later) |
| `~channel <n>` | host | switch the bridge's radio to channel n |
| `~channel ok <n>` / `~channel failed <n>` | bridge | the answer, with the channel the radio is on now |
| `~spectrum` | host | measure how busy each channel is (about a second, the radio leaves its channel meanwhile) |
| `~spectrum <dbm\|pct> <current> <ch>:<MHz>:<tenths> ...` | bridge | the answer: unit (energy in dBm, or percent of the time in use), the current channel, then per channel its number, center frequency and value in tenths, e.g. `~spectrum pct 6 1:2412:35 ... 13:2472:0`; `~spectrum failed` if the radio can't measure |

The host resends its keys every 5 seconds, so a bridge that restarted gets them back. A host whose bridge
radio is ESP-NOW pairs by broadcast, like ESP-NOW nodes. A bridge that reports a channel can be moved: the
host then searches all channels of the bridge's radio, pairs on the droid's channel, and keeps that channel
with its pairing. A host with nothing else paired joins the droid's channel instead of moving the droid, so a
droid that another remote drives stays where that remote expects it. Bridges without a channel in `~addr`
(older firmware) stay on their channel, and a host doesn't send `~spectrum` to a bridge that doesn't list
`spectrum` there.

## Versioning

Nodes advertise their protocol version in node info (byte 5, bits 3..7), pairing requests (byte 6, bits
3..7) and pairing replies (byte 3). Firmware from before 1.0 sends 0 there.

- A node refuses a pairing request with another version: reply result 6, with its own version.
- A requester doesn't pair if the reply's version differs from its own, even if the result is OK
  (firmware from before 1.0 doesn't check, and replies OK with version 0).
- Nodes that are already paired compare the version the other one announces when it comes alive (and in
  discovery and pairing packets). If it differs (one side got new firmware), a node ignores the other's
  packets, except pairing packets, until the versions match again; remotes and Monaco Deck say which side
  needs an update.
- `GET_VERSION` (config type 26) tells a paired node the library version, the protocol version and the
  firmware version the node's code sets.

**A new version** is needed for any change that a node with the old version would misread: new meaning
for a used field, a moved field, a new packet layout, or a feature that is unsafe if the other side
ignores it (that is why the E-stop and heartbeat bits came with version 1). Within a version, new
optional features may use the unused bits, which older nodes send as 0 and ignore, and new config request
types, which older nodes answer with an error.

## Portability

The reference implementation reads and writes packets by casting the bytes to packed C structs with bit
fields. That works with GCC and Clang on little-endian machines (ESP32, x86, ARM) — the layout described
here. On Windows, use MinGW-w64 or Clang with GCC bit field layout, not MSVC: Microsoft's bit field
layout (used by MSVC, clang-cl, and MinGW with `-mms-bitfields`) starts a new storage unit whenever the
declared type of the next field changes size, so the same struct comes out with other offsets and a
different size. The packet structs ask for the GCC layout explicitly (`gcc_struct`) where the compiler
supports it. Size checks at compile time catch most wrong layouts; beyond that, every Monaco protocol
checks the bit positions against known bytes when it starts (`wireFormatOK()`) and refuses to start if
they are wrong, and the test suite in [`test/host`](../test/host/) compares whole packets with fixed bytes.

An implementation in another language should encode the fields explicitly, as described above.

## Worked examples

These are the "golden" packets from [`test/host/test_main.cpp`](../test/host/test_main.cpp).

**Discovery broadcast**, `0b003e00000952656d6f74650000000000d8`:

| Bytes | Value | Meaning |
|---|---|---|
| `0b` | 0000 1011 | type 3 (pairing), source 2 (droid), seqnum 0, extended 0 |
| `00` | 0 | DISCOVERY_BROADCAST |
| `3e` | 62 | builder ID |
| `00 00` | | station ID, station detail |
| `09` | 0000 1001 | is transmitter, protocol version 1 |
| `52 65 6d 6f 74 65 00 00 00 00` | "Remote" | name |
| `00` | | unused |
| `d8` | | CRC |

**Set a float parameter**, `220b0205020000c03f000000000000000094`:

| Bytes | Value | Meaning |
|---|---|---|
| `22` | 0010 0010 | type 2 (config), source 0 (left remote), seqnum 2 |
| `0b` | 00 001011 | SET_PARAM_VALUE (11), reply 0 |
| `02 05` | | group 2, index 5 |
| `02` | | type float |
| `00 00 c0 3f` | 1.5 | value |
| `00` × 8 | | unused |
| `94` | | CRC |

**Control packet**, `00ff60fedf7ffffdfdfdfdfdbd8000000018`: stick at horizontal −0.5, vertical 0.8,
button 1 pressed, everything else centered or 0, primary. Payload bits 0..9 are `0x0ff` = 255
(⌊0.25 · 1023⌋), bits 10..19 are `0x398` = 920 (⌊0.9 · 1023⌋).
