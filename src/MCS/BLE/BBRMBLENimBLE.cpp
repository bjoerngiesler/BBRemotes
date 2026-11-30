// MBLEBackend for the ESP32: NimBLE-Arduino. See BBRMBLEBackend.h for what a backend does.
#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include "BBRMBLEBackend.h"
#include "../../BBRNimBLE.h"
#include <NimBLEDevice.h>
#include <map>
#include <mutex>

using namespace bb;
using namespace bb::rmt;

namespace {

NodeAddr toNodeAddr(const NimBLEAddress& a) {
    // NimBLE keeps the address least significant byte first; NodeAddr most significant first.
    uint8_t mac[6];
    for(int i=0; i<6; i++) mac[i] = a.getVal()[5-i];
    NodeAddr addr;
    addr.fromMACAddress(mac);
    return addr;
}

std::string refOf(const NimBLEAddress& a) {
    return toNodeAddr(a).toString() + "/" + std::to_string(a.getType());
}

class NimBLEBackend: public MBLEBackend, public NimBLEServerCallbacks, public NimBLECharacteristicCallbacks,
                     public NimBLEClientCallbacks, public NimBLEScanCallbacks {
public:
    bool begin(const std::string& name, const NodeAddr& ownId, EventFn fn) override {
        if(!nimble::acquire(name)) return false;
        fn_ = fn;
        id_ = ownId.isZero() ? toNodeAddr(NimBLEDevice::getAddress()) : ownId;
        server_ = NimBLEDevice::createServer();
        server_->setCallbacks(this, false);
        server_->advertiseOnDisconnect(false);
        NimBLEService* svc = server_->createService(MBLE_SERVICE_UUID);
        rx_ = svc->createCharacteristic(MBLE_RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
        rx_->setCallbacks(this);
        tx_ = svc->createCharacteristic(MBLE_TX_UUID, NIMBLE_PROPERTY::NOTIFY);
        tx_->setCallbacks(this);
        idChar_ = svc->createCharacteristic(MBLE_ID_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::WRITE);
        idChar_->setValue(id_.byte, 6);
        idChar_->setCallbacks(this);
        svc->start();
        server_->start();
        running_ = true;
        return true;
    }

    void end() override {
        if(!running_) return;
        NimBLEDevice::getAdvertising()->stop();
        NimBLEDevice::getScan()->stop();
        std::map<int, Conn> conns;
        { std::lock_guard<std::mutex> l(mutex_); conns.swap(conns_); }
        for(auto& c: conns) {
            if(c.second.client != nullptr) {
                if(c.second.client->isConnected()) c.second.client->disconnect();
                NimBLEDevice::deleteClient(c.second.client);
            } else {
                server_->disconnect(c.second.handle);
            }
        }
        nimble::release();
        running_ = false;
    }

    NodeAddr ownId() override { return id_; }

    void poll() override {
        // Clients that connected (in NimBLE's task) get their GATT setup here; dead clients are deleted here.
        std::vector<int> setup, dead;
        {
            std::lock_guard<std::mutex> l(mutex_);
            for(auto& c: conns_) {
                if(c.second.client == nullptr) continue;
                if(c.second.dead) dead.push_back(c.first);
                else if(c.second.needsSetup) { c.second.needsSetup = false; setup.push_back(c.first); }
            }
        }
        for(int id: setup) setupClient(id);
        for(int id: dead) {
            NimBLEClient* client = nullptr;
            {
                std::lock_guard<std::mutex> l(mutex_);
                auto it = conns_.find(id);
                if(it == conns_.end()) continue;
                client = it->second.client;
                conns_.erase(it);
            }
            NimBLEDevice::deleteClient(client);
        }
        if(running_ && !NimBLEDevice::getAdvertising()->isAdvertising() && !advUUID_.empty() &&
           millis() - lastAdvTry_ > 1000) {
            lastAdvTry_ = millis();
            NimBLEDevice::getAdvertising()->start(); // stops with each connection; at the limit, it can't restart
        }
    }

    bool advertise(const std::string& uuid, const std::string& name) override {
        advUUID_ = uuid;
        NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
        NimBLEAdvertisementData ad;
        ad.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
        ad.addServiceUUID(NimBLEUUID(uuid));
        NimBLEAdvertisementData sr;
        sr.setName(name);
        adv->stop();
        adv->setAdvertisementData(ad);
        adv->setScanResponseData(sr);
        return adv->start();
    }

    bool scan(bool on, bool aggressive) override {
        NimBLEScan* s = NimBLEDevice::getScan();
        if(!on) return s->stop();
        s->setScanCallbacks(this, false);
        s->setActiveScan(true);               // the name is in the scan response
        s->setMaxResults(0);                  // results go to onResult() only, nothing is kept
        if(aggressive) { s->setInterval(100); s->setWindow(100); }
        else           { s->setInterval(200); s->setWindow(40); }
        return s->start(0, false, true);
    }

    bool connect(const std::string& ref) override {
        size_t slash = ref.rfind('/');
        if(slash == std::string::npos) return false;
        NimBLEAddress addr(ref.substr(0, slash), uint8_t(atoi(ref.c_str() + slash + 1)));
        NimBLEClient* client = NimBLEDevice::createClient();
        if(client == nullptr) return false;
        client->setClientCallbacks(this, false);
        client->setConnectionParams(6, 12, 0, 200); // 7.5..15 ms interval, 2 s supervision timeout
        client->setConnectTimeout(4000);
        int id;
        {
            std::lock_guard<std::mutex> l(mutex_);
            id = nextConn_++;
            Conn c;
            c.client = client;
            c.ref = ref;
            conns_[id] = c;
        }
        if(!client->connect(addr, true, true, true)) {
            std::lock_guard<std::mutex> l(mutex_);
            conns_[id].dead = true;
            return false;
        }
        return true;
    }

    void disconnect(int conn) override {
        NimBLEClient* client = nullptr;
        uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
        {
            std::lock_guard<std::mutex> l(mutex_);
            auto it = conns_.find(conn);
            if(it == conns_.end()) return;
            client = it->second.client;
            handle = it->second.handle;
        }
        if(client != nullptr) client->disconnect();
        else server_->disconnect(handle);
    }

    bool send(int conn, const void* data, size_t len) override {
        NimBLERemoteCharacteristic* rx = nullptr;
        uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
        {
            std::lock_guard<std::mutex> l(mutex_);
            auto it = conns_.find(conn);
            if(it == conns_.end() || !it->second.ready) return false;
            rx = it->second.remoteRx;
            handle = it->second.handle;
        }
        if(rx != nullptr) return rx->writeValue((const uint8_t*)data, len, false);
        return tx_->notify((const uint8_t*)data, len, handle);
    }

    bool setTxPower(int dbm) override { return NimBLEDevice::setPower(int8_t(dbm)); }

    std::string refForId(const NodeAddr& id) override {
        return id.toString() + "/" + std::to_string(BLE_ADDR_PUBLIC); // an ESP32's ID is its public address
    }

    // ---- NimBLE callbacks (NimBLE's task) ----

    void onConnect(NimBLEServer*, NimBLEConnInfo& info) override {
        std::lock_guard<std::mutex> l(mutex_);
        Conn c;
        c.handle = info.getConnHandle();
        conns_[nextConn_++] = c;
    }

    void onDisconnect(NimBLEServer*, NimBLEConnInfo& info, int) override {
        int id = -1;
        bool wasReady = false;
        {
            std::lock_guard<std::mutex> l(mutex_);
            for(auto& c: conns_) if(c.second.client == nullptr && c.second.handle == info.getConnHandle()) id = c.first;
            if(id < 0) return;
            wasReady = conns_[id].ready;
            conns_.erase(id);
        }
        if(wasReady) linkDown(id);
    }

    void onWrite(NimBLECharacteristic* chr, NimBLEConnInfo& info) override {
        NimBLEAttValue v = chr->getValue();
        int id = serverConn(info.getConnHandle());
        if(id < 0) return;
        if(chr == idChar_) {
            if(v.size() != 6) return;
            {
                std::lock_guard<std::mutex> l(mutex_);
                conns_[id].peer.fromMACAddress(v.data());
                conns_[id].idKnown = true;
            }
            checkServerReady(id);
            idChar_->setValue(id_.byte, 6); // a write replaced it
        } else if(chr == rx_) {
            bool ready;
            { std::lock_guard<std::mutex> l(mutex_); ready = conns_[id].ready; }
            if(!ready) return;
            MBLEEvent e;
            e.type = MBLEEvent::DATA;
            e.conn = id;
            e.data.assign(v.data(), v.data() + v.size());
            fn_(e);
        }
    }

    void onRead(NimBLECharacteristic* chr, NimBLEConnInfo&) override {
        if(chr == idChar_) idChar_->setValue(id_.byte, 6); // always our ID, whatever a central wrote
    }

    void onSubscribe(NimBLECharacteristic* chr, NimBLEConnInfo& info, uint16_t subValue) override {
        if(chr != tx_) return;
        int id = serverConn(info.getConnHandle());
        if(id < 0) return;
        bool wasReady;
        {
            std::lock_guard<std::mutex> l(mutex_);
            wasReady = conns_[id].ready;
            conns_[id].subscribed = (subValue & 1) != 0;
            if(!conns_[id].subscribed) conns_[id].ready = false;
        }
        if(subValue & 1) checkServerReady(id);
        else if(wasReady) linkDown(id);
    }

    void onConnect(NimBLEClient* client) override {
        std::lock_guard<std::mutex> l(mutex_);
        for(auto& c: conns_) if(c.second.client == client) c.second.needsSetup = true;
    }

    void onConnectFail(NimBLEClient* client, int) override { clientGone(client); }
    void onDisconnect(NimBLEClient* client, int) override { clientGone(client); }

    void onResult(const NimBLEAdvertisedDevice* dev) override {
        MBLEEvent e;
        e.type = MBLEEvent::SCAN_RESULT;
        for(uint8_t i=0; i<dev->getServiceUUIDCount(); i++) {
            NimBLEUUID u = dev->getServiceUUID(i);
            if(u.bitSize() == 128) e.uuids.push_back(u.toString());
        }
        if(e.uuids.empty()) return;
        e.ref = refOf(dev->getAddress());
        e.name = dev->getName();
        fn_(e);
    }

private:
    struct Conn {
        NimBLEClient* client = nullptr;              // we are central
        NimBLERemoteCharacteristic* remoteRx = nullptr;
        std::string ref;
        bool needsSetup = false, dead = false;
        uint16_t handle = BLE_HS_CONN_HANDLE_NONE;   // they are central
        bool idKnown = false, subscribed = false;
        bool ready = false;
        NodeAddr peer = {};
    };
    std::map<int, Conn> conns_;
    std::mutex mutex_;
    int nextConn_ = 0;
    EventFn fn_;
    NodeAddr id_ = {};
    NimBLEServer* server_ = nullptr;
    NimBLECharacteristic *rx_ = nullptr, *tx_ = nullptr, *idChar_ = nullptr;
    std::string advUUID_;
    unsigned long lastAdvTry_ = 0;
    bool running_ = false;

    int serverConn(uint16_t handle) {
        std::lock_guard<std::mutex> l(mutex_);
        for(auto& c: conns_) if(c.second.client == nullptr && c.second.handle == handle) return c.first;
        return -1;
    }

    void checkServerReady(int id) {
        MBLEEvent e;
        {
            std::lock_guard<std::mutex> l(mutex_);
            Conn& c = conns_[id];
            if(c.ready || !c.idKnown || !c.subscribed) return;
            c.ready = true;
            e.peerId = c.peer;
        }
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.weConnected = false;
        fn_(e);
    }

    void linkDown(int id) {
        MBLEEvent e;
        e.type = MBLEEvent::LINK_DOWN;
        e.conn = id;
        fn_(e);
    }

    void clientGone(NimBLEClient* client) {
        int id = -1;
        bool wasReady = false;
        std::string ref;
        {
            std::lock_guard<std::mutex> l(mutex_);
            for(auto& c: conns_) if(c.second.client == client && !c.second.dead) id = c.first;
            if(id < 0) return;
            Conn& c = conns_[id];
            wasReady = c.ready;
            ref = c.ref;
            c.ready = false;
            c.remoteRx = nullptr;
            c.dead = true;              // poll() deletes the client
        }
        if(wasReady) linkDown(id);
        else {
            MBLEEvent e;
            e.type = MBLEEvent::CONNECT_FAILED;
            e.ref = ref;
            fn_(e);
        }
    }

    // The central's side of the handshake: read the peer's ID, write ours, subscribe. Blocking GATT calls:
    // in the application's task (poll()), never in NimBLE's.
    void setupClient(int id) {
        NimBLEClient* client;
        {
            std::lock_guard<std::mutex> l(mutex_);
            client = conns_[id].client;
        }
        NimBLERemoteService* svc = client->getService(MBLE_SERVICE_UUID);
        NimBLERemoteCharacteristic* rx = svc ? svc->getCharacteristic(MBLE_RX_UUID) : nullptr;
        NimBLERemoteCharacteristic* tx = svc ? svc->getCharacteristic(MBLE_TX_UUID) : nullptr;
        NimBLERemoteCharacteristic* idc = svc ? svc->getCharacteristic(MBLE_ID_UUID) : nullptr;
        NimBLEAttValue peer;
        if(idc != nullptr) peer = idc->readValue();
        bool ok = rx != nullptr && tx != nullptr && idc != nullptr && peer.size() == 6 &&
                  idc->writeValue(id_.byte, 6, true);
        if(ok) {
            ok = tx->subscribe(true, [this, id](NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
                MBLEEvent e;
                e.type = MBLEEvent::DATA;
                e.conn = id;
                e.data.assign(data, data + len);
                fn_(e);
            });
        }
        if(!ok) {
            client->disconnect(); // -> onDisconnect -> CONNECT_FAILED
            return;
        }
        MBLEEvent e;
        {
            std::lock_guard<std::mutex> l(mutex_);
            Conn& c = conns_[id];
            c.remoteRx = rx;
            c.peer.fromMACAddress(peer.data());
            c.ready = true;
            e.peerId = c.peer;
        }
        e.type = MBLEEvent::LINK_READY;
        e.conn = id;
        e.weConnected = true;
        fn_(e);
    }
};

} // namespace

MBLEBackend* bb::rmt::createPlatformMBLEBackend() {
    return new NimBLEBackend;
}

#endif // BBR_HAS_BLE
