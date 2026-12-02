// No Bluetooth LE backend on this platform (yet): MBLEProtocol::init() reports that and fails.
// Linux will get a BlueZ backend here.
#include "BBRConfig.h"
#include "MCS/BLE/BBRMBLEBackend.h"

bb::rmt::MBLEBackend* bb::rmt::createPlatformMBLEBackend() {
    return nullptr;
}

// No BLE central either: the commercial droid protocols (Droid Depot, Sphero) report that in init() and fail.
#include "CommercialBLE/BBRBLECentral.h"
bb::rmt::BLECentral* bb::rmt::createBLECentral() {
    return nullptr;
}
