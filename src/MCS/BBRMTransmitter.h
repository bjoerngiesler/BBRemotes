#if !defined(BBRMTRANSMITTER_H)
#define BBRMTRANSMITTER_H

#include "../BBRTransmitter.h"
#include "BBRMProtocol.h"

namespace bb {
namespace rmt {

class MProtocol;

//! Monaco Protocol Transmitter
class MTransmitter: public TransmitterBase<MProtocol> {
public:
    MTransmitter(MProtocol* proto);
    virtual bool canAddAxes() override { return false; };

    virtual bool transmit() override;
    virtual bool transmitRawControlPacket(const MControlPacket& packet);
};
}; // rmt
}; // bb

#endif // BBRMTRANSMITTER_H