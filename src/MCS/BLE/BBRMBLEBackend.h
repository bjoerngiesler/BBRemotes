#if !defined(BBRMBLEBACKEND_H)
#define BBRMBLEBACKEND_H

#include "BBRConfig.h"
#if BBR_HAS_MONACO_BLE

#include "../../BBRTypes.h"
#include <functional>
#include <string>
#include <vector>

namespace bb {
namespace rmt {

/**
 * What MBLEProtocol needs from a platform's Bluetooth LE stack (NimBLE on the ESP32, CoreBluetooth on macOS,
 * BlueZ on Linux). The backend runs the GATT side of a Monaco link -- the Monaco service, advertising,
 * scanning, connecting, the ID handshake -- and reports links by connection number; everything Monaco
 * (pairing, which node to reconnect, packets) is MBLEProtocol's.
 *
 * GATT: one primary service MBLE_SERVICE_UUID with
 *  - RX (write, write without response): peers write Monaco packets here,
 *  - TX (notify): packets to a peer that connected to us,
 *  - ID (read, write): reading gives this node's Monaco ID (6 bytes); a central writes its own ID here.
 * A central, after connecting: reads the peer's ID, writes its own ID, subscribes to TX. A link is ready
 * (LINK_READY) when both sides know each other's ID: on the central after subscribing, on the peripheral
 * when the central has written its ID and subscribed.
 *
 * Advertising: one 128-bit service UUID that carries the node's ID, roles and builder ID (see
 * MBLEProtocol::idUUID()), plus the node name; macOS can't advertise anything else.
 */
static constexpr const char* MBLE_SERVICE_UUID = "6d6f6e61-636f-0001-8b8b-5242424d5254";
static constexpr const char* MBLE_RX_UUID      = "6d6f6e61-636f-0002-8b8b-5242424d5254";
static constexpr const char* MBLE_TX_UUID      = "6d6f6e61-636f-0003-8b8b-5242424d5254";
static constexpr const char* MBLE_ID_UUID      = "6d6f6e61-636f-0004-8b8b-5242424d5254";
static constexpr const char* MBLE_ADV_PREFIX   = "6d6f6e61-636f-0005-";   // + "RRBB-" + 12 hex digits of the ID

struct MBLEEvent {
    enum Type {
        SCAN_RESULT,     // ref, name, uuids: an advertisement
        LINK_READY,      // conn, peerId, weConnected
        LINK_DOWN,       // conn
        DATA,            // conn, data
        CONNECT_FAILED   // ref
    } type;
    int conn = -1;
    std::string ref;                // how to connect to the device (backend specific: address, UUID, path)
    std::string name;
    std::vector<std::string> uuids; // advertised 128-bit service UUIDs, lower case
    NodeAddr peerId = {};
    bool weConnected = false;
    std::vector<uint8_t> data;
};

class MBLEBackend {
public:
    typedef std::function<void(const MBLEEvent&)> EventFn;   // may be called from any thread

    virtual ~MBLEBackend() {}
    //! Starts the stack and the GATT server. `ownId` zero: the backend picks one (ESP32: its BLE address).
    virtual bool begin(const std::string& name, const NodeAddr& ownId, EventFn fn) = 0;
    virtual void end() = 0;
    virtual NodeAddr ownId() = 0;
    //! Called from MBLEProtocol::step() (the application's task): for work that can't run in stack callbacks.
    virtual void poll() {}
    //! Advertise (connectable) with this service UUID and name; replaces what was advertised before.
    virtual bool advertise(const std::string& uuid, const std::string& name) = 0;
    //! Scan for advertisements (SCAN_RESULT). `aggressive`: full duty cycle (discovery), else a light one.
    virtual bool scan(bool on, bool aggressive) = 0;
    //! Connect to a device from a SCAN_RESULT (or refForId()). Later LINK_READY or CONNECT_FAILED.
    virtual bool connect(const std::string& ref) = 0;
    virtual void disconnect(int conn) = 0;
    virtual bool send(int conn, const void* data, size_t len) = 0;
    virtual bool setTxPower(int dbm) { return false; }
    //! A ref to try for a node whose advertisement we haven't seen (ESP32: its ID is its public address).
    virtual std::string refForId(const NodeAddr& id) { return ""; }
};

//! The backend of this platform, or nullptr if it has none.
MBLEBackend* createPlatformMBLEBackend();

}; // rmt
}; // bb

#endif // BBR_HAS_MONACO_BLE
#endif // BBRMBLEBACKEND_H
