# TODO for 1.0: Safety, protocol version, transport encryption

Tasks for Claude Code. Work through them in order; each task names the files to start from, what to do and how
to verify it. Keep the existing code style. All wire-format changes (tasks S4, S5, V1) go into **one** format
change, so 1.0 breaks compatibility once, not three times.

Background: a droid that keeps driving when it no longer hears its remote is the most common real-world hazard
with large droids (100 kg R2 units driving off stage edges). Today the library does nothing on a lost link unless
the droid's code asks it to.

Current state (checked on commit 4e872ed):
- `Protocol::step()` ([src/BBRProtocol.cpp](../src/BBRProtocol.cpp), ~line 341) only calls the comm timeout watchdog if one was registered
  with `setCommTimeoutWatchdog()`. `commTimeoutSeconds_` defaults to 0, the callback to `nullptr`.
- Inputs registered with `Receiver::addInput()` ([src/BBRReceiver.h](../src/BBRReceiver.h)) are `float&` references or callbacks; on a
  timeout they keep their last value.
- The timer is reset only by primary control packets (`commHappened()` in [src/MCS/BBRMProtocol.cpp](../src/MCS/BBRMProtocol.cpp) ~line 143).
  Keep it that way.
- The watchdog callbacks in examples/MCSReceiver, examples/SimBridge and [examples/MonacoHostTools/monaco_rx.cpp](../examples/MonacoHostTools/monaco_rx.cpp)
  only print a message. Only the README's minimal droid zeroes its inputs.
- Monaco Deck already sends neutral values when its UI thread stops calling `setInput()`
  ([apps/MonacoDeck/src/Link.h](../apps/MonacoDeck/src/Link.h), INPUT_TIMEOUT_MS). Good; the remotes don't have an equivalent yet.

---

## S1. No failsafe callback, no operation (done)

A receiver must not run without a failsafe.

- In `Protocol::step()`: if this protocol has a receiver (`createReceiver()` was called) and no comm timeout
  callback is set, print an error and return without doing anything else (no packet processing, no
  transmitting, no storage).
- Rate-limit the message (e.g. once per second), so the serial console stays readable.
- Message, something like:
  `BBRemotes: no failsafe set. Call setCommTimeoutWatchdog() before step(). Refusing to operate.`
- Transmitter-only protocols, configurators and the commercial BLE protocols (Sphero, Droid Depot: they are
  transmitter-side) are not affected.
- Reject a timeout of 0 or less in `setCommTimeoutWatchdog()` (print an error, keep the receiver refusing).

Verify: build examples/MCSReceiver with the watchdog line removed: it prints the error and does not pair or
receive. With the line in: works as before.

Done: `Protocol::failsafeMissing()`, checked first in every `step()`. Verified on the host with monaco_rx. The
Simulator and the left remote's inter-remote link got watchdogs (they had none).

## S2. The library sets inputs to failsafe values itself (done)

- On a timeout, before calling the user's callback, the library sets every input to its failsafe value: `float&`
  inputs are written, callback inputs are called once with the value.
- Default failsafe value: the input's mix evaluated with all axes centered / buttons released (i.e. "neutral").
- Per-input override, e.g. `rx->setFailsafe(input, value)` and `rx->setFailsafeHold(input)` (keep last value, for
  a dome or lights).
- Document the order (inputs first, then callback) in [BBRProtocol.h](../src/BBRProtocol.h).

Verify: unit test (see S8) and the loopback test.

Done: `Receiver::applyFailsafe()`, called from `Protocol::step()` before the watchdog callback; `setFailsafe()`,
`setFailsafeHold()`, `setFailsafeNeutral()`. Inputs without a mix are left alone.

## S3. Re-arm only after neutral (done)

After a timeout, inputs marked as arming-relevant stay at their failsafe value until a control packet arrives in
which their mixed value is neutral (inside the deadband). Only then do they follow the transmitter again.

- Flag per input, e.g. an optional argument to `addInput()` or `rx->setRequiresNeutralToArm(input)`. Default: on
  for inputs with the standard drive names (`INPUT_NAME_SPEED`, `INPUT_NAME_TURN_RATE`, ...), off otherwise.
- Also applies after boot and after pairing: a droid never starts moving because a stick was already deflected.
- Print once when re-armed.

Verify: loopback test (S8) with the stick deflected when the link comes back.

Done: `setRequiresNeutralToArm()`, `isArmed()`, `setArmingDeadband()` (default 0.05). Disarmed on boot, timeout
and when a transmitter is paired. SimBridge and monaco_rx opt in their custom-named drive inputs.

## S4. Emergency stop bit (wire format) (done)

- `MControlPacket` ([src/MCS/BBRMPacket.h](../src/MCS/BBRMPacket.h)) uses bits 0..103 of its 16-byte payload; bits 104..127 are free. Add
  an `estop : 1` bit.
- Evaluated by the library, independent of any mix, so it cannot be remapped away over the air.
- On the droid it latches: inputs go to failsafe, a new `setEstopCallback()` is called, and the state stays
  until explicitly reset (`rx->resetEstop()`, or a dedicated reset from the transmitter when the droid allows it).
- Monaco Remotes: a button combination (to be defined with Björn) sets the bit. Monaco Deck: a clearly visible
  E-STOP button plus a gamepad combination.
- Show the latched state in the base telemetry, so Deck and remotes can display it.

Done: control packet bit 104 (`estop`), state packet bit 11 (`estopLatched`), `CONFIG_RESET_ESTOP`.
`Receiver::setEstopCallback()`, `triggerEstop()`, `resetEstop()`, `setRemoteEstopReset()`;
`Transmitter::setEstop()` (sent for at least 500 ms); `MProtocol::resetRemoteEstop()`. Remotes: both top
buttons + Confirm on either remote (Björn); they show "E-STOP latched". Deck: E-STOP button, L1+R1+Start, banner
and reset. Note: the combo also presses Confirm and the top buttons, which have their own functions on the
remote -- check on the hardware that nothing unwanted happens.

## S5. Transmitter heartbeat (wire format) (done)

- Add a small counter (e.g. 4 bits) in the free control-packet bits, incremented once per cycle of the
  transmitter's own control loop (not by the radio code).
- The receiver treats a counter that stops changing for longer than the comm timeout like a timeout: the radio
  still sends, but the transmitter's loop is stuck.
- Monaco Remotes: increment from the main loop. Deck: from the UI thread's `setInput()`.

Done: bits 105 (`heartbeatActive`) and 106..109 (`heartbeat`). `Transmitter::heartbeat()` marks the loop alive;
the wire counter steps once per packet if it was called since the last one (a counter per loop cycle could
alias: a loop at 16x the packet rate would look frozen). Remotes: `Input::updateTransmitter()`; Deck: while its
UI delivers input; MCSTransmitter and monaco_tx too.

## S6. Shorter default timeout, link quality

- Examples and docs use 0.5 s today (12 packets at 25 Hz; a 100 kg R2 at 1.5 m/s moves 75 cm before braking).
- (done) Change examples to 0.25 s and document the trade-off (README, "A minimal droid"). Still open: before settling, measure false timeouts on ESP-NOW and
  XBee with a busy 2.4 GHz band (Björn).
- (done) Expose link quality in the API: `Protocol::linkStats(addr)` (last-packet age, packets per second, longest
  gap in the last 2..4 s). Deck warns "weak link" in its status line. Not a loss percentage: the 3-bit sequence
  number wraps too fast and counts packets to all nodes; S5's per-frame counter will give exact loss. The remotes
  already have their own signal widgets ([UI.cpp](../apps/MonacoRemotes/src/UI/UI.cpp)); switching them to linkStats() is optional.

## S7. Mix sanity check (done)

When a mix is edited (Deck, remotes, `MixManager::setMix()`): if an arming-relevant input's mix does not give a
neutral value with all axes centered, warn before saving. Deck: dialog; remotes: confirmation on the display.

Done: `AxisMix::restValue()`, `mixMovesAtRest()`, `isDriveInputName()`; the droid warns on its console
(`Receiver::setMix()`), Deck shows the warning in the editor and asks before applying, the remotes' mix editor
asks on the display ("Moves at rest: +50% / Save anyway?") before saving. Note: "neutral" here means 0, not the mix's rest value -- a drive input whose mix gives 0.5
at rest would use 0.5 as its failsafe value and arm at half speed.

## S8. Tests (done)

- Host unit tests for the library core (new [`test/host`](../test/host/), built in CI):
  - failsafe values written on timeout, callback order (S2),
  - re-arm logic (S3),
  - E-stop latch (S4), heartbeat timeout (S5),
  - S1: receiver without callback refuses to operate.
- Extend `make check` in apps/MonacoDeck (loopback transmitter -> monaco_rx):
  1. drive, kill the transmitter: monaco_rx reports neutral inputs within the timeout,
  2. restart the transmitter with the stick deflected: inputs stay neutral until the stick returns to center.
- Golden-byte tests for `MPacket`: known packets serialize to exactly these 18 bytes (also guards the bitfield
  layout, see V2).

Done: test/host (`make -C test/host check`, in CI): golden bytes for control, pairing, config and state packets,
Sat lines and the reader's resync, mixes, S1 refusal, failsafe and arming, builder ID filter, link stats. The
loopback test went into examples/MonacoHostTools `make check` ("failsafe check"), not Deck's, since it is
monaco_tx -> monaco_rx.

## S9. Examples and docs (done)

- All examples: failsafe callbacks that do something sensible (they now get neutral inputs from the library;
  the callback stops motors / logs).
- README: replace "Safe by design" with what is actually guaranteed (paired nodes, checksums, failsafe on link
  loss, re-arm after neutral, E-stop, transport encryption where available).
- New [doc/Safety.md](Safety.md): what the library does, and what it cannot do:
  - The watchdog runs in `protocol.step()`. If the droid's loop blocks (I2C hang, long delay), it never fires.
    Use a second, independent layer: the motor controller's own serial timeout, or the ESP32 task watchdog.
  - Stop is not "motors off": a balancing droid (BB-8) must keep balancing with a zero setpoint; a heavy droid
    needs a limited braking ramp so it doesn't tip forward.

## S10. Supervise the secondary remote (done)

Before: only primary packets reset the timeout. A silent right remote left its inputs at their last value, and
after a primary timeout the right remote's packets still reached the inputs, so a drive input on the right stick
(DomeRate) re-armed and drove with no timeout watching it.

Done: secondary packets feed the inputs only while the primary link is up (`Protocol::controlLinkUp()`); the
E-stop bit and the raw data callback (the left remote forwards its right half) still work. A separate timeout
for secondary packets (`secondaryCommHappened()`, checked in `Protocol::step()`) calls
`Receiver::applyFailsafeSecondary()`: inputs whose mix uses a secondary axis go to failsafe and disarm; the
user's callback isn't called. The heartbeat is checked separately for secondary packets. Host test
`testSecondary()`.

## S11. A changed mix disarms (done)

Before: a remote could change an armed drive input's mix while driving, and the input followed the new mix at
once (e.g. onto an axis that was deflected). Done: `Receiver::setMix()` sets such an input to its failsafe value
and disarms it when the mix actually changes (`AxisMix::operator==`). Host test `testMixChange()`.

## S12. One active transmitter (done; displays to check on the hardware)

Before: several paired transmitters all drove at once, and any of them kept the timeout from firing (e.g. your
remotes and a friend's both paired and switched on). Design (Björn): several transmitters may be paired, but
the droid takes input from one at a time; it tells each remote in the base telemetry whether it is the active
one; an inactive remote takes over by holding any button.

Done: `Protocol::activeTransmitter()`: the first transmitter heard after boot; stays active through a lost link;
another takes over by holding any button for `setTakeoverHoldTime()` (default 2 s; packets with the E-stop bit
don't count). On a takeover all inputs go to failsafe, and the new transmitter's packets reach the inputs once
its buttons are released. Inactive transmitters' E-stop counts. State packet bit 12 (`activeTransmitter`), per
destination; `Telemetry::activeTransmitter`. Unpairing the active one makes the next one heard active. Host
test `testActiveTransmitter()`. Also: a stopped heartbeat now counts as lost from when the counter stopped (it
took two timeouts before).

Monaco Deck shows a "NOT ACTIVE" banner, the left remote a "Not active / Hold any button 2s" message (again
every 5 s). Check on the hardware: the message on the remote's display, and that holding a button on the inactive
remote doesn't trigger anything unwanted on the remote itself.

## Later

- Won't fix: mix outputs aren't clamped to ±1. Turning a curve up past 100 % to overdrive is by design (Björn).
  Droid code should clamp to its own limits.

---

Protocol version (V1), compiler-independent wire format (V2), transport encryption (E1) and the release
cleanup are in [TODO-1.0.md](TODO-1.0.md).
