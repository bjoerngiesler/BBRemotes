Monaco Deck's settings window (View/Back, or a click on the droid pill), the counterpart of the Monaco Remotes' menu
([`apps/MonacoRemotes/doc/menu-structure.md`](../../MonacoRemotes/doc/menu-structure.md)). Tabs instead of a menu tree; the steps of a tab replace its content.

* Droids                                  tiles of all droids (two side by side, scrolling; still picture of the model,
                                          name, transport or "In use"), the selected one large on the right; under
                                          both, a two-line log of the link
    * <tile>                              shows that droid on the right; doesn't connect
    * New droid (the last tile)
        * Wi-Fi                           Monaco over UDP
        * Bluetooth                       Monaco over BLE
        * Satellite transceiver...        USB port, protocol: SatBridge board (radio as flashed), Monaco remote with
                                          ESP-NOW / XBee / Bluetooth LE / UDP; channel for a remote; Search for droids
        * Droid Depot                     over BLE (Linux only so far)
        * Sphero                          R2-D2, R2-Q5, BB-8, BB-9E over BLE (Linux only so far)
        * <plugin transports>             from plugins (doc/plugins.md): its settings, if any; Search for droids
            * <Droid 1..n> [Pair]         search starts by itself; then a name dialog (default: the droid's name,
                                          -2, -3 ... if taken)
        * Password                        the default password (as in Global)
    * <selected droid>                    live model (turns; drag to turn it), "name (the name it announced)" if
                                          they differ, link, radio, model
        * Load                            another droid than the one in use: switches to it and connects
        * Disconnect / Connect            the droid in use; disconnected, the Deck lets go of the radio (USB port)
        * Settings...                     Rename...; for the droid in use: USB port, channel (satellite setups; a
                                          plugin's settings), Channels... (the channel meter, a window of its own,
                                          see below), Paired with <droid> [Unpair] or Search for droids [Pair];
                                          another droid: Load first
        * Delete                          asks first; deleting the one in use switches to the first other one
* Mappings                                the droid's inputs and their receiver-side mixes
* Parameters                              Monaco droids only
* Actions                                 Monaco droids: fire / switch / hold, Pin (Actions box), Paddle (L4 L5 R4 R5)
* Telemetry
* Display                                 full screen, main screen layout, skin (this droid's, your default; Reload), droid model, camera, labels, plugins (loaded or refused)
* Global                                  for all droids: Keep driving while this window is open, the default password
* Done                                    back to the main screen (as View/Back)

Channels window (Channels..., or `--channels`): one bar per channel of the link's radio, the current one in accent
colour. Measure (pauses the link for about a second), click a bar, Switch to channel N (moves the paired droid along;
if it doesn't arrive, both stay). Measures through a satellite transceiver on ESP-NOW or XBee, with
SatBridge or Monaco Remotes firmware 1.1.1 or later. Stays open, in front of the settings, after they close.

Notes
* A setup is a stored protocol: transport (for a satellite transceiver also port, protocol and channel), paired droid,
  and for commercial droids the mixes. Files: `<settings>/setups/<id>.txt` and `<id>.bin`; the id never changes, so a
  rename only rewrites the .txt. Pairing, unpairing and mix changes are stored right away, so there is no Save.
* Through a satellite transceiver, droids see the transceiver's radio address, so each protocol needs its own pairing:
  the protocol is fixed per setup (make a new droid for another one), the port and channel can change.
* "New droid" uses a draft setup while searching and pairing; it is stored once named. Backing out of the search (or
  leaving the tab's steps) drops it and goes back to the setup in use before.
* The first start with setups turns the old per-transport pairing files (pairing-udp.bin, ...) into setups named
  after their transport, and uses the one the old settings had chosen.
* Command line: --sat, --ble, --droiddepot, --sphero, --loopback/--if pick the first setup with that transport (made
  if there is none). Over --loopback, a Wi-Fi setup keeps its pairing in `<id>-loopback.bin`, apart from the LAN one.
