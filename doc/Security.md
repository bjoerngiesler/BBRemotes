# Security

**Safety** is resilience against accidents: a remote's battery dying, a crowded 2.4 GHz band, someone
inadvertently sending on the same channel. **Security** is resilience against intentional attacks: someone
reading the traffic, or pretending to be your transmitter.

BBRemotes is built for strong safety (see [Safety.md](Safety.md)). Its **security is weak**, and we say so
openly. For the intended use — hobby droids at home, at builder meetings and at conventions, where nobody is
trying to take over your droid — we consider that acceptable for 1.0. If your setup has to withstand a
deliberate attacker, BBRemotes 1.0 is not enough on its own.

## What an attacker within radio range can do today

**Read everything.** No transport is encrypted: ESP-NOW peers are added without encryption, XBee runs without
AES, UDP is plain, and Monaco over BLE doesn't bond. Control values, telemetry, parameters and node names can be
recorded by anyone with a suitable radio or on the same network.

**Pair with your droid.** A droid accepts pairing requests at any time. The pairing secret is a fixed default
that is the same for every node (unless the droid's code sets its own with `setPairingSecret()`), and it travels
in clear text in the pairing request. Anyone with the firmware, or who recorded a pairing, can pair a transmitter
or configurator of their own, and then drive the droid, change its mixes and its parameters.

**Pretend to be your transmitter.** Packets are accepted by sender address (MAC, XBee or IP address). Addresses
can be forged, so an attacker who has seen your remote's address can send control and configuration packets in
its name, without pairing.

**Replay.** There is no replay protection: recorded packets can be sent again later. The 3-bit sequence number
is for ordering, not for security.

**Learn secret parameters.** Parameters marked secret (e.g. a Wi-Fi password) can't be read back from the droid,
but setting one sends the value over the air in clear text.

**Jam or flood the link.** No radio protocol can prevent this. Here safety takes over: when control packets stop
getting through, the droid's failsafe sets the inputs to neutral and waits for the sticks to be centered before
it drives again. An attack that blocks the link stops the droid; it doesn't make it drive.

## What is not a security feature

- **Pairing** keeps other people's remotes from controlling your droid by accident. Against an attacker it
  doesn't help (see above).
- **The builder ID** only keeps other builders' nodes out of your discovery list. It is one byte, sent in clear
  text.
- **Checksums** catch corrupted packets, not forged ones: anyone can compute them.

## What you can do

- **Keep a physical kill switch** on large droids, independent of the radio. It covers both a failing radio and
  someone else's.
- Set your own pairing secret with `setPairingSecret()` (on the droid and the transmitter). It doesn't stop
  someone who records a pairing, but it stops casual pairing with the default.
- **UDP:** use your own WPA2/WPA3 network, not an open one, and never forward the UDP ports to the internet.
- **Satellite:** the serial line to a SatBridge is as trustworthy as the computer it is plugged into.
- Don't store secrets on a droid that you'd mind someone else learning.

## Planned

Transport encryption with a key per droid, made from a password (see doc/TODO-1.0.md, E1):

- the builder chooses a password at the droid's first build (a file in the project folder that git ignores);
  the build turns it into a 128-bit key and compiles it in. No pairing button is needed on the droid;
- each remote and Monaco Deck stores a default password, entered once. When pairing, you choose between the
  default and a password for just this droid, e.g. another builder's;
- pairing proves that both sides know the key without sending it; ESP-NOW encryption for paired peers, XBee
  AES, BLE bonding with encryption.

This will make reading the traffic and sending in someone else's name much harder, but the protection is only
as good as the password: choose a long one. Anyone who knows it, or has the droid in hand and reads its flash,
has full access. UDP stays unencrypted; use your own network.

## Reporting a security problem

Open an issue on GitHub, or, for anything you'd rather not post publicly, contact the maintainers on
[Discord](https://discord.gg/wEAYUV2dQq).
