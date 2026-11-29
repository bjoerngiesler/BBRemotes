/*
  SatBridge -- transparent ESP-NOW <-> serial bridge for BBRemotes
  2026 by the Bavarian Builders

  Lets a device without ESP-NOW talk Monaco to remotes and droids: an MKR WiFi 1010 in a droid (on a UART),
  or a PC program (on USB). The other end runs MSatProtocol, which handles pairing, mixes, parameters and
  telemetry itself -- the bridge only forwards packets with their addresses, in both directions. Remotes see
  the bridge's MAC address as the address of the device behind it. The bridge itself is not a node: it
  doesn't show up in discovery and stores nothing.

  Line format: see serializeSatLine() in BBRMPacket.h.

  Build variants (platformio.ini):
    xiao_esp32s3       link on USB (Serial). Library log output goes to the same port; MSatProtocol ignores
                       everything outside [...] lines.
    xiao_esp32s3_uart  link on Serial1, pins SATBRIDGE_UART_RX / SATBRIDGE_UART_TX; USB is free for log output.
  SATBRIDGE_BAUD sets the UART speed (default 2000000; must match the other end's MSatProtocol::init()).
  Over USB the baud rate is irrelevant.
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

#if !defined(SATBRIDGE_BAUD)
#define SATBRIDGE_BAUD 2000000
#endif

#if defined(SATBRIDGE_UART_RX) && defined(SATBRIDGE_UART_TX)
#define SATBRIDGE_UART 1
#define SATLINK Serial1
#else
#define SATLINK Serial   // HWCDC (USB) on the S3 -- a Stream, but not a HardwareSerial
#endif

MESPProtocol radio;
SatBridge bridge(&radio, &SATLINK);

void setup() {
  Serial.begin(115200);
#if SATBRIDGE_UART
  Serial1.begin(SATBRIDGE_BAUD, SERIAL_8N1, SATBRIDGE_UART_RX, SATBRIDGE_UART_TX);
#endif
  radio.init("SatBridge");
  bridge.begin();
#if SATBRIDGE_UART
  Serial.printf("SatBridge: ESP-NOW <-> Serial1 at %d baud\n", SATBRIDGE_BAUD);
#endif
}

void loop() {
  bridge.step();
  // Status on the USB port. With the link on USB this goes between the Sat lines; MSatProtocol ignores
  // text outside lines (and can show it, see MSatProtocol::setOtherTextCallback()).
  static unsigned long lastStats = 0;
  if(millis() - lastStats > 5000) {
    lastStats = millis();
    Serial.printf("SatBridge: channel %d, %lu packets to serial, %lu to radio, %lu invalid lines, %lu send failures\n",
                  radio.currentChannel(), bridge.packetsToSerial(), bridge.packetsToRadio(), bridge.invalidLines(), bridge.sendFailures());
  }
  delay(1);
}
