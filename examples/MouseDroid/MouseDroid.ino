/*
  MouseDroid: a small droid with BBRemotes, for the Arduino IDE. See README.md.
  Seeed XIAO ESP32-S3: steering servo on D10, motor controller on D9, DFPlayer Mini on D0 (its RX) and D1 (its TX).
*/

#include <LibBBRemotes.h>
#include <DFRobotDFPlayerMini.h>

using namespace bb::rmt;

const char DROID_PASSWORD[] = "";   // remotes need the same one to pair
static_assert(sizeof(DROID_PASSWORD) > 1, "Enter a password for your droid in DROID_PASSWORD");

const uint8_t STEER_PIN = D10, DRIVE_PIN = D9, LED_PIN = 21;

MESPProtocol protocol;
Receiver* receiver;
DFRobotDFPlayerMini player;

float speed = 0, turnRate = 0;        // -1..1, from the remote
float maxSpeed = 90, maxSteer = 90;   // degrees, the remote can change them
int volume = 25;

// -90..90 degrees. The usual RC servo / ESC pulse: 1500 us in the middle, 1000..2000 us at the ends.
// 16384 / 20000: 14 bits per 20 ms period (50 Hz), see ledcAttach() below.
void writeServo(uint8_t pin, float degrees) {
  ledcWrite(pin, (1500 + constrain(degrees, -90.0f, 90.0f) / 90 * 500) * 16384 / 20000);
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);   // off
  ledcAttach(STEER_PIN, 50, 14);
  ledcAttach(DRIVE_PIN, 50, 14);
  Serial1.begin(9600, SERIAL_8N1, D1, D0);
  player.begin(Serial1, false);   // false: don't wait for answers, so the droid also runs without a DFPlayer

  protocol.setPairingPassword(DROID_PASSWORD);
  protocol.init("MouseDroid");
  protocol.setDroidType(DROID_TYPE_STEERED);
  protocol.setModelName("MSE6");
  receiver = protocol.createReceiver();

  receiver->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
  receiver->addInput(INPUT_NAME_TURN_RATE, turnRate, {AXIS_JOY_H, INTERP_LIN_CENTERED_INV});

  ActionGroup& sounds = receiver->actions().group("Sounds");
  for(int track = 1; track <= 14; track++) {
    sounds.addTrigger("Sound" + std::to_string(track), [track]() { player.play(track); });
  }
  sounds.addHold("Siren", [](bool held) { if(held) player.loop(15); else player.stop(); });
  receiver->actions().group("Mouse").addToggle("Lights", [](bool on) { digitalWrite(LED_PIN, on ? LOW : HIGH); });

  ParameterGroup& drive = protocol.parameters().group("Drive");
  drive.add("maxSpeed", maxSpeed).range(0, 90).step(1);
  drive.add("maxSteer", maxSteer).range(0, 90).step(1);
  protocol.parameters().group("Sound").add("volume", volume).range(0, 30).step(1)
    .onChange([](Parameter&, Parameter::Source) { player.volume(volume); });

  useNVSStorage(protocol);   // keeps pairing and parameters
  protocol.restore();
  player.volume(volume);

  protocol.setCommTimeoutWatchdog(0.25, [](Protocol*, float) { Serial.println("No remote: stopped"); });   // required
  receiver->setRemoteEstopReset(true);   // the remote may clear an E-stop
}

void loop() {
  protocol.step();
  writeServo(STEER_PIN, turnRate * maxSteer);
  writeServo(DRIVE_PIN, speed * maxSpeed);

  static unsigned long lastTelemetry = 0;
  if(millis() - lastTelemetry >= 100) {   // status for the remote's display
    lastTelemetry = millis();
    Telemetry telemetry;
    telemetry.batteryStatus = Telemetry::STATUS_NA;
    telemetry.driveMode = Telemetry::DRIVE_VEL;
    protocol.sendTelemetry(telemetry);
  }
}
