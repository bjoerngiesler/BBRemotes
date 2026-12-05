#if !defined(BBRMRECEIVER_H)
#define BBRMRECEIVER_H

#include "../BBRReceiver.h"
#include "BBRMPacket.h"

namespace bb {
namespace rmt {

//! Monaco Protocol Receiver
class MReceiver: public Receiver {
public:
	//! Handles the E-stop bit and the raw data callback always; feeds the inputs only if `deliverInputs` (false for
	//! secondary packets while the primary link is down, or from a transmitter whose control loop has stopped).
	virtual bool incomingControlPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MControlPacket& packet,
	                                   bool deliverInputs = true);
	virtual bool incomingStatePacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MStatePacket& packet);

protected:
	//! Buttons (the 1-bit axes, also of the secondary remote) are neutral when released (0), all others centered.
	virtual float neutralAxisValue(AxisID axis) const override;
};

}; // rmt
}; // bb

#endif // BBRMRECEIVER_H