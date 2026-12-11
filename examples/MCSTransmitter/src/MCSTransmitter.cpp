/*
  MCSTransmitter example: a remote control with one joystick, over ESP-NOW.
  Pairs with the first receiver it finds (e.g. the MCSReceiver example) and sends the stick to it.
  Put the droid's password on the first line of bbr_password.txt next to platformio.ini (see doc/Security.md).
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

// The joystick's pins. The classic ESP32 has no A1/A2 on most boards: GPIO 32 and 33 (ADC1) instead.
#if defined(CONFIG_IDF_TARGET_ESP32)
static const uint8_t JOY_HOR_PIN = 32;
static const uint8_t JOY_VER_PIN = 33;
#else
static const uint8_t JOY_HOR_PIN = A1;
static const uint8_t JOY_VER_PIN = A2;
#endif

MESPProtocol protocol;
Transmitter *tx;

void setup() {
  Serial.begin(115200);

  protocol.init("Transmitter");
  tx = protocol.createTransmitter();

  // Look for receivers until one is found, and pair with it
  while(!protocol.isPaired()) {
    protocol.discoverNodes();
    if(protocol.numDiscoveredNodes() > 0) protocol.pairWith(protocol.discoveredNode(0));
  }
}

void loop() {
  // analogRead() gives 0..4095, the stick's center is about half of that: send it as 0..1
  tx->setAxisValue(AXIS_JOY_H, analogRead(JOY_HOR_PIN) / 4095.0f, UNIT_UNITY);
  tx->setAxisValue(AXIS_JOY_V, analogRead(JOY_VER_PIN) / 4095.0f, UNIT_UNITY);
  tx->heartbeat();   // our loop is alive: if it hangs, the droid stops
  protocol.step();
  delay(10);
}
