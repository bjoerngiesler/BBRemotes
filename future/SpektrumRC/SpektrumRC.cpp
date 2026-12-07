#include "SpektrumRC.h"
#include <Stream.h>

SpektrumRC::SpektrumRC(Stream &serial): ser(serial) {
  sync = false; // not synchronized
  conn = false; // not connected
}

bool SpektrumRC::read() {
  // not connected? see if there is serial data; if there isn't, return immediately
  if(!conn) {
    if(!ser.available()) return false;
    conn = true;
#if defined(DEBUG_SPEKTRUM)
    Serial.println("Connected");
#endif
  }

  // the protocol is: 
  //   DELAY = 11ms (DX7/9), 22ms (DX6i)
  //   16 bytes, DELAY, 16 bytes, DELAY, etc.
  // byte 0 must be 00xx00xx, byte 1 must be 00000001

  const int MINDELAY=7, MAXDELAY=30;
  const int MAXPKGBYTES = 256;

  if(!sync) {
    ser.flush(); // make sure we get bytes as soon as they arrive
    
    int bytedelay, pkgbytes;

    pkgbytes = 0;
    
    // read a maximum of 20 bytes waiting for a gap of 7ms or more
    while(pkgbytes < MAXPKGBYTES && !sync) {
      
      // wait for a byte; maximum of 20ms
      bytedelay = 0;
      while(bytedelay < MAXDELAY && !ser.available()) {
        bytedelay++;
        delay(1);
      }
      
      if(bytedelay >= MAXDELAY) {
        // waited too long for something to arrive? 
        // this means the connection died / the transmitter got shut off
#if defined(DEBUG_SPEKTRUM)
        Serial.println("Timeout waiting for data");
#endif
        conn = false; // go to sleep until something arrives again
        return false;
      } else if(bytedelay < MINDELAY) {
        // delay too short? must be an intra-packet byte
        pkgbytes++;
        continue;
      } else {
        // delay 
#if defined(DEBUG_SPEKTRUM)
        Serial.print("Byte delay: "); Serial.print(bytedelay, DEC); Serial.println(" -- SYNC");
#endif
        sync = true;
      }
    }
    
    if(!sync) {
#if defined(DEBUG_SPEKTRUM)
      Serial.print("Timeout: Read "); Serial.print(pkgbytes, DEC); Serial.println(" waiting for delay");
#endif
      return false;
    }
  }
  
  // synced, but nothing available? This can happen if read()
  // is called too often
  if(!ser.available()) {

    unsigned long t = millis();
    
    // timer wrapped (happens every 50 days after Arduino turned on) 
    // or time delay larger than max?    
    if(t < lastdatamillis || (t - lastdatamillis) > MAXDELAY) {
#if defined(DEBUG_SPEKTRUM)
      Serial.println("Connection lost");
#endif
      conn = false;
    }
    return false;
  } 

  lastdatamillis = millis();
  // read data. if we're synced, this must come in bursts; there should
  // never be more than (10/115200)s = 90us delay between bytes.
  char data[16]; int pos = 0;
  while(pos < sizeof(data)) {
    if(!ser.available()) delay(1);
    if(!ser.available()) {
#if defined(DEBUG_SPEKTRUM)
      Serial.print("LOST SYNC at pos ");
      Serial.print(pos, DEC);
      Serial.println(" due to timeout");
#endif
      sync = false;
      return false;
    }
    data[pos++] = ser.read();
  }
  
  // sanity check
  // the first byte is a status byte: 0 0 W1 W0 0 0 S1 S0; therefore b & 0x33 must be 0
  // the second byte must be 00000001
  if((data[0] & 0xcc) != 0 || 
     data[1] != 1) {
    Serial.print("LOST SYNC due to wrong sync bytes: ");
    Serial.print(data[0], HEX); Serial.print(" ");
    Serial.println(data[1], HEX);
    sync = false;
    return false;
  }
  
  // the first byte is a status byte
  // 0 0 W1 W0 0 0 S1 S0
  signal = (data[0] & 0x03);
  warning = (data[0] & 0x30) >> 4;
    
  for(int i=0; i<10; i++) chan[i] = 0;
  
  for(int i=0; i<7; i++) {
    // each 16-bit word is constructed as follows:
    // F1 F2 C3 C2 C1 C0 D9 D8   D7 D6 D5 D4 D3 D2 D1 D0
    // where C3-C0 is the channel number, D9-D0 the channel data
    // F1 is a flag for the DX9 meaning 2nd frame
    // F2 is a flag indicating an unused channel    
    
    uint8_t b0 = data[2*i+2], b1 = data[2*i+3];
    if(b0 & 0x40) continue;
    
    int chno = (b0 & 0x3c) >> 2;

    if(chno > 9) {
#if defined(DEBUG_SPEKTRUM)
      Serial.print("ERROR: Invalid channel index "); Serial.print(chno, DEC);
      Serial.println(" -- SYNC LOST");
#endif
      sync = false;
      return false;
    }
    
    chan[chno] = b0 & 0x3;
    chan[chno] = (chan[chno] << 8) | b1;

#if defined(DEBUG_SPEKTRUM)
    Serial.print(" #"); Serial.print(chno, DEC); Serial.print(": "); 
    Serial.print(chan[chno], DEC);
#endif
  }
#if defined(DEBUG_SPEKTRUM)
  Serial.println();
#endif

  ser.flush();
  return true;
}





