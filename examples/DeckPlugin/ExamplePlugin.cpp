// Example Monaco Deck plugin: Monaco over UDP under a protocol type of its own, as the transport "example/udp".
//
// It behaves like Deck's built-in UDP transport, so a droid, the SimBridge or monaco_rx can't tell the difference:
// a setup on this transport pairs, drives, edits mappings and parameters and shows telemetry as usual. That makes it
// a check that plugins load and work on a platform, and a starting point for a plugin of your own: replace
// MUDPProtocol by your protocol, keep the rest.
//
// The file name is the plugin's id: this builds as example.dylib / example.so / example.dll, so its transport ids
// start with "example/" and its settings file is example.txt. See apps/MonacoDeck/doc/plugins.md.
#include <MonacoDeckPlugin.h>

// Exactly once per plugin: what this plugin was built against. Deck checks it before calling anything else.
BBDECK_PLUGIN_ABI

using namespace bb::rmt;

// One printable character, not one of the library's (BBRTypes.h). Ask in the BBRemotes repository for one of your own.
static const ProtocolType EXAMPLE_UDP = ProtocolType('1');

// The protocol. A subclass of MProtocol (here through MUDPProtocol) brings everything Deck uses: pairing with
// keys, mixes on the droid, parameters, telemetry. Only the type is different.
class ExampleProtocol: public MUDPProtocol {
public:
    virtual ProtocolType protocolType() override { return EXAMPLE_UDP; }
};

static DeckHost* host_ = nullptr;

// Called once at Deck's start, on the UI thread. Register the protocol, then the transport. Return false with *error
// set if the plugin can't run: Deck lists it as refused, with that reason.
extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api, const char** name, const char** error) {
    host_ = host;
    *name = "Example";

    // A setting of the plugin's own, kept in <settings>/plugins/example.txt: how often Deck has started it
    DeckSettings own = host->pluginSettings();
    int starts = atoi(own["starts"].c_str()) + 1;
    own["starts"] = std::to_string(starts);
    host->savePluginSettings(own);
    host->log("Example plugin loaded into Monaco Deck " + host->deckVersion() + " (start " + std::to_string(starts) + ")");

    if(!ProtocolFactory::registerProtocol(EXAMPLE_UDP, "Example (Monaco over UDP)", []() -> Protocol* { return new ExampleProtocol; })) {
        *error = "protocol type '1' is taken";
        return false;
    }

    // The transport: what "New droid" offers, with the settings a setup on it needs
    DeckTransport t;
    t.id = "example/udp";                  // "<plugin file name>/<transport>"
    t.name = "Example: Monaco over UDP";
    t.badge = "Ex";
    t.type = EXAMPLE_UDP;

    DeckSettingField iface;
    iface.kind = DeckSettingField::TEXT;
    iface.key = "interface";
    iface.label = "Interface";
    iface.help = "IP address, empty: the LAN";
    t.fields.push_back(iface);

    DeckSettingField port;
    port.kind = DeckSettingField::INTEGER;
    port.key = "port";
    port.label = "Local port";
    port.help = "0: the default";
    port.min = 0;
    port.max = 65535;
    port.defaultValue = "0";
    t.fields.push_back(port);

    // On the link thread, on a new protocol, before its init(): apply the setup's settings
    t.configure = [](Protocol* proto, const DeckSettings& settings, std::string& error) {
        ExampleProtocol* p = dynamic_cast<ExampleProtocol*>(proto);
        if(p == nullptr) { error = "not the example protocol"; return false; }
        auto get = [&](const char* k) { auto it = settings.find(k); return it != settings.end() ? it->second : std::string(); };
        if(!get("interface").empty()) p->setInterface(get("interface").c_str());
        int port = atoi(get("port").c_str());
        if(port > 0) p->setLocalPort(uint16_t(port));
        return true;
    };
    return host->addTransport(t);
}

// Called once when Deck quits, on the UI thread, after the link has stopped
extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {
    if(host_ != nullptr) host_->log("Example plugin: goodbye");
}
