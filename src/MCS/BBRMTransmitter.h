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

    /**
     * Remote pair mode, for a transmitter that is a whole Monaco pair (e.g. a handheld: left half = primary,
     * right half = secondary). It starts with the 19 axes of one remote. addAxis() takes the other half's, in
     * order, each named "R" + the name of its counterpart (rename those first, then add): axis NUM_PRIMARY + n
     * is axis n of the secondary remote, with that axis's bit depth. Once all 19 are there, every transmit()
     * also sends a secondary packet (primary = false), as the right remote of a pair would; receivers map its
     * axes as SECONDARY_ADD + n. Other axes can't be added.
     */
    virtual AxisID addAxis(const std::string& name, uint8_t bitDepth) override;
    bool sendsSecondary() const { return axes_.size() == 2 * NUM_PRIMARY; }

    static const uint8_t NUM_PRIMARY = 19;
};
}; // rmt
}; // bb

#endif // BBRMTRANSMITTER_H