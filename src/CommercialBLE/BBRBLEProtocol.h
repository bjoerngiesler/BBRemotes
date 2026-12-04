#if !defined(BBRBLEPROTOCOL_H)
#define BBRBLEPROTOCOL_H

#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRProtocol.h"
#include "BBRBLECentral.h"

namespace bb {
namespace rmt {

//! Bluetooth Low Energy Protocol superclass for commercial BLE receivers (Droid Depot, Sphero), on a BLECentral:
//! NimBLE on the ESP32, BlueZ on Linux hosts.
class BLEProtocol: public Protocol {
public:
    BLEProtocol();
    virtual ~BLEProtocol();

    virtual ProtocolType protocolType() override { return INVALID_PROTOCOL; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    virtual bool discoverNodes(float timeout = 5) override;
    //! Whether a device found in a scan is one of this protocol's droids, by its advertised name.
    virtual bool isAcceptableForDiscovery(const std::string& name) = 0;

    virtual bool requiresConnection() override { return true; }
    virtual bool isConnected() override { return central_ != nullptr && central_->isConnected(); }

    virtual bool connect() override;

    //! Told what connecting is doing ("Searching for the droid...", "Unlocking..."), for a status line. Called
    //! from the thread that connects.
    void setProgressCallback(std::function<void(const std::string&)> cb);

protected:
    //! Logs a connection step and tells the progress callback
    void progress(const std::string& what);
    std::function<void(const std::string&)> progressCB_;

    virtual bool connect(const NodeAddr& addr) override = 0;
    //! Connects to the node at the BLE level, with the address type remembered from discovery or pairing.
    bool connectDevice(const NodeAddr& addr);

    BLECentral* central_;
    bool initialized_;
};

};
}; // bb

#endif // BBR_HAS_COMMERCIAL_BLE
#endif // BBRBLEPROTOCOL_H
