#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include "BBRMBLEProtocol.h"
#include "../../BBRNimBLE.h"

using namespace bb;
using namespace bb::rmt;

static const NimBLEUUID SERVICE_UUID("6d6f6e61-636f-0001-8b8b-5242424d5254");
static const NimBLEUUID RX_UUID("6d6f6e61-636f-0002-8b8b-5242424d5254");  // peers write packets here
static const NimBLEUUID TX_UUID("6d6f6e61-636f-0003-8b8b-5242424d5254");  // we notify packets here
// Manufacturer data: company ID 0xFFFF (reserved for tests, little endian) and "BB", then optionally a packet.
static const uint8_t ADV_MAGIC[4] = {0xff, 0xff, 'B', 'B'};
static const unsigned long ADVERTISING_RETRY_MS = 1000;
static const unsigned long CONNECT_GIVE_UP_MS = 5000;

MBLEProtocol::MBLEProtocol() {
}

MBLEProtocol::~MBLEProtocol() {
    if(initialized_) deinit();
}

bool MBLEProtocol::init(const std::string& nodeName) {
    nodeName_ = nodeName;
    if(initialized_) return true;

    Serial.printf("Initializing Monaco over BLE... ");
    if(!nimble::acquire(nodeName)) {
        Serial.printf("failure.\n");
        return false;
    }
    server_ = NimBLEDevice::createServer();
    server_->setCallbacks(this, false);
    server_->advertiseOnDisconnect(false); // updateAdvertising() takes care of it
    NimBLEService* svc = server_->createService(SERVICE_UUID);
    rxChar_ = svc->createCharacteristic(RX_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    rxChar_->setCallbacks(this);
    txChar_ = svc->createCharacteristic(TX_UUID, NIMBLE_PROPERTY::NOTIFY);
    txChar_->setCallbacks(this);
    svc->start();
    server_->start();
    initialized_ = true;
    seqnum_ = 0;
    Serial.printf("success. Address: %s\n", toNodeAddr(NimBLEDevice::getAddress()).toString().c_str());

    updateAdvertising(true);
    return true;
}

void MBLEProtocol::deinit() {
    if(!initialized_) return;
    NimBLEDevice::getAdvertising()->stop();
    for(auto& l: links_) {
        if(l.client != nullptr) {
            if(l.client->isConnected()) l.client->disconnect();
            NimBLEDevice::deleteClient(l.client);
            l.client = nullptr;
        }
        if(l.serverHandle != BLE_HS_CONN_HANDLE_NONE) server_->disconnect(l.serverHandle);
    }
    links_.clear();
    nimble::release();
    server_ = nullptr;
    rxChar_ = txChar_ = nullptr;
    advertisingMode_ = -1;
    advertised_.clear();
    initialized_ = false;
}

// ---- Addresses ----

NodeAddr MBLEProtocol::toNodeAddr(const NimBLEAddress& a) {
    // NimBLE keeps the address least significant byte first; NodeAddr most significant first.
    uint8_t mac[6];
    for(int i=0; i<6; i++) mac[i] = a.getVal()[5-i];
    NodeAddr addr;
    addr.fromMACAddress(mac);
    return addr;
}

NimBLEAddress MBLEProtocol::toBLEAddress(const NodeAddr& addr, uint8_t type) {
    return NimBLEAddress(addr.toString(), type);
}

uint8_t MBLEProtocol::knownAddrType(const NodeAddr& addr) {
    for(auto& s: seenAddrTypes_) if(s.first == addr) return s.second;
    for(auto& n: pairedNodes_) if(n.addr == addr) return (n.protoSpecific & FLAG_RANDOM_ADDR) ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
    Link* l = findLink(addr);
    return l != nullptr ? l->addrType : BLE_ADDR_PUBLIC;
}

// ---- Links ----

MBLEProtocol::Link* MBLEProtocol::findLink(const NodeAddr& addr) {
    for(auto& l: links_) if(l.addr == addr) return &l;
    return nullptr;
}

MBLEProtocol::Link& MBLEProtocol::link(const NodeAddr& addr) {
    Link* l = findLink(addr);
    if(l != nullptr) return *l;
    Link n;
    n.addr = addr;
    n.addrType = knownAddrType(addr);
    links_.push_back(n);
    return links_.back();
}

MBLEProtocol::Link* MBLEProtocol::linkByServerHandle(uint16_t handle) {
    for(auto& l: links_) if(l.serverHandle == handle) return &l;
    return nullptr;
}

MBLEProtocol::Link* MBLEProtocol::linkByClient(NimBLEClient* client) {
    for(auto& l: links_) if(l.client == client) return &l;
    return nullptr;
}

unsigned int MBLEProtocol::numLinks() {
    unsigned int n = 0;
    for(auto& l: links_) if(l.ready()) n++;
    return n;
}

bool MBLEProtocol::isLinked(const NodeAddr& addr) {
    Link* l = findLink(addr);
    return l != nullptr && l->ready();
}

bool MBLEProtocol::startClient(Link& l, bool blocking) {
    if(l.client == nullptr) {
        l.client = NimBLEDevice::createClient();
        if(l.client == nullptr) {
            printf("No BLE client available (too many connections?)\n");
            return false;
        }
        l.client->setClientCallbacks(this, false);
        l.client->setConnectionParams(6, 12, 0, 200); // 7.5..15 ms interval, 2 s supervision timeout
        l.client->setConnectTimeout(3000);
    }
    l.lastAttemptMS = millis();
    NimBLEAddress a = toBLEAddress(l.addr, l.addrType);
    if(blocking) {
        printf("Connecting to %s...\n", l.addr.toString().c_str());
        if(!l.client->connect(a, true, false, true)) {
            printf("Could not connect to %s\n", l.addr.toString().c_str());
            return false;
        }
        return setupClient(l);
    }
    l.connecting = l.client->connect(a, true, true, true);
    return l.connecting;
}

bool MBLEProtocol::setupClient(Link& l) {
    l.connecting = false;
    if(l.clientReady) return true;
    NimBLERemoteService* svc = l.client->getService(SERVICE_UUID);
    NimBLERemoteCharacteristic* rx = svc != nullptr ? svc->getCharacteristic(RX_UUID) : nullptr;
    NimBLERemoteCharacteristic* tx = svc != nullptr ? svc->getCharacteristic(TX_UUID) : nullptr;
    if(rx == nullptr || tx == nullptr) {
        printf("%s has no Monaco service\n", l.addr.toString().c_str());
        l.client->disconnect();
        return false;
    }
    NodeAddr addr = l.addr;
    bool ok = tx->subscribe(true, [this, addr](NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
        if(len != sizeof(MPacket)) return;
        Event e = {};
        e.type = EV_PACKET;
        e.addr = addr;
        memcpy((void*)&e.packet, data, sizeof(MPacket));
        if(e.packet.calculateCRC() != e.packet.crc) return;
        queue(e);
    });
    if(!ok) {
        printf("Could not subscribe to %s\n", l.addr.toString().c_str());
        l.client->disconnect();
        return false;
    }
    l.remoteRx = rx;
    l.clientReady = true;
    l.upSinceMS = millis();
    linkUp(l);
    return true;
}

void MBLEProtocol::linkUp(Link& l) {
    printf("BLE link to %s up (%s)\n", l.addr.toString().c_str(), l.clientReady ? "we connected" : "it connected");
    // What other transports broadcast at boot: each node gets it once its link is up for the first time.
    if(sentComealive_ && !l.comealiveSent && isPaired(l.addr)) {
        l.comealiveSent = true;
        MPacket p = makeComealivePacket();
        stampPacket(p);
        transmitRaw(l.addr, p);
    }
}

void MBLEProtocol::maintainLinks() {
    unsigned long now = millis();
    // Reconnect to the nodes we paired with (the other side only waits)
    for(size_t i=0; i<pairedNodes_.size(); i++) {
        const NodeDescription n = pairedNodes_[i];
        if(!(n.protoSpecific & FLAG_WE_CONNECT)) continue;
        Link& l = link(n.addr);
        l.addrType = (n.protoSpecific & FLAG_RANDOM_ADDR) ? BLE_ADDR_RANDOM : BLE_ADDR_PUBLIC;
        if(l.connecting && now - l.lastAttemptMS > CONNECT_GIVE_UP_MS) {
            l.client->cancelConnect();
            l.connecting = false;
        }
        if(!l.ready() && !l.connecting && now - l.lastAttemptMS > RECONNECT_INTERVAL_MS) startClient(l, false);
    }
    // Close connections nobody needs (unpaired, or strangers), and forget empty links
    for(auto it = links_.begin(); it != links_.end(); ) {
        bool wanted = isPaired(it->addr) || isDiscovered(it->addr) || isForwarding();
        bool connected = (it->client != nullptr && it->client->isConnected()) || it->serverHandle != BLE_HS_CONN_HANDLE_NONE;
        if(!wanted && connected && now - it->upSinceMS > IDLE_LINK_TIMEOUT_MS) {
            printf("Closing the BLE link to %s (not paired)\n", it->addr.toString().c_str());
            if(it->client != nullptr && it->client->isConnected()) it->client->disconnect();
            if(it->serverHandle != BLE_HS_CONN_HANDLE_NONE) server_->disconnect(it->serverHandle);
            it->upSinceMS = now; // don't repeat before the disconnect event arrives
        }
        if(!wanted && !connected && !it->connecting) {
            if(it->client != nullptr) NimBLEDevice::deleteClient(it->client);
            it = links_.erase(it);
        } else {
            ++it;
        }
    }
}

// ---- Advertising ----

void MBLEProtocol::updateAdvertising(bool force) {
    if(!initialized_) return;
    // Checked once a second: the content (roles, name, pairing mode) changes as the application sets up the
    // protocol, e.g. a transmitter created after init().
    static unsigned long lastCheck = 0;
    if(!force && millis() - lastCheck < ADVERTISING_RETRY_MS) return;
    lastCheck = millis();
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    int mode = acceptsPairingRequests() ? 1 : 0;

    uint8_t md[sizeof(ADV_MAGIC) + sizeof(MPacket)];
    memcpy(md, ADV_MAGIC, sizeof(ADV_MAGIC));
    size_t len = sizeof(ADV_MAGIC);
    if(mode == 1) {
        MPacket reply;
        reply.type = MPacket::PACKET_TYPE_PAIRING;
        MPairingPacket& p = reply.payload.pairing;
        p.type = p.PAIRING_DISCOVERY_REPLY;
        p.pairingPayload.discovery.builderId = builderId_;
        p.pairingPayload.discovery.stationId = stationId_;
        p.pairingPayload.discovery.stationDetail = stationDetail_;
        p.pairingPayload.discovery.isTransmitter = (transmitter_ != nullptr);
        p.pairingPayload.discovery.isReceiver = (receiver_ != nullptr);
        p.pairingPayload.discovery.isConfigurator = (configurator_ != nullptr);
        p.pairingPayload.discovery.name = nodeName_;
        reply.seqnum = 0; // fixed, so the content only changes when the node does
        reply.source = source_;
        reply.crc = reply.calculateCRC();
        memcpy(md + len, &reply, sizeof(reply));
        len += sizeof(reply);
    }
    std::vector<uint8_t> content(md, md + len);
    if(!force && content == advertised_ && adv->isAdvertising()) return;

    NimBLEAdvertisementData ad;
    ad.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
    ad.setManufacturerData(md, len);
    NimBLEAdvertisementData sr;
    sr.setName(nodeName_.substr(0, NAME_MAXLEN));
    sr.addServiceUUID(SERVICE_UUID);

    adv->stop();
    adv->setAdvertisementData(ad);
    adv->setScanResponseData(sr);
    if(adv->start()) {
        advertisingMode_ = mode;
        advertised_ = content;
    }
}

// ---- Discovery and pairing ----

bool MBLEProtocol::discoverNodes(float timeout) {
    discoveredNodes_.clear();
    NimBLEScan* scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(this, false);
    scan->setActiveScan(false);   // the advertisement itself has the discovery reply
    scan->setInterval(100);
    scan->setWindow(100);
    scan->clearResults();
    unsigned long ms = (unsigned long)(timeout * 1000);
    scan->start(ms, false, true);
    unsigned long start = millis();
    while(millis() - start < ms) {
        step();
        delay(10);
    }
    scan->stop();
    scan->clearResults();
    return true;
}

void MBLEProtocol::onResult(const NimBLEAdvertisedDevice* dev) {
    if(!dev->haveManufacturerData()) return;
    std::string md = dev->getManufacturerData();
    if(md.size() != sizeof(ADV_MAGIC) + sizeof(MPacket) || memcmp(md.data(), ADV_MAGIC, sizeof(ADV_MAGIC)) != 0) return;
    Event e = {};
    e.type = EV_ADVERTISEMENT;
    e.addr = toNodeAddr(dev->getAddress());
    e.addrType = dev->getAddress().getType();
    memcpy((void*)&e.packet, md.data() + sizeof(ADV_MAGIC), sizeof(MPacket));
    if(e.packet.calculateCRC() != e.packet.crc) return;
    queue(e);
}

bool MBLEProtocol::pairWith(const NodeDescription& descr) {
    // We start it, so we keep the link up: remember that (and the address type) with the node. Set before
    // pairing, so the entry has it when the pairing callback stores it.
    uint16_t flags = FLAG_WE_CONNECT | (knownAddrType(descr.addr) == BLE_ADDR_RANDOM ? FLAG_RANDOM_ADDR : 0);
    NodeDescription d = descr;
    d.protoSpecific = flags;
    if(!MProtocol::pairWith(d)) return false;
    for(auto& n: pairedNodes_) { // re-pairing a node we already had: its entry stays, give it the flags
        if(n.addr == descr.addr && n.protoSpecific != flags) {
            n.protoSpecific = flags;
            storedStateChanged();
        }
    }
    return true;
}

bool MBLEProtocol::acceptsPairingRequests() {
    // Same rule as ESP-NOW: nodes without a configurator role, or paired with a configurator.
    bool isConfigurator = (configurator_ == nullptr);
    for(auto& n: pairedNodes_) {
        if(n.isConfigurator) isConfigurator = true;
    }
    return isConfigurator;
}

// ---- Sending ----

bool MBLEProtocol::transmitRaw(const NodeAddr& addr, const MPacket& packet) {
    Link* l = findLink(addr);
    if(l != nullptr && l->clientReady && l->remoteRx != nullptr) {
        return l->remoteRx->writeValue((const uint8_t*)&packet, sizeof(packet), false);
    }
    if(l != nullptr && l->serverSubscribed) {
        return txChar_->notify((const uint8_t*)&packet, sizeof(packet), l->serverHandle);
    }
    // No link yet. While pairing (a discovered node, not paired yet), connect now -- the user waits for it.
    // Paired nodes are reconnected in the background by maintainLinks().
    if((isDiscovered(addr) && !isPaired(addr)) || isForwarding()) {
        Link& nl = link(addr);
        nl.addrType = knownAddrType(addr);
        if(!nl.connecting && !nl.ready() && startClient(nl, true)) {
            Link* r = findLink(addr);
            if(r != nullptr && r->ready()) return transmitRaw(addr, packet);
        }
    }
    return false;
}

bool MBLEProtocol::transmitRawBroadcast(const MPacket& packet) {
    for(size_t i=0; i<links_.size(); i++) {
        if(links_[i].ready()) transmitRaw(links_[i].addr, packet);
    }
    return true; // nobody linked is not an error; COMEALIVE reaches nodes when their link comes up (linkUp())
}

bool MBLEProtocol::setTxPower(int dbm) {
    return NimBLEDevice::setPower(int8_t(dbm));
}

// ---- Receiving ----

void MBLEProtocol::onConnect(NimBLEServer* server, NimBLEConnInfo& info) {
    Event e = {};
    e.type = EV_SERVER_CONNECTED;
    e.addr = toNodeAddr(info.getAddress());
    e.addrType = info.getAddress().getType();
    e.handle = info.getConnHandle();
    queue(e);
}

void MBLEProtocol::onDisconnect(NimBLEServer* server, NimBLEConnInfo& info, int reason) {
    Event e = {};
    e.type = EV_SERVER_DISCONNECTED;
    e.addr = toNodeAddr(info.getAddress());
    e.handle = info.getConnHandle();
    queue(e);
}

void MBLEProtocol::onSubscribe(NimBLECharacteristic* chr, NimBLEConnInfo& info, uint16_t subValue) {
    if(chr != txChar_) return;
    Event e = {};
    e.type = (subValue & 1) ? EV_SERVER_SUBSCRIBED : EV_SERVER_CONNECTED; // unsubscribed: connected, not ready
    e.addr = toNodeAddr(info.getAddress());
    e.addrType = info.getAddress().getType();
    e.handle = info.getConnHandle();
    queue(e);
}

void MBLEProtocol::onWrite(NimBLECharacteristic* chr, NimBLEConnInfo& info) {
    if(chr != rxChar_) return;
    NimBLEAttValue v = chr->getValue();
    if(v.size() != sizeof(MPacket)) return;
    Event e = {};
    e.type = EV_PACKET;
    e.addr = toNodeAddr(info.getAddress());
    e.addrType = info.getAddress().getType();
    memcpy((void*)&e.packet, v.data(), sizeof(MPacket));
    if(e.packet.calculateCRC() != e.packet.crc) return;
    queue(e);
}

void MBLEProtocol::onConnect(NimBLEClient* client) {
    Event e = {};
    e.type = EV_CLIENT_CONNECTED;
    e.client = client;
    queue(e);
}

void MBLEProtocol::onConnectFail(NimBLEClient* client, int reason) {
    Event e = {};
    e.type = EV_CLIENT_FAILED;
    e.client = client;
    queue(e);
}

void MBLEProtocol::onDisconnect(NimBLEClient* client, int reason) {
    Event e = {};
    e.type = EV_CLIENT_DISCONNECTED;
    e.client = client;
    queue(e);
}

void MBLEProtocol::queue(const Event& e) {
    // NimBLE's task -- no logging here.
    std::lock_guard<std::mutex> lock(eventsMutex_);
    if(events_.size() >= MAX_QUEUE_LENGTH) {
        // Drop the oldest packet (fresh control data matters more); connection events are never dropped.
        for(auto it = events_.begin(); it != events_.end(); ++it) {
            if(it->type == EV_PACKET || it->type == EV_ADVERTISEMENT) { events_.erase(it); droppedPackets_++; break; }
        }
    }
    events_.push_back(e);
}

bool MBLEProtocol::handleEvent(const Event& e) {
    switch(e.type) {
    case EV_PACKET:
        return false;
    case EV_ADVERTISEMENT: {
        bool known = false;
        for(auto& s: seenAddrTypes_) if(s.first == e.addr) { s.second = e.addrType; known = true; }
        if(!known) seenAddrTypes_.push_back({e.addr, e.addrType});
        return false;
    }
    case EV_SERVER_CONNECTED: {
        Link& l = link(e.addr);
        bool fresh = l.serverHandle != e.handle;
        l.serverHandle = e.handle;
        l.addrType = e.addrType;
        if(fresh) {
            l.serverSubscribed = false;
            l.upSinceMS = millis();
            printf("BLE connection from %s\n", e.addr.toString().c_str());
        }
        updateAdvertising(true); // a connection stops advertising
        return true;
    }
    case EV_SERVER_SUBSCRIBED: {
        Link& l = link(e.addr);
        l.serverHandle = e.handle;
        l.addrType = e.addrType;
        if(!l.serverSubscribed) {
            l.serverSubscribed = true;
            if(!l.clientReady) linkUp(l);
        }
        return true;
    }
    case EV_SERVER_DISCONNECTED: {
        Link* l = linkByServerHandle(e.handle);
        if(l != nullptr) {
            l->serverHandle = BLE_HS_CONN_HANDLE_NONE;
            l->serverSubscribed = false;
            printf("BLE connection from %s closed\n", l->addr.toString().c_str());
        }
        updateAdvertising(true);
        return true;
    }
    case EV_CLIENT_CONNECTED: {
        Link* l = linkByClient(e.client);
        if(l != nullptr && !l->clientReady) setupClient(*l);
        return true;
    }
    case EV_CLIENT_FAILED: {
        Link* l = linkByClient(e.client);
        if(l != nullptr) l->connecting = false;
        return true;
    }
    case EV_CLIENT_DISCONNECTED: {
        Link* l = linkByClient(e.client);
        if(l != nullptr) {
            if(l->clientReady) printf("BLE link to %s lost\n", l->addr.toString().c_str());
            l->clientReady = false;
            l->remoteRx = nullptr;
            l->connecting = false;
        }
        return true;
    }
    }
    return true;
}

bool MBLEProtocol::step() {
    std::deque<Event> events;
    unsigned int dropped;
    {
        std::lock_guard<std::mutex> lock(eventsMutex_);
        events.swap(events_);
        dropped = droppedPackets_;
        droppedPackets_ = 0;
    }
    if(dropped != 0) printf("BLE receive queue full, dropped %u packets\n", dropped);
    for(auto& e: events) {
        if(!handleEvent(e)) incomingPacket(e.addr, e.packet);
    }
    if(initialized_) {
        maintainLinks();
        updateAdvertising();
    }
    return MProtocol::step();
}

bool MBLEProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                                 NodeAddr& addr, MPacket& packet, bool handleOthers, float timeout) {
    while(true) {
        std::deque<Event> events;
        {
            std::lock_guard<std::mutex> lock(eventsMutex_);
            events.swap(events_);
        }
        while(events.size()) {
            Event e = events.front();
            events.pop_front();
            if(handleEvent(e)) continue;
            if(fn(e.packet, e.addr)) {
                addr = e.addr;
                packet = e.packet;
                if(events.size()) { // the rest goes back in front of whatever arrived meanwhile
                    std::lock_guard<std::mutex> lock(eventsMutex_);
                    events_.insert(events_.begin(), events.begin(), events.end());
                }
                return true;
            } else if(handleOthers) {
                incomingPacket(e.addr, e.packet);
            }
        }
        timeout -= .01;
        if(timeout < 0) break;
        delay(10);
    }
    return false;
}

#endif // BBR_HAS_BLE
