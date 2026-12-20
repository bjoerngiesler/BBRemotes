# Security

**Safety** is resilience against accidents: a remote's battery dying, a crowded 2.4 GHz band, someone
inadvertently sending on the same channel. **Security** is resilience against intentional attacks: someone
reading the traffic, or pretending to be your transmitter.

BBRemotes is built for strong safety (see [Safety.md](Safety.md)). Its security is the security of a password:
pairing needs the droid's password, and on ESP-NOW the traffic of paired nodes is encrypted. That is meant for
hobby droids at home, at builder meetings and at conventions. It is not a hardened system: if your setup has to
withstand a determined attacker, BBRemotes alone is not enough.

## How it works

**One password per droid.** The builder chooses a password when building the droid: the first line of
`bbr_password.txt` in the droid's project folder (next to platformio.ini; keep it out of git). The build
([scripts/bbr_pairing_key.py](../scripts/bbr_pairing_key.py), run automatically by PlatformIO) turns it into a 128-bit key with PBKDF2-HMAC-SHA256
and compiles the key in; the password itself never reaches the droid. Without the file the build stops. Short
passwords (under 10 characters) give a warning. Without PlatformIO (Arduino
IDE), set the password in the sketch with `protocol.setPairingPassword()`, as
[examples/MouseDroid](../examples/MouseDroid/) does, and don't publish the sketch with it. It is then in the firmware
in clear text; to avoid that, run the script by hand (its header says how).

**A default password on remotes and Monaco Deck.** You enter it once: on a Monaco remote under
Remotes > Password... (or `rss password <password>` on the USB console), in Monaco Deck on the Droids tab, in the
simulator in the Connection panel. Only the key is stored. Droids built with the same password pair with one
press. For another builder's droid, the remote notices that the droid uses another password and asks for it,
for this pairing only. The left remote passes its default password on to the right remote over their
encrypted link, whenever it changes and when the right remote comes back; the left remote's password wins.

**Pairing proves the key without sending it.** The droid sends a random challenge, the remote answers with an
HMAC over it made with the key, the droid proves the same back (see [Protocol.md](Protocol.md#keys)). Neither
the password nor the key goes over the air, and a recorded pairing can't be replayed.

**Encryption.** Each pairing gives the two nodes a fresh link key. On ESP-NOW, paired nodes are encrypted
peers (CCMP with the link key): nobody else can read their traffic, and unencrypted frames sent in a paired
node's name are dropped by the radio.

| Transport | Pairing | Traffic |
|---|---|---|
| ESP-NOW | password handshake | encrypted, per pair of nodes |
| XBee (droids, and the link between the two Monaco remotes) | password handshake | **not encrypted** in 1.0 (see below) |
| UDP | password handshake | not encrypted: use your own WPA2/WPA3 network |
| Bluetooth LE (Monaco, experimental) | password handshake | not encrypted, no bonding |
| SatBridge serial line | done by the host | as trustworthy as the computer it is plugged into |

**XBee encryption will come in the next version, but it will not require a change in protocol.** The code is
there (one AES key per radio, the droid's key), but the remotes' XBee 3 modules showed garbled frames with AES
on in the mode BBRemotes uses, so it stays off in 1.0. Until then, XBee pairings are authenticated, but the
traffic can be read and, by someone who has seen your remote's address, forged.

## What an attacker within radio range can still do

**Guess the password offline.** Someone who records a pairing can try passwords against it on a computer,
as fast as their hardware computes PBKDF2. A long password (a few random words, well over 10 characters)
makes that hopeless; a short or common one doesn't.

**Read the key from a droid.** The key is in the droid's flash, unencrypted (no ESP32 flash encryption).
Someone who has your droid in hand can read it, and with it pair with every droid that uses the same password.

**Use the password.** Everyone who knows a password has full access to every droid built with it, like a
Wi-Fi password: driving, mixes, parameters. A remote paired with the right remote can also change the
remotes' default password (parameter pairing.key). Give a droid its own password if you share yours.

**Listen to unencrypted transports.** XBee (in 1.0), UDP and BLE carry control values, telemetry, parameters
and names in clear text, and an attacker who has seen a node's address can send packets in its name. Setting a
*secret* parameter (e.g. a Wi-Fi password) over one of them sends the value in clear text.

**Jam or flood the link.** No radio protocol can prevent this. Here safety takes over: when control packets stop
getting through, the droid's failsafe sets the inputs to neutral and waits for the sticks to be centered before
it drives again. An attack that blocks the link stops the droid; it doesn't make it drive.

## What is not a security feature

- **The builder ID** only keeps other builders' nodes out of your discovery list. It is one byte, sent in clear
  text.
- **Checksums** catch corrupted packets, not forged ones: anyone can compute them.
- **The key ID** a droid announces is a fingerprint, so a remote can pick the right password. It reveals
  nothing about the key.

## What you can do

- **Choose a long password**, and a droid-specific one for droids that others drive.
- **Prefer ESP-NOW** for droids where it matters, until XBee encryption comes.
- **Keep a physical kill switch** on large droids, independent of the radio. It covers both a failing radio and
  someone else's.
- **UDP:** use your own WPA2/WPA3 network, not an open one, and never forward the UDP ports to the internet.
- Changing a password means rebuilding the droid and pairing again; existing pairings keep their link keys until
  they are unpaired.
- Don't store secrets on a droid that you'd mind someone else learning.

## Reporting a security problem

Open an issue on GitHub, or, for anything you'd rather not post publicly, contact the maintainers on
[Discord](https://discord.gg/wEAYUV2dQq).
