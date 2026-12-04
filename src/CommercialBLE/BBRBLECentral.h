#if !defined(BBRBLECENTRAL_H)
#define BBRBLECENTRAL_H

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "../BBRTypes.h"
#include <functional>
#include <string>
#include <vector>

namespace bb {
namespace rmt {

/**
 * A Bluetooth LE central (GATT client) with one connection: what the commercial droid protocols (Droid Depot,
 * Sphero) need -- scan by name, connect, find a characteristic, write to it. One per protocol; blocking calls,
 * all from one thread. Implementations: NimBLE on the ESP32 (BBRBLECentralNimBLE.cpp), BlueZ on Linux hosts
 * (host/ble_bluez.cpp).
 */
class BLECentral {
public:
    struct Device {
        NodeAddr addr;               // most significant byte first, as NodeAddr keeps MAC addresses
        bool randomAddress = true;   // the address type (the commercial droids use random addresses)
        std::string name;            // advertised name
    };

    virtual ~BLECentral() {}
    //! Starts the platform's Bluetooth stack (if not running yet). `ownName`: our name, where the stack wants one.
    virtual bool begin(const std::string& ownName) = 0;
    virtual void end() = 0;
    //! Scans for `seconds` (blocking); every device seen once, with its name.
    virtual bool scan(float seconds, std::vector<Device>& found) = 0;
    //! Connects (blocking) and discovers the peer's services. Drops a previous connection.
    virtual bool connect(const NodeAddr& addr, bool randomAddress) = 0;
    virtual void disconnect() = 0;
    virtual bool isConnected() = 0;
    //! A characteristic of the connected peer, by service and characteristic UUID (128 bit, any case): a handle
    //! for write(), or -1 if there is none. Handles are valid until the next connect() or disconnect().
    virtual int characteristic(const char* serviceUUID, const char* charUUID) = 0;
    //! If set: told what a long call (connect) is doing, for a status line
    std::function<void(const std::string&)> progress;
    void report(const std::string& what) { if(progress) progress(what); }

    //! Writes to a characteristic: without response if the characteristic allows it, unless `withResponse`
    //! (some droids ignore set-up writes without response).
    virtual bool write(int chr, const uint8_t* data, size_t len, bool withResponse = false) = 0;
    //! Subscribes to a characteristic's notifications; receive() then hands them out.
    virtual bool subscribe(int chr) { return false; }
    //! The next notification received on a subscribed characteristic, if any (doesn't block). A droid may split
    //! its answers over several notifications, or put several in one.
    virtual bool receive(int chr, std::vector<uint8_t>& data) { return false; }
};

//! This platform's central, or nullptr if it has none.
BLECentral* createBLECentral();

}; // rmt
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRBLECENTRAL_H
