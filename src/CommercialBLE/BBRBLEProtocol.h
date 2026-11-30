#if !defined(BBRBLEPROTOCOL_H)
#define BBRBLEPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <NimBLEDevice.h>

#include "BBRProtocol.h"

namespace bb {
namespace rmt {

//! Bluetooth Low Energy Protocol superclass for commercial BLE receivers. Uses NimBLE-Arduino (less flash and RAM
//! than the Bluedroid-based ESP32 BLE library, more simultaneous connections). Only one BLE stack can run at a
//! time, so everything in BBRemotes that uses BLE goes through NimBLE.
class BLEProtocol: public Protocol, public NimBLEScanCallbacks, public NimBLEClientCallbacks {
public:
    BLEProtocol();

    virtual ProtocolType protocolType() override { return INVALID_PROTOCOL; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    // BLE callbacks
    virtual bool discoverNodes(float timeout = 5) override;
    virtual void onResult(const NimBLEAdvertisedDevice* advertisedDevice) override;

    virtual bool isAcceptableForDiscovery(const NimBLEAdvertisedDevice* advertisedDevice) = 0;

    NimBLEClient* getClient() { return pClient_; }

    virtual bool requiresConnection() override { return true; }
    virtual bool isConnected() override { return connected_; }

    virtual bool connect() override;

    // BLEClientCallbacks methods
    void onConnect(NimBLEClient *pClient) override;
    void onDisconnect(NimBLEClient *pClient, int reason) override;

protected:
    virtual bool connect(const NodeAddr& addr) override = 0;
    //! The node's BLE address, with the address type (public / random) remembered from discovery.
    NimBLEAddress bleAddress(const NodeAddr& addr);
    //! Creates the client on first use.
    NimBLEClient* client();

    NimBLEScan* pBLEScan_;
    const NimBLEAdvertisedDevice* myDevice_;
    NimBLERemoteCharacteristic* pRemoteCharacteristic_;

    NimBLEClient* pClient_;

    bool connected_;
    bool initialized_;
};

};
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRBLEPROTOCOL_H