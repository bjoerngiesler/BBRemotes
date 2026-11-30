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
     * right half = secondary): every transmit() then also sends a secondary packet (primary = false) with the
     * values set here, as the right remote of a pair would. Receivers map its axes as SECONDARY_ADD + n.
     */
    void setSendsSecondary(bool on) { sendsSecondary_ = on; }
    bool sendsSecondary() const { return sendsSecondary_; }
    //! Axis value of the secondary packet, 0..1 (UNIT_UNITY). Default 0.5.
    void setSecondaryAxisValue(AxisID axis, float value) { if(axis < NUM_SECONDARY) secondary_[axis] = value; }

protected:
    static const uint8_t NUM_SECONDARY = 19;
    bool sendsSecondary_ = false;
    float secondary_[NUM_SECONDARY];
};
}; // rmt
}; // bb

#endif // BBRMTRANSMITTER_H