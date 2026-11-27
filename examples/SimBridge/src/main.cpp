/*
  SimBridge -- a BBRemotes receiver for PC-side programs
  2026 by the Bavarian Builders

  Runs a Monaco receiver over ESP-NOW, exactly like a droid would: remotes discover it as "SimBridge",
  pair with it, and send control packets. The receiver computes the droid's inputs with the usual
  receiver-side mixes and prints them over USB serial, one line per received packet:

      BBR vel=0.123 turn=-0.050 headP=0.000 headR=0.010 headH=-0.200 nod=0.000

  and "BBR timeout" when no data arrived for 0.5 s. Values are in [-1, 1] (buttons in [0, 1]).

  In the other direction, the PC program can send telemetry lines, which are forwarded to the paired
  remote(s) as Monaco state packets:

      TEL speed=0.42 pitch=-3.1 roll=0 heading=271.5 mode=1 [batt=11.8]

  speed in m/s, angles in degrees, mode as Telemetry::DriveMode (0 off, 1 vel, 2 autopos, 3 pos),
  batt in volts (battery status is "not available" if omitted).
  A browser page can read this with the Web Serial API (Chrome / Edge), see e.g. the D-O simulation.

  The inputs and default mixes are those of the D-O firmware (NewDODroid), so a remote set up for D-O
  works unchanged, and mixes can be inspected and changed from the remote like on the real droid.
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

MESPProtocol protocol;
Receiver *rx = nullptr;

// Same inputs as NewDODroid (DODroid.cpp). The ones printed below are what the simulation uses.
float turn = 0, vel = 0, headP = 0, headR = 0, headH = 0, nod = 0, vol = 0;
float drvVel = 0, drvPos = 0, headAnneal = 0, playGreet = 0, playHappy = 0, playSad = 0;
float twitch1 = 0, twitch2 = 0, twitch3 = 0;

void dataFinishedCB(const NodeAddr& addr, uint8_t seqnum) {
  Serial.printf("BBR vel=%.3f turn=%.3f headP=%.3f headR=%.3f headH=%.3f nod=%.3f drvVel=%.0f drvPos=%.0f\n",
                vel, turn, headP, headR, headH, nod, drvVel, drvPos);
}

void timeoutCB(Protocol* proto, float seconds) {
  Serial.printf("BBR timeout\n");
}

// Parse a "TEL key=value ..." line from the PC and forward it to the paired remote(s).
void handleTelemetryLine(char* line) {
  if(strncmp(line, "TEL ", 4) != 0) return;
  Telemetry t = {};
  t.batteryStatus = Telemetry::STATUS_NA;
  t.driveStatus = t.servoStatus = t.overallStatus = Telemetry::STATUS_OK;
  t.driveMode = Telemetry::DRIVE_VEL;
  for(char* tok = strtok(line + 4, " "); tok != nullptr; tok = strtok(nullptr, " ")) {
    char* eq = strchr(tok, '=');
    if(eq == nullptr) continue;
    *eq = 0;
    float v = atof(eq + 1);
    if(!strcmp(tok, "speed")) t.speed = v;
    else if(!strcmp(tok, "pitch")) t.imuPitch = v;
    else if(!strcmp(tok, "roll")) t.imuRoll = v;
    else if(!strcmp(tok, "heading")) t.imuHeading = v;
    else if(!strcmp(tok, "mode")) t.driveMode = (Telemetry::DriveMode)constrain(int(v), 0, 7);
    else if(!strcmp(tok, "batt")) { t.batteryVoltage = v; t.batteryStatus = Telemetry::STATUS_OK; }
  }
  protocol.sendTelemetry(t);
}

void readSerialCommands() {
  static char buf[160];
  static size_t len = 0;
  while(Serial.available()) {
    char c = Serial.read();
    if(c == '\n' || c == '\r') {
      if(len > 0) { buf[len] = 0; handleTelemetryLine(buf); len = 0; }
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

  InputID turnI = rx->addInput("turn", turn);
  InputID velI = rx->addInput("vel", vel);
  InputID headPI = rx->addInput("headP", headP);
  InputID headRI = rx->addInput("headR", headR);
  InputID headHI = rx->addInput("headH", headH);
  InputID nodI = rx->addInput("nod", nod);
  InputID volI = rx->addInput("vol", vol);
  InputID drvVelI = rx->addInput("drvVel", drvVel);
  InputID drvPosI = rx->addInput("drvPos", drvPos);
  InputID headAnnealI = rx->addInput("headAnneal", headAnneal);
  InputID playGreetI = rx->addInput("playGreet", playGreet);
  InputID playHappyI = rx->addInput("playHappy", playHappy);
  InputID playSadI = rx->addInput("playSad", playSad);
  InputID twitch1I = rx->addInput("twitch1", twitch1);
  rx->addInput("twitch2", twitch2);
  rx->addInput("twitch3", twitch3);

  // Default mixes as in NewDODroid. Left (primary) remote axes: 0 JoyH, 1 JoyV, 2 RotR, 3 RotP, 4 RotH, ...
  rx->setMix(turnI, AxisMix(0, INTERP_LIN_CENTERED));
  rx->setMix(velI, AxisMix(1, INTERP_LIN_CENTERED));
  rx->setMix(headPI, AxisMix(2, INTERP_LIN_CENTERED));
  rx->setMix(headRI, AxisMix(3, INTERP_LIN_CENTERED_INV)); // inverted: remote roll sign is opposite to head roll
  rx->setMix(headHI, AxisMix(4, INTERP_LIN_CENTERED_INV)); // inverted: remote heading is clockwise-positive, head heading left-positive
  rx->setMix(volI, AxisMix(8, INTERP_LIN_POSITIVE));
  rx->setMix(playGreetI, AxisMix(11, INTERP_LIN_POSITIVE));
  rx->setMix(playHappyI, AxisMix(12, INTERP_LIN_POSITIVE));
  rx->setMix(headAnnealI, AxisMix(13, INTERP_LIN_POSITIVE));
  rx->setMix(playSadI, AxisMix(14, INTERP_LIN_POSITIVE));
  rx->setMix(drvVelI, AxisMix(15, INTERP_LIN_POSITIVE));
  rx->setMix(nodI, AxisMix(1+SECONDARY_ADD, INTERP_LIN_CENTERED));
  rx->setMix(drvPosI, AxisMix(15+SECONDARY_ADD, INTERP_LIN_POSITIVE));
  rx->setMix(twitch1I, AxisMix(16+SECONDARY_ADD, INTERP_LIN_POSITIVE));

  rx->setDataFinishedCallback(dataFinishedCB);
  protocol.setCommTimeoutWatchdog(0.5, timeoutCB);
  Serial.printf("SimBridge ready -- pair your remote with \"SimBridge\".\n");
}

void loop() {
  readSerialCommands();
  protocol.step();
  delay(2);
}
