#include "RightSubsys.h"
#include "RemoteSubsys.h"
#include "Config.h"

#include <MCS/BBRMProtocol.h>


RightSubsys RightSubsys::inst;

Result RightSubsys::initialize() {
    return Subsystem::initialize("right", "Right Subsystem", help_.c_str());
}

Result RightSubsys::start() {
    return Subsystem::start();
}

Result RightSubsys::stop() { 
    return Subsystem::stop();
}

// A Monaco protocol as the right remote uses it
static Transmitter* rightTransmitter(Protocol* p) {
    switch(p->protocolType()) {
    case MONACO_XBEE:
    case MONACO_UDP:
    case MONACO_ESPNOW:
    case MONACO_BLE:
        ((MProtocol*)p)->setPacketSource(MPacket::PACKET_SOURCE_RIGHT_REMOTE);
        ((MProtocol*)p)->setTransmittersArePrimary(false);
        break;
    default:
        break;
    }
    return p->createTransmitter();
}

Result RightSubsys::step() {
    // Follow changes of the current protocol (create/load at runtime), not just the one at boot.
    if(currentProto_ != nullptr && currentProto_ != RemoteSubsys::inst.currentProtocol()) {
        bb::printf("Current protocol changed\n");
        currentProto_ = nullptr;
        transmitter_ = nullptr;
    }
    if(currentProto_ == nullptr) {
        currentProto_ = RemoteSubsys::inst.currentProtocol();
        if(currentProto_ == nullptr) {
            bb::printf("currentProtocol is nullptr!");
            return RES_SUBSYS_HW_DEPENDENCY_MISSING;
        }
        currentProto_->addDestroyCB([this](Protocol *p){protocolDestroyed(p);});

        transmitter_ = rightTransmitter(currentProto_);
        // Also on the link to the left remote while another setup is active: without a transmitter it has no role
        // there, and the left remote ignores it when searching. Pairing then makes that link the current one.
        Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
        if(inter != nullptr && inter != currentProto_) rightTransmitter(inter);
        Input::inst.setupAxesFromTransmitter(transmitter_);
        bb::printf("Right remote now using new protocol of tye %c\n", currentProto_->protocolType());
    }

    Input::inst.update();

    if(transmitter_ == nullptr) return RES_SUBSYS_HW_DEPENDENCY_MISSING;
    Input::inst.updateTransmitter(transmitter_);

    LRBase::step();

    return RES_OK;
}

void RightSubsys::protocolDestroyed(Protocol* p) {
    if(p == currentProto_) {
        transmitter_ = nullptr;
        currentProto_ = nullptr;
    }
}