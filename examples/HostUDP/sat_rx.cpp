/*
  sat_rx -- a Monaco receiver on a PC that talks to remotes through a SatBridge (see README.md)

  The SatBridge (examples/SatBridge, e.g. on a XIAO on USB) forwards ESP-NOW packets with their addresses;
  this program runs MSatProtocol on its serial port and behaves like a small droid: inputs "turn" and "vel"
  with default mixes from axes 0 and 1, accepts pairing, prints the inputs, and sends telemetry back.
  Remotes see it under the bridge's MAC address.

    ./sat_rx <serial device> [name]     e.g. ./sat_rx /dev/cu.usbmodem2101 SatRx
*/
#include <LibBBRemotes.h>
#include "PairingFile.h"

using namespace bb::rmt;

static float turn = 0, vel = 0;
static unsigned long packets = 0;

int main(int argc, char** argv) {
    if(argc < 2) {
        Serial.printf("Usage: %s <serial device> [name]\n", argv[0]);
        return 1;
    }
    const char* device = argv[1];
    const char* name = argc > 2 ? argv[2] : "SatRx";

    static HardwareSerial link;
    if(!link.openDevice(device)) {
        Serial.printf("Could not open %s\n", device);
        return 1;
    }

    MSatProtocol protocol;
    if(!protocol.init(name, &link)) return 1;
    // Show the bridge's own log lines (text between the Sat lines)
    static std::string bridgeText;
    protocol.setOtherTextCallback([](char c) {
        if(c == '\n') { if(!bridgeText.empty()) Serial.printf("[bridge] %s\n", bridgeText.c_str()); bridgeText.clear(); }
        else if(c != '\r') bridgeText += c;
    });
    Receiver* rx = protocol.createReceiver();
    const std::string pairingFile = std::string("sat_rx_") + name + "_pairing.bin";
    loadPairing(protocol, pairingFile);
    rx->setMix(rx->addInput("turn", turn), AxisMix(0, INTERP_LIN_CENTERED));
    rx->setMix(rx->addInput("vel", vel), AxisMix(1, INTERP_LIN_CENTERED));

    rx->setDataFinishedCallback([](const NodeAddr& addr, uint8_t) {
        if(packets++ % 25 == 0) Serial.printf("RX from %s: vel=%.3f turn=%.3f (%lu packets)\n", addr.toString().c_str(), vel, turn, packets);
    });
    protocol.setCommTimeoutWatchdog(0.5, [](Protocol*, float s) { Serial.printf("RX timeout (%.1f s without data)\n", s); });
    protocol.setUnpairingCallback([pairingFile](Protocol* p, const NodeDescription& n) {
        savePairing(*p, pairingFile);
        Serial.printf("Unpaired from \"%s\"\n", std::string(n.name).c_str());
    });
    protocol.setPairingCallback([pairingFile](Protocol* p, const NodeDescription& n) {
        savePairing(*p, pairingFile);
        Serial.printf("Paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
    });

    Serial.printf("\"%s\" ready on %s -- pair your remote with it.\n", name, device);
    unsigned long lastTelemetry = 0;
    while(true) {
        protocol.step();
        if(protocol.isPaired() && millis() - lastTelemetry > 100) { // 10 Hz, like a droid
            lastTelemetry = millis();
            Telemetry t = {};
            t.batteryStatus = Telemetry::STATUS_NA;
            t.driveStatus = t.servoStatus = t.overallStatus = Telemetry::STATUS_OK;
            t.driveMode = Telemetry::DRIVE_VEL;
            t.speed = vel;
            t.imuHeading = 90.0f;
            protocol.sendTelemetry(t);
        }
        delay(2);
    }
}
