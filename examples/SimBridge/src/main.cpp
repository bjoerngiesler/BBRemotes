/*
  SimBridge -- a BBRemotes receiver for PC-side programs
  2026 by the Bavarian Builders

  Runs a Monaco receiver over ESP-NOW (or Bluetooth LE: build environment xiao_esp32s3_ble, SIMBRIDGE_BLE=1),
  exactly like a droid would: remotes and transmitters discover it as "SimBridge",
  pair with it, and send control packets. The receiver computes the droid's inputs with the usual
  receiver-side mixes and prints them over USB serial. The lines are described in SimBridgeCore.h:

      AX L JoyH=0.000 JoyV=0.512 ...                  raw axes of each received packet
      BBR turn=-0.050 vel=0.123 headP=0.000 ...       all inputs after mixing
      BBR timeout                                     no data for 0.5 s

  In the other direction, the PC program can send telemetry lines, which are forwarded to the paired
  remote(s) as Monaco state packets:

      TEL speed=0.42 pitch=-3.1 roll=0 heading=271.5 mode=1 [batt=11.8]

  speed in m/s, angles in degrees, mode as Telemetry::DriveMode (0 off, 1 vel, 2 autopos, 3 pos),
  batt in volts (battery status is "not available" if omitted).
  A browser page can read this with the Web Serial API (Chrome / Edge), see e.g. the D-O simulation.
  examples/MonacoHostTools/monaco_simbridge does the same over UDP, a SatBridge or BLE and a WebSocket, without this board.

  The inputs and default mixes are those of the D-O firmware (NewDODroid), so a remote set up for D-O
  works unchanged, and mixes can be inspected and changed from the remote like on the real droid.
*/

#include <LibBBRemotes.h>
#include "SimBridgeCore.h"

using namespace bb::rmt;

#if SIMBRIDGE_BLE
MBLEProtocol protocol;   // Monaco over Bluetooth LE, e.g. for Monaco Deck on a handheld
#else
MESPProtocol protocol;
#endif
Receiver *rx = nullptr;

void readSerialCommands() {
  static char buf[160];
  static size_t len = 0;
  while(Serial.available()) {
    char c = Serial.read();
    if(c == '\n' || c == '\r') {
      if(len > 0) {
        buf[len] = 0;
        Telemetry t;
        if(simbridge::parseTelemetry(buf, t)) protocol.sendTelemetry(t);
        len = 0;
      }
    } else if(len < sizeof(buf) - 1) {
      buf[len++] = c;
    } else {
      len = 0; // overlong line -- drop it
    }
  }
}

void setup() {
  Serial.begin(115200);
  unsigned long t = millis();
  while(!Serial && millis() - t < 3000) delay(10);

  protocol.init("SimBridge");
  rx = protocol.createReceiver();
  if(rx == nullptr) {
    Serial.printf("Error: Could not create receiver!\n");
    while(true) delay(1000);
  }
  simbridge::setupInputs(rx);
  // Pairing and mixes (also those a remote sets) survive a restart; the protocol saves them when they change.
  useNVSStorage(protocol);
  protocol.restore();

  rx->setDataReceivedCallback([](const NodeAddr&, uint8_t, const void* data, uint8_t len) {
    if(len != sizeof(MControlPacket)) return;
    char line[400];
    simbridge::formatAxes(*(const MControlPacket*)data, line, sizeof(line));
    Serial.println(line);
  });
  rx->setDataFinishedCallback([](const NodeAddr&, uint8_t) {
    char line[400];
    simbridge::formatInputs(line, sizeof(line));
    Serial.println(line);
  });
  // The library has set the inputs to neutral before calling this: pass them on, so the simulation stops too
  protocol.setCommTimeoutWatchdog(0.25, [](Protocol*, float) {
    Serial.printf("BBR timeout\n");
    char line[400];
    simbridge::formatInputs(line, sizeof(line));
    Serial.println(line);
  });
  Serial.printf("SimBridge ready -- pair your remote with \"SimBridge\".\n");
}

void loop() {
  readSerialCommands();
  protocol.step();
  delay(2);
}
