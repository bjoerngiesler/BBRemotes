# Safety

A droid that keeps driving when it no longer hears its remote is the most common real-world hazard with large
droids: a 100 kg R2 unit driving off a stage edge. This page describes what BBRemotes does about it, what it
cannot do, and what you have to do in your droid's code.

Safety here means resilience against accidents: a remote's battery dying, a crowded 2.4 GHz band, someone
inadvertently sending on the same channel. Resilience against intentional attacks is security, and that is
weak in BBRemotes 1.0; see [Security.md](Security.md).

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

**Drive inputs re-arm only at neutral.** After boot, after a timeout and after a transmitter was paired, an input
that requires arming stays at its failsafe value until a control packet arrives in which its mixed value is
neutral (within `armingDeadband()`, default 0.05). Only then does it follow the transmitter again, and the
library prints `Input "Speed" armed`. So a droid never starts moving because a stick was already deflected when
the link came up. Arming is on by default for the inputs with the standard drive names (`INPUT_NAME_SPEED`,
`INPUT_NAME_TURN_RATE`, `INPUT_NAME_X`, `INPUT_NAME_Y`, `INPUT_NAME_SPEEDY`, `INPUT_NAME_DOME_RATE`); for any
other input call `rx->setRequiresNeutralToArm(input, true)`.

The host test `make -C examples/MonacoHostTools check` verifies both: inputs are neutral when the watchdog
callback runs, and a transmitter that comes back with the stick deflected does not move the input until the
stick was centered.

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

- a balancing droid (BB-8, D-O) must keep balancing with a zero setpoint; cutting the motors makes it fall over;
- a heavy droid needs a limited braking ramp, so it doesn't tip forward or skid.

**Only primary control packets reset the timeout.** The timeout watches the primary (left) remote. If the
secondary (right) remote of a pair goes silent while the primary keeps sending, there is no timeout, and inputs
mixed from secondary axes keep their last value. Map drive inputs to the primary remote.

**The transmitter side.** Monaco Deck sends neutral values when its UI thread stops delivering input (see
apps/MonacoDeck/src/Link.h). The Monaco Remotes don't have an equivalent yet: a remote whose main loop hangs
while its radio keeps sending would keep sending its last values.

## Not there yet

Planned for 1.0 (see doc/TODO-Safety.md and doc/TODO-1.0.md):

- **Emergency stop:** a latching E-stop bit in the control packet, independent of any mix.
- **Transmitter heartbeat:** a counter from the transmitter's control loop, so a receiver notices a transmitter
  whose loop is stuck while its radio still sends.
- **Exact packet loss:** today `Protocol::linkStats()` gives the last-packet age, packets per second and the
  longest recent gap (Monaco Deck warns with it); an exact loss figure comes with the heartbeat counter.

Transport encryption is a security matter; see [Security.md](Security.md).
