# Writing a Monaco Deck plugin

A plugin adds to Monaco Deck without changing BBRemotes or Deck. It is a shared library (`.dylib`, `.so`, `.dll`)
that Deck loads at startup. Today a plugin can:

- register protocols with the BBRemotes `ProtocolFactory`, e.g. a new radio;
- add **transports**: a protocol type plus the settings a droid setup with it needs (a serial port, a frequency);
- keep settings of its own.

Your transports show up in Settings > Droids, "New droid...", after the built-in ones, with their settings drawn by
Deck. A droid set up with one is a setup like any other: searched, paired, named, kept with its settings. Coming
next (see [the design](../../../doc/future/MonacoDeck-Plugins.md)): telemetry, input devices and status.

A plugin never changes what Deck sends, or how: see "Safety".

## Quick start

The example plugin, [`examples/DeckPlugin`](../../../examples/DeckPlugin), is where to start: Monaco over UDP under
a protocol type of its own, with two settings, commented. Deck's build makes it, and every package carries it in
`examples/DeckPlugin`, built, with its source. Deck doesn't load it from there: copy it into your plugins folder
(below) to try it.

The test plugins in [`test/plugins`](../test/plugins) cover the rest:

- [`hello.cpp`](../test/plugins/hello.cpp): loads, logs, keeps a setting of its own.
- [`udptwo.cpp`](../test/plugins/udptwo.cpp): a protocol and a transport. Monaco over UDP under its own protocol
  type `'0'`, with two settings. `make check` drives `monaco_rx` through it, with mappings, parameters and
  telemetry.
- [`mismatch.cpp`](../test/plugins/mismatch.cpp): built against "another" library, so Deck refuses it.

Build Deck, then the test plugins, and see what Deck makes of them:

```sh
cd apps/MonacoDeck
make && make plugins
./MonacoDeck --plugins build/testplugins --plugin-list
```

## The interface

One header, [`plugin/MonacoDeckPlugin.h`](../plugin/MonacoDeckPlugin.h). A plugin:

1. puts `BBDECK_PLUGIN_ABI` in exactly one source file. It exports what the plugin was built against; Deck checks
   it before calling anything else in the plugin;
2. defines `bbdeck_plugin_init()` and, if it needs one, `bbdeck_plugin_shutdown()`. The header declares both, with C
   linkage, so a definition with other parameters is a compile error. (Deck finds them by name only.)

```cpp
#include <MonacoDeckPlugin.h>
using namespace bb::rmt;

BBDECK_PLUGIN_ABI

class MyProtocol: public MProtocol { /* ... */ ProtocolType protocolType() override { return ProtocolType('7'); } };

extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api,
                                                 const char** name, const char** error) {
    *name = "My radio";
    if(!ProtocolFactory::registerProtocol(ProtocolType('7'), "My radio", []() -> Protocol* { return new MyProtocol; })) {
        *error = "protocol type '7' is taken";
        return false;
    }
    DeckTransport t;
    t.id = "myradio/dongle";           // "<plugin file name>/<transport>"
    t.name = "My radio dongle";
    t.badge = "MyR";
    t.type = ProtocolType('7');
    DeckSettingField port;
    port.kind = DeckSettingField::SERIAL_PORT;
    port.key = "port";
    port.label = "USB port";
    t.fields.push_back(port);
    t.configure = [](Protocol* p, const DeckSettings& s, std::string& error) {
        // link thread, before p->init(): open the port, set the radio up
        return static_cast<MyProtocol*>(p)->openPort(s.at("port"), error);
    };
    return host->addTransport(t);
}

extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {}
```

**`bbdeck_plugin_init`** runs on the UI thread at Deck's start. Register protocols first, then transports. Return
false with `*error` set if the plugin can't run (a missing driver, say): Deck lists it as refused.

**`DeckHost`** is what Deck offers:

| | |
|---|---|
| `log(line)` | a line in Deck's log, prefixed with the plugin |
| `addTransport(t)` | refused if the id doesn't start with `<plugin file name>/`, is taken, or the protocol type isn't registered |
| `pluginSettings()`, `savePluginSettings()` | the plugin's own settings, `<settings>/plugins/<plugin file name>.txt` |
| `serialPorts()` | the serial ports Deck sees |
| `deckVersion()` | e.g. `v1.2.0` |

**The plugin file name** (without `lib` and the extension) is the plugin's id: `myradio.dylib`, `libmyradio.so` and
`myradio.dll` are all `myradio`. Transport ids and the settings file go by it, so keep it.

**Protocol types** are one printable character. The library's own are taken (see `ProtocolType` in
[`BBRTypes.h`](../../../src/BBRTypes.h)); pick another, and ask in the BBRemotes repository so two plugins don't
pick the same.

**Threads:** `init`, `shutdown` and the `DeckHost` functions on the UI thread. `configure` and every protocol method
on the link thread, as with Deck's own protocols. Threads of your own must not call into the protocol.

**Deck goes by what your protocol says it does**, through the `Protocol` interface:

Deck never checks which protocol it has.

- `receiverSideMixing()`: true, and the droid's mappings are edited in the Mappings tab (`retrieveInputs()`,
  `sendMixes()`); false, and the mixes live in Deck, fixed, made by input name: `Speed` and `TurnRate` on the
  left stick (turn rate left positive), `DomeAngle` or `DomeRate` on the right, `Emote0`..`Emote4` on A/B/X/Y and
  the right stick's click. Use the library's input names (`INPUT_NAME_...` in `BBRTypes.h`) to get them.
- The transmitter's axes: Deck names the first 19 after the handheld's left half, then adds the right half's as
  "R" + name. A transmitter that can't add axes gets the left half only.
- `requiresConnection()`: Deck connects at start and reconnects every few seconds;
  `setConnectionProgressCallback()` tells it what connecting is doing, for the status line.
- `discoverNodes(0)`: "Search for droids" lets your protocol decide how long a search takes.
- `setPairingKey()`, `setNextPairingKey()`, `lastPairingError()`, `versionError()`: passwords and why a pairing
  failed (`supportsPairingKeys()` says whether you take keys).
- `retrieveModel()`, `retrieveVersion()`, `retrieveActions()`, `retrieveTelemetryChannels()`,
  `requestTelemetryStream()`, `retrieveParameters()` and the rest of the configuration calls: implement what your
  droids can answer. The defaults return false, and Deck shows nothing for them. `retrieveModel()` may answer
  without asking the droid, if you know the model otherwise.
- `modelVariant()`: what the droid is, in words (e.g. "R2-Q5"): the suggested name of a new setup, and the
  model's colours from `colors-<variant>.txt` in the model's folder (spaces left out of the file name).
- `telemetryReceived()`: call it with what you know (battery voltage and status, say), even if the rest stays
  empty; the main screen's battery comes from there.
- `channelInfo()`: one short line on why your radio can't measure channels.
- `requestEstopReset()`: only if your droids can clear a latched E-stop on request, and only when they allow it.

A subclass of `MProtocol` (Monaco over a new radio) has all of these already, and its transmitter sends both
halves of the handheld as primary and secondary remote.

## Building

A plugin is built against the BBRemotes headers and Monaco Deck's shared BBRemotes library, with the same compiler
family and C++ runtime as Deck. With this repository checked out and Deck built (`apps/MonacoDeck`):

```sh
R=path/to/BBRemotes
FLAGS="-std=gnu++17 -O2 -DBBR_HOST=1 -fvisibility=hidden -I$R/host/include -I$R/src -I$R/apps/MonacoDeck/plugin"
# macOS
c++ $FLAGS -shared myradio.cpp $R/apps/MonacoDeck/libbbremotes.dylib -o myradio.dylib
# Linux
c++ $FLAGS -fPIC -shared myradio.cpp $R/apps/MonacoDeck/libbbremotes.so -o myradio.so
# Windows (MSYS2 UCRT64)
g++ $FLAGS -shared myradio.cpp $R/apps/MonacoDeck/build/libbbremotes.dll.a -lws2_32 -o myradio.dll
```

The test plugins' rule in the [Makefile](../Makefile) (`make plugins`) does the same.

**The ABI check is strict.** A plugin subclasses library classes, so it depends on their layout, not only on
function names. `BBDECK_PLUGIN_ABI` exports the library version, compiler family, C++ runtime and the sizes of the
core classes as your build sees them; Deck compares that with its own and refuses the plugin on any difference.
In practice: build your plugin against the BBRemotes version of the Deck it is for, and again for every new Deck
release. `--plugin-list` and the log show both descriptions when they differ.

## Where plugins live

Deck loads every `.dylib` / `.so` / `.dll` in, in this order:

1. the app's own plugins folder: `Contents/PlugIns` in the macOS app, `plugins` next to the program elsewhere;
2. your plugins folder, `<settings>/plugins` (Settings > Display, Plugins, "Open the plugins folder"):
   - macOS: `~/Library/Application Support/Bavarian Builders/MonacoDeck/plugins`
   - Windows: `%APPDATA%\Bavarian Builders\MonacoDeck\plugins`
   - Linux: `~/.local/share/Bavarian Builders/MonacoDeck/plugins`
3. folders given with `--plugins <folder>`.

A second plugin with the same file name is refused. Settings > Display, Plugins lists every plugin found: loaded
or refused, and why.

macOS: a plugin you downloaded may carry the quarantine flag; `xattr -d com.apple.quarantine myradio.dylib` removes
it. Plugins inside the app bundle must be signed with it.

## Trying it

```sh
./MonacoDeck --plugins <folder> --plugin-list              # what loads, what is refused and why; exit 1 if any was refused
./MonacoDeck --plugins <folder> --transport myradio/dongle --set port=/dev/cu.usbserial-1 --pair MyDroid
./MonacoDeck --plugins <folder> --transport myradio/dongle --set port=COM3 --headless --pair MyDroid --seconds 10
```

Or from the command line: `--transport` uses the first droid setup with your transport, and makes one if there is
none; `--set` gives its settings (stored with that setup; fields never set get their `defaultValue`). Add `--pair
<droid>` to pair at start. With `--headless` no setup is involved: the run uses the transport directly. The main
screen and the Mappings, Parameters, Actions and Telemetry tabs then work with what your protocol supports.
`MONACO_PREF_DIR=<folder>` keeps a test's settings and pairings away from yours.

**A setup whose plugin is missing** (removed, or refused after a Deck update) stays, greyed out in the list, with
"Plugin missing" when you use it. Its pairing file is left alone, and it works again once the plugin is back.

## Safety

The rules in [Safety.md](../../../doc/Safety.md) and the transmitter's duties in
[CONTRIBUTING.md](../../../CONTRIBUTING.md) stay as they are:

- **Deck owns the send path.** The link thread calls `step()` and owns the transmitter. The input timeout (neutral
  values after 200 ms without fresh input), the E-stop and the heartbeat are Deck's; no plugin changes them.
- **A protocol for a receiver that doesn't do BBRemotes mixing** takes on the transmitter's duties from
  CONTRIBUTING.md: send the protocol's E-stop if it has one, else document what the other end does when the
  signal stops. Deck shows plugin transports as experimental.
- **Crashes:** a plugin runs in Deck's process. If it crashes, Deck goes down with it, sending stops, and the
  droid's comm timeout and failsafe take over.
- **Trust:** a plugin is native code with Deck's rights. Install only plugins you trust.
