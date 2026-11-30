// No Bluetooth LE backend on this platform (yet): MBLEProtocol::init() reports that and fails.
// Linux will get a BlueZ backend here.
#include "BBRConfig.h"
#include "MCS/BLE/BBRMBLEBackend.h"

bb::rmt::MBLEBackend* bb::rmt::createPlatformMBLEBackend() {
    return nullptr;
}
