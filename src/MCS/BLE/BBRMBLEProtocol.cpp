#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_MONACO_BLE

#include "BBRMBLEProtocol.h"
#include <string.h>
#include <strings.h>

using namespace bb;
using namespace bb::rmt;

static const unsigned long SIGHTING_VALID_MS = 30000;    // a seen address is tried for this long
static const unsigned long SIGHTING_FRESH_MS = 10000;    // younger: no need to scan for the node
static const unsigned long CONNECT_GIVE_UP_MS = 30000;   // if the backend never reports back
static const unsigned long SCAN_RESTART_MS = 10000;      // light scans restart, so changed adverts are seen again

MBLEProtocol::MBLEProtocol(MBLEBackend* backend) {
    backend_ = backend != nullptr ? backend : createPlatformMBLEBackend();
}

MBLEProtocol::~MBLEProtocol() {
    if(initialized_) deinit();
    delete backend_;
}

bool MBLEProtocol::init(const std::string& nodeName) {
    if(!wireFormatOK()) return false; // see BBRMPacket.h
    nodeName_ = nodeName;
    if(initialized_) return true;
    if(backend_ == nullptr) {
        printf("Monaco over BLE: no Bluetooth LE support on this platform\n");
        return false;
    }
    Serial.printf("Initializing Monaco over BLE... ");
    if(!backend_->begin(nodeName, nodeId_, [this](const MBLEEvent& e) { queue(e); })) {
        Serial.printf("failure.\n");
        return false;
    }
    nodeId_ = backend_->ownId();
    initialized_ = true;
    seqnum_ = 0;
    Serial.printf("success. Node ID: %s\n", nodeId_.toString().c_str());
    updateAdvertising();
    return true;
}

void MBLEProtocol::deinit() {
    if(!initialized_) return;
    backend_->end();
    links_.clear();
    conns_.clear();
    advertisedUUID_.clear();
    scanState_ = 0;
    initialized_ = false;
}

// ---- Advertised ID ----

std::string MBLEProtocol::idUUID(const NodeAddr& id, uint8_t roles, uint8_t builderId) {
    char buf[40];
    snprintf(buf, sizeof(buf), "%s%02x%02x-%02x%02x%02x%02x%02x%02x", MBLE_ADV_PREFIX, roles, builderId,
             id.byte[0], id.byte[1], id.byte[2], id.byte[3], id.byte[4], id.byte[5]);
    return buf;
}

bool MBLEProtocol::parseIdUUID(const std::string& uuid, NodeAddr& id, uint8_t& roles, uint8_t& builderId) {
    size_t n = strlen(MBLE_ADV_PREFIX);
    if(uuid.size() != 36 || strncasecmp(uuid.c_str(), MBLE_ADV_PREFIX, n) != 0) return false;
    auto hex = [&uuid](size_t pos, uint8_t& v) {
        unsigned int x;
        if(sscanf(uuid.c_str() + pos, "%2x", &x) != 1) return false;
        v = uint8_t(x);
        return true;
    };
    uint8_t b[6];
    if(!hex(n, roles) || !hex(n + 2, builderId)) return false;
    for(int i=0; i<6; i++) if(!hex(n + 5 + 2*i, b[i])) return false;
    id.fromMACAddress(b);
    return true;
}

void MBLEProtocol::updateAdvertising() {
    if(!initialized_) return;
    // The content changes as the application sets up the protocol (e.g. a transmitter created after init()).
    uint8_t roles = (transmitter_ != nullptr ? ROLE_TRANSMITTER : 0) | (receiver_ != nullptr ? ROLE_RECEIVER : 0) |
                    (configurator_ != nullptr ? ROLE_CONFIGURATOR : 0) | (acceptsPairingRequests() ? ROLE_PAIRING : 0);
    std::string uuid = idUUID(nodeId_, roles, builderId_);
    std::string name = nodeName_.substr(0, NAME_MAXLEN);
    if(uuid == advertisedUUID_ && name == advertisedName_) return;
    if(backend_->advertise(uuid, name)) {
        advertisedUUID_ = uuid;
        advertisedName_ = name;
    }
}

// ---- Links ----

MBLEProtocol::Link* MBLEProtocol::findLink(const NodeAddr& id) {
    for(auto& l: links_) if(l.id == id) return &l;
    return nullptr;
}

MBLEProtocol::Link& MBLEProtocol::link(const NodeAddr& id) {
    Link* l = findLink(id);
    if(l != nullptr) return *l;
    Link n;
    n.id = id;
    links_.push_back(n);
    return links_.back();
}

unsigned int MBLEProtocol::numLinks() {
    unsigned int n = 0;
    for(auto& l: links_) if(l.conn >= 0) n++;
    return n;
}

bool MBLEProtocol::isLinked(const NodeAddr& id) {
    Link* l = findLink(id);
    return l != nullptr && l->conn >= 0;
}

bool MBLEProtocol::startConnect(Link& l) {
    l.lastAttemptMS = millis();
    auto s = seen_.find(l.id);
    if(s == seen_.end() || millis() - s->second.ms > SIGHTING_VALID_MS) return false; // updateScanning() looks
    if(scanState_ != 0) { backend_->scan(false, false); scanState_ = 0; } // stacks can't scan while connecting
    l.connecting = backend_->connect(s->second.ref);
    return l.connecting;
}

bool MBLEProtocol::waitForLink(const NodeAddr& id, unsigned long timeoutMS) {
    // Handle link events while waiting; packets stay queued for whoever reads them next.
    unsigned long start = millis();
    while(millis() - start < timeoutMS) {
        backend_->poll();
        std::deque<MBLEEvent> events = takeEvents();
        std::deque<MBLEEvent> keep;
        for(auto& e: events) {
            if(e.type == MBLEEvent::DATA) { keep.push_back(e); continue; }
            NodeAddr a; MPacket p;
            handleEvent(e, a, p);
        }
        if(!keep.empty()) {
            std::lock_guard<std::mutex> lock(eventsMutex_);
            events_.insert(events_.begin(), keep.begin(), keep.end());
        }
        Link* l = findLink(id);
        if(l != nullptr && l->conn >= 0) return true;
        if(l != nullptr && !l->connecting) return false; // failed
        delay(10);
    }
    return false;
}

bool MBLEProtocol::findNode(const NodeAddr& id, unsigned long timeoutMS) {
    // Scan (fully) until the node advertises; link events are handled, packets stay queued.
    if(scanState_ != 2) {
        if(scanState_ != 0) backend_->scan(false, false);
        backend_->scan(true, true);
        scanState_ = 2;
        scanStartedMS_ = millis();
    }
    unsigned long start = millis();
    bool found = false;
    while(!found && millis() - start < timeoutMS) {
        backend_->poll();
        std::deque<MBLEEvent> events = takeEvents(), keep;
        for(auto& e: events) {
            if(e.type == MBLEEvent::DATA) { keep.push_back(e); continue; }
            NodeAddr a; MPacket p;
            handleEvent(e, a, p);
        }
        if(!keep.empty()) {
            std::lock_guard<std::mutex> lock(eventsMutex_);
            events_.insert(events_.begin(), keep.begin(), keep.end());
        }
        auto s = seen_.find(id);
        found = s != seen_.end() && s->second.ms >= start;
        if(!found) delay(10);
    }
    backend_->scan(false, false);
    scanState_ = 0;
    return found;
}

void MBLEProtocol::linkUp(Link& l) {
    // What other transports broadcast at boot: each node gets it once its link is up for the first time.
    if(sentComealive_ && !l.comealiveSent && isPaired(l.id)) {
        l.comealiveSent = true;
        MPacket p = makeComealivePacket();
        stampPacket(p);
        transmitRaw(l.id, p);
    }
}

void MBLEProtocol::maintainLinks() {
    unsigned long now = millis();
    // Reconnect to the nodes we paired with (the other side only waits)
    for(size_t i=0; i<pairedNodes_.size(); i++) {
        NodeAddr id = pairedNodes_[i].addr;
        if(!(pairedNodes_[i].protoSpecific & FLAG_WE_CONNECT)) continue;
        Link& l = link(id);
        if(l.connecting && now - l.lastAttemptMS > CONNECT_GIVE_UP_MS) l.connecting = false;
        if(l.conn < 0 && !l.connecting && !discovering_ && now - l.lastAttemptMS > RECONNECT_INTERVAL_MS) startConnect(l);
    }
    // Close links nobody needs (unpaired, or strangers), and forget empty ones
    for(auto it = links_.begin(); it != links_.end(); ) {
        bool wanted = isPaired(it->id) || isDiscovered(it->id) || isForwarding();
        if(!wanted && it->conn >= 0 && now - it->upSinceMS > IDLE_LINK_TIMEOUT_MS) {
            printf("Closing the BLE link to %s (not paired)\n", it->id.toString().c_str());
            for(auto& c: conns_) if(c.second == it->id) backend_->disconnect(c.first);
            it->upSinceMS = now; // don't repeat before the link-down event arrives
        }
        if(!wanted && it->conn < 0 && !it->connecting) it = links_.erase(it);
        else ++it;
    }
}

void MBLEProtocol::updateScanning() {
    // Aggressive while discovering; lightly while a node we reconnect to hasn't been seen recently (we connect
    // to where it advertises: computers change their BLE address); off while connecting (BLE stacks can't do
    // both) and otherwise.
    int want = discovering_ ? 2 : 0;
    if(want == 0) {
        bool connecting = false, missing = false;
        for(auto& l: links_) if(l.connecting) connecting = true;
        for(auto& n: pairedNodes_) {
            if(!(n.protoSpecific & FLAG_WE_CONNECT) || isLinked(n.addr)) continue;
            auto s = seen_.find(n.addr);
            if(s == seen_.end() || millis() - s->second.ms > SIGHTING_FRESH_MS) missing = true;
        }
        // A bridge: scan while a node it forwards to has no link (control packets connect when it's been seen)
        if(isForwarding()) for(auto& l: links_) if(l.conn < 0) missing = true;
        if(missing && !connecting) want = 1;
    }
    bool restart = want == 1 && scanState_ == 1 && millis() - scanStartedMS_ > SCAN_RESTART_MS;
    if(want == scanState_ && !restart) return;
    if(scanState_ != 0) backend_->scan(false, false);
    if(want != 0) backend_->scan(true, want == 2);
    scanState_ = want;
    scanStartedMS_ = millis();
}

// ---- Discovery and pairing ----

bool MBLEProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
    discoveredNodes_.clear();
    discovering_ = true;
    updateScanning();
    unsigned long ms = (unsigned long)(timeout * 1000), start = millis();
    while(millis() - start < ms) {
        step();
        delay(10);
    }
    discovering_ = false;
    updateScanning();
    return true;
}

bool MBLEProtocol::pairWith(const NodeDescription& descr) {
    // We start it, so we keep the link up. Set before pairing, so the entry has it when the pairing callback
    // stores it.
    NodeDescription d = descr;
    d.protoSpecific = FLAG_WE_CONNECT;
    if(!MProtocol::pairWith(d)) return false;
    for(auto& n: pairedNodes_) { // re-pairing a node we already had: its entry stays, give it the flag
        if(n.addr == descr.addr && n.protoSpecific != FLAG_WE_CONNECT) {
            n.protoSpecific = FLAG_WE_CONNECT;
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
    if(!initialized_) return false;
    Link* l = findLink(addr);
    if(l != nullptr && l->conn >= 0) return backend_->send(l->conn, &packet, sizeof(packet));
    // No link yet. While pairing (a discovered node, not paired yet), connect now -- the user waits for it.
    // Paired nodes are reconnected in the background by maintainLinks().
    if((isDiscovered(addr) && !isPaired(addr)) || isForwarding()) {
        Link& nl = link(addr);
        // A bridge forwards control packets 25 times a second: don't block on those, connect in the background and
        // drop them until the link is up. Pairing and configuration packets wait for the connection.
        if(isForwarding() && packet.type == MPacket::PACKET_TYPE_CONTROL) {
            if(!nl.connecting && millis() - nl.lastAttemptMS > RECONNECT_INTERVAL_MS) startConnect(nl);
            return false;
        }
        if(!nl.connecting) {
            printf("Connecting to %s...\n", addr.toString().c_str());
            if(!startConnect(nl)) {
                // Seen too long ago (e.g. a retry after the search): look for it again for a moment
                if(!findNode(addr, FIND_TIMEOUT_MS) || !startConnect(nl)) {
                    printf("Can't find %s (not advertising?)\n", addr.toString().c_str());
                    return false;
                }
            }
        }
        if(waitForLink(addr, CONNECT_TIMEOUT_MS)) {
            Link* r = findLink(addr);
            return backend_->send(r->conn, &packet, sizeof(packet));
        }
        printf("Could not connect to %s\n", addr.toString().c_str());
    }
    return false;
}

bool MBLEProtocol::transmitRawBroadcast(const MPacket& packet) {
    // A bridge forwarding a search: over BLE, searching is scanning (the advertisements carry the discovery replies,
    // which then get forwarded). The searcher repeats its broadcast every second, which keeps the scan going.
    if(isForwarding() && packet.type == MPacket::PACKET_TYPE_PAIRING &&
       packet.payload.pairing.type == MPairingPacket::PAIRING_DISCOVERY_BROADCAST) {
        discovering_ = true;
        forwardDiscoveryUntilMS_ = millis() + FORWARD_DISCOVERY_MS;
        updateScanning();
    }
    for(auto& c: conns_) backend_->send(c.first, &packet, sizeof(packet));
    return true; // nobody linked is not an error; COMEALIVE reaches nodes when their link comes up (linkUp())
}

bool MBLEProtocol::setTxPower(int dbm) {
    return backend_ != nullptr && backend_->setTxPower(dbm);
}

// ---- Receiving ----

void MBLEProtocol::queue(const MBLEEvent& e) {
    // Any thread -- no logging here.
    std::lock_guard<std::mutex> lock(eventsMutex_);
    if(events_.size() >= MAX_QUEUE_LENGTH) {
        // Drop the oldest packet or advertisement (fresh control data matters more); link events stay.
        for(auto it = events_.begin(); it != events_.end(); ++it) {
            if(it->type == MBLEEvent::DATA || it->type == MBLEEvent::SCAN_RESULT) {
                if(it->type == MBLEEvent::DATA) droppedPackets_++;
                events_.erase(it);
                break;
            }
        }
    }
    events_.push_back(e);
}

std::deque<MBLEEvent> MBLEProtocol::takeEvents() {
    std::deque<MBLEEvent> events;
    std::lock_guard<std::mutex> lock(eventsMutex_);
    events.swap(events_);
    return events;
}

bool MBLEProtocol::handleEvent(const MBLEEvent& e, NodeAddr& addr, MPacket& packet) {
    switch(e.type) {
    case MBLEEvent::DATA: {
        auto c = conns_.find(e.conn);
        if(c == conns_.end() || e.data.size() != sizeof(MPacket)) return false;
        memcpy((void*)&packet, e.data.data(), sizeof(MPacket));
        if(packet.calculateCRC() != packet.crc) return false;
        addr = c->second;
        return true;
    }
    case MBLEEvent::SCAN_RESULT: {
        for(auto& u: e.uuids) {
            NodeAddr id; uint8_t roles, builder;
            if(!parseIdUUID(u, id, roles, builder) || id == nodeId_) continue;
            seen_[id] = {e.ref, e.name, millis()};
            if(!discovering_ || !(roles & ROLE_PAIRING)) continue;
            // What a PAIRING_DISCOVERY_REPLY would say; MProtocol adds it to the discovered nodes.
            packet = MPacket();
            packet.type = MPacket::PACKET_TYPE_PAIRING;
            MPairingPacket& p = packet.payload.pairing;
            p.type = p.PAIRING_DISCOVERY_REPLY;
            p.pairingPayload.discovery.builderId = builder;
            p.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION; // not advertised: the pairing reply decides
            p.pairingPayload.discovery.isTransmitter = (roles & ROLE_TRANSMITTER) != 0;
            p.pairingPayload.discovery.isReceiver = (roles & ROLE_RECEIVER) != 0;
            p.pairingPayload.discovery.isConfigurator = (roles & ROLE_CONFIGURATOR) != 0;
            p.pairingPayload.discovery.name = e.name.empty() ? id.toString().substr(9) : e.name;
            packet.crc = packet.calculateCRC();
            addr = id;
            return true;
        }
        return false;
    }
    case MBLEEvent::LINK_READY: {
        if(e.peerId == nodeId_ || e.peerId.isZero()) { backend_->disconnect(e.conn); return false; }
        conns_[e.conn] = e.peerId;
        Link& l = link(e.peerId);
        bool wasUp = l.conn >= 0;
        l.conn = e.conn;
        l.connecting = false;
        if(!wasUp) {
            l.upSinceMS = millis();
            printf("BLE link %s %s up\n", e.weConnected ? "to" : "from", e.peerId.toString().c_str());
            linkUp(l);
        }
        return false;
    }
    case MBLEEvent::LINK_DOWN: {
        auto c = conns_.find(e.conn);
        if(c == conns_.end()) return false;
        NodeAddr id = c->second;
        conns_.erase(c);
        Link* l = findLink(id);
        if(l != nullptr && l->conn == e.conn) {
            l->conn = -1;
            for(auto& o: conns_) if(o.second == id) l->conn = o.first; // another connection to the same node
            if(l->conn < 0) printf("BLE link to %s lost\n", id.toString().c_str());
        }
        return false;
    }
    case MBLEEvent::CONNECT_FAILED: {
        for(auto& l: links_) {
            auto s = seen_.find(l.id);
            if(s != seen_.end() && s->second.ref == e.ref && l.conn < 0) l.connecting = false;
        }
        return false;
    }
    }
    return false;
}

bool MBLEProtocol::step() {
    if(failsafeMissing()) return false;
    if(initialized_) backend_->poll();
    std::deque<MBLEEvent> events = takeEvents();
    unsigned int dropped;
    {
        std::lock_guard<std::mutex> lock(eventsMutex_);
        dropped = droppedPackets_;
        droppedPackets_ = 0;
    }
    if(dropped != 0) printf("BLE receive queue full, dropped %u packets\n", dropped);
    for(auto& e: events) {
        NodeAddr addr; MPacket packet;
        if(handleEvent(e, addr, packet)) incomingPacket(addr, packet);
    }
    if(forwardDiscoveryUntilMS_ != 0 && millis() > forwardDiscoveryUntilMS_) { // a forwarded search is over
        forwardDiscoveryUntilMS_ = 0;
        discovering_ = false;
    }
    if(initialized_) {
        maintainLinks();
        updateScanning();
        updateAdvertising();
    }
    return MProtocol::step();
}

bool MBLEProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                                 NodeAddr& addr, MPacket& packet, bool handleOthers, float timeout) {
    // By the clock: handling a packet can take long (a flash write), so counting passes would wait too long
    unsigned long start = millis(), timeoutMs = timeout > 0 ? (unsigned long)(timeout * 1000.0f) : 0;
    while(true) {
        if(initialized_) backend_->poll();
        std::deque<MBLEEvent> events = takeEvents();
        while(events.size()) {
            MBLEEvent e = events.front();
            events.pop_front();
            NodeAddr a; MPacket p;
            if(!handleEvent(e, a, p)) continue;
            if(fn(p, a)) {
                addr = a;
                packet = p;
                if(events.size()) { // the rest goes back in front of whatever arrived meanwhile
                    std::lock_guard<std::mutex> lock(eventsMutex_);
                    events_.insert(events_.begin(), events.begin(), events.end());
                }
                return true;
            } else if(handleOthers) {
                incomingPacket(a, p);
            }
        }
        if(millis() - start >= timeoutMs) break;
        delay(10);
    }
    return false;
}

#endif // BBR_HAS_MONACO_BLE
