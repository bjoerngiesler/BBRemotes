/*
  MCSReceiver example
  2025 by Björn Giesler
  The droid side of a simple remote control: receives speed and turn rate over Monaco (MCS) via ESP-NOW,
  using the Bavarian Builders' BBRemotes framework, and prints them on the serial console.
  Pair it with the MCSTransmitter example (set to MONACO_ESPNOW), a Monaco Remote or the Monaco Deck.
  HOW TO USE:
    1. Put your droid password on the first line of bbr_password.txt next to platformio.ini. The build refuses
       to run without it; remotes and the Monaco Deck pair using the same password (see doc/Security.md).
    2. Flash it to an ESP32 (platformio.ini is set up for a Seeed XIAO ESP32-C3) and open the serial monitor.
    3. Pair a transmitter with "Receiver" and move the stick: speed and turn rate are printed as they change.
    4. Replace the printf in dataFinishedCB() with code that drives your motors.
  For another transport, replace MESPProtocol with MXBProtocol (XBee on Serial1), MUDPProtocol or MBLEProtocol.
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

MESPProtocol protocol;
Receiver *rx = nullptr;

// These variables hold the values for the inputs the droid defines. The library writes them before it calls
// dataFinishedCB(), in the range -1..1.
float speed=0, turn=0;
// These hold the input IDs.
uint8_t speedInput, turnInput;

// Called whenever a data packet was received and speed and turn were updated. This is where a real droid would
// command its motors. Here we print the values -- not on every packet (25 per second or more), but when they
// change noticeably, and at least once a second so you can see packets are coming in.
void dataFinishedCB(const NodeAddr& addr, uint8_t seqnum) {
  static float lastSpeed = 0, lastTurn = 0;
  static unsigned long lastPrint = 0;
  unsigned long now = millis();
  bool changed = fabsf(speed - lastSpeed) > 0.02f || fabsf(turn - lastTurn) > 0.02f;
  if((changed && now - lastPrint >= 100) || now - lastPrint >= 1000) {
    bb::rmt::printf("From %s: speed %5.2f, turn %5.2f (packet %d)\n", addr.toString().c_str(), speed, turn, seqnum);
    lastSpeed = speed;
    lastTurn = turn;
    lastPrint = now;
  }
}

// Called once when nothing was received for the timeout set below. The library has already set speed and turn
// to their failsafe values (neutral, i.e. 0), and they stay there until the stick was centered again. Use this
// to bring the droid to a controlled stop: brake with a limited ramp, or for a balancing droid keep balancing
// with a zero setpoint -- "motors off" is not always the safe choice. See doc/Safety.md.
void timeoutCB(Protocol* proto, float timeout) {
  bb::rmt::printf("Timeout! No data received in %.2f seconds -- stopping\n", timeout);
}

void setup() {
  Serial.begin(115200);
  // Give the serial monitor a moment to connect, but don't wait for it forever: a droid runs without a computer.
  while(!Serial && millis() < 3000);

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

  bb::rmt::printf("Waiting for a transmitter to pair with \"Receiver\"...\n");
}

void loop() {
  // Let the protocol do its work
  protocol.step();
  delay(5);
}
