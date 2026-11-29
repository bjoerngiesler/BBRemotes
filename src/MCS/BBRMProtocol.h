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
    virtual bool pairWith(const NodeDescription& descr) override;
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
    struct __attribute__ ((packed)) StoredSettings {
        uint8_t source;   // byte 0: MPacket::PacketSource
        uint8_t primary;  // byte 1: transmitters are primary (0/1)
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


protected:
    bool isPairedAsConfigurator(const NodeAddr& addr);
    //! Answers a parameter request (server side). Returns false for an ERROR reply.
    bool handleParameterRequest(const NodeAddr& addr, MConfigPacket& packet);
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