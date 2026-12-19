#if !defined(BBRMPROTOCOL_H)
#define BBRMPROTOCOL_H

#include "../BBRProtocol.h"
#include "../BBRCrypto.h"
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

    virtual bool discoverNodes(float timeout = 0) override;   // 0: 5 s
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

    /**
     * Pairing keys (see BBRCrypto.h, doc/Security.md). A droid has one key: pairings prove it, and transport
     * encryption comes from it. A remote's own key is its default password's: pairWith() uses it unless
     * setNextPairingKey() gave another one (another builder's droid). Compiled in with BBR_PAIRING_KEY (32 hex
     * digits, from scripts/bbr_pairing_key.py), else set here. Without a key the node can't pair.
     */
    virtual bool supportsPairingKeys() override { return true; }
    virtual void setPairingKey(const PairingKey& key) override;
    /**
     * The key new Monaco protocols start with: BBR_PAIRING_KEY if compiled in, else none until an application
     * sets one (a remote's default password, Monaco Deck's settings, the simulator's --password). Existing
     * protocols keep theirs: call setPairingKey() on them too.
     */
    static void setDefaultPairingKey(const PairingKey& key) { defaultKey() = key; }
    static const PairingKey& defaultPairingKey() { return defaultKey(); }
    virtual const PairingKey& pairingKey() const override { return ownKey_; }
    //! The key for the next pairWith() only (and, on XBee, for discovery until then): another builder's droid.
    virtual void setNextPairingKey(const PairingKey& key) override { nextKey_ = key; }
    //! The key ID the node announced in the last challenge (after PAIRING_ERROR_WRONG_PASSWORD: ask for its password)
    uint32_t lastChallengeKeyID() const { return lastChallengeKeyID_; }
    //! The key a paired node's link uses, or nullptr
    /**
     * Bridges (SatBridge): the link key of a node the other end of the serial line has paired with, so that the
     * radio encrypts what it forwards to that node and decrypts what comes from it (ESP-NOW). An invalid key
     * removes it. MSatProtocol sends its link keys to the bridge; other protocols ignore this.
     */
    virtual void setForwardKey(const NodeAddr& addr, const PairingKey& key) {}
    //! This node's address on the radio, as peers see it (zero if unknown). A bridge tells MSatProtocol.
    virtual NodeAddr radioAddress() { return NodeAddr(); }
    /**
     * Radios with one key for everything (XBee): for a while, encrypt with `key` (invalid key: not at all)
     * instead of with the paired nodes' key -- searching and pairing need this. active false ends it.
     * MSatProtocol does this through its bridge; radios with per-peer keys ignore it.
     */
    virtual void overrideRadioKey(bool active, const PairingKey& key = PairingKey()) {}
    const PairingKey* linkKey(const NodeAddr& addr) const { auto it = linkKeys_.find(addr); return it == linkKeys_.end() ? nullptr : &it->second; }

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
    virtual bool sendAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value) override;
    virtual bool requestTelemetryStream(const NodeDescription& node, uint8_t rateHz, uint8_t* channels = nullptr, uint8_t* parts = nullptr) override;
    virtual bool sendTelemetryStreamRequest(const NodeDescription& node, uint8_t rateHz) override;


    //! Asks a droid to reset its latched E-stop (only works if the droid allows it, see Receiver::setRemoteEstopReset()).
    virtual bool requestEstopReset(const NodeDescription& node) override;

    //! Why the last pairWith() failed (PAIRING_ERROR_NONE if it succeeded). The codes: Protocol::PairingError.
    virtual PairingError lastPairingError() const override { return lastPairingError_; }
    /**
     * A paired node that announced another protocol version (in its came-alive or discovery packets, or a pairing
     * reply): e.g. the droid got new firmware, the remote didn't. Its packets are ignored (except pairing) until
     * the versions match again. PAIRING_ERROR_PEER_TOO_OLD / _TOO_NEW, or PAIRING_ERROR_NONE if it matches or
     * isn't known; pairingErrorText() says what to do.
     */
    virtual PairingError versionError(const NodeAddr& addr) const override;
    //! The Monaco protocol version a node announced in discovery (MONACO_PROTOCOL_VERSION for BLE, which doesn't say).
    uint8_t discoveredProtocolVersion(const NodeAddr& addr) const { auto it = discoveredVersions_.find(addr); return it == discoveredVersions_.end() ? 0 : it->second; }

protected:
    // Transport hooks for pairing keys
    //! True: a pairing's link key is derived from the droid's key and both nonces (each pairing its own key; a
    //! later password change doesn't break it). False (XBee: one key per radio): the link uses the droid's key.
    virtual bool derivesLinkKeys() { return true; }
    //! True if an encrypted peer drops unencrypted frames (ESP-NOW): pairing packets then go as broadcasts.
    virtual bool pairingByBroadcast() { return false; }
    //! Whether `suffix` (a pairing packet's target, see addressSuffix()) is our own address's. Transports that
    //! send pairing packets as broadcasts must implement it.
    virtual bool isOwnAddressSuffix(const uint8_t suffix[3]) { return true; }
    //! Called when link keys change (paired, unpaired, loaded): the transport sets up encryption.
    virtual void linkKeysChanged() {}
    //! The transport's limit on encrypted peers (0: none)
    virtual unsigned maxEncryptedPeers() { return 0; }
    virtual void pairedNodeRemoved(const NodeAddr& addr) override;
    bool sendPairingPacket(const NodeAddr& addr, MPacket& packet);
    //! A pairing packet's target: the first 3 bytes of SHA-256 over the address's 8 bytes
    static void addressSuffix(const NodeAddr& addr, uint8_t out[3]);
    PairingKey ownKey_, nextKey_;
    static PairingKey& defaultKey();
    uint32_t lastChallengeKeyID_ = 0;
    std::map<NodeAddr, PairingKey> linkKeys_;
    struct PendingChallenge { uint8_t nonce[MPairingPacket::NONCE_SIZE]; uint8_t rolesByte; MaxlenString name; bool asConfigurator, asTransmitter, asReceiver; unsigned long sinceMS; };
    std::map<NodeAddr, PendingChallenge> challenges_;
    bool isPairedAsConfigurator(const NodeAddr& addr);
    bool isPairedAsTransmitter(const NodeAddr& addr);
    PairingError lastPairingError_ = PAIRING_ERROR_NONE;
    std::map<NodeAddr, uint8_t> discoveredVersions_;
    std::map<NodeAddr, uint8_t> announcedVersions_; //!< the last protocol version every node told us, paired or not
    void noteVersion(const NodeAddr& addr, uint8_t version);
    bool handleActionRequest(const NodeAddr& addr, MConfigPacket& packet);
    struct HeartbeatState { uint8_t value = 0; unsigned long changedMS = 0; bool valid = false; };
    std::map<NodeAddr, HeartbeatState> heartbeats_, secondaryHeartbeats_; // primary and secondary packets apart
    bool controlPaused_ = false;
    struct ControlPause {
        ControlPause(MProtocol* p);
        ~ControlPause() { p_->controlPaused_ = before_; }
        MProtocol* p_;
        bool before_;
    };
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
    void stepComealive();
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

	MPacket::PacketSource source_ = MPacket::PACKET_SOURCE_LEFT_REMOTE;
    bool primary_ = true;
    bool sentComealive_;
    //! A droid that has lost its pairing (firmware upload) depends on its partner hearing the COMEALIVE, and a
    //! broadcast can get lost, or the partner is switched on later. So it is repeated until somebody has paired,
    //! with pauses that double up to COMEALIVE_MAX_MS. Not after an unpairing: that one was wanted.
    static constexpr unsigned long COMEALIVE_MAX_MS = 30000;
    bool repeatComealive_ = true;
    unsigned long comealiveMS_ = 0, comealivePauseMS_ = 2000;
};

}; // rmt
}; // bb

#endif // BBRMPROTOCOL_H