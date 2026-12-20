// Test plugin: loads, logs, and keeps a setting of its own (how many times Deck started it). No protocol.
#include <MonacoDeckPlugin.h>

BBDECK_PLUGIN_ABI

static DeckHost* host_ = nullptr;

extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api, const char** name, const char** error) {
    host_ = host;
    *name = "Hello";
    DeckSettings s = host->pluginSettings();
    int starts = atoi(s["starts"].c_str()) + 1;
    s["starts"] = std::to_string(starts);
    host->savePluginSettings(s);
    host->log("hello from Monaco Deck " + host->deckVersion() + ", start " + std::to_string(starts) + ", " +
              std::to_string(host->serialPorts().size()) + " serial ports");
    return true;
}

extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {
    if(host_ != nullptr) host_->log("goodbye");
}
