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
  SATBRIDGE_TX_DBM caps the radio's TX power (default 15 dBm, like the Monaco remotes' wifi.txPower): some XIAO
  ESP32-S3 boards send and receive unreliably at the full 20 dBm.
*/

#include <LibBBRemotes.h>
#include <esp_wifi.h>

using namespace bb::rmt;

#if !defined(SATBRIDGE_BAUD)
#define SATBRIDGE_BAUD 2000000
#endif
#if !defined(SATBRIDGE_TX_DBM)
#define SATBRIDGE_TX_DBM 15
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

// Wi-Fi (re)starts at full power -- the protocol restarts it e.g. on a channel change. Apply the cap again
// whenever it differs.
static void applyTxPower() {
  static int8_t applied = -1;  // what the driver made of our value (it rounds to its steps)
  int8_t q = 0;
  if(esp_wifi_get_max_tx_power(&q) != ESP_OK || q == applied) return;
  if(esp_wifi_set_max_tx_power(SATBRIDGE_TX_DBM * 4) == ESP_OK) esp_wifi_get_max_tx_power(&applied);
}

void loop() {
  bridge.step();
  static unsigned long lastTxCheck = 0;
  if(millis() - lastTxCheck > 1000) {
    lastTxCheck = millis();
    applyTxPower();
  }
  // Status on the USB port. With the link on USB this goes between the Sat lines; MSatProtocol ignores
  // text outside lines (and can show it, see MSatProtocol::setOtherTextCallback()).
  static unsigned long lastStats = 0;
  if(millis() - lastStats > 5000) {
    lastStats = millis();
    int8_t q = 0;
    esp_wifi_get_max_tx_power(&q);
    Serial.printf("SatBridge: channel %d, TX %.2f dBm, %lu packets to serial, %lu to radio, %lu invalid lines, %lu send failures\n",
                  radio.currentChannel(), q / 4.0, bridge.packetsToSerial(), bridge.packetsToRadio(), bridge.invalidLines(), bridge.sendFailures());
  }
  delay(1);
}
