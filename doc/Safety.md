# Safety

A droid that keeps driving when it no longer hears its remote is the most common real-world hazard with large
droids: a 100 kg R2 unit driving off a stage edge. This page describes what BBRemotes does about it, what it
cannot do, and what you have to do in your droid's code.

Safety here means resilience against accidents: a remote's battery dying, a crowded 2.4 GHz band, someone
inadvertently sending on the same channel. Resilience against intentional attacks is security, and that is
weak in BBRemotes; see [Security.md](Security.md).

## What the library guarantees

**Only paired nodes control a droid.** Control packets and configuration requests from nodes that are not
paired are ignored, so another builder's remote on the same channel can't drive your droid by accident. (This
protects against mistakes, not against someone who wants to; see [Security.md](Security.md).) All packets carry
a checksum; corrupted packets are dropped.

**No receiver without a failsafe.** A protocol with a receiver refuses to operate until
`setCommTimeoutWatchdog()` was called with a timeout greater than 0 and a callback. Until then, `step()`
processes no packets, transmits nothing and stores nothing, and prints once per second:

    BBRemotes: no failsafe set. Call setCommTimeoutWatchdog() before step(). Refusing to operate.

**Inputs go to failsafe values on link loss.** When no primary control packet has arrived for the timeout, the
library, in this order:

1. sets every input to its failsafe value: `float&` inputs are written, callback inputs are called once with
   the value;
2. disarms the drive inputs (see below);
3. calls your watchdog callback, once per timeout.

The default failsafe value is **neutral**: the input's mix evaluated with all sticks centered and all buttons
released. For the usual centered mixes that is 0. Per input you can choose otherwise:

```cpp
rx->setFailsafe(input, value);   // a fixed value
rx->setFailsafeHold(input);      // keep the last value (a dome angle, lights)
rx->setFailsafeNeutral(input);   // back to the default
```

Inputs without a mix are never written by the library, also not on a timeout.

**Watch your drive mixes.** "Neutral" is whatever the mix gives at rest. A drive input mapped to a 0..1 curve
(e.g. `INTERP_LIN_POSITIVE` on a stick) gives 0.5 with the stick centered: the droid moves with the sticks
centered, its failsafe value is half speed, and it arms at half speed. Map drive inputs with a curve that passes
through 0 in the middle. The droid prints a warning when it gets such a mix, and Monaco Deck asks before it
sends one.

Input values can go beyond ±1: a curve can be turned up to 127 % to overdrive, and an additive mix of two axes
adds up. That's by design; clamp the values to what your motors and servos can take.

**Drive inputs re-arm only at neutral.** After boot, after a timeout and after a transmitter was paired, an input
that requires arming stays at its failsafe value until a control packet arrives in which its mixed value is
neutral (within `armingDeadband()`, default 0.05). Only then does it follow the transmitter again, and the
library prints `Input "Speed" armed`. So a droid never starts moving because a stick was already deflected when
the link came up. Arming is on by default for the inputs with the standard drive names (`INPUT_NAME_SPEED`,
`INPUT_NAME_TURN_RATE`, `INPUT_NAME_X`, `INPUT_NAME_Y`, `INPUT_NAME_SPEEDY`, `INPUT_NAME_DOME_RATE`); for any
other input call `rx->setRequiresNeutralToArm(input, true)`.

**Emergency stop.** Every control packet has an E-stop bit, evaluated by the library before any mix, so it can't
be mapped away. When a paired transmitter sets it (in a primary or a secondary packet), the droid latches: the
inputs go to their failsafe values, the callback set with `rx->setEstopCallback()` is called once, and control
packets are ignored until the E-stop is reset. Reset it from the droid's code with `rx->resetEstop()`; remotes
can reset it only if the droid allows it (`rx->setRemoteEstopReset(true)`). After a reset the drive inputs must
see neutral again. The latched state goes back to the remotes in the base telemetry.

Neutral inputs alone don't stop a droid that moves by itself, such as one that balances: its control loop keeps
running. Use the callback to stop it, in the way that is safe for your droid. One that stands without balancing can
switch its drive off and brake; one that would fall over should stop driving but keep balancing.

- Monaco Remotes: both top buttons + Confirm, on either remote of a pair. "Clear E-Stop" in the droid's menu
  resets it.
- Monaco Deck: the E-STOP button on the drive screen, or L1 + R1 + Start (the same buttons). Deck shows when
  the droid reports the E-stop latched, and offers the reset.
- Your own transmitter: `tx->setEstop(true)`. A single call is enough: the bit is sent for at least 0.5 s, so a
  short press survives lost packets.

**Transmitter heartbeat.** A transmitter that calls `tx->heartbeat()` once per cycle of its control loop marks
its packets as supervised. If its radio keeps sending but the loop has stopped (the counter in the packets no
longer moves) for longer than the comm timeout, the droid treats it like a lost link: failsafe values, then the
watchdog callback. Monaco Remotes call it from their main loop, Monaco Deck while its UI delivers input.
Transmitters that never call it are not supervised this way.

**The secondary remote is supervised too.** With a pair of remotes (or the Deck's two halves), the primary one
carries the link: the timeout watches its packets. The secondary's packets reach the inputs only while that link
is up, so after a link loss a drive input on the secondary stick (e.g. the dome) can't re-arm and drive on its
own. If the secondary goes silent, or its control loop stops, while the primary keeps sending, the inputs mixed
from its axes go to their failsafe values and must see neutral again; the others keep working, and your watchdog
callback isn't called (the droid is still under control). Which remote of a pair is primary is a setting
([Primary and secondary](../README.md#primary-and-secondary)); the radio link of a Monaco pair always runs
through the left remote, which forwards the right one's packets.

**One remote drives at a time.** Several remotes can be paired with a droid (yours, a spare, a friend's), but
the droid follows only its *active* transmitter: the first one it hears after boot. The others' sticks and
buttons are ignored; their E-stop still works. The active remote stays active through a lost link: the droid
stops and waits for it, and a spare lying on the table doesn't take over by itself. To take over, hold any
button on the other remote for 2 s (`setTakeoverHoldTime()` changes that). The droid then sets all inputs to
their failsafe values; the new remote drives once its buttons are released and its sticks centered. The
droid tells each remote in its telemetry whether it is the active one, so the remotes and Monaco Deck can show
it. (That needs telemetry: the droid's code has to call `sendTelemetry()`.)

**Actions only from the driver.** Actions (doors, arms; see [`BBRActions.h`](../src/BBRActions.h)) can only be fired by the
droid's active transmitter, while its link is up and the E-stop isn't latched. A hold action (an arm that
extends while you hold it on the remote) runs only while the remote renews it: it stops unless renewed within
300 ms, on link loss, on an E-stop and when another remote takes over. Toggles (a door) keep their
state: if a door must close on link loss, do it in your watchdog callback (`action.set(false)`).

**A changed mix disarms.** When a remote changes the mix of an armed drive input, the input goes to its failsafe
value and follows again only once it is neutral with the new mix. (A new mix could put it on an axis that is
deflected right now, or turn it around.) Sending the same mix again changes nothing.

**Protocol version.** Discovery and pairing carry the Monaco protocol version. Nodes with different versions
don't pair, and remotes and Deck say which side needs an update -- a droid with older firmware wouldn't know the
E-stop bit.

The host tests check all of this: `make -C test/host check` (unit tests) and
`make -C apps/MonacoHostTools check` (two programs over loopback: inputs are neutral when the watchdog
callback runs, a transmitter that comes back with the stick deflected doesn't move the input until it was
centered, an E-stop latches and holds the inputs at their failsafe values).

## Choosing the timeout

The examples use 0.25 s. At 25 control packets per second that is about 6 lost packets in a row. A 100 kg R2 at
1.5 m/s still covers 38 cm before it starts braking (75 cm at 0.5 s). Shorter timeouts stop sooner, but on a busy
2.4 GHz band (conventions) a short burst of interference can then stop the droid for no reason. Heavy or fast
droids should stay at 0.25 s or below; a small droid on a crowded floor can afford more.

## What the library cannot do

**The watchdog runs in `protocol.step()`.** If your droid's loop blocks (an I2C bus hangs, a long `delay()`, a
blocking file operation), `step()` isn't called and the watchdog never fires; the motors keep their last
command. Add a second, independent layer:

- the motor controller's own command timeout (most serial motor controllers, e.g. RoboClaw or ODrive, have one),
  so it stops when your code stops sending;
- and/or the ESP32 task watchdog (`esp_task_wdt`), which resets the board when the loop stops running.

**Stop is not always "motors off".** The library gives you neutral inputs; what neutral means for your droid is
up to your code:

- a droid that would fall over without balancing must keep balancing with a zero setpoint; one that stands on its own, like D-O (its weight sits below the axle), can stop driving and brake;
- a heavy droid needs a limited braking ramp, so it doesn't tip forward or skid.


**Commercial droids.** Sphero and Droid Depot droids know nothing of the failsafe, the E-stop or the heartbeat;
their own firmware decides what happens on link loss. Monaco Deck sends neutral values while its E-stop is on;
the Monaco Remotes don't, and those droids don't latch.

## Not there yet

- **Exact packet loss:** `Protocol::linkStats()` gives the last-packet age, packets per second and the longest
  recent gap (Monaco Deck warns with it), not a loss percentage.

Transport encryption is a security matter; see [Security.md](Security.md).
