/*
  udp_rx -- a Monaco receiver over UDP that runs on a PC (see README.md)

  Behaves like a small droid: inputs "turn" and "vel" with default mixes from axes 0 and 1, accepts
  pairing requests, prints the inputs, and sends telemetry back to the paired transmitter.

    ./udp_rx [name] [seconds]     defaults: "HostRx", run forever
*/
#include <LibBBRemotes.h>

using namespace bb::rmt;

static float turn = 0, vel = 0;
static unsigned long packets = 0;
static float maxTurn = 0, maxVel = 0;

int main(int argc, char** argv) {
    const char* name = argc > 1 ? argv[1] : "HostRx";
    float seconds = argc > 2 ? atof(argv[2]) : 0;

    MUDPProtocol protocol;
    // Loopback by default: works on one computer without network or macOS "Local Network" permission.
    // BBR_UDP_LAN=1 uses the LAN instead (e.g. to talk to an ESP32); BBR_UDP_IF=<ip> picks the interface.
    if(getenv("BBR_UDP_IF") != nullptr) protocol.setInterface(getenv("BBR_UDP_IF"));
    else if(getenv("BBR_UDP_LAN") == nullptr) protocol.setInterface("127.0.0.1");
    if(!protocol.init(name)) return 1;
    Receiver* rx = protocol.createReceiver();
    InputID turnI = rx->addInput("turn", turn);
    InputID velI = rx->addInput("vel", vel);
    rx->setMix(turnI, AxisMix(0, INTERP_LIN_CENTERED));
    rx->setMix(velI, AxisMix(1, INTERP_LIN_CENTERED));

    rx->setDataFinishedCallback([](const NodeAddr& addr, uint8_t seqnum) {
        if(fabsf(turn) > maxTurn) maxTurn = fabsf(turn);
        if(fabsf(vel) > maxVel) maxVel = fabsf(vel);
        if(packets++ % 25 == 0) Serial.printf("RX from %s: vel=%.3f turn=%.3f (%lu packets)\n", addr.toString().c_str(), vel, turn, packets);
    });
    protocol.setCommTimeoutWatchdog(0.5, [](Protocol*, float s) { Serial.printf("RX timeout (%.1f s without data)\n", s); });
    protocol.setPairingCallback([](Protocol*, const NodeDescription& n) {
        Serial.printf("RX paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
    });

    Serial.printf("Receiver \"%s\" ready.\n", name);
    unsigned long start = millis(), lastTelemetry = 0;
    while(seconds <= 0 || millis() - start < seconds * 1000) {
        protocol.step();
        if(millis() - lastTelemetry > 100) { // 10 Hz, like a droid
            lastTelemetry = millis();
            Telemetry t = {};
            t.batteryStatus = Telemetry::STATUS_NA;
            t.driveStatus = t.servoStatus = t.overallStatus = Telemetry::STATUS_OK;
            t.driveMode = Telemetry::DRIVE_VEL;
            t.speed = vel;           // pretend the droid follows the command
            t.imuHeading = 90.0f;
            protocol.sendTelemetry(t);
        }
        delay(2);
    }
    Serial.printf("RX done: %lu packets, max |vel| %.2f, max |turn| %.2f\n", packets, maxVel, maxTurn);
    // The transmitter sends vel = 0.8 sin(t), turn = 0.5 cos(t); with timed runs, check that this arrived.
    if(seconds > 0 && (packets < 10 || maxTurn < 0.45f || maxTurn > 0.55f)) return 2;
    return 0;
}
