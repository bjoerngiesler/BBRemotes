#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRBLEProtocol.h"

using namespace bb;
using namespace bb::rmt;

BLEProtocol::BLEProtocol() {
    central_ = nullptr;
    initialized_ = false;
}

BLEProtocol::~BLEProtocol() {
    if(initialized_) deinit();
    delete central_;
}

bool BLEProtocol::init(const std::string& nodeName) {
    if(initialized_) {
        // Not an error: e.g. ProtocolFactory::loadProtocol() on a protocol that is already in use.
        bb::rmt::printf("Already initialized\n");
        return true;
    }

    bb::rmt::printf("Initializing BLE device\n");
    if(central_ == nullptr) central_ = createBLECentral();
    if(central_ == nullptr) {
        bb::rmt::printf("No Bluetooth LE central on this platform\n");
        return false;
    }
    central_->progress = progressCB_;
    if(!central_->begin(nodeName)) return false;
    nodeName_ = nodeName;
    initialized_ = true;
    return true;
}

void BLEProtocol::deinit() {
    if(!initialized_) {
        printf("Not initialized\n");
        return;
    }
    if(central_ != nullptr) central_->end();
    initialized_ = false;
}

bool BLEProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
    discoveredNodes_.clear();
    if(!initialized_) {
        Serial.printf("BLE protocol not initialized -- cannot discover\n");
        return false;
    }
    std::vector<BLECentral::Device> found;
    if(!central_->scan(timeout, found)) return false;
    for(auto& d: found) {
        if(!isAcceptableForDiscovery(d.name)) continue;
        Serial.printf("Found node %s \"%s\" (%s address)\n", d.addr.toString().c_str(), d.name.c_str(), d.randomAddress ? "random" : "public");
        NodeDescription descr = {};
        descr.addr = d.addr;
        descr.name = d.name;
        descr.isReceiver = true;
        descr.isConfigurator = false;
        descr.isTransmitter = false;
        descr.protoSpecific = d.randomAddress ? 1 : 0;   // the NimBLE address type (BLE_ADDR_RANDOM = 1), as stored before
        discoveredNodes_.push_back(descr);
        uint8_t type = DROID_TYPE_UNKNOWN;
        std::string modelName;
        if(retrieveModel(descr, type, modelName)) discoveredTypes_[descr.addr] = type;   // known from the name, without connecting
    }
    return true;
}

void BLEProtocol::setConnectionProgressCallback(std::function<void(const std::string&)> cb) {
    progressCB_ = cb;
    if(central_ != nullptr) central_->progress = cb;
}

void BLEProtocol::progress(const std::string& what) {
    Serial.printf("%s\n", what.c_str());
    if(progressCB_) progressCB_(what);
}

bool BLEProtocol::connectDevice(const NodeAddr& addr) {
    if(!initialized_) return false;
    bool random = true;   // what the commercial droids use
    for(auto& n: pairedNodes_) if(n.addr == addr) random = n.protoSpecific != 0;
    for(auto& n: discoveredNodes_) if(n.addr == addr) random = n.protoSpecific != 0;
    std::string name;
    for(auto& n: pairedNodes_) if(n.addr == addr) name = std::string(n.name);
    for(auto& n: discoveredNodes_) if(n.addr == addr) name = std::string(n.name);
    progress("Connecting to " + (name.empty() ? addr.toString() : name) + "...");
    if(!central_->connect(addr, random)) {
        Serial.printf("Connecting failed\n");
        return false;
    }
    Serial.printf(" - Connected\n");
    return true;
}

bool BLEProtocol::connect() {
    if(pairedNodes_.size() == 0) {
        Serial.printf("No paired receivers -- cannot connect!\n");
        return false;
    }
    return connect(pairedNodes_[0].addr);
}

#endif // BBR_HAS_COMMERCIAL_BLE
