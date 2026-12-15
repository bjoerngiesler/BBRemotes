# DeckPlugin

An example plugin for Monaco Deck: Monaco over UDP under a protocol type of its own, as the transport "Example: Monaco over UDP" (`example/udp`). A droid, the SimBridge or `monaco_rx` can't tell it from Deck's built-in UDP, so a setup on it pairs, drives, edits mappings and parameters and shows telemetry as usual.

It comes with Monaco Deck, in the app's plugins folder, so every package shows that plugins load. Settings > Display, Plugins lists it with its transport. Remove the file to get rid of it.

To start a plugin of your own, copy [`ExamplePlugin.cpp`](ExamplePlugin.cpp), rename it (the file name is the plugin's id), pick another protocol type and replace `MUDPProtocol` with your protocol. The interface, building and the rules are in [apps/MonacoDeck/doc/plugins.md](../../apps/MonacoDeck/doc/plugins.md).

## Building and trying it

Deck's own build makes it (`build/plugins/example.dylib`, `.so` or `.dll`):

```sh
cd apps/MonacoDeck
make
./MonacoDeck --plugins build/plugins --plugin-list
```

In Deck: Settings > Droids, "New droid...", "Example: Monaco over UDP". Or drive `monaco_rx` through it, on this
computer, from the command line:

```sh
../MonacoHostTools/monaco_rx --password test MyDroid 30 &
./MonacoDeck --plugins build/plugins --transport example/udp --set interface=127.0.0.1 --password test --pair MyDroid
```
