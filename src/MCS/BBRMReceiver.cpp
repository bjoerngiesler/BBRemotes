#include "BBRMReceiver.h"
#include "BBRTypes.h"

using namespace bb;
using namespace bb::rmt;

bool MReceiver::incomingControlPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MControlPacket& packet,
                                      bool deliverInputs) {
    if(dataReceivedCB_ != nullptr) dataReceivedCB_(addr, seqnum, &packet, sizeof(packet));

    // E-stop: from any paired transmitter, primary or secondary packet, independent of the mixes. Latches.
    if(packet.estop) triggerEstop();
    if(estopLatched_ || !deliverInputs) {
        if(dataFinishedCB_ != nullptr) dataFinishedCB_(addr, seqnum);
        return true;
    }

    for(uint8_t i = 0; i<inputs_.size(); i++) {
        if(!hasMixForInput(i)) continue;

        const AxisMix& mix = mixForInput(i);
        AxisID axis1 = mix.axis1;
        AxisID axis2 = mix.axis2;

        if(packet.primary && ((axis1 >= SECONDARY_ADD && axis1 != AXIS_INVALID) || (axis2 >= SECONDARY_ADD && axis2 != AXIS_INVALID))) {
            //bb::rmt::printf("Secondary axis, but primary packet - not for us\n");
            continue;
        } else if(!packet.primary && (axis1 < SECONDARY_ADD || axis2 < SECONDARY_ADD)) {
            //bb::rmt::printf("Primary axis, but secondary packet - not for us\n");
            continue;
        }

        if(axis1 >= SECONDARY_ADD && axis1 != AXIS_INVALID) {
            axis1 -= SECONDARY_ADD;
        }
        if(axis2 >= SECONDARY_ADD && axis2 != AXIS_INVALID) {
            axis2 -= SECONDARY_ADD;
        }

        float val1, val2;

        val1 = packet.getAxis(axis1, UNIT_UNITY);
        val2 = packet.getAxis(axis2, UNIT_UNITY);
        //bb::rmt::printf("axis1: %d axis2: %d val1: %f val2: %f\n", axis1, axis2, val1, val2);

        float out = mix.compute(val1, 0, 1, val2, 0, 1);

        deliver(i, out); // honours arming (see Receiver)
    }
    if(dataFinishedCB_ != nullptr) dataFinishedCB_(addr, seqnum);
    return true;
}

float MReceiver::neutralAxisValue(AxisID axis) const {
    return defaultAxisRestValue(axis); // MControlPacket axes 11..18 are 1 bit: buttons, at rest 0
}

bool MReceiver::incomingStatePacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MStatePacket& packet) {
    printf("Incoming state packet from %s, source %d, seqnum %d!\n",
           addr.toString().c_str(), source, seqnum);
    return true;
}
