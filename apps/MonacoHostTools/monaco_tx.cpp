/*
  monaco_tx -- a Monaco transmitter on a PC, over UDP, a SatBridge, or Bluetooth LE (see README.md)

  Discovers receivers, pairs with the one named on the command line (or the first one found), and
  sends a slow sine on axis 1 (vel) and a cosine on axis 0 (turn) at the default 25 Hz. Prints the
  telemetry the receiver sends back.

    ./monaco_tx [transport options] [receiver-name] [seconds]     defaults: UDP on this computer, first receiver found, run forever

  Transport options: see Transport.h (--udp, --lan, --if <ip>, --port <n>, --sat <device>, --ble).

  BBR_UNPAIRED=1 makes it an intruder for tests: it discovers the receiver but does not pair, then sends
  control packets (full deflection) and tries to change a mix. A receiver must ignore all of it.
  BBR_INVERT_VEL=1 (test): after pairing, inverts the receiver's "vel" mix (input 1).
  BBR_DEFLECT=1 (test): holds vel fully deflected for the first 1.5 s, centers it for 0.5 s, then the sine.
  BBR_ESTOP=1 (test): sets the E-stop after 1.5 s of sending.
  BBR_ACTIONS=1 (test): after 1 s of sending, lists the receiver's actions, fires Test/Wave, switches Test/Door on
  and starts the hold Test/Extend without renewing it (the receiver stops it after 300 ms).
*/
#include <LibBBRemotes.h>
#include "Transport.h"

using namespace bb::rmt;

static unsigned long telemetryPackets = 0;

int main(int argc, char** argv) {
    if(wantsHelp(argc, argv)) {
        ::printf("monaco_tx -- a Monaco transmitter for testing receivers: pairs and sends a test signal\n\n"
               "Usage: monaco_tx [options] [receiver] [seconds]\n\n"
               "  receiver              the receiver's name to pair with (default: the first one found)\n"
               "  seconds               stop after this long (default: run until Ctrl-C)\n\n"
               "Sends a sine on axis 1 (vel) and a cosine on axis 0 (turn) at 25 Hz and prints the telemetry it gets.\n"
               "Exit code 2 if no telemetry came back, 3 if no receiver was found.\n\n"
               "%s\n"
               "UDP stays on this computer unless --lan or --if is given.\n\n"
               "Tests: BBR_UNPAIRED=1 sends without pairing (a receiver must ignore it), BBR_INVERT_VEL=1 inverts the\n"
               "receiver's \"vel\" mix after pairing.\n", transportHelp());
        return 0;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0); // line by line, also into a file: logs survive a crash
    TransportOptions transport;
    std::vector<std::string> args;
    if(!parseTransportOptions(argc, argv, transport, args)) return 1;
    std::string target = args.size() > 0 ? args[0] : "";
    float seconds = args.size() > 1 ? atof(args[1].c_str()) : 0;

    MProtocol* proto = createTransport(transport, "HostTx", true);
    if(proto == nullptr) return 1;
    MProtocol& protocol = *proto;
    Transmitter* tx = protocol.createTransmitter();
    // Monaco transmitters have fixed axes 0..18 (addAxis() would append after them); name the first two.
    const AxisID horAxis = 0, verAxis = 1;
    tx->setAxisName(horAxis, "JoyH");
    tx->setAxisName(verAxis, "JoyV");

    protocol.setTelemetryReceivedCB([](Protocol*, const NodeAddr& addr, uint8_t, const Telemetry& t) {
        if(telemetryPackets++ % 10 == 0) Serial.printf("TX telemetry from %s: speed=%.2f heading=%.0f\n", addr.toString().c_str(), t.speed, t.imuHeading);
    });

    unsigned long start = millis();
    if(getenv("BBR_UNPAIRED") != nullptr) {
        NodeDescription target_d;
        bool found = false;
        while(!found && (seconds <= 0 || millis() - start < seconds * 1000)) {
            protocol.discoverNodes(1);
            for(unsigned int i=0; i<protocol.numDiscoveredNodes(); i++) {
                const NodeDescription& d = protocol.discoveredNode(i);
                if(d.isReceiver && (target.empty() || std::string(d.name) == target)) { target_d = d; found = true; }
            }
        }
        if(!found) { Serial.printf("TX: no receiver found\n"); return 3; }
        Serial.printf("TX (unpaired) found \"%s\" -- sending without pairing\n", std::string(target_d.name).c_str());
        protocol.mixManager(target_d.addr).setMix(0, AxisMix(5, INTERP_LIN_CENTERED_INV));
        protocol.sendMixes(target_d);
        while(seconds <= 0 || millis() - start < seconds * 1000) {
            MPacket packet;
            packet.type = MPacket::PACKET_TYPE_CONTROL;
            for(int a = 0; a < 19; a++) packet.payload.control.setAxis(a, 0.5f, UNIT_UNITY_CENTERED);
            packet.payload.control.primary = true;
            protocol.sendPacket(target_d.addr, packet);
            protocol.step();
            delay(40);
        }
        Serial.printf("TX (unpaired) done\n");
        return 0;
    }

    // Discover and pair. The time limit includes this, so a test run can't hang here.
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
    if(getenv("BBR_INVERT_VEL") != nullptr) { // test: change a mix on the receiver (input 1 = "vel" on monaco_rx)
        const NodeDescription& d = protocol.pairedNodes()[0];
        protocol.mixManager(d.addr).setMix(1, AxisMix(1, INTERP_LIN_CENTERED_INV));
        Serial.printf("TX inverting vel on \"%s\": %s\n", std::string(d.name).c_str(), protocol.sendMixes(d) ? "ok" : "failed");
    }

    // BBR_TELEM=1: query the receiver's model and telemetry channels, subscribe to its stream at 25 Hz
    static unsigned long frames = 0, completeFrames = 0, badValues = 0;
    static int sineIndex = -1;
    bool telem = getenv("BBR_TELEM") != nullptr;
    unsigned long lastRenew = 0;
    if(telem) {
        const NodeDescription& d = protocol.pairedNodes()[0];
        uint8_t type = 0;
        std::string model;
        if(protocol.retrieveModel(d, type, model)) Serial.printf("TX model: \"%s\", type %s\n", model.c_str(), droidTypeName(type));
        std::vector<RemoteTelemetryChannel> channels;
        if(protocol.retrieveTelemetryChannels(d, channels)) {
            Serial.printf("TX telemetry channels: %zu\n", channels.size());
            for(auto& c: channels) {
                Serial.printf("  %u %s.%s [%s] x %g\n", c.streamIndex, c.group.c_str(), c.name.c_str(), telemetryUnitName(c.unit), c.scale);
                if(c.name == "sine") sineIndex = c.streamIndex;
            }
        }
        protocol.setTelemetryFrameCallback([](const NodeAddr&, const TelemetryFrame& f) {
            frames++;
            if(f.complete()) completeFrames++;
            if(sineIndex >= 0 && (size_t)sineIndex < f.raw.size() && (f.raw[sineIndex] < -1000 || f.raw[sineIndex] > 1000)) badValues++;
        });
    }

    unsigned long sendStart = millis();
    bool deflect = getenv("BBR_DEFLECT") != nullptr;
    bool estopTest = getenv("BBR_ESTOP") != nullptr;
    bool actionsTest = getenv("BBR_ACTIONS") != nullptr;
    while(seconds <= 0 || millis() - start < seconds * 1000) {
        if(telem && millis() - lastRenew > 2000) {
            lastRenew = millis();
            uint8_t ch = 0, parts = 0;
            if(frames == 0) {
                bool ok = protocol.requestTelemetryStream(protocol.pairedNodes()[0], 25, &ch, &parts);
                Serial.printf("TX telemetry stream requested: %s, %d channels in %d packets\n", ok ? "ok" : "failed", ch, parts);
            } else {
                protocol.sendTelemetryStreamRequest(protocol.pairedNodes()[0], 25);   // renew without waiting
            }
        }
        float t = (millis() - sendStart) / 1000.0f;
        if(deflect && t < 1.5f) tx->setAxisValue(verAxis, 0.8f, UNIT_UNITY_CENTERED);      // stick held: must not drive
        else if(deflect && t < 2.0f) tx->setAxisValue(verAxis, 0, UNIT_UNITY_CENTERED);    // centered: arms
        else tx->setAxisValue(verAxis, 0.8f * sinf(t), UNIT_UNITY_CENTERED);
        if(estopTest && t > 1.5f && !tx->estop()) { Serial.printf("TX: E-stop\n"); tx->setEstop(true); }
        tx->heartbeat(); // our control loop is alive (receivers notice if it stops while the radio still sends)
        if(actionsTest && t > 1.0f) {
            actionsTest = false;
            const NodeDescription& droid = protocol.pairedNodes()[0];
            std::vector<RemoteActionGroup> groups;
            bool ok = protocol.retrieveActions(droid, groups);
            Serial.printf("TX actions: %s, %d groups\n", ok ? "read" : "not read", int(groups.size()));
            for(size_t g = 0; g < groups.size(); g++) {
                for(size_t i = 0; i < groups[g].actions.size(); i++) {
                    const std::string& n = groups[g].actions[i].name;
                    ActionValue v = ACTION_ON;
                    if(groups[g].name != "Test" || (n != "Wave" && n != "Door" && n != "Extend")) continue;
                    bool state = false;
                    bool done = protocol.performAction(droid, g, i, v, &state);
                    Serial.printf("TX action %s: %s, state %d\n", n.c_str(), done ? "ok" : "refused", state);
                }
            }
        }
        tx->setAxisValue(horAxis, 0.5f * cosf(t), UNIT_UNITY_CENTERED);
        protocol.step();
        delay(2);
    }
    Serial.printf("TX done: %lu telemetry packets\n", telemetryPackets);
    if(telem) {
        Serial.printf("TX telemetry stream: %lu frames, %lu complete, %lu bad values\n", frames, completeFrames, badValues);
        if(completeFrames == 0 || badValues > 0) return 4;
    }
    return telemetryPackets > 0 ? 0 : 2;
}
