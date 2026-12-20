/*
  MouseDroid: a complete small droid with BBRemotes, for the Arduino IDE.

  A steering servo and a drive servo (or ESC), driven over ESP-NOW from a Monaco Remote or Monaco Deck.
  Board: Seeed XIAO ESP32-S3 (others: change the pins). What to install: see README.md.
*/

#include <LibBBRemotes.h>

using namespace bb::rmt;

// Choose a password for your droid: remotes need the same one to pair. Don't publish the sketch with it.
const char DROID_PASSWORD[] = "";
static_assert(sizeof(DROID_PASSWORD) > 1, "Enter a password for your droid in DROID_PASSWORD");

// Wiring
const uint8_t STEER_SERVO_PIN = D10, DRIVE_SERVO_PIN = D9;
const uint8_t SOUND_TX_PIN = D0, SOUND_RX_PIN = D1;   // optional DFPlayer Mini: to its RX and TX
const uint8_t LED_PIN = 21;        // the LED on the XIAO ESP32-S3. It is on when the pin is LOW.

// Flip these if the droid steers the wrong way or drives backwards
const float STEER_DIRECTION = 1;
const float SPEED_DIRECTION = 1;

MESPProtocol protocol;             // the radio: ESP-NOW
Receiver* receiver = nullptr;      // what the droid can be told to do

// Inputs, set by the library: -1..1. They go to 0 by themselves when the link is lost and on an E-stop.
float speed = 0, turnRate = 0;     // forward and left are positive

// Parameters, which a remote can change: servo deflection at full stick, in degrees
float maxSpeed = 90, maxSteer = 90;
int volume = 25;                   // of the DFPlayer Mini, 0..30


// ---- Hardware ----

// 0..180 degrees, 90 is the middle
void writeServo(uint8_t pin, float degrees) {
  float us = 544 + constrain(degrees, 0.0f, 180.0f) / 180 * (2400 - 544);   // pulse length
  ledcWrite(pin, us * 16384 / 20000);                                       // 14 bits for the 20 ms between pulses
}

// Commands of the DFPlayer Mini. Without one, nothing happens.
enum SoundCommand { SOUND_PLAY = 0x03, SOUND_VOLUME = 0x06, SOUND_REPEAT = 0x08, SOUND_STOP = 0x16 };

void sound(SoundCommand command, uint8_t value = 0) {   // value: track number or volume
  uint16_t checksum = -(0xFF + 6 + command + value);
  uint8_t frame[] = {0x7E, 0xFF, 6, command, 0, 0, value, uint8_t(checksum >> 8), uint8_t(checksum), 0xEF};
  Serial1.write(frame, sizeof(frame));
}


// ---- BBRemotes ----

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);           // off
  ledcAttach(STEER_SERVO_PIN, 50, 14);   // 50 Hz, 14 bits
  ledcAttach(DRIVE_SERVO_PIN, 50, 14);
  writeServo(STEER_SERVO_PIN, 90);
  writeServo(DRIVE_SERVO_PIN, 90);
  Serial1.begin(9600, SERIAL_8N1, SOUND_RX_PIN, SOUND_TX_PIN);

  // 1. The protocol and a receiver. Remotes show the name when pairing.
  protocol.setPairingPassword(DROID_PASSWORD);
  protocol.init("MouseDroid");
  protocol.setDroidType(DROID_TYPE_STEERED);
  protocol.setModelName("MSE6");         // the 3D model in Monaco Deck
  receiver = protocol.createReceiver();

  // 2. Inputs, and which axis of the remote moves them. Can be changed from the remote later.
  receiver->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
  receiver->addInput(INPUT_NAME_TURN_RATE, turnRate, {AXIS_JOY_H, INTERP_LIN_CENTERED_INV});   // inverted: stick right = turn right

  // 3. Actions. Remotes show them in a menu and can put them on a button.
  //    Sound1 to Sound14 play tracks 1 to 14, Siren repeats track 15 while held.
  ActionGroup& sounds = receiver->actions().group("Sounds");
  for(uint8_t track = 1; track <= 14; track++) {
    sounds.addTrigger("Sound" + std::to_string(track), [track]() {
      Serial.printf("Sound %d\n", track);
      sound(SOUND_PLAY, track);
    });
  }
  sounds.addHold("Siren", [](bool held) {
    Serial.println(held ? "Siren starts" : "Siren stops");
    if(held) sound(SOUND_REPEAT, 15);
    else sound(SOUND_STOP);
  });
  receiver->actions().group("Mouse").addToggle("Lights", [](bool on) { digitalWrite(LED_PIN, on ? LOW : HIGH); });

  // 4. Parameters a remote can read, change and save
  ParameterGroup& drive = protocol.parameters().group("Drive");
  drive.add("maxSpeed", maxSpeed).range(0, 90).step(1).help("Drive servo deflection at full speed, degrees");
  drive.add("maxSteer", maxSteer).range(0, 90).step(1).help("Steering servo deflection at full turn, degrees");
  protocol.parameters().group("Sound").add("volume", volume).range(0, 30).step(1);

  // 5. Keep pairing, mixes and parameters when the droid is switched off
  useNVSStorage(protocol);
  protocol.restore();

  // 6. Safety. The watchdog is required: without it the receiver doesn't work. speed and turnRate are already 0 here.
  protocol.setCommTimeoutWatchdog(0.25, [](Protocol*, float) { Serial.println("No remote: stopped"); });
  receiver->setEstopCallback([]() { Serial.println("E-STOP"); });
  receiver->setRemoteEstopReset(true);   // the remote may clear an E-stop: this droid is safe standing still
}

void loop() {
  protocol.step();                       // receives, and updates speed and turnRate

  writeServo(STEER_SERVO_PIN, 90 + STEER_DIRECTION * turnRate * maxSteer);
  writeServo(DRIVE_SERVO_PIN, 90 + SPEED_DIRECTION * speed * maxSpeed);

  static int sentVolume = -1;
  if(volume != sentVolume && millis() > 2000) {   // the DFPlayer needs up to 2 s to start
    sentVolume = volume;
    sound(SOUND_VOLUME, volume);
  }

  static unsigned long lastTelemetry = 0;
  if(millis() - lastTelemetry >= 100) {  // the droid's status for the remote's display
    lastTelemetry = millis();
    Telemetry telemetry;
    telemetry.batteryStatus = Telemetry::STATUS_NA;   // not measured
    telemetry.driveMode = Telemetry::DRIVE_VEL;
    protocol.sendTelemetry(telemetry);
  }

  delay(5);
}
