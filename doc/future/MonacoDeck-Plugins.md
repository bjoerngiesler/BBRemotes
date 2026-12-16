# Monaco Deck plugins

Status: steps 1 to 5 done on branch 1.2.0pre (2026-12-15), for 1.2.0. Builds on
`ProtocolFactory::registerProtocol()` (BBRemotes 0651acd). For plugin authors:
[apps/MonacoDeck/doc/plugins.md](../../apps/MonacoDeck/doc/plugins.md).

What was built differs from this design in a few places (marked "Built:" below).

## Goal

Let people add to Monaco Deck without changing BBRemotes or Deck: a plugin is a shared library (`.dylib`, `.so`,
`.dll`) that Deck loads at startup.

**Stage 1** (this document in detail):

- register protocols, through `ProtocolFactory::registerProtocol()`;
- declare the settings a setup with that protocol needs (e.g. the serial port of a dongle);
- keep settings: per droid setup, and the plugin's own.

**Later stages** (outlined at the end):

- feed and read the telemetry;
- add input devices (joysticks, steering wheels, pedals, head tracking);
- read link status, failsafe and E-stop state.

**Not a goal:** changing what Deck sends, or how. The safety architecture stays as it is (see "Safety").

## Decisions

### In-process, C++

A protocol in BBRemotes is a C++ subclass of `Protocol`, so the plugin runs inside Deck's process and implements
that class. The alternative, plugins as separate processes behind a pipe (like the SatBridge), would isolate
crashes and allow any language, but would need a second, message-based protocol API next to `Protocol`. It may
still be the right model for input devices later.

### BBRemotes as a shared library

Deck links BBRemotes statically today. The protocol registry and `ProtocolFactory`'s instances live inside the
library, so a plugin with its own copy of BBRemotes would register with that copy, and Deck would never see the
protocol. Plugins must use Deck's copy:

- **Chosen:** BBRemotes builds as a shared library next to Deck (`libbbremotes.dylib` in the app bundle's
  `Frameworks`, `libbbremotes.so` next to the binary with `$ORIGIN` in the rpath, `bbremotes.dll` next to the
  `.exe`). Deck and plugins both link it.
- Rejected: Deck exports the library's symbols from its executable (`-rdynamic`, `-bundle_loader`). Fine on
  macOS and Linux, but on Windows it needs an export list and an import library for the `.exe`.

Consequences:

- `STATIC=1` release builds keep SDL3 linked in but not BBRemotes. On Linux, one more file ships next to the
  binary. On Windows the C++ runtime can no longer be linked statically into the `.exe` (`-static`): Deck, the
  BBRemotes DLL and the plugins must share one runtime (`libstdc++-6.dll`, `libgcc_s_seh-1.dll`,
  `libwinpthread-1.dll` next to the `.exe`). Otherwise memory allocated on one side and freed on the other, and
  every `std::string` passed across, breaks.
- The library's `BBR_HOST` build needs symbol visibility: a `BBR_API` macro on the public classes
  (`__declspec(dllexport/dllimport)` on Windows, `visibility("default")` elsewhere). Classes plugins subclass
  (`Protocol`, `MProtocol`, `Transmitter`, `TransmitterBase<>`, `Receiver`) need their vtables and typeinfo
  exported too.
- Firmware builds are unchanged: everything stays static there.
- **Built:** only Deck uses the shared library; the Simulator, the host tools and the host tests keep compiling the
  library in. No `BBR_API` macro: macOS and Linux export everything by default, and MinGW exports every symbol of
  a DLL that marks none. On Linux Deck uses the system's libstdc++ (backward compatible) instead of shipping one:
  a bundled older copy would also be handed to the graphics drivers. Windows ships the three runtime DLLs.

### A strict compatibility check

A plugin subclasses library classes, so it depends on their memory layout, not only on function names. It must
be built against the same BBRemotes headers, with the same compiler family and C++ runtime as Deck. The check:

- The library exports `const char* bbr_abi()`: library version, compiler and runtime, and the sizes of the core
  structs, e.g. `"bbremotes 1.2.0; clang 17 libc++; P=312 MP=1840 T=96 SB=5872"`.
- The plugin's entry point gets Deck's string and compares it with the one compiled into the plugin (the same
  function, inline in the header). On a mismatch it returns an error naming both; Deck lists the plugin as
  refused, with the reason, and doesn't call anything else in it.
- **Built:** Deck does the comparison, not the plugin: `BBDECK_PLUGIN_ABI` (one line in the plugin) exports
  `bbdeck_plugin_abi()` and `bbdeck_plugin_api()`, and Deck checks both before `bbdeck_plugin_init()`. A plugin
  that forgets the check can't crash Deck that way. The description holds the library version, compiler family,
  C++ runtime family and the sizes of `Protocol`, `MProtocol`, `Transmitter`, `MTransmitter`, `Receiver`,
  `MUDPProtocol` and `std::string`.
- Deck never unloads a plugin while it runs (protocol vtables and registered functions point into it).

### Settings as data, drawn by Deck

Plugins describe their settings; Deck draws them. They then work with gamepad navigation on the Steam Deck, look
like the rest of Deck, and no ImGui state crosses the library boundary. Field types for stage 1:

| Kind | Stored as | Deck shows |
|------|-----------|------------|
| `SERIAL_PORT` | device path | Deck's serial port list (`Link::serialPorts()`), with refresh |
| `CHOICE` | the choice's key | a combo box |
| `INTEGER` | decimal | a slider or input in [min, max] |
| `TEXT` | the text | an input field |
| `CHECKBOX` | `0` / `1` | a checkbox |

Plugins don't draw their own UI in stage 1. If a case comes up that the fields can't express, add a field kind.

### Storage owned by Deck

Plugins never write Deck's files.

- **Per setup:** the setup's `<id>.txt` gets `transport = plugin`, `plugin = <transport id>` and one
  `plugin.<key> = <value>` line per field. Copy, rename and delete of setups need no changes.
- **The plugin's own settings:** `<settings>/plugins/<plugin name>.txt`, key/value lines, read and written
  through `DeckHost`.
- **Pairing:** unchanged: the protocol's storage block in the setup's `<id>.bin`, with the protocol's settings
  in the 100 bytes of `StorageBlock::protocolSpecific`.

## API sketch

One header, `MonacoDeckPlugin.h`, shipped with Deck:

```cpp
#include <LibBBRemotes.h>

struct DeckSettingField {
    enum Kind { SERIAL_PORT, CHOICE, INTEGER, TEXT, CHECKBOX };
    Kind kind;
    std::string key;                   // stored as plugin.<key>; letters, digits, '_'
    std::string label, help;
    std::vector<std::pair<std::string, std::string>> choices;   // CHOICE: (key, label)
    int min = 0, max = 0;              // INTEGER
    std::string defaultValue;
};
typedef std::map<std::string, std::string> DeckSettings;

//! A transport a plugin adds: one entry in "New droid", one kind of setup.
struct DeckTransport {
    std::string id;                    // stable, stored in setups: "<plugin>/<transport>", e.g. "lora/sx1262"
    std::string name;                  // "LoRa dongle (SX1262)"
    std::string badge;                 // short, for lists: "LoRa"
    bb::rmt::ProtocolType type;        // registered with ProtocolFactory::registerProtocol() before this
    std::vector<DeckSettingField> fields;
    //! Link thread, after creating the protocol and before init(): apply the setup's settings (open the serial
    //! port, set the radio's frequency, ...). false: the link fails with `error`.
    std::function<bool(bb::rmt::Protocol* proto, const DeckSettings& settings, std::string& error)> configure;
    bool experimental = true;          // marked as such in Deck (new protocols start experimental)
};

//! Provided by Deck.
class DeckHost {
public:
    virtual void log(const std::string& line) = 0;
    virtual bool addTransport(const DeckTransport& transport) = 0;      // refused if the id is taken or the type
                                                                        // isn't registered
    virtual DeckSettings pluginSettings() = 0;                          // this plugin's own
    virtual bool savePluginSettings(const DeckSettings& settings) = 0;
    virtual std::vector<std::string> serialPorts() = 0;
protected:
    ~DeckHost() = default;
};

#define BBDECK_PLUGIN_API 1
//! Each plugin exports these two, with C linkage.
extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api,
                                                 const char** name, const char** error);
extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown();      // at Deck's exit, after the link has stopped
```

A plugin's `init` checks `hostAbi` and `api`, registers its protocols with `ProtocolFactory`, then its transports
with `host->addTransport()`.

**Threads:** `init`, `shutdown` and the settings functions run on the UI thread. `configure` and every protocol
method run on the link thread only, as Deck's own protocols do. A plugin that starts threads of its own must not
call into the protocol from them.

**Loading:** at startup, from the app's own `plugins` folder (in the bundle on macOS) and from
`<settings>/plugins`. Deck lists every plugin found in the settings ("Plugins" in the Display tab, or an
About entry): name, file, loaded or refused, and why.

**A setup whose plugin is missing** (removed, or refused after a Deck update) stays: it is listed greyed out with
"plugin missing: lora/sx1262", can be deleted, and comes back when the plugin does. Its pairing block stays in
storage untouched, as with unregistered types in `ProtocolFactory`.

## Changes in Deck

- **`DroidSetup`:** a `PLUGIN` transport, the transport id, and the settings map. `transportName()` and
  `transportBadge()` take a plugin's from its `DeckTransport`.
- **The settings window, "New droid":** plugin transports after the built-in ones; their fields drawn from the
  description.
- **`Link`:** a `setupPlugin()` next to `setupUDP()` and friends: `ProtocolFactory::getOrCreateProtocol(type)`,
  `configure()`, `init()`. The built-in transports keep creating their protocols as now.
- **`Link` asks the protocol instead of the transport.** Today it splits by transport: Monaco protocols
  (`MProtocol`) get configuration, telemetry and the model; the commercial BLE droids get connect and reconnect
  and transmitter-side mixes. With plugins it asks: `dynamic_cast<MProtocol*>`, `requiresConnection()`,
  `receiverSideMixing()`. A plugin adding a new Monaco link (LoRa, say) then gets configuration and telemetry for
  free. This is the "Apps" item of P2 in [TODO-1.0.md](../TODO-1.0.md); Monaco Remotes can follow the same way.
- **Headless mode** (`make check`): a setup can name a plugin transport, so the tests can run one.

## Safety

The rules in [Safety.md](../Safety.md) and the transmitter's duties in [CONTRIBUTING.md](../../CONTRIBUTING.md)
stay as they are. For plugins that means:

- **Deck owns the send path.** The link thread calls `step()` and owns the transmitter. What goes out is Deck's
  decision: the input timeout (`Link::INPUT_TIMEOUT_MS`: neutral values after 200 ms without fresh input), the
  E-stop (button, L1+R1+Start, at least `Transmitter::ESTOP_MIN_MS`) and the heartbeat. No plugin setting or
  function changes them.
- **E-stop:** plugins may trigger it (later stages: an input device's own kill switch), never clear it. Clearing
  a droid's latched E-stop stays a user action in Deck.
- **Foreign receivers:** a plugin protocol for a receiver that doesn't do BBRemotes mixing takes on the
  transmitter's duties from CONTRIBUTING.md ("A transmitter for a foreign receiver"): send the protocol's E-stop
  if it has one, else document what the other end does when the signal stops. Deck shows such transports as
  experimental until someone vouches for them.
- **Crashes:** a plugin runs in Deck's process. If it crashes, Deck goes down with it, sending stops, and the
  droid's comm timeout and failsafe take over: the same net as for any other Deck crash.
- **Trust:** a plugin is native code with Deck's rights. Install only plugins you trust; Deck says so where
  plugins are listed. On macOS, plugins in the app bundle must be signed with the bundle; ones in the settings
  folder may need the quarantine flag removed.

## Later stages

All of these keep the plugin outside the send path.

- **Telemetry:** Deck hands plugins every base telemetry message and extended frame (read-only, on the UI
  thread, after `TelemetryPlayback`); plugins may add derived channels that Deck shows in the Telemetry tab and
  can record. A plugin can't send to the droid.
- **Input devices:** a plugin registers a device that produces axis values (and buttons) in Deck's `ControlInput`
  terms, polled by the UI thread each frame. The device has its own staleness timeout: a device that stops
  delivering counts as neutral, exactly like the gamepad. Deck's mapping of devices to axes is a setting, not
  plugin code. A device's kill switch maps to the E-stop.
- **Status:** read-only snapshots of what `LinkStatus` has: link statistics, failsafe and E-stop state, battery.
  An overlay or an external display, say.
- Maybe: plugins drawing their own panels (an ImGui context handed over explicitly), if the field kinds don't
  cover a real case.

## Steps

1. Done: BBRemotes as a shared library for Deck, `bbr_abi()`. Windows with the shared runtime. Deck behaves as
   before.
2. Done: `MonacoDeckPlugin.h`, loading, the plugin list (Settings > Display, Plugins), the version check. Test
   plugins in `apps/MonacoDeck/test/plugins`: one that only logs, one refused for its ABI, and `udptwo`, Monaco
   over UDP under its own type `'0'` with a transport. Before step 3, `--transport <id> [--set key=value]` drove
   through a plugin transport (pairing in `setups/plugin-<transport>.bin`).
3. Done: `DroidSetup` with plugin transports (`transport=plugin`, `pluginTransport=<id>`, `plugin.<key>=<value>`
   in the setup file), their settings fields in "New droid" and for the setup in use. Built: no `setupPlugin()`;
   main gives `Link` the transport's protocol type and `configure` (as for `--transport`), and a setup whose plugin
   is missing fails with "Plugin missing: <id>" before the pairing file is touched. `--transport` in window mode
   makes or picks a setup with that transport. Protocol types stay one character for 1.2.0 (ExpressLRS `'L'`,
   Crossfire `'C'`); a name instead is planned for 1.3.0.
4. Done (first): `Link` asking the protocol instead of the transport. One setup path for every protocol, all
   through the `Protocol` interface: `receiverSideMixing()` decides axes and mixes, `requiresConnection()`
   connecting, the configuration calls' results what the droid offers. Pairing keys and pairing errors moved from
   `MProtocol` into `Protocol` (virtuals, no-op defaults; `supportsPairingKeys()`). Casts are left only for the
   Monaco transmitter's primary/secondary packet, the SatBridge's channel reasons and the remote E-stop reset (a
   Monaco request the droid must allow); the protocol type only for Sphero and Droid Depot extras. Later the same
   day those went too: local mixes by input name for every protocol without receiver-side mixing, the secondary
   remote as the transmitter's axes 19..37, `requestEstopReset()`, `channelInfo()`, `modelVariant()`,
   `setConnectionProgressCallback()`, `discoverNodes(0)`, Sphero's battery as telemetry, Sphero and Droid Depot
   answering `retrieveModel()`. Link has no protocol type checks and no casts left. Protocols by
   type come from `ProtocolFactory` (the commercial ones too now), with `configure` before `init()`.
5. Done: an example plugin in `examples/DeckPlugin`, from `udptwo` (Monaco over UDP as type `'1'`, transport
   `example/udp`). Built with Deck, shipped in each package's `examples/DeckPlugin` (not loaded unless copied
   into a plugins folder), and CI checks it loads from there.

**Verify:** `make check` with the example plugin: a setup on its transport reaches `monaco_rx` over loopback,
with mappings, parameters and telemetry, as the built-in UDP does today. (Done for `--transport`: "plugin load
check" and "plugin protocol check" in `make check`, on all three platforms in CI. A setup on `example/udp` made
by `--transport` in window mode drove `monaco_rx`; without the plugin it was listed greyed out, "Plugin missing",
its pairing file unchanged: checked by hand on macOS.) A plugin built against another library
version is refused with a message and Deck starts without it. A setup whose plugin is missing loads greyed out,
and its pairing survives. On all three platforms.

## Open questions

- The plugin list's place in the UI: its own tab, or in About? (Built: a section at the end of Settings > Display.)
- Do plugins need to show anything on the main screen in stage 1 (a dongle's status), or is the log enough?
- Version policy: every BBRemotes release breaks plugin compatibility under the strict check. Is that acceptable
  until the API is declared stable (P2's "API stability")?
