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
    virtual bool sendPacket(const NodeAddr& addr, MPacket& packet, bool bumpSeqnum=true) = 0;
    virtual bool sendBroadcastPacket(MPacket& packet, bool bumpSeqnum=true) = 0;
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

    using Protocol::sendMixes;
    virtual bool sendMixes(const NodeDescription& descr) override;


protected:
    bool isPairedAsConfigurator(const NodeAddr& addr);

    std::function<void(const NodeAddr&, const MPacket&)> packetReceivedCB_;
    std::function<void(const NodeAddr&, const MPairingPacket&)> nodeCameAliveCB_;

    uint32_t pairingSecret_;
	MPacket::PacketSource source_ = MPacket::PACKET_SOURCE_LEFT_REMOTE;
    bool primary_ = true;
    bool sentComealive_;
};

}; // rmt
}; // bb

#endif // BBRMPROTOCOL_H