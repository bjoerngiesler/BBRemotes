/*
  SpektrumRC -- library to talk to a Spektrum satellite receiver over serial
 
  The Spektrum 2.4GHz satellite receiver is a small device that connects to
  a regular Spektrum receiver via three wires; these are 3.3V (leftmost, usually
  orange), GND (center, usually black) and serial data (rightmost, usually grey).
  The serial data is sent at 115200bps and contains data for all possible remote
  channels (6 for the DX6i, 7 for the DX7, 9 for the DX9).
 
  Example use for this library:

  ---------------------------------------------------------------
  #include <SpektrumRC.h>

  // Connect to Serial1, 2, 3 on an Arduino Mega
  // On non-Mega Arduinos, use Serial instead, but then USB
  // output doesn't work
  SpektrumRC spektrum(Serial1); 

  void setup() {
    Serial.begin(115200);  // console serial
    Serial1.begin(115200); // SpektrumRC's serial
  }

  void loop() {
    if(spektrum.read()) {
      for(int i=0; i<7; i++) {
        Serial.print("CH"); Serial.print(i, DEC); Serial.print(": ");
	Serial.print(spektrum.channel((SpektrumRC::ChannelIndex)i));
	Serial.print(" ");
      }
      Serial.println();
    }

    delay(10);
  }
  ---------------------------------------------------------------

  FAQ

  Q: This doesn't work! I'm not getting back any data!

  A: First, check your connections: The Spektrum's orange wire goes
  into 3V3, the black wire into GND, and the grey wire into the serial
  RX pin. Second, check that the serial port you're using is not in
  use by USB at the same time; that won't work. Third, you can define
  DEBUG_SPEKTRUM below; this will dump a lot of useful info onto the
  serial console.
  
  Q: I need my USB-to-Serial connection and don't have a Mega. Does
  this work with NewSoftSerial?

  A: I've tried and found that NewSoftSerial isn't reliable at
  115.200bps, so currently it does not. This might change with future
  versions of NewSoftSerial, so the library is written so that you can
  pass NewSoftSerial streams to it. Give it a shot and tell me your
  results!

  Q: Are there caveats / issues I should be aware of?

  A: Yes, there are.

  First, the Spektrum receiver sends one data packet every 22ms (DX6i)
  resp. 11ms (DX7, DX9). If you don't read these fast enough
  (i.e. call read() every 20ms resp. 10ms or so), the serial buffer
  will overflow eventually. You can experiment with the delay()
  statement in the above example code; on my Mega, it becomes glitchy
  at 16 or more.

  Second, read() tries to actively re-sync to the data stream if sync
  was lost. This involves some waiting for data, so if synchronized()
  returns false, read() might take a while to return.

  Third, there is no 100% reliable way to determine if sync was lost
  without having access to the time the bytes were received over the
  serial connection, and the Arduino doesn't offer this. The serial
  protocol does not define reliable sync points. There are a number of
  checks that can be performed, and the library tests all of them. I
  haven't had a single false sync while developing this so I'm pretty
  sure it works reliably. However, if the code should ever sync
  wrongly to the data stream, this would lead to completely broken
  channel values which might cause unpredictable behavior. Just
  sayin'. :-)

*/

#if !defined(SPEKTRUMRC_H)
#define SPEKTRUMRC_H

#include <WProgram.h>
#include <Stream.h>

// Remove comment slashes below for debugging info
// #define DEBUG_SPEKTRUM

class SpektrumRC {
public:
  SpektrumRC(Stream &ser);

  bool read();  
  bool connected() { return conn; }
  bool synchronized() { return sync; }
  int signalStrength() { return signal; }
  int warningFlags() { return warning; }
  
  typedef enum {
    CH_THRO = 0,
    CH_AILE = 1,
    CH_ELEV = 2,
    CH_RUDD = 3,
    CH_GEAR = 4,
    CH_FLAP = 5,
    CH_AUX2 = 6
  } ChannelIndex;
 
  int16_t channel(ChannelIndex index) { return chan[index]; }
  
private:
  int16_t chan[10];

  Stream &ser;
  bool sync, conn;
  int signal, warning;
  unsigned long lastdatamillis;
};

#endif // SPEKTRUMRC_H
