# MouseDroid

A complete small droid in one Arduino sketch: steering servo and motor controller (ESC), driven over ESP-NOW from a Monaco Remote or Monaco Deck. It has drive inputs, actions, parameters you can change from the remote, an E-stop, and sound from a DFPlayer Mini (optional).

## With the Arduino IDE

1. **Board:** in the Boards Manager, install "esp32" by Espressif Systems, version 3 or newer. Select "XIAO_ESP32S3" (or your ESP32 board, and change the pins at the top of the sketch).
2. **Libraries:** install "NimBLE-Arduino" (version 2.3 or newer) and "DFRobotDFPlayerMini" in the Library Manager. Download BBRemotes from GitHub (Code > Download ZIP) and add it with Sketch > Include Library > Add .ZIP Library...
3. **Sketch:** open File > Examples > BBRemotes > MouseDroid and save it in your sketchbook.
4. **Password:** enter one in `DROID_PASSWORD`. The sketch doesn't compile without. Remotes need the same password to pair (see [doc/Security.md](../../doc/Security.md)). Don't publish the sketch with your password in it.
5. **First test with the wheels off the ground.** Upload, pair the remote with "MouseDroid", then move the stick. If it steers or drives the wrong way, invert that axis in the remote's input mix.

## Actions

There is one of each kind.

| Action | Kind | What it does |
|---|---|---|
| Sound1 to Sound14 | Trigger | Play tracks 1 to 14, once per press |
| Lights | Toggle | Switches the LED on the board on and off (XIAO ESP32-S3; other boards: change `LED_PIN`) |
| Siren | Hold | Repeats track 15 while you hold the button. It also stops when the link is lost or on an E-stop |

On the Monaco Remotes they are in the Actions... menu, and you can put them on a button there.

## Sound

Connect RX of the DFPlayer Mini to D0, TX to D1, and 5 V and GND. If it hums, put a 1 kOhm resistor in the line to RX. The speaker goes to SPK_1 and SPK_2. The sketch plays tracks by number, which is the order in which the files were copied to the SD card. The remote can change the volume (Sound > volume). Without a DFPlayer Mini the droid works the same, only silent.

## Good to know

- The droid only follows the stick after it was centered once: after the start, after a lost link and after an E-stop.
- `loop()` must run often. Don't use long `delay()`s in it, or packets arrive late.
- `setRemoteEstopReset(true)` lets the remote clear an E-stop. Leave it out if your droid could be dangerous when it starts moving again. Then only a restart clears the E-stop. See [doc/Safety.md](../../doc/Safety.md).
