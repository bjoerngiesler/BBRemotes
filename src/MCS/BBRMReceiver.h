#if !defined(BBRMRECEIVER_H)
#define BBRMRECEIVER_H

#include "../BBRReceiver.h"
#include "BBRMPacket.h"

namespace bb {
namespace rmt {

//! Monaco Protocol Receiver
class MReceiver: public Receiver {
public:
	virtual bool incomingControlPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MControlPacket& packet);
	virtual bool incomingStatePacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MStatePacket& packet);

protected:
	//! Buttons (the 1-bit axes, also of the secondary remote) are neutral when released (0), all others centered.
	virtual float neutralAxisValue(AxisID axis) const override;
};

}; // rmt
}; // bb

#endif // BBRMRECEIVER_H