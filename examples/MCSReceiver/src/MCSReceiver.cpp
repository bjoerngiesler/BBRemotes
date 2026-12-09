/*
  MCSReceiver example: the droid side of a remote control, over ESP-NOW.
  Receives speed and turn rate from a paired remote (e.g. the MCSTransmitter example) and prints them.
  Put your droid password on the first line of bbr_password.txt next to platformio.ini (see doc/Security.md).
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

MESPProtocol protocol;
float speed = 0, turn = 0;   // -1..1, set by the library from the remote's stick

// Called after every received packet: drive your motors here.
void dataFinishedCB(const NodeAddr& addr, uint8_t seqnum) {
  Serial.printf("speed %5.2f turn %5.2f\n", speed, turn);
}

// Called when the remote has gone silent. speed and turn are already 0: stop the droid (see doc/Safety.md).
void timeoutCB(Protocol* proto, float timeout) {
  Serial.printf("Timeout -- stopping\n");
}

void setup() {
  Serial.begin(115200);

  protocol.init("Receiver");
  Receiver *rx = protocol.createReceiver();
  rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);       // speed follows the stick's vertical axis
  rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);    // turn rate follows its horizontal axis
  rx->setDataFinishedCallback(dataFinishedCB);
  protocol.setCommTimeoutWatchdog(0.25, timeoutCB);        // required

  useNVSStorage(protocol);   // remember the pairing across restarts
  protocol.restore();
}

void loop() {
  protocol.step();
  delay(5);
}
