#if !defined(BBRMPROTOCOL_H)
#define BBRMPROTOCOL_H

#include "../BBRProtocol.h"
#include "BBRMPacket.h"

namespace bb {
namespace rmt {

//! Monaco Protocol
class MProtocol: public Protocol {
public:
    enum TransmitterTypes {
        LEFT_TX = 0,
        RIGHT_TX = 1
    };

    MProtocol();

    virtual ProtocolType protocolType() override { return INVALID_PROTOCOL; }

    virtual bool serialize(StorageBlock& block) override;
    virtual bool deserialize(StorageBlock& block) override;

    virtual Transmitter* createTransmitter(uint8_t transmitterType=0) override;
    virtual Receiver* createReceiver() override;

    virtual uint8_t numTransmitterTypes() override { return 2; }
    virtual uint8_t numChannels(uint8_t transmitterType) override { return 19; }

    virtual bool discoverNodes(float timeout = 5) override;
    //! Pairs; if the node was discovered on another channel, pairs there and then moves it to ours ("adopting" it).
    virtual bool pairWith(const NodeDescription& descr) override;
    virtual bool changeChannel(uint8_t channel, float timeout = 3.0f) override;
    using Protocol::unpairFrom;
    virtual bool unpairFrom(const NodeDescription& node, bool asTransmitter, bool asReceiver, bool asConfigurator) override;

    virtual bool receiverSideMixing() override { return true; }
    using Protocol::retrieveInputs;
    virtual bool retrieveInputs(const NodeDescription& descr) override;
    using Protocol::retrieveMixes;
    virtual bool retrieveMixes(const NodeDescription& descr) override;

    virtual bool step() override;
    //! Stamp (sequence number, source, CRC) and send. Transports implement transmitRaw() instead.
    virtual bool sendPacket(const NodeAddr& addr, MPacket& packet, bool bumpSeqnum=true);
    virtual bool sendBroadcastPacket(MPacket& packet, bool bumpSeqnum=true);
    //! Send a packet exactly as it is (already stamped) -- implemented by each transport. Also used for
    //! forwarding, where the packet must keep its original sequence number, source and CRC.
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) = 0;
    virtual bool transmitRawBroadcast(const MPacket& packet) = 0;

    /**
     * Forward mode, for bridges (see SatBridge): every received packet goes to `cb` and nothing else
     * happens with it -- no pairing, no config replies, no comealive of our own. Send with transmitRaw().
     * nullptr turns forward mode off.
     */
    void setForwardMode(std::function<void(const NodeAddr&, const MPacket&)> cb) { forwardCB_ = cb; }
    bool isForwarding() const { return forwardCB_ != nullptr; }
    //! A bridge relays others' control packets; it must not send its own (they'd come from the same address).
    virtual bool transmitsOwnPackets() override { return !isForwarding(); }
    virtual void bumpSeqnum();
    virtual uint8_t seqnum() override { return seqnum_; }

    void sendComealive();

    void setPacketSource(MPacket::PacketSource src) { source_ = src; }
	MPacket::PacketSource packetSource() { return source_; }

    virtual bool sendTelemetry(const Telemetry& telem) override;
    virtual bool sendTelemetry(const NodeAddr& configuratorAddr, const Telemetry& telem) override;

    void setTransmittersArePrimary(bool p) { primary_ = p; if(transmitter_ != nullptr) transmitter_->setPrimary(p); }
    bool areTransmittersPrimary() { return primary_; }

    void setPairingSecret(uint32_t secret) { pairingSecret_ = secret; }

    void setPacketReceivedCB(std::function<void(const NodeAddr&, const MPacket&)> cb) { packetReceivedCB_ = cb; }
    void setNodeCameAliveCB(std::function<void(const NodeAddr&, const MPairingPacket&)> cb) { nodeCameAliveCB_ = cb; }

    virtual bool incomingPacket(const NodeAddr& addr, const MPacket& packet);
	virtual bool incomingConfigPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, MConfigPacket& packet);
	virtual bool incomingPairingPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MPairingPacket& packet);
	virtual bool incomingStatePacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MStatePacket& packet);
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr& )> fn, 
                               NodeAddr& addr, MPacket& packet, 
                               bool handleOthers, float timeout) = 0;

    virtual void describe(ProtocolDescription& desc) override;

    //! MProtocol's part of StorageBlock::protocolSpecific -- the single definition of its format, used by
    //! serialize(), deserialize() and describeStored(). Subclasses store nothing beyond this (so far).
    struct BBR_PACKED StoredSettings {
        uint8_t source;   // byte 0: MPacket::PacketSource
        uint8_t primary;  // byte 1: transmitters are primary (0/1)
        uint8_t channel;  // byte 2: radio channel, 0 = the transport's default (older blocks have 0 here)
    };
    //! Decodes the protocol-specific bytes of a stored Monaco protocol into `details`, without an instance.
    static void describeStored(const uint8_t* protocolSpecific, std::vector<std::pair<std::string,std::string>>& details);

    virtual bool retrieveParameters(const NodeDescription& node) override;
    virtual bool retrieveParameterValues(const NodeDescription& node) override;
    using Protocol::setRemoteParameter;
    virtual bool setRemoteParameter(const NodeDescription& node, uint8_t group, uint8_t index, double value) override;
    using Protocol::setRemoteStringParameter;
    virtual bool setRemoteStringParameter(const NodeDescription& node, uint8_t group, uint8_t index, const std::string& value) override;
    virtual bool saveRemoteParameters(const NodeDescription& node) override;

    using Protocol::sendMixes;
    virtual bool sendMixes(const NodeDescription& descr) override;

    virtual bool retrieveTelemetryChannels(const NodeDescription& node, std::vector<RemoteTelemetryChannel>& channels) override;
    virtual bool retrieveModel(const NodeDescription& node, uint8_t& droidType, std::string& modelName) override;
    virtual bool retrieveVersion(const NodeDescription& node, NodeVersion& version) override;
    virtual bool retrieveActions(const NodeDescription& node, std::vector<RemoteActionGroup>& groups) override;
    virtual bool performAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value, bool* state = nullptr) override;
    virtual bool requestTelemetryStream(const NodeDescription& node, uint8_t rateHz, uint8_t* channels = nullptr, uint8_t* parts = nullptr) override;


    //! Asks a droid to reset its latched E-stop (only works if the droid allows it, see Receiver::setRemoteEstopReset()).
    bool resetRemoteEstop(const NodeDescription& node);

    //! Why the last pairWith() failed (PAIRING_ERROR_NONE if it succeeded).
    enum PairingError { PAIRING_ERROR_NONE, PAIRING_ERROR_TIMEOUT, PAIRING_ERROR_REFUSED, PAIRING_ERROR_PEER_TOO_OLD, PAIRING_ERROR_PEER_TOO_NEW };
    PairingError lastPairingError() const { return lastPairingError_; }
    static const char* pairingErrorText(PairingError e);
    /**
     * A paired node that announced another protocol version (in its came-alive or discovery packets, or a pairing
     * reply): e.g. the droid got new firmware, the remote didn't. Its packets are ignored (except pairing) until
     * the versions match again. PAIRING_ERROR_PEER_TOO_OLD / _TOO_NEW, or PAIRING_ERROR_NONE if it matches or
     * isn't known; pairingErrorText() says what to do.
     */
    PairingError versionError(const NodeAddr& addr) const;
    //! The Monaco protocol version a node announced in discovery (MONACO_PROTOCOL_VERSION for BLE, which doesn't say).
    uint8_t discoveredProtocolVersion(const NodeAddr& addr) const { auto it = discoveredVersions_.find(addr); return it == discoveredVersions_.end() ? 0 : it->second; }

protected:
    bool isPairedAsConfigurator(const NodeAddr& addr);
    bool isPairedAsTransmitter(const NodeAddr& addr);
    PairingError lastPairingError_ = PAIRING_ERROR_NONE;
    std::map<NodeAddr, uint8_t> discoveredVersions_;
    std::map<NodeAddr, uint8_t> announcedVersions_; //!< the last protocol version every node told us, paired or not
    void noteVersion(const NodeAddr& addr, uint8_t version);
    bool handleActionRequest(const NodeAddr& addr, MConfigPacket& packet);
    struct HeartbeatState { uint8_t value = 0; unsigned long changedMS = 0; bool valid = false; };
    std::map<NodeAddr, HeartbeatState> heartbeats_, secondaryHeartbeats_; // primary and secondary packets apart
    //! Takeover (see Protocol::activeTransmitter()): since when an inactive transmitter holds a button, in its
    //! primary and its secondary packets. True once it has been held for the takeover hold time.
    std::map<NodeAddr, unsigned long> holdStartPrimary_, holdStartSecondary_;
    bool takeoverHeld(const NodeAddr& addr, const MControlPacket& c);
    //! After a takeover: the new transmitter's packets don't reach the inputs while buttons are still held.
    bool releasePendingPrimary_ = false, releasePendingSecondary_ = false;
    //! True if the packet's heartbeat counter hasn't changed for longer than the comm timeout (see S5).
    bool heartbeatStalled(std::map<NodeAddr, HeartbeatState>& states, const NodeAddr& addr, const MControlPacket& c);
    //! How long pairWith() waits for the pairing reply, in seconds.
    virtual float pairingReplyTimeout() { return 0.5f; }

    // Channels
    uint8_t storedChannel_ = 0; // 0 = transport default
    enum ChannelState : uint8_t { CHANNEL_IDLE, CHANNEL_SWITCH_PENDING, CHANNEL_TRIAL };
    ChannelState channelState_ = CHANNEL_IDLE;
    uint8_t trialChannel_ = 0, previousChannel_ = 0;
    unsigned long trialStartMS_ = 0, lastTrialComealiveMS_ = 0, trialTimeoutMS_ = 0;
    NodeAddr channelConfigurator_ = {};
    bool handleChannelRequest(const NodeAddr& addr, MConfigPacket& packet);
    void stepChannelChange();
    void commitChannel(uint8_t channel);
    //! Two-phase move of the given nodes and ourselves to `channel` (see Protocol::changeChannel()).
    bool moveNodesToChannel(const std::vector<NodeDescription>& nodes, uint8_t channel, float timeout);
    bool pairWithOnCurrentChannel(const NodeDescription& descr);
    void discoverOnCurrentChannel(MPacket& discoveryPacket, float timeout);
    void sendComealiveNow();
    MPacket makeComealivePacket();
    //! Answers a parameter request (server side). Returns false for an ERROR reply.
    bool handleParameterRequest(const NodeAddr& addr, MConfigPacket& packet);

    // Extended telemetry: streams this node sends (one per subscriber), frames being received
    bool handleTelemetryRequest(const NodeAddr& addr, MConfigPacket& packet);
    void stepTelemetryStreams();
    bool incomingTelemetryPacket(const NodeAddr& addr, const MTelemetryPacket& packet);
    struct TelemetryStream {
        NodeAddr addr;
        uint8_t rateHz = 0;
        uint8_t frame = 0;
        unsigned long leaseUntil = 0, lastFrameMS = 0;
    };
    std::vector<TelemetryStream> telemStreams_;
    struct TelemetryAssembly { TelemetryFrame frame; bool active = false; };
    std::map<NodeAddr, TelemetryAssembly> telemAssembly_;
    bool handleStringRequest(const NodeAddr& addr, MConfigPacket& packet, ParameterGroup& g, Parameter& p);
    //! Reads a string parameter of another node chunk by chunk, checking that it didn't change in between.
    bool readRemoteString(const NodeAddr& addr, uint8_t group, uint8_t index, std::string& value);
    //! A string value being received from a configurator, applied after its last chunk (key: group << 8 | index).
    struct StringStaging {
        std::string buf;
        uint8_t totalLength = 0, checksum = 0;
        bool applied = false;
    };
    std::map<uint16_t, StringStaging> stringStaging_;
    //! Sends a config request and waits for the reply of the same type for which `isReply` holds; retries on
    //! timeout. Returns true for REPLY_OK, false for REPLY_ERROR (no retry) or if every try timed out.
    bool configRequest(const NodeAddr& addr, const MConfigPacket& request,
                       std::function<bool(const MConfigPacket&)> isReply, MConfigPacket& reply);

    std::function<void(const NodeAddr&, const MPacket&)> packetReceivedCB_;
    std::function<void(const NodeAddr&, const MPacket&)> forwardCB_;
    void stampPacket(MPacket& packet) { packet.seqnum = seqnum_; packet.source = source_; packet.crc = packet.calculateCRC(); }
    std::function<void(const NodeAddr&, const MPairingPacket&)> nodeCameAliveCB_;

    uint32_t pairingSecret_;
	MPacket::PacketSource source_ = MPacket::PACKET_SOURCE_LEFT_REMOTE;
    bool primary_ = true;
    bool sentComealive_;
};

}; // rmt
}; // bb

#endif // BBRMPROTOCOL_H