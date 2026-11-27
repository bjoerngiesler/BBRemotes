#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include "BBRBLEProtocol.h"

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
    BLEDevice::init(nodeName.c_str());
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
    BLEDevice::deinit();

	initialized_ = false;
}


bool BLEProtocol::discoverNodes(float timeout) {
    discoveredNodes_.clear();
    if(pBLEScan_ == nullptr) pBLEScan_ = BLEDevice::getScan(); //create new scan
    pBLEScan_->setAdvertisedDeviceCallbacks(this);
    pBLEScan_->setActiveScan(true); //active scan uses more power, but get results faster
    pBLEScan_->setInterval(100);
    pBLEScan_->setWindow(99);  // less or equal setInterval value
    pBLEScan_->start(timeout, false);
    return true;
}

void BLEProtocol::onResult(BLEAdvertisedDevice advertisedDevice) {
//      Serial.printf("Found device with name \"%s\"\n", advertisedDevice.getName().c_str());
//      if(advertisedDevice.haveServiceUUID() && advertisedDevice.isAdvertisingService(SERVICE_UUID)) {
    if(isAcceptableForDiscovery(advertisedDevice)) {
        esp_bd_addr_t* addr = (esp_bd_addr_t*)advertisedDevice.getAddress().getNative();
        Serial.printf("Found node %s\n", advertisedDevice.toString().c_str());
        Serial.printf("Address type 0x%x\n", advertisedDevice.getAddressType());

        NodeDescription descr = {};
        descr.addr.fromMACAddress(*addr);
        descr.name = advertisedDevice.getName();
        descr.isReceiver = true;
        descr.isConfigurator = false;
        descr.isTransmitter = false;
        discoveredNodes_.push_back(descr);
    }
}

bool BLEProtocol::connect() {
    if(pairedNodes_.size() == 0) {
        Serial.printf("No paired receivers -- cannot connect!\n");
        return false;
    }
    return connect(pairedNodes_[0].addr);
}


void BLEProtocol::onConnect(BLEClient *pClient) {
    Serial.printf("Connected\n");
    connected_ = true;
}

void BLEProtocol::onDisconnect(BLEClient *pClient) {
    Serial.printf("Disconnected\n");
    connected_ = false;
}

#endif // BBR_HAS_BLE