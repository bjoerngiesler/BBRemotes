/*
  XBeeReceiver example: the droid side of a remote control, over XBee -- for boards without ESP-NOW, such as the
  Arduino MKR WiFi 1010 (SAMD), with an XBee on Serial1.
  Receives speed and turn rate from a paired remote (a Monaco Remote, or Monaco Deck through a remote as the bridge)
  and prints them.
  Put your droid password on the first line of bbr_password.txt next to platformio.ini (see doc/Security.md).
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

MXBProtocol protocol;
float speed = 0, turn = 0;   // -1..1, set by the library from the remote's stick

// Called after every received packet: drive your motors here.
void dataFinishedCB(const NodeAddr& addr, uint8_t seqnum) {
  Serial.print("speed "); Serial.print(speed); Serial.print(" turn "); Serial.println(turn);
}

// Called when the remote has gone silent. speed and turn are already 0: stop the droid (see doc/Safety.md).
void timeoutCB(Protocol* proto, float timeout) {
  Serial.println("Timeout -- stopping");
}

void setup() {
  Serial.begin(115200);

  protocol.init("Receiver", DEFAULT_RCHAN, DEFAULT_RPAN, &Serial1);   // the XBee on Serial1
  Receiver *rx = protocol.createReceiver();
  rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);       // speed follows the stick's vertical axis
  rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);    // turn rate follows its horizontal axis
  rx->setDataFinishedCallback(dataFinishedCB);
  protocol.setCommTimeoutWatchdog(0.25, timeoutCB);        // required
}

void loop() {
  protocol.step();
  delay(5);
}
