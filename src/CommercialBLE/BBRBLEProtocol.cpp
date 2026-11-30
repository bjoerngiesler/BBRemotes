#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include "BBRBLEProtocol.h"
#include "../BBRNimBLE.h"

using namespace bb;
using namespace bb::rmt;

BLEProtocol::BLEProtocol() {
    pBLEScan_ = nullptr;
    myDevice_ = nullptr;
    pRemoteCharacteristic_ = nullptr;
    pClient_ = nullptr;
    connected_ = false;
    initialized_ = false;
}

bool BLEProtocol::init(const std::string& nodeName) {
    if(initialized_) {
        // Not an error: e.g. ProtocolFactory::loadProtocol() on a protocol that is already in use.
        bb::rmt::printf("Already initialized\n");
        return true;
    }

    bb::rmt::printf("Initializing BLE device\n");
    if(!nimble::acquire(nodeName)) return false;
    nodeName_ = nodeName;
    initialized_ = true;
    return true;
}

void BLEProtocol::deinit() {
	if(!initialized_) {
		printf("Not initialized\n");
		return;
	}

    pClient_ = nullptr;
    myDevice_ = nullptr;
    pBLEScan_ = nullptr;
    connected_ = false;
    nimble::release();

	initialized_ = false;
}


bool BLEProtocol::discoverNodes(float timeout) {
    discoveredNodes_.clear();
    if(pBLEScan_ == nullptr) pBLEScan_ = NimBLEDevice::getScan();
    pBLEScan_->setScanCallbacks(this);
    pBLEScan_->setActiveScan(true); //active scan uses more power, but get results faster
    pBLEScan_->setInterval(100);
    pBLEScan_->setWindow(99);  // less or equal setInterval value
    pBLEScan_->getResults(uint32_t(timeout * 1000), false); // blocks for the scan; results arrive in onResult()
    pBLEScan_->clearResults();
    return true;
}

void BLEProtocol::onResult(const NimBLEAdvertisedDevice* advertisedDevice) {
    if(isAcceptableForDiscovery(advertisedDevice)) {
        const NimBLEAddress& a = advertisedDevice->getAddress();
        Serial.printf("Found node %s\n", advertisedDevice->toString().c_str());
        Serial.printf("Address type 0x%x\n", a.getType());

        // NimBLE keeps the address least significant byte first; NodeAddr (like ESP-NOW MACs) most significant first
        uint8_t mac[6];
        for(int i=0; i<6; i++) mac[i] = a.getVal()[5-i];
        NodeDescription descr = {};
        descr.addr.fromMACAddress(mac);
        descr.name = advertisedDevice->getName();
        descr.isReceiver = true;
        descr.isConfigurator = false;
        descr.isTransmitter = false;
        descr.protoSpecific = a.getType();
        discoveredNodes_.push_back(descr);
    }
}

NimBLEAddress BLEProtocol::bleAddress(const NodeAddr& addr) {
    uint8_t type = BLE_ADDR_RANDOM; // what the commercial droids use; was hard-coded before
    for(auto& n: pairedNodes_) if(n.addr == addr) type = n.protoSpecific;
    for(auto& n: discoveredNodes_) if(n.addr == addr) type = n.protoSpecific;
    return NimBLEAddress(addr.toString(), type);
}

NimBLEClient* BLEProtocol::client() {
    if(pClient_ == nullptr) {
        pClient_ = NimBLEDevice::createClient();
        if(pClient_ != nullptr) pClient_->setClientCallbacks(this, false);
    }
    return pClient_;
}

bool BLEProtocol::connect() {
    if(pairedNodes_.size() == 0) {
        Serial.printf("No paired receivers -- cannot connect!\n");
        return false;
    }
    return connect(pairedNodes_[0].addr);
}


void BLEProtocol::onConnect(NimBLEClient *pClient) {
    Serial.printf("Connected\n");
    connected_ = true;
}

void BLEProtocol::onDisconnect(NimBLEClient *pClient, int reason) {
    Serial.printf("Disconnected (reason %d)\n", reason);
    connected_ = false;
}

#endif // BBR_HAS_BLE