/*
  BBRemoteTransmitter example
  2025 by Björn Giesler
  This example realizes a simple 3-axis remote control using the Bavarian Builders' 
  BBRemotes framework to communicate over various communication mechanisms.
  HOW TO USE:
    1. Choose what communication protocol you want to use, and uncomment the respective
       lines in the protocol section.
    2. Modify the pin mappings in the pins section to reflect the pins you have connected
       the hardware (joysticks, pots, buttons) to.
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

MESPProtocol protocol;
Receiver *rx = nullptr;

// These variables hold the values for the inputs the droid defines.
float speed=0, turn=0;
// These hold the input IDs.
uint8_t speedInput, turnInput;

// Called whenever a data packet was received.
void dataFinishedCB(const NodeAddr& addr, uint8_t seqnum) {
  //bb::rmt::printf("Speed: %f Turn: %f Seqnum: %d\n", speed, turn, seqnum);
}

// Called once when nothing was received for the timeout set below. The library has already set speed and turn
// to their failsafe values (neutral, i.e. 0), and they stay there until the stick was centered again. Use this
// to bring the droid to a controlled stop: brake with a limited ramp, or for a balancing droid keep balancing
// with a zero setpoint -- "motors off" is not always the safe choice. See doc/Safety.md.
void timeoutCB(Protocol* proto, float timeout) {
  bb::rmt::printf("Timeout! No data received in %.2f seconds -- stopping\n", timeout);
}

void setup() {
  Serial.begin(2000000);

  while(!Serial);
  delay(3000);

  Serial.print("Hello world\n");
  bb::rmt::printf("MCS Receiver example\n");

  // Initialize the protocol, giving this station a name
  protocol.init("Receiver");
  // Ask the protocol to create a receiver. Some protocols cannot do this and will return nullptr.
  rx = protocol.createReceiver();
  if(rx == nullptr) {
    bb::rmt::printf("Error: Could not create receiver!\n");
    while(true);
  }

  // Tell the receiver about the two inputs our droid knows, and which remote axis drives each by default
  // (linear, -1..1). The input names are predefined by the library, but you can use any string. The axis
  // constants are the Monaco remotes' layout; other remotes may differ, and remotes can change the mixes.
  // For another curve or a two-axis mix, pass an AxisMix: e.g. {AXIS_BTN1, INTERP_LIN_POSITIVE}.
  speedInput = rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
  turnInput = rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);

  // Keep pairing and mixes (also those a remote changes) across restarts, in the ESP32's NVS. The protocol
  // saves them by itself whenever they change. Restore after adding the inputs and setting the default mixes.
  useNVSStorage(protocol);
  protocol.restore();

  // Tell the receiver to call dataFinishedCB() whenever a packet was handled
  rx->setDataFinishedCallback(dataFinishedCB);

  // Tell the receiver to call timeoutCB() whenever no data is received for a certain time. Required: a receiver
  // without it refuses to operate. 0.25 s is about 6 lost packets at 25 Hz; see the README for the trade-off.
  protocol.setCommTimeoutWatchdog(.25, timeoutCB);
}

void loop() {
  // Let the protocol do its work
  protocol.step();
  delay(5);
}