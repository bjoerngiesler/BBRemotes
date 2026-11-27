/*
  udp_tx -- a Monaco transmitter over UDP that runs on a PC (see README.md)

  Discovers receivers, pairs with the one named on the command line (or the first one found), and
  sends a slow sine on axis 1 (vel) and a cosine on axis 0 (turn) at the default 25 Hz. Prints the
  telemetry the receiver sends back.

    ./udp_tx [receiver-name] [seconds]     defaults: first receiver found, run forever
*/
#include <LibBBRemotes.h>

using namespace bb::rmt;

static unsigned long telemetryPackets = 0;

int main(int argc, char** argv) {
    std::string target = argc > 1 ? argv[1] : "";
    float seconds = argc > 2 ? atof(argv[2]) : 0;

    MUDPProtocol protocol;
    // Loopback by default: works on one computer without network or macOS "Local Network" permission.
    // BBR_UDP_LAN=1 uses the LAN instead (e.g. to talk to an ESP32); BBR_UDP_IF=<ip> picks the interface.
    if(getenv("BBR_UDP_IF") != nullptr) protocol.setInterface(getenv("BBR_UDP_IF"));
    else if(getenv("BBR_UDP_LAN") == nullptr) protocol.setInterface("127.0.0.1");
    if(!protocol.init("HostTx")) return 1;
    Transmitter* tx = protocol.createTransmitter();
    // Monaco transmitters have fixed axes 0..18 (addAxis() would append after them); name the first two.
    const AxisID horAxis = 0, verAxis = 1;
    tx->setAxisName(horAxis, "JoyH");
    tx->setAxisName(verAxis, "JoyV");

    protocol.setTelemetryReceivedCB([](Protocol*, const NodeAddr& addr, uint8_t, const Telemetry& t) {
        if(telemetryPackets++ % 10 == 0) Serial.printf("TX telemetry from %s: speed=%.2f heading=%.0f\n", addr.toString().c_str(), t.speed, t.imuHeading);
    });

    // Discover and pair. The time limit includes this, so a test run can't hang here.
    unsigned long start = millis();
    while(!protocol.isPaired()) {
        if(seconds > 0 && millis() - start > seconds * 1000) { Serial.printf("TX: no receiver found\n"); return 3; }
        protocol.discoverNodes(2);
        const NodeDescription* found = nullptr;
        for(unsigned int i=0; i<protocol.numDiscoveredNodes(); i++) {
            const NodeDescription& d = protocol.discoveredNode(i);
            Serial.printf("Discovered \"%s\" at %s%s\n", std::string(d.name).c_str(), d.addr.toString().c_str(), d.isReceiver ? " (receiver)" : "");
            if(found == nullptr && d.isReceiver && (target.empty() || std::string(d.name) == target)) found = &d;
        }
        if(found == nullptr) { Serial.printf("No matching receiver yet, retrying...\n"); continue; }
        NodeDescription d = *found;
        if(protocol.pairWith(d)) Serial.printf("TX paired with \"%s\"\n", std::string(d.name).c_str());
    }

    unsigned long sendStart = millis();
    while(seconds <= 0 || millis() - start < seconds * 1000) {
        float t = (millis() - sendStart) / 1000.0f;
        tx->setAxisValue(verAxis, 0.8f * sinf(t), UNIT_UNITY_CENTERED);
        tx->setAxisValue(horAxis, 0.5f * cosf(t), UNIT_UNITY_CENTERED);
        protocol.step();
        delay(2);
    }
    Serial.printf("TX done: %lu telemetry packets\n", telemetryPackets);
    return telemetryPackets > 0 ? 0 : 2;
}
