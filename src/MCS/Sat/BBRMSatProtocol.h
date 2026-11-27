#if !defined(BBRMSATPROTOCOL_H)
#define BBRMSATPROTOCOL_H

#include "../BBRMProtocol.h"

namespace bb {
namespace rmt {

//! Monaco-over-Serial Satellite Protocol
class MSatProtocol: public MProtocol {
public:
    MSatProtocol();

    virtual bool init(const std::string& nodeName) override;
    bool init(HardwareSerial* ser);

    virtual ProtocolType protocolType() override { return MONACO_SAT; }

    virtual bool acceptsPairingRequests() override { return false; }

    virtual bool serialize(StorageBlock& block) override { return false; }
    virtual bool deserialize(StorageBlock& block) override { return false; }

    // The satellite link is receive-only: no transmitter.
    virtual Transmitter* createTransmitter(uint8_t transmitterType=0) override { return nullptr; }

    virtual bool discoverNodes(float timeout = 5) override { return false; }

    virtual bool step() override;
    virtual bool sendPacket(const NodeAddr& addr, MPacket& packet, bool bumpSeqnum=true) override { return false; }
    virtual bool sendBroadcastPacket(MPacket& packet, bool bumpSeqnum=true) override { return false; }

    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr& )> fn, 
                               NodeAddr& addr, MPacket& packet, 
                               bool handleOthers, float timeout) override;


    virtual void printInfo() override;

protected:
    std::string serialRecStr_;
    HardwareSerial* ser_;
};

};
};

#endif // BBRMSATPROTOCOL_H