#if !defined(BBRBLEPROTOCOL_H)
#define BBRBLEPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include <BLEDevice.h>
#include <BLEUtils.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>

#include "BBRProtocol.h"

namespace bb {
namespace rmt {

//! Bluetooth Low Energy Protocol superclass for commercial BLE receivers
class BLEProtocol: public Protocol, public BLEAdvertisedDeviceCallbacks, public BLEClientCallbacks {
public:
    BLEProtocol();

    virtual ProtocolType protocolType() override { return INVALID_PROTOCOL; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    // BLE callbacks
    virtual bool discoverNodes(float timeout = 5) override;
    virtual void onResult(BLEAdvertisedDevice advertisedDevice) override;

    virtual bool isAcceptableForDiscovery(BLEAdvertisedDevice advertisedDevice) = 0;

    BLEClient* getClient() { return pClient_; }

    virtual bool requiresConnection() override { return true; }
    virtual bool isConnected() override { bb::rmt::printf("Connected: %d\n", connected_); return connected_; }

    virtual bool connect() override;

    // BLEClientCallbacks methods
    void onConnect(BLEClient *pClient) override;
    void onDisconnect(BLEClient *pClient) override;

protected:
    virtual bool connect(const NodeAddr& addr) override = 0;

    BLEScan* pBLEScan_;
    BLEAdvertisedDevice* myDevice_;
    BLERemoteCharacteristic* pRemoteCharacteristic_;

    BLEClient* pClient_;

    bool connected_;
    bool initialized_;
};

};
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRBLEPROTOCOL_H