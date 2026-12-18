# DeckPlugin

An example plugin for Monaco Deck: Monaco over UDP under a protocol type of its own, as the transport "Example: Monaco over UDP" (`example/udp`). A droid, the SimBridge or `monaco_rx` can't tell it from Deck's built-in UDP, so a setup on it pairs, drives, edits mappings and parameters and shows telemetry as usual.

Every Monaco Deck package carries it, built, in `examples/DeckPlugin` (`example.dylib`, `.so` or `.dll`), with this source. Deck doesn't load it from there. To try it, copy the file into your plugins folder (Settings > Display, Plugins, "Open the plugins folder") and restart Deck: the Plugins list then shows it with its transport. Delete it to get rid of it.

Or start Deck with `--plugins` pointing to the example's folder, once. On macOS:

```sh
"Monaco Deck.app/Contents/MacOS/MonacoDeck" --plugins examples/DeckPlugin
```

To start a plugin of your own, copy [`ExamplePlugin.cpp`](ExamplePlugin.cpp), rename it (the file name is the plugin's id), pick another protocol type and replace `MUDPProtocol` with your protocol. The interface, building and the rules are in [apps/MonacoDeck/doc/plugins.md](../../apps/MonacoDeck/doc/plugins.md).

## Building and trying it

Deck's own build makes it (`build/examples/example.dylib`, `.so` or `.dll`):

```sh
cd apps/MonacoDeck
make
./MonacoDeck --plugins build/examples --plugin-list
```

In Deck: Settings > Droids, "New droid...", "Example: Monaco over UDP". Or drive `monaco_rx` through it, on this
computer, from the command line:

```sh
../MonacoHostTools/monaco_rx --password test MyDroid 30 &
./MonacoDeck --plugins build/examples --transport example/udp --set interface=127.0.0.1 --password test --pair MyDroid
```
