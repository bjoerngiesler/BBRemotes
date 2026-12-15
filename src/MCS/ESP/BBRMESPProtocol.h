#if !defined(BBRMESPPROTOCOL_H)
#define BBRMESPPROTOCOL_H

#include "BBRConfig.h"
#if BBR_HAS_ESPNOW

#include "../BBRMProtocol.h"
#include <esp_now.h>
#include <WiFi.h>
#include <vector>
#include <mutex>
#include <deque>
#include <map>

namespace bb {
namespace rmt {

//! Monaco-over-ESPnow Protocol
class MESPProtocol: public MProtocol {
public:
    MESPProtocol();
    virtual ~MESPProtocol() override;
	
    virtual ProtocolType protocolType() override { return MONACO_ESPNOW; }

    virtual bool init(const std::string& nodeName) override;
    virtual bool deserialize(StorageBlock& block) override;


    virtual bool discoverNodes(float timeout = 0) override;

    static void onDataSent(const unsigned char *buf, esp_now_send_status_t status);
    static void onDataReceived(const esp_now_recv_info_t *mac, const uint8_t *data, int len);

    virtual bool acceptsPairingRequests() override;

    // Channels: the Wi-Fi channel, 1..13. Not changeable while Wi-Fi is connected to an access point (then
    // the access point decides the channel).
    virtual bool supportsSpectrumMeasurement() override { return supportsChannelChange(); }
    virtual std::string channelInfo() override { return supportsChannelChange() ? "" : "Not available: follows the Wi-Fi network"; }
    //! Listens about 100 ms on each channel and reports the share of time used by received frames (percent).
    //! Takes about 1.5 s, during which ESP-NOW is off our channel.
    virtual bool measureSpectrum(SpectrumMeasurement& result) override;
    virtual bool supportsChannelChange() override;
    virtual uint8_t currentChannel() override;
    virtual std::vector<uint8_t> availableChannels() override;
    virtual bool setChannel(uint8_t channel) override;

    virtual bool step() override;

    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) override;
    virtual bool transmitRawBroadcast(const MPacket& packet) override;

    virtual bool incomingPairingPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MPairingPacket& packet) override;

    virtual void enqueuePacket(const NodeAddr& addr, const MPacket& packet);
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn, 
                               NodeAddr& addr, MPacket& packet, 
                               bool handleOthers, float timeout) override;

    virtual void setForwardKey(const NodeAddr& addr, const PairingKey& key) override;
    virtual NodeAddr radioAddress() override;


protected:
    // Encryption: every paired node is an ESP-NOW peer encrypted with its link key (ESP-NOW's CCMP, per peer).
    // An encrypted peer's unencrypted unicasts are dropped, so pairing packets go out as broadcasts, with the
    // addressee's address suffix in them.
    virtual bool pairingByBroadcast() override { return true; }
    virtual bool isOwnAddressSuffix(const uint8_t suffix[3]) override;
    virtual void linkKeysChanged() override;
    virtual unsigned maxEncryptedPeers() override { return ESP_NOW_MAX_ENCRYPT_PEER_NUM; }
    virtual void pairedNodeRemoved(const NodeAddr& addr) override;
    //! Adds addr as an ESP-NOW peer, or changes it: encrypted with key, unencrypted if key is nullptr
    bool setPeer(const NodeAddr& addr, const uint8_t* key);
    //! The key addr's packets are encrypted with: its link key, or (bridging) the key the other end sent; nullptr if none
    const uint8_t* peerKey(const NodeAddr& addr) const;
    std::map<NodeAddr, PairingKey> forwardKeys_;

    void enterPairingModeIfNecessary();
    void addBroadcastAddress();
    void removeBroadcastAddress();

    void addTempPeer(const NodeAddr& addr);
    void cleanupTempPeers();

    unsigned long keepTempPeerMS_;
    struct TempPeer {
        NodeAddr addr;
        unsigned long msAdded;
    };
    std::vector<TempPeer> tempPeers_; 
    bool broadcastAdded_;
    bool espNowInitialized_ = false;

    struct AddrAndPacket {
        NodeAddr addr;
        MPacket packet;
    };
    // Filled by the WiFi task (onDataReceived), drained by step() / waitForPacket(). Bounded, oldest dropped first.
    static const size_t MAX_QUEUE_LENGTH = 32;
    std::deque<AddrAndPacket> packetQueue_;
    unsigned int droppedPackets_ = 0;
    std::mutex packetQueueMutex_;
}; 
}; // rmt
}; // bb

#endif // BBR_HAS_ESPNOW
#endif // BBRMESPPROTOCOL_H