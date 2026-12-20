#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_ESPNOW

#include "BBRMESPProtocol.h"
#include "../../BBRTypes.h"
#include <esp_wifi.h>
#include <soc/soc_caps.h>

using namespace bb;
using namespace bb::rmt;

#include <limits.h> // for ULONG_MAX

#if !defined(WRAPPEDDIFF)
#define WRAPPEDDIFF(a, b, max) ((a>=b) ? a-b : (max-b)+a)
#endif // WRAPPEDDIFF

static MESPProtocol *proto = nullptr;

static const NodeAddr broadcastAddr = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00};
static esp_now_peer_info broadcastPeer = {};

MESPProtocol::MESPProtocol() {
    memcpy(broadcastPeer.peer_addr, &broadcastAddr, 6);
    broadcastPeer.channel = 0;  
    broadcastPeer.encrypt = false;
    proto = this;
    keepTempPeerMS_ = 10000;
    broadcastAdded_ = false;
}

MESPProtocol::~MESPProtocol() {
    // Only tear down what init() set up -- calling into ESP-NOW without esp_now_init() crashes.
    if(espNowInitialized_) {
        Serial.printf("Shutting down ESP-NOW.\n");
        flushSendQueue();
        esp_now_unregister_recv_cb();
        esp_now_unregister_send_cb();
        espNowInitialized_ = false;
        esp_now_deinit();
        Serial.printf("ESP-NOW shutdown successful.\n");
    }
    if(proto == this) proto = nullptr;
}

bool MESPProtocol::init(const std::string& nodeName) {
    if(!wireFormatOK()) return false; // see BBRMPacket.h
    if(espNowInitialized_) {
        nodeName_ = nodeName;
        return true;
    }

    Serial.printf("Initializing ESP-NOW... ");

    if(!startESPNow()) {
        Serial.printf("failure.\n");
        return false;
    }
    espNowInitialized_ = true;

    Serial.printf("success.\n");
    Serial.printf("MAC address: ");
    Serial.println(WiFi.macAddress());

    seqnum_ = 0;

    nodeName_ = nodeName;

    return true;
}

bool MESPProtocol::startESPNow() {
    if(!WiFi.mode(WIFI_STA) || esp_now_init() != ESP_OK) return false;
    // The primary master key only encrypts the per-peer keys (LMK) inside the chip; every node uses the same one.
    static const uint8_t PMK[16] = {'B', 'B', 'R', 'e', 'm', 'o', 't', 'e', 's', ' ', 'P', 'M', 'K', ' ', 'v', '1'};
    if(esp_now_set_pmk(PMK) != ESP_OK) Serial.printf("esp_now_set_pmk() failed... ");
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(esp_now_recv_cb_t(onDataReceived));
    return true;
}

bool MESPProtocol::deserialize(StorageBlock& block) {
	bool retval = MProtocol::deserialize(block);
    if(retval == false) {
        bb::rmt::printf("Error deserializing\n");
        return false;
    }

    // MProtocol::deserialize() has called linkKeysChanged(), which adds the paired nodes as peers
    return retval;
}

NodeAddr MESPProtocol::radioAddress() {
    NodeAddr own;
    uint8_t mac[6];
    if(esp_wifi_get_mac(WIFI_IF_STA, mac) == ESP_OK) own.fromMACAddress(mac);
    return own;
}

bool MESPProtocol::isOwnAddressSuffix(const uint8_t suffix[3]) {
    NodeAddr own = radioAddress();
    if(own.isZero()) return true;
    uint8_t s[3];
    addressSuffix(own, s);
    return memcmp(s, suffix, 3) == 0;
}

const uint8_t* MESPProtocol::peerKey(const NodeAddr& addr) const {
    const PairingKey* k = linkKey(addr);
    if(k != nullptr && k->valid) return k->bytes;
    auto it = forwardKeys_.find(addr);
    return it != forwardKeys_.end() ? it->second.bytes : nullptr;
}

bool MESPProtocol::setPeer(const NodeAddr& addr, const uint8_t* key) {
    if(!espNowInitialized_) return false;
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, addr.byte, 6);
    peerInfo.channel = 0;
    peerInfo.ifidx = WIFI_IF_STA;
    peerInfo.encrypt = key != nullptr;
    if(key != nullptr) memcpy(peerInfo.lmk, key, ESP_NOW_KEY_LEN);
    esp_err_t err = esp_now_is_peer_exist(addr.byte) ? esp_now_mod_peer(&peerInfo) : esp_now_add_peer(&peerInfo);
    if(err != ESP_OK) {
        // a peer can't change between encrypted and not in place on every IDF version: replace it
        esp_now_del_peer(addr.byte);
        err = esp_now_add_peer(&peerInfo);
    }
    if(err != ESP_OK) {
        bb::rmt::printf("Could not add peer %s (%s, error 0x%x)\n", addr.toString().c_str(), key ? "encrypted" : "unencrypted", err);
        return false;
    }
    return true;
}

void MESPProtocol::linkKeysChanged() {
    for(auto& n: pairedNodes_) {
        const uint8_t* key = peerKey(n.addr);
        if(setPeer(n.addr, key)) bb::rmt::printf("Peer %s %s\n", n.addr.toString().c_str(), key ? "encrypted" : "unencrypted (no link key)");
    }
}

void MESPProtocol::pairedNodeRemoved(const NodeAddr& addr) {
    MProtocol::pairedNodeRemoved(addr);
    if(isPaired(addr)) return;   // still paired in another role
    for(auto it = tempPeers_.begin(); it != tempPeers_.end(); ++it) if(it->addr == addr) { tempPeers_.erase(it); break; }
    if(espNowInitialized_ && forwardKeys_.count(addr) == 0) esp_now_del_peer(addr.byte);
}

void MESPProtocol::setForwardKey(const NodeAddr& addr, const PairingKey& key) {
    auto it = forwardKeys_.find(addr);
    if(key.valid && it != forwardKeys_.end() && it->second == key) return;   // repeated (sent every few seconds)
    if(!key.valid && it == forwardKeys_.end()) return;
    if(key.valid) forwardKeys_[addr] = key;
    else forwardKeys_.erase(addr);
    if(key.valid) setPeer(addr, key.bytes);
    else if(espNowInitialized_ && esp_now_is_peer_exist(addr.byte)) esp_now_del_peer(addr.byte);
    bb::rmt::printf("Forwarding to %s %s\n", addr.toString().c_str(), key.valid ? "encrypted" : "unencrypted");
}


bool MESPProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
    if(!broadcastAdded_) addBroadcastAddress();
    bool res = MProtocol::discoverNodes(timeout);
    removeBroadcastAddress();
    return res;
}

// ESP-NOW repeats a packet nobody acknowledges for many ms, which takes airtime from the nodes that are there. So after
// GONE_AFTER failures in a row a node gets control and state packets only every GONE_PROBE_MS, until one arrives or it is
// heard again. E-stops and everything else always go out.
void MESPProtocol::sendResult(const uint8_t* mac, esp_now_send_status_t status) {
    if(proto == nullptr || mac == nullptr) return;
    NodeAddr addr;
    addr.fromMACAddress(mac);
    proto->packetQueueMutex_.lock();
    auto it = proto->sendStates_.find(addr);
    if(it != proto->sendStates_.end()) {
        SendState& s = it->second;
        if(status == ESP_NOW_SEND_SUCCESS) s.failed = 0;
        else if(s.failed < GONE_AFTER && ++s.failed == GONE_AFTER) s.probeMS = millis();
    }
    proto->sendQueue_.finished();
    proto->packetQueueMutex_.unlock();
    proto->sendNext();
}

bool MESPProtocol::worthSending(const NodeAddr& addr, const MPacket& packet) {
    if(addr == broadcastAddr) return true;
    if(packet.type != MPacket::PACKET_TYPE_STATE && packet.type != MPacket::PACKET_TYPE_CONTROL) return true;
    if(packet.type == MPacket::PACKET_TYPE_CONTROL && packet.payload.control.estop) return true;
    bool worth = true;
    packetQueueMutex_.lock();
    SendState& s = sendStates_[addr];
    if(s.failed >= GONE_AFTER) {
        worth = millis() - s.probeMS >= GONE_PROBE_MS;
        if(worth) s.probeMS = millis();
    }
    packetQueueMutex_.unlock();
    return worth;
}

void MESPProtocol::onDataReceived(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
    uint8_t* mac = info->src_addr;

    if(len != sizeof(MPacket)) {
        Serial.printf("onDataReceived(%02x:%02x:%02x:%02x:%02x:%02x, 0x%p, %d) - invalid size (should be %d)\n", 
                      mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], data, len, sizeof(MPacket));
        return;
    }

    MPacket* packet = (MPacket*)data;
    if(packet->calculateCRC() != packet->crc) {
        Serial.printf("Packet received, but CRC invalid (0x%x, should be 0x%x)\n", packet->crc, packet->calculateCRC());
        return;
    }

    if(proto == nullptr) {
        Serial.printf("Packet received, but proto is NULL\n");
        return;
    }

    NodeAddr addr;
    addr.fromMACAddress(mac);
    proto->enqueuePacket(addr, *packet);
}

static void printSendError(esp_err_t error) {
    switch(error) {
    case ESP_ERR_ESPNOW_NOT_INIT:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_NOT_INIT)\n", error);
        break;
    case ESP_ERR_ESPNOW_ARG:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_ARG)\n", error);
        break;
    case ESP_ERR_ESPNOW_NO_MEM:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_NO_MEM)\n", error);
        break;
    case ESP_ERR_ESPNOW_FULL:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_FULL)\n", error);
        break;
    case ESP_ERR_ESPNOW_NOT_FOUND:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_NOT_FOUND)\n", error);
        break;
    case ESP_ERR_ESPNOW_INTERNAL:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_INTERNAL)\n", error);
        break;
    case ESP_ERR_ESPNOW_EXIST:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_EXIST)\n", error);
        break;
    case ESP_ERR_ESPNOW_IF:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_IF)\n", error);
        break;
    case ESP_ERR_ESPNOW_CHAN:
        bb::rmt::printf("esp_now_send() returns error 0x%x (ESP_ERR_ESPNOW_CHAN)\n", error);
        break;
    default:
        bb::rmt::printf("esp_now_send() returns unknown error 0x%x\n", error);
    }
}

bool MESPProtocol::step() {
    if(failsafeMissing()) return false;
    enterPairingModeIfNecessary();
    cleanupTempPeers();

    std::deque<AddrAndPacket> queue;
    unsigned int dropped;
    packetQueueMutex_.lock();
    queue.swap(packetQueue_);
    dropped = droppedPackets_;
    droppedPackets_ = 0;
    packetQueueMutex_.unlock();
    if(dropped != 0) bb::rmt::printf("Receive queue full, dropped %u packets\n", dropped);

    packetQueueMutex_.lock();
    esp_err_t error = lastSendError_;
    lastSendError_ = ESP_OK;
    bool stuck = sendQueue_.stuck(millis());
    packetQueueMutex_.unlock();
    if(error != ESP_OK) printSendError(error);
    if(stuck && (lastRestartMS_ == 0 || millis() - lastRestartMS_ > 10000)) {
        restartRadio();
        lastRestartMS_ = millis();
    }
    sendNext();   // in case a result never came

    while(queue.size()) {
        AddrAndPacket ap = queue.front();
        queue.pop_front();
        //printf("Packet from %s type %d\n", ap.addr.toString().c_str(), ap.packet.type);
        incomingPacket(ap.addr, ap.packet);
    }

    return MProtocol::step();
}

bool MESPProtocol::transmitRaw(const NodeAddr& addr, const MPacket& packet) {
    // A bridge sends to whoever it forwards for; ESP-NOW needs them registered as peers. addTempPeer() also
    // keeps an existing temporary peer alive while traffic flows.
    if(isForwarding() && addr != broadcastAddr) addTempPeer(addr);

    if(!worthSending(addr, packet)) return true;

    packetQueueMutex_.lock();
    bool queued = sendQueue_.push(addr, packet);
    packetQueueMutex_.unlock();
    if(!queued) bb::rmt::printf("ESP-NOW send queue full\n");
    sendNext();
    return queued;
}

// Hands the next packet to ESP-NOW if the result of the last one is there, see ESPSendQueue. Called from the main loop and,
// when a result arrives, from the Wi-Fi task.
void MESPProtocol::sendNext() {
    ESPSendQueue::Entry e;
    while(true) {
        packetQueueMutex_.lock();
        bool send = espNowInitialized_ && !restarting_ && sendQueue_.next(e, millis());
        packetQueueMutex_.unlock();
        if(!send) return;
        esp_err_t error = esp_now_send(e.addr.byte, (const uint8_t*)&e.packet, sizeof(e.packet));
        if(error == ESP_OK) return;
        packetQueueMutex_.lock();
        // Only these mean that the Wi-Fi library is in trouble. The others are about this one packet.
        if(error == ESP_ERR_ESPNOW_NO_MEM || error == ESP_ERR_ESPNOW_INTERNAL) sendQueue_.failed(millis());
        else sendQueue_.finished();
        lastSendError_ = error;        // printed by step(): no logging in the Wi-Fi task
        packetQueueMutex_.unlock();
        if(error == ESP_ERR_ESPNOW_NO_MEM) return;   // try again later, not at once
    }
}

// Waits until everything queued is sent, e.g. before its peer is removed
void MESPProtocol::flushSendQueue(unsigned long timeoutMS) {
    for(unsigned long start = millis(); millis() - start < timeoutMS; delay(1)) {
        sendNext();
        packetQueueMutex_.lock();
        bool idle = sendQueue_.idle();
        packetQueueMutex_.unlock();
        if(idle) return;
    }
}

// The way out if sending is stuck all the same. ESP-NOW alone, or stopping and starting Wi-Fi, isn't enough: the Wi-Fi
// library must give up its buffers (esp_wifi_deinit(), which WiFi.mode(WIFI_OFF) calls). Takes about 0.2 s.
void MESPProtocol::restartRadio() {
    if(WiFi.getMode() != WIFI_STA || WiFi.status() == WL_CONNECTED) {
        bb::rmt::printf("ESP-NOW sending is stuck. Wi-Fi is also used otherwise, so only a restart helps.\n");
        return;
    }
    bb::rmt::printf("ESP-NOW sending is stuck, restarting the radio\n");
    uint8_t channel = currentChannel();
    int8_t power = 0;
    bool hasPower = esp_wifi_get_max_tx_power(&power) == ESP_OK;
    packetQueueMutex_.lock();
    restarting_ = true;
    packetQueueMutex_.unlock();
    esp_now_unregister_recv_cb();
    esp_now_unregister_send_cb();
    esp_now_deinit();
    WiFi.mode(WIFI_OFF);
    delay(100);
    bool ok = startESPNow();
    if(ok) {
        if(hasPower) esp_wifi_set_max_tx_power(power);
        setChannel(channel);
        bool broadcast = broadcastAdded_;
        broadcastAdded_ = false;
        if(broadcast) addBroadcastAddress();
        linkKeysChanged();
        for(auto& k: forwardKeys_) setPeer(k.first, k.second.bytes);
        for(auto& p: tempPeers_) if(!esp_now_is_peer_exist(p.addr.byte)) setPeer(p.addr, nullptr);
    }
    packetQueueMutex_.lock();
    sendQueue_.clear();
    restarting_ = false;
    packetQueueMutex_.unlock();
    bb::rmt::printf("Radio restart %s\n", ok ? "done" : "failed");
}

bool MESPProtocol::transmitRawBroadcast(const MPacket& packet) {
    if(!broadcastAdded_) addBroadcastAddress();
    return transmitRaw(broadcastAddr, packet);
}

// ---- Channels ----

bool MESPProtocol::supportsChannelChange() {
    return espNowInitialized_ && WiFi.status() != WL_CONNECTED;
}

uint8_t MESPProtocol::currentChannel() {
    uint8_t primary = 0;
    wifi_second_chan_t second;
    if(esp_wifi_get_channel(&primary, &second) != ESP_OK) return 0;
    return primary;
}

std::vector<uint8_t> MESPProtocol::availableChannels() {
    std::vector<uint8_t> c;
    for(uint8_t i=1; i<=13; i++) c.push_back(i);
    return c;
}

bool MESPProtocol::setChannel(uint8_t channel) {
    if(!supportsChannelChange() || channel < 1 || channel > 13) return false;
    flushSendQueue();
    return esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) == ESP_OK;
}

// Spectrum: sum the airtime of every frame heard while listening on a channel.
static volatile uint32_t sniffAirtimeUS = 0;

#if !(defined(SOC_WIFI_HE_SUPPORT) && SOC_WIFI_HE_SUPPORT)
// PHY rate of a received frame in Mbit/s, and its preamble time.
static float frameRateMbps(const wifi_pkt_rx_ctrl_t& c, uint32_t& preambleUS) {
    if(c.sig_mode == 0) { // legacy (802.11b DSSS / 802.11g OFDM)
        switch(c.rate) {
        case 0:  preambleUS = 192; return 1;
        case 1:  preambleUS = 192; return 2;
        case 2:  preambleUS = 192; return 5.5;
        case 3:  preambleUS = 192; return 11;
        case 5:  preambleUS = 96;  return 2;
        case 6:  preambleUS = 96;  return 5.5;
        case 7:  preambleUS = 96;  return 11;
        case 8:  preambleUS = 20;  return 48;
        case 9:  preambleUS = 20;  return 24;
        case 10: preambleUS = 20;  return 12;
        case 11: preambleUS = 20;  return 6;
        case 12: preambleUS = 20;  return 54;
        case 13: preambleUS = 20;  return 36;
        case 14: preambleUS = 20;  return 18;
        case 15: preambleUS = 20;  return 9;
        default: preambleUS = 20;  return 6;
        }
    }
    // 802.11n: MCS 0..7 per stream at 20 MHz, long guard interval
    static const float mcsRate[8] = {6.5, 13, 19.5, 26, 39, 52, 58.5, 65};
    preambleUS = 36;
    float r = mcsRate[c.mcs % 8] * (1 + c.mcs / 8);
    if(c.cwb) r *= 2.08f;
    return r;
}
#endif

static void sniffCB(void* buf, wifi_promiscuous_pkt_type_t type) {
    const wifi_promiscuous_pkt_t* pkt = (const wifi_promiscuous_pkt_t*)buf;
#if defined(SOC_WIFI_HE_SUPPORT) && SOC_WIFI_HE_SUPPORT
    uint32_t preambleUS = 40; // no portable rate field on Wi-Fi 6 chips: assume 6 Mbit/s
    float rate = 6;
#else
    uint32_t preambleUS;
    float rate = frameRateMbps(pkt->rx_ctrl, preambleUS);
#endif
    sniffAirtimeUS += preambleUS + uint32_t(pkt->rx_ctrl.sig_len * 8 / rate);
}

bool MESPProtocol::measureSpectrum(SpectrumMeasurement& result) {
    if(!supportsChannelChange()) return false;
    const unsigned long DWELL_MS = 100;
    flushSendQueue();
    uint8_t home = currentChannel();
    result = SpectrumMeasurement();
    result.unit = SpectrumMeasurement::UNIT_PERCENT;
    result.currentChannel = home;

    wifi_promiscuous_filter_t filter = {};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_ALL;
    esp_wifi_set_promiscuous_filter(&filter);
    esp_wifi_set_promiscuous_rx_cb(sniffCB);
    esp_wifi_set_promiscuous(true);
    for(uint8_t ch: availableChannels()) {
        esp_wifi_set_channel(ch, WIFI_SECOND_CHAN_NONE);
        sniffAirtimeUS = 0;
        delay(DWELL_MS);
        float percent = sniffAirtimeUS / (DWELL_MS * 10.0f); // us / (ms * 1000) * 100
        if(percent > 100) percent = 100;
        result.channels.push_back({ch, uint16_t(2407 + 5 * ch), percent});
    }
    esp_wifi_set_promiscuous(false);
    esp_wifi_set_promiscuous_rx_cb(nullptr);
    esp_wifi_set_channel(home, WIFI_SECOND_CHAN_NONE);
    return true;
}

bool MESPProtocol::acceptsPairingRequests() {
    bool isConfigurator = (configurator_ == nullptr);
    for(auto& n: pairedNodes_) {
        if(n.isConfigurator) isConfigurator = true;
    }
    return isConfigurator;
}

void MESPProtocol::enterPairingModeIfNecessary() {
    if(acceptsPairingRequests()) addBroadcastAddress();
    else removeBroadcastAddress();
}

bool MESPProtocol::incomingPairingPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MPairingPacket& packet) {
    if((packet.type == packet.PAIRING_DISCOVERY_BROADCAST || 
        packet.type == packet.PAIRING_DISCOVERY_REPLY) &&
        acceptsPairingRequests()) {       
        //Serial.printf("Received discovery broadcast. Temporarily adding %s as a peer.\n", addr.toString().c_str());
        addTempPeer(addr);
    } else if((packet.type == packet.PAIRING_REQUEST)) {
        Serial.printf("Received pairing packet. Temporarily adding %s as a peer.\n", addr.toString().c_str());
        addTempPeer(addr);
    }

    return MProtocol::incomingPairingPacket(addr, source, seqnum, packet);
}

void MESPProtocol::addBroadcastAddress() {
    if(broadcastAdded_ == true) return;
    if(esp_now_add_peer(&broadcastPeer) != ESP_OK) {
        Serial.printf("Failed to add peer\n");
    } else {
        broadcastAdded_ = true;
    }
}

void MESPProtocol::removeBroadcastAddress() {
    if(broadcastAdded_ == false) return;
    flushSendQueue();
    if(esp_now_del_peer(broadcastAddr.byte) != ESP_OK) {
        Serial.printf("Failed to remove peer\n");
    } else {
        broadcastAdded_ = false;
    }
}

void MESPProtocol::addTempPeer(const NodeAddr& addr) {
    for(auto& t: tempPeers_) {
        if(t.addr == addr) {
            t.msAdded = millis();
            return;
        }
    }

    // a paired node, or one the bridge has a key for, is a peer of its own: not ours to remove later
    if(esp_now_is_peer_exist(addr.byte)) return;
    if(forwardKeys_.count(addr)) { setPeer(addr, forwardKeys_[addr].bytes); return; }
    esp_now_peer_info_t peerInfo = {};
    memcpy(peerInfo.peer_addr, addr.byte, 6);
    peerInfo.channel = 0;  
    peerInfo.encrypt = false;

    esp_err_t err = esp_now_add_peer(&peerInfo);
    if(err == ESP_ERR_ESPNOW_EXIST) {
        return;
    } else if(err != ESP_OK) {
        bb::rmt::printf("Failed to add temp peer %s (error 0x%x)\n", addr.toString().c_str(), err);
        return;
    }

    bb::rmt::printf("Added temp peer %s\n", addr.toString().c_str());
    tempPeers_.push_back({addr, millis()});
}

void MESPProtocol::cleanupTempPeers() {
    std::vector<TempPeer> stillTemp;
    for(auto& p: tempPeers_) {
        if(WRAPPEDDIFF(millis(), p.msAdded, ULONG_MAX) <= keepTempPeerMS_) {
            stillTemp.push_back(p);
        } else if(isPaired(p.addr)) {
            // Now a paired node: keep it as an ESP-NOW peer, we need it to send to it.
            bb::rmt::printf("Temp peer %s is now paired, keeping it as a peer.\n", p.addr.toString().c_str());
        } else if(isDiscovered(p.addr)) {
            // Still in the discovery list, a pairing request may follow. Check again later.
            stillTemp.push_back(p);
        } else {
            bb::rmt::printf("Removing temp peer %s\n", p.addr.toString().c_str());
            esp_now_del_peer(p.addr.byte);
        }
    }
    tempPeers_ = stillTemp;
}

void MESPProtocol::enqueuePacket(const NodeAddr& addr, const MPacket& packet) {
    // Called from the WiFi task -- no logging here.
    packetQueueMutex_.lock();
    if(packetQueue_.size() >= MAX_QUEUE_LENGTH) {
        packetQueue_.pop_front(); // drop the oldest; fresh control data matters more
        droppedPackets_++;
    }
    packetQueue_.push_back({addr, packet});
    auto it = sendStates_.find(addr);
    if(it != sendStates_.end()) it->second.failed = 0;   // it's there
    packetQueueMutex_.unlock();
}

bool MESPProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn, 
                                 NodeAddr& addr, MPacket& packet, 
                                 bool handleOthers, float timeout) {
    // By the clock: handling a packet can take long (a flash write), so counting passes would wait too long
    unsigned long start = millis(), timeoutMs = timeout > 0 ? (unsigned long)(timeout * 1000.0f) : 0;
    while(true) {
        std::deque<AddrAndPacket> queue;
        packetQueueMutex_.lock();
        queue.swap(packetQueue_);
        packetQueueMutex_.unlock();

        // Handle packets without holding the lock: handlers can call user callbacks, send packets, or
        // take long (e.g. a flash write), and the WiFi task must be able to keep enqueueing meanwhile.
        while(queue.size()) {
            AddrAndPacket ap = queue.front();
            queue.pop_front();

            if(fn(ap.packet, ap.addr) == true) {
                addr = ap.addr;
                packet = ap.packet;
                // Put the rest back in front of whatever arrived meanwhile, so step() handles it in order.
                if(queue.size()) {
                    packetQueueMutex_.lock();
                    packetQueue_.insert(packetQueue_.begin(), queue.begin(), queue.end());
                    packetQueueMutex_.unlock();
                }
                return true;
            } else if(handleOthers == true) {
                incomingPacket(ap.addr, ap.packet);
            }
        }
        if(millis() - start >= timeoutMs) break;
        delay(10);
    }
    return false;
}

#endif // BBR_HAS_ESPNOW
