/*
  MCSTransmitter example
  2025 by Björn Giesler
  A simple remote control with one 2-axis joystick, using the Bavarian Builders' BBRemotes framework to send
  over one of several transports. It pairs with the first receiver it finds (e.g. the MCSReceiver example)
  and sends the stick as the Monaco axes AXIS_JOY_H and AXIS_JOY_V.
  HOW TO USE:
    1. Choose the protocol you want to use in the protocol section below. The MCSReceiver example uses
       MONACO_ESPNOW.
    2. Modify the pin mappings in the pins section to reflect the pins you have connected the joystick to.
       Keep the stick centered while the example starts: that is where it measures the center.
    3. For MONACO_XBEE, also check the XBee pins in setup().
    4. Put the droid's password on the first line of bbr_password.txt next to platformio.ini. The build
       refuses to run without it (see doc/Security.md).
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

// Uncomment the protocol you want to use
ProtocolType type =
  MONACO_ESPNOW;
  // MONACO_XBEE;
  // MONACO_BLE;
  // MONACO_UDP;
  // SPHERO_BLE;
  // DROIDDEPOT_BLE;
  // SPEKTRUM_DSSS;

// These input pins are used to read the remote hardware. Modify them so they reflect
// how you connect your joystick module or similar to the remote.
static const uint8_t JOY_HOR_PIN        = A1;
static const uint8_t JOY_VER_PIN        = A2;

// Code below

Protocol *protocol = nullptr;
Transmitter *tx = nullptr;

// The ESP32's ADC reads 0..4095. The center is measured at startup, because cheap joysticks rarely sit at 2048.
static const float ADC_MAX = 4095.0f;
float joyCenterHor, joyCenterVer;

// Reads one stick axis as -1..1 around the measured center. Flip the sign if your stick is mounted the other way
// round: the receiver expects right and forward to be positive.
float readAxis(uint8_t pin, float center) {
  float v = (analogRead(pin) - center) / (ADC_MAX / 2.0f);
  return constrain(v, -1.0f, 1.0f);
}

bool pair() {
  protocol->discoverNodes();
  Serial.printf("%d nodes discovered\n", protocol->numDiscoveredNodes());

  if(protocol->numDiscoveredNodes() != 0) {
    for(unsigned int i=0; i<protocol->numDiscoveredNodes(); i++) {
      const NodeDescription& descr = protocol->discoveredNode(i);
      Serial.printf("    %s: %s\n", descr.addr.toString().c_str(), std::string(descr.name).c_str());
    }

    const NodeDescription& descr = protocol->discoveredNode(0);
    Serial.printf("Trying to pair with \"%s\" (%s)... ", std::string(descr.name).c_str(), descr.addr.toString().c_str());
    if(protocol->pairWith(descr) == true) {
      Serial.printf("success!\n");
      return true;
    }
    Serial.printf("failure.\n");
    return false;
  }

  Serial.printf("No appropriate nodes discovered!\n");
  return false;
}

void setup() {
  Serial.begin(115200);
  // Give the serial monitor a moment to connect, but don't wait for it forever: the remote runs without a computer.
  while(!Serial && millis() < 3000);
  Serial.printf("MCS Transmitter example\n");
  Serial.printf("Transmission protocol used: %s\n", protocolTypeName(type));

  // Measure the stick's center. Don't touch it while the example starts.
  joyCenterHor = 0;
  joyCenterVer = 0;
  for(unsigned int i=0; i<100; i++) {
    joyCenterHor += analogRead(JOY_HOR_PIN);
    joyCenterVer += analogRead(JOY_VER_PIN);
  }
  joyCenterHor /= 100.0f;
  joyCenterVer /= 100.0f;

  // Only for MONACO_XBEE: the XBee is connected to Serial1. Here it's on D7 (RX) and D6 (TX), the XIAO's UART
  // pins. If your XBee is on your board's default Serial1 pins, you don't need this; other protocols ignore it.
  if(type == MONACO_XBEE) Serial1.setPins(D7, D6);

  protocol = ProtocolFactory::getOrCreateProtocol(type);
  if(protocol == nullptr) {
    Serial.printf("Error: Could not create protocol!\n");
    while(true);
  }
  protocol->init("Transmitter");
  tx = protocol->createTransmitter();
  if(tx == nullptr) {
    Serial.printf("Error: Could not create transmitter!\n");
    while(true);
  }

  // Pair with the first receiver found and connect to it; try again every second until it works.
  while(true) {
    if(!protocol->isPaired()) {
      Serial.println("Pairing...");
      pair();
    }
    if(protocol->isPaired() && !protocol->isConnected()) {
      Serial.println("Connecting...");
      protocol->connect();
    }
    if(protocol->isPaired() && protocol->isConnected()) {
      Serial.println("Connected.");
      break;
    }

    protocol->step();
    delay(1000);
  }

  // Ask the receiver which inputs it has (speed, turn rate, ...), and name our axes so a configurator can show them.
  protocol->retrieveInputs();
  tx->setAxisName(AXIS_JOY_H, "JoyHor");
  tx->setAxisName(AXIS_JOY_V, "JoyVer");
}

void loop() {
  tx->setAxisValue(AXIS_JOY_H, readAxis(JOY_HOR_PIN, joyCenterHor), UNIT_UNITY_CENTERED);
  tx->setAxisValue(AXIS_JOY_V, readAxis(JOY_VER_PIN, joyCenterVer), UNIT_UNITY_CENTERED);
  // Tell the receivers our loop is alive: if it hangs while the radio keeps sending, they stop the droid
  tx->heartbeat();
  // An E-stop button, if you have one: the droid latches it until it is reset there.
  // tx->setEstop(digitalRead(ESTOP_PIN) == LOW);
  protocol->step();
  delay(10);
}
