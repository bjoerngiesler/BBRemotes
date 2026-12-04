// BLECentral on the ESP32: NimBLE (shared with Monaco over BLE through nimble::acquire()/release()).
#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE && BBR_HAS_BLE

#include "BBRBLECentral.h"
#include "../BBRNimBLE.h"
#include <NimBLEDevice.h>
#include <deque>
#include <map>
#include <mutex>

using namespace bb;
using namespace bb::rmt;

namespace {

class NimBLECentral: public BLECentral, public NimBLEScanCallbacks, public NimBLEClientCallbacks {
public:
    ~NimBLECentral() { end(); }

    bool begin(const std::string& ownName) override {
        if(started_) return true;
        if(!nimble::acquire(ownName)) {
            Serial.printf("BLE: NimBLE init failed\n");
            return false;
        }
        started_ = true;
        return true;
    }

    void end() override {
        if(client_ != nullptr) {
            if(client_->isConnected()) client_->disconnect();
            NimBLEDevice::deleteClient(client_);
            client_ = nullptr;
        }
        chars_.clear();
        if(started_) nimble::release();
        started_ = false;
    }

    bool scan(float seconds, std::vector<Device>& found) override {
        if(!started_) return false;
        found.clear();
        found_ = &found;
        NimBLEScan* s = NimBLEDevice::getScan();
        s->setScanCallbacks(this);
        s->setActiveScan(true);   // active scan uses more power, but gets results (and names) faster
        s->setInterval(100);
        s->setWindow(99);         // less or equal setInterval value
        // Not getResults(): that returns at once when the scan cannot start, and says so only in NimBLE's log.
        // Results arrive in onResult().
        if(!s->start(uint32_t(seconds * 1000), false, true)) {
            Serial.printf("BLE: scan could not start (connection in progress or host not synced)\n");
            found_ = nullptr;
            return false;
        }
        unsigned long start = millis();
        while(s->isScanning() && millis() - start < (unsigned long)(seconds * 1000) + 1000) delay(10);
        if(s->isScanning()) s->stop();
        s->clearResults();
        found_ = nullptr;
        Serial.printf("BLE: scanned %.1f s, %d devices seen\n", (millis() - start) / 1000.0f, int(found.size()));
        return true;
    }

    void onResult(const NimBLEAdvertisedDevice* dev) override {
        if(found_ == nullptr) return;
        const NimBLEAddress& a = dev->getAddress();
        // NimBLE keeps the address least significant byte first; NodeAddr (like ESP-NOW MACs) most significant first
        uint8_t mac[6];
        for(int i = 0; i < 6; i++) mac[i] = a.getVal()[5 - i];
        Device d;
        d.addr.fromMACAddress(mac);
        d.randomAddress = a.getType() != BLE_ADDR_PUBLIC;
        d.name = dev->getName();
        for(auto& f: *found_) if(f.addr == d.addr) { if(f.name.empty()) f.name = d.name; return; }
        found_->push_back(d);
    }

    bool connect(const NodeAddr& addr, bool randomAddress) override {
        if(!started_) return false;
        if(client_ == nullptr) {
            client_ = NimBLEDevice::createClient();
            if(client_ == nullptr) return false;
            client_->setClientCallbacks(this, false);
        }
        chars_.clear();
        { std::lock_guard<std::mutex> l(rxMutex_); rx_.clear(); }
        if(client_->isConnected()) client_->disconnect();
        report("Connecting over Bluetooth...");
        // NimBLE negotiates the MTU by itself. Writes longer than MTU-3 become long writes with response.
        if(!client_->connect(NimBLEAddress(addr.toString(), randomAddress ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC))) return false;
        Serial.printf("BLE: MTU %d\n", client_->getMTU());
        return true;
    }

    void disconnect() override {
        chars_.clear();
        { std::lock_guard<std::mutex> l(rxMutex_); rx_.clear(); }
        if(client_ != nullptr && client_->isConnected()) client_->disconnect();
    }

    bool isConnected() override { return client_ != nullptr && client_->isConnected(); }

    int characteristic(const char* serviceUUID, const char* charUUID) override {
        if(!isConnected()) return -1;
        NimBLERemoteService* s = client_->getService(NimBLEUUID(serviceUUID));
        if(s == nullptr) return -1;
        NimBLERemoteCharacteristic* c = s->getCharacteristic(NimBLEUUID(charUUID));
        if(c == nullptr) return -1;
        chars_.push_back(c);
        return int(chars_.size()) - 1;
    }

    bool write(int chr, const uint8_t* data, size_t len, bool withResponse) override {
        if(chr < 0 || chr >= int(chars_.size()) || !isConnected()) return false;
        return chars_[chr]->writeValue(data, len, withResponse);
    }

    bool subscribe(int chr) override {
        if(chr < 0 || chr >= int(chars_.size()) || !isConnected()) return false;
        NimBLERemoteCharacteristic* c = chars_[chr];
        // the callback runs in the NimBLE host task: queue, receive() takes them out in the caller's
        return c->subscribe(true, [this, chr](NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
            std::lock_guard<std::mutex> l(rxMutex_);
            auto& q = rx_[chr];
            if(q.size() < 64) q.push_back(std::vector<uint8_t>(data, data + len));
        });
    }

    bool receive(int chr, std::vector<uint8_t>& data) override {
        std::lock_guard<std::mutex> l(rxMutex_);
        auto it = rx_.find(chr);
        if(it == rx_.end() || it->second.empty()) return false;
        data = std::move(it->second.front());
        it->second.pop_front();
        return true;
    }

    void onConnect(NimBLEClient*) override { Serial.printf("BLE: connected\n"); }
    void onDisconnect(NimBLEClient*, int reason) override { Serial.printf("BLE: disconnected (reason %d)\n", reason); }

private:
    bool started_ = false;
    NimBLEClient* client_ = nullptr;
    std::vector<NimBLERemoteCharacteristic*> chars_;
    std::vector<Device>* found_ = nullptr;
    std::mutex rxMutex_;
    std::map<int, std::deque<std::vector<uint8_t>>> rx_;   // notifications per characteristic handle
};

} // namespace

BLECentral* bb::rmt::createBLECentral() { return new NimBLECentral; }

#endif // BBR_HAS_COMMERCIAL_BLE && BBR_HAS_BLE
