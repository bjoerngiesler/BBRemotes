# BBRemotes
The Bavarian Droid Builders' Remote Control Library

## Overview

While there isn't a lot of documentation here, please see [this presentation]( https://github.com/bjoerngiesler/BBRemotes/blob/main/Documentation/20251201%20Monaco%20Control%20System.pdf).		

For an API reference, see [here](https://codedocs.xyz/bjoerngiesler/BBRemotes/index.html).

## Apps

- `apps/MonacoDeck` -- **Monaco Deck**: drive droids from a PC or handheld (Steam Deck, ROG Ally) with a gamepad. `make`; see its README.
- `apps/MonacoRemotes` -- **Monaco Remotes**: the firmware of the Monaco remotes (Seeed XIAO ESP32-S3). `pio run -e remote`; needs the BBDroids checkout next to this one (`../Code/Arduino/LibBB`, `RemoteDisplay`).
- `apps/Simulator` -- a simulated D-O that Monaco Deck (or a remote) can pair with and drive.
- `apps/models` -- droid models (URDF) for Monaco Deck and the Simulator.
