Icons in [brackets]. Coloured parts of an icon are drawn in colour on the normal background, and in the text colour
on the selected (inverted) entry.

* <Droid setup>... [droid]                HEADER: the setup's name. "New droid..." [plus] instead, if no droid is paired
    * Mixing... [mix]                     straight to the droid's inputs (picks the droid first if there are several)
        * <Input 1..n>
            * Axis Mix
    * Parameters... [x=]                  Monaco droids only
        * <Group 1..n> [x=]
            * <Parameter 1..n>
    * Clear E-Stop [estop]                Monaco droids only; "Clear E-Stop..." with a list if there are several droids. Works only if the droid allows it
    * Channel... [antenna]                if the transport can change channels; "All" if the droid shares the remotes' link
    * Info... [i]                         setup, transport, channel, all paired nodes (R/T/C)
    * Rename... [pencil]                  not for a droid on the remotes' link ("default")
    * Unpair... [broken link]
* Actions... [bolt]                      Monaco droids only; read from the droid each time
    * <Group 1..n>... [bolt]
        * <Action 1..n>                   [bolt] trigger, [switch] toggle (shows its state), [arrow on button] hold:
                                          OK down fires / switches / starts, OK up ends a hold
    * On buttons... [four buttons]
        * Primary remote... / Secondary remote... [remotes, the one it is highlighted]
            * <P1..P4, PJoy> or <S1..S4, SJoy>: <action>   [bolt] if it has one
                * None [bin] / <Group/Action 1..n>
* Droids... [two droids]
    * <Setup 1..n> [transport badge]      current one in green; select = switch to it
    * New droid... [plus]
        * <Transport> [transport badge]   XBee, ESP-NOW, UDP, Droid Depot, Sphero
            * <Droid 1..n> [its droid type]  pair; then a name dialog (default: the droid's name, -2, -3 ... if taken)
    * Copy... [two sheets]                name dialog; the copy becomes the current setup
    * Delete... [bin]
        * <Setup 1..n> [transport badge]  all setups, current one in green; deleting it switches to "default"
* Remotes... [two remotes]
    * Primary: Left / Right [the primary remote highlighted]   select = swap; button modes and actions stay with the role
    * Button Mode... [four buttons]
        * Primary remote... / Secondary remote... [remotes, the one it is highlighted]
            * <P1..P4, PJoy> or <S1..S4, SJoy>   immediate, on/off toggle, incremental rotation / translation, shown by icon
    * LED Brightness... [bulb]
    * Joystick Deadband... [crosshair]
    * Password... [key]                   the default password; the left remote passes it on to the right one
    * Channel... [antenna]
    * Parameters... [x=]                  the partner remote's, if one is paired
    * Unpair <remote>... [broken link]    or "Pair remote..." [link] if none is paired

Notes
* A setup is a stored protocol: transport, paired droid, mixes. Pairing, unpairing and channel changes store it
  right away, so there is no Save.
* A droid on the remotes' own transport joins their link ("default"): only one such droid at a time. It is listed
  under its droid's name; deleting it isn't possible (unpair it instead), and the partner remote is never shown as
  its droid. See [doc/future/Networks.md](../../../doc/future/Networks.md) for the clean solution, parked.
* Backing out of the droid search before pairing goes back to the setup that was current before.
* Long data lists (parameter values, mix inputs) have no icons: an icon makes a row twice as high.
