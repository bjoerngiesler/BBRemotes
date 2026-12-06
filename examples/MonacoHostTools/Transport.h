// Transport choice shared by the Monaco host tools: UDP (default), a SatBridge on a serial port, or Bluetooth LE.
//
//   --udp              UDP (default); --loopback / --lan / --if <ip> pick the interface, --port <n> the local port
//   --sat <device>     through a SatBridge (examples/SatBridge) on that serial port; peers see the bridge's address
//     --sat-bridge <radio> [--sat-channel <n>]   the bridge is a Monaco remote: switch it into bridge mode with this
//                        radio (espnow, xbee, ble, udp) and channel ("rss satbridge <radio> [<channel>]")
//   --ble              Bluetooth LE (Monaco over BLE)
//
// The environment variables of the earlier HostUDP tools still work: BBR_UDP_IF=<ip>, BBR_UDP_LAN=1, BBR_UDP_PORT=<n>.
#pragma once

#include <LibBBRemotes.h>
#include <cstdlib>
#include <functional>
#include <cstdio>
#include <ctime>
#include <unistd.h>
#include <cstring>
#include <cerrno>
#include <string>
#include <vector>

struct TransportOptions {
    enum Type { UDP, SAT, BLE } type = UDP;
    std::string satDevice;
    std::string satRadio;          // non-empty: the bridge is a Monaco remote, put into bridge mode with this radio
    int satChannel = 0;            // and channel (0: the radio's default)
    std::string udpInterface;      // empty: as the tool's default (loopback or LAN)
    bool udpLan = false;
    uint16_t udpPort = 0;          // 0: default (7710 or the next free one)
    std::string password;          // --password: pairing password (also made the library's default pairing key)
};

//! Takes the transport options out of argv; the rest (positional arguments, tool options) stays in `rest`.
//! Returns false (after printing why) for a bad option.
inline bool parseTransportOptions(int argc, char** argv, TransportOptions& o, std::vector<std::string>& rest) {
    if(getenv("BBR_UDP_IF") != nullptr) o.udpInterface = getenv("BBR_UDP_IF");
    if(getenv("BBR_UDP_LAN") != nullptr) o.udpLan = true;
    if(getenv("BBR_UDP_PORT") != nullptr) o.udpPort = atoi(getenv("BBR_UDP_PORT"));
    if(getenv("BBR_PASSWORD") != nullptr) o.password = getenv("BBR_PASSWORD");
    for(int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto value = [&](std::string& v) {
            if(i + 1 >= argc) { Serial.printf("%s needs a value\n", a.c_str()); return false; }
            v = argv[++i];
            return true;
        };
        std::string v;
        if(a == "--udp") o.type = TransportOptions::UDP;
        else if(a == "--ble") o.type = TransportOptions::BLE;
        else if(a == "--sat") { if(!value(o.satDevice)) return false; o.type = TransportOptions::SAT; }
        else if(a == "--sat-bridge") { if(!value(o.satRadio)) return false; }
        else if(a == "--sat-channel") { if(!value(v)) return false; o.satChannel = atoi(v.c_str()); }
        else if(a == "--loopback") o.udpInterface = "127.0.0.1";
        else if(a == "--lan") o.udpLan = true;
        else if(a == "--if") { if(!value(o.udpInterface)) return false; }
        else if(a == "--port") { if(!value(v)) return false; o.udpPort = atoi(v.c_str()); }
        else if(a == "--password") { if(!value(o.password)) return false; }
        else rest.push_back(a);
    }
    // Protocols made from now on pair with this password's key (a droid: only remotes that know it can pair)
    if(!o.password.empty()) bb::rmt::MProtocol::setDefaultPairingKey(bb::rmt::PairingKey::fromPassword(o.password));
    return true;
}

//! The transport options for --help texts.
inline const char* transportHelp() {
    return
        "Transport (default: UDP):\n"
        "  --udp                 Monaco over UDP (Wi-Fi / Ethernet)\n"
        "    --loopback          this computer only (no network needed)\n"
        "    --lan               the LAN interface (to reach remotes and droids on the network)\n"
        "    --if <ip>           this interface\n"
        "    --port <n>          this local port (default: 7710 or the next free one)\n"
        "  --sat <device>        through a SatBridge on this serial port: a small ESP32 board with examples/SatBridge\n"
        "                        (its radio as flashed), or a Monaco remote with --sat-bridge\n"
        "    --sat-bridge <radio>  the bridge is a Monaco remote: switch it into bridge mode with this radio:\n"
        "                        espnow, xbee, ble or udp (\"rss satbridge <radio> [<channel>]\")\n"
        "    --sat-channel <n>   ... on this channel (default: the radio's own)\n"
        "  --ble                 Monaco over Bluetooth LE (macOS: CoreBluetooth, Linux: BlueZ)\n"
        "  --password <pw>       pairing password: a droid pairs only with remotes that know it, a remote pairs only\n"
        "                        with droids built with it\n"
        "\n"
        "Environment: BBR_UDP_IF=<ip>, BBR_UDP_LAN=1, BBR_UDP_PORT=<n>, BBR_PASSWORD=<pw> (as --if, --lan, --port,\n"
        "--password), BBR_BLE_ADAPTER=hci1\n"
        "(Linux: another Bluetooth adapter).\n";
}

//! True if argv asks for help (-h, --help).
inline bool wantsHelp(int argc, char** argv) {
    for(int i = 1; i < argc; i++) if(!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) return true;
    return false;
}

//! Short name for file names and messages: "udp", "sat", "ble".
inline const char* transportKey(const TransportOptions& o) {
    return o.type == TransportOptions::SAT ? "sat" : o.type == TransportOptions::BLE ? "ble" : "udp";
}

//! Creates and initializes the protocol. `udpLoopbackDefault`: without --lan / --if, UDP stays on this computer
//! (no network or macOS "Local Network" permission needed). Returns nullptr (after printing why) on failure.
//! A SatBridge's own log lines go to `bridgeText` line by line, if given.
static unsigned int seedForId = (unsigned int)time(nullptr) ^ (unsigned int)getpid();

inline bb::rmt::MProtocol* createTransport(const TransportOptions& o, const std::string& name, bool udpLoopbackDefault,
                                           std::function<void(const std::string&)> bridgeText = nullptr) {
    using namespace bb::rmt;
    if(o.type == TransportOptions::SAT) {
        static HardwareSerial link;
        if(!link.openDevice(o.satDevice.c_str())) {
            Serial.printf("Could not open %s: %s\n", o.satDevice.c_str(), strerror(errno));
            return nullptr;
        }
        if(!o.satRadio.empty()) { // a Monaco remote as the bridge: switch it into bridge mode (it may still be booting)
            std::string cmd = "rss satbridge " + o.satRadio + (o.satChannel > 0 ? " " + std::to_string(o.satChannel) : "");
            Serial.printf("Sending to the bridge: %s\n", cmd.c_str());
            if(!MSatProtocol::startRemoteBridge(&link, cmd, 30, [](const std::string& l) { Serial.printf("[bridge] %s\n", l.c_str()); })) {
                Serial.printf("The remote on %s didn't confirm bridge mode\n", o.satDevice.c_str());
                return nullptr;
            }
        }
        MSatProtocol* sat = new MSatProtocol;
        if(!sat->init(name, &link)) { delete sat; return nullptr; }
        static std::string line;
        static std::function<void(const std::string&)> cb;
        cb = bridgeText != nullptr ? bridgeText : [](const std::string& l) { Serial.printf("[bridge] %s\n", l.c_str()); };
        sat->setOtherTextCallback([](char c) {
            if(c == '\n') { if(!line.empty()) cb(line); line.clear(); }
            else if(c != '\r') line += c;
        });
        return sat;
    }
    if(o.type == TransportOptions::BLE) {
#if BBR_HAS_MONACO_BLE
        MBLEProtocol* ble = new MBLEProtocol;
        // The node ID peers pair with: created once per name, kept in ble_id_<name>.bin
        std::string idFile = "ble_id_" + name + ".bin";
        NodeAddr id = {};
        if(FILE* f = fopen(idFile.c_str(), "rb")) { if(fread(id.byte, 1, 6, f) != 6) id = NodeAddr(); fclose(f); }
        if(id.isZero()) {
            uint8_t b[6];
            for(auto& x: b) x = uint8_t(rand_r(&seedForId) >> 8);
            b[0] = (b[0] & 0xfc) | 0x02;   // locally administered, unicast: can't clash with a real address
            id.fromMACAddress(b);
            if(FILE* f = fopen(idFile.c_str(), "wb")) { fwrite(id.byte, 1, 6, f); fclose(f); }
        }
        ble->setNodeId(id);
        if(!ble->init(name)) { delete ble; return nullptr; }
        return ble;
#else
        Serial.printf("Bluetooth LE is not available on this platform yet\n");
        return nullptr;
#endif
    }
    MUDPProtocol* udp = new MUDPProtocol;
    if(!o.udpInterface.empty()) udp->setInterface(o.udpInterface.c_str());
    else if(udpLoopbackDefault && !o.udpLan) udp->setInterface("127.0.0.1");
    if(o.udpPort != 0) udp->setLocalPort(o.udpPort);
    if(!udp->init(name)) { delete udp; return nullptr; }
    return udp;
}

//! Where the transport is, for "ready" messages.
inline std::string transportDescription(const TransportOptions& o, bb::rmt::MProtocol* p) {
    if(o.type == TransportOptions::SAT) return "SatBridge on " + o.satDevice;
    if(o.type == TransportOptions::BLE) return "Bluetooth LE";
    return "UDP " + ((bb::rmt::MUDPProtocol*)p)->localAddress().toString();
}
