// Test plugin with a protocol: Monaco over UDP under its own protocol type '0', as a transport "udptwo/loopback".
// The same as Deck's built-in UDP, so a droid (or monaco_rx) can't tell the difference: "make check" drives
// monaco_rx through it, with mappings, parameters and telemetry. The pattern for a real plugin protocol.
#include <MonacoDeckPlugin.h>

BBDECK_PLUGIN_ABI

using namespace bb::rmt;

static const ProtocolType UDPTWO = ProtocolType('0');

class UDPTwoProtocol: public MUDPProtocol {
public:
    virtual ProtocolType protocolType() override { return UDPTWO; }
};

extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api, const char** name, const char** error) {
    *name = "UDP two (test)";
    if(!ProtocolFactory::registerProtocol(UDPTWO, "Monaco UDP two", []() -> Protocol* { return new UDPTwoProtocol; })) {
        *error = "protocol type '0' is taken";
        return false;
    }
    DeckTransport t;
    t.id = "udptwo/loopback";
    t.name = "UDP two (test)";
    t.badge = "UDP2";
    t.type = UDPTWO;
    DeckSettingField iface;
    iface.kind = DeckSettingField::TEXT;
    iface.key = "interface";
    iface.label = "Interface";
    iface.help = "IP address, empty: the LAN";
    iface.defaultValue = "127.0.0.1";
    t.fields.push_back(iface);
    DeckSettingField port;
    port.kind = DeckSettingField::INTEGER;
    port.key = "port";
    port.label = "Local port";
    port.min = 0;
    port.max = 65535;
    port.defaultValue = "0";   // 0: the default (7710 or the next free one)
    t.fields.push_back(port);
    t.configure = [host](Protocol* proto, const DeckSettings& settings, std::string& error) {
        UDPTwoProtocol* p = dynamic_cast<UDPTwoProtocol*>(proto);
        if(p == nullptr) { error = "not a UDP two protocol"; return false; }
        auto get = [&](const char* k) { auto it = settings.find(k); return it != settings.end() ? it->second : std::string(); };
        if(!get("interface").empty()) p->setInterface(get("interface").c_str());
        int port = atoi(get("port").c_str());
        if(port > 0) p->setLocalPort(uint16_t(port));
        host->log("configured: interface " + (get("interface").empty() ? std::string("LAN") : get("interface")) + ", port " + std::to_string(port));
        return true;
    };
    return host->addTransport(t);
}

extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {}
