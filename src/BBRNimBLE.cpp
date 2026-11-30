#include "BBRNimBLE.h"
#if BBR_HAS_BLE

#include <NimBLEDevice.h>

static int users = 0;

bool bb::rmt::nimble::acquire(const std::string& deviceName) {
    if(users == 0 && !NimBLEDevice::isInitialized()) {
        if(!NimBLEDevice::init(deviceName)) return false;
    }
    users++;
    return true;
}

void bb::rmt::nimble::release() {
    if(users == 0) return;
    users--;
    if(users == 0) NimBLEDevice::deinit(true);
}

#endif // BBR_HAS_BLE
