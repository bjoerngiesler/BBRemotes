#include "LeftSubsys.h"
#include "Actions.h"
#include "RemoteSubsys.h"
#include "UI/UI.h"
#include "Config.h"

#include <MCS/BBRMTransmitter.h>
#include <MCS/BBRMProtocol.h>

LeftSubsys LeftSubsys::inst;

static bool isMonacoProto(Protocol* p) {
    if(p == nullptr) return false;
    ProtocolType t = p->protocolType();
    return t == MONACO_XBEE || t == MONACO_UDP || t == MONACO_ESPNOW || t == MONACO_BLE;
}

Result LeftSubsys::initialize() {
    receiver_ = nullptr;
    interSetupComplete_ = false;
    return Subsystem::initialize("left", "Left Subsystem", help_.c_str());
}

Result LeftSubsys::start() {
    UI::ui.start();
    RemoteSubsys::inst.setCurrentChangedCB([this](Protocol *p){setupCurrent(p);});
    setupCurrent(RemoteSubsys::inst.interremoteProtocol());
    if(RemoteSubsys::inst.currentProtocol() != RemoteSubsys::inst.interremoteProtocol())
        setupCurrent(RemoteSubsys::inst.currentProtocol());
    return Subsystem::start();
}

Result LeftSubsys::stop() { 
    return Subsystem::stop();
}

Result LeftSubsys::step() {
    Input::inst.update();

    // The screen is drawn in four parts on consecutive cycles: each part every 4th cycle, as before, but no
    // single cycle draws everything.
    int part = Runloop::runloop.getSequenceNumber() % 4;
    if(part == 0) {
        static uint8_t seqnum;
        UI::ui.leftRemoteVis()->visualizeFromInput();
        UI::ui.updateLeftSeqnum(seqnum++);
    }
    UI::ui.drawGUI(part);

    if(transmitter_ == nullptr) return RES_SUBSYS_HW_DEPENDENCY_MISSING;
    //bb::printf("Updating transmitter in left\n");
    // Actions on buttons and held actions; buttons with an action are sent as not pressed
    Actions::inst.step();
    for(int b = 0; b < 5; b++) Input::inst.setButtonSuppressed(Input::Button(b), Actions::inst.suppressed(b));
    // The primary flag goes on the remote that is primary (remote.rightPrimary); the right remote's packets get
    // theirs in dataReceivedCB()
    if(isMonacoProto(currentProto_)) {
        bool wantPrimary = !RemoteSubsys::inst.rightIsPrimary();
        if(((MProtocol*)currentProto_)->areTransmittersPrimary() != wantPrimary) ((MProtocol*)currentProto_)->setTransmittersArePrimary(wantPrimary);
    }
    Input::inst.updateTransmitter(transmitter_);

    LRBase::step();

    return RES_OK;
}

void LeftSubsys::setupCurrent(Protocol* p) {
    if(p == nullptr) {
        bb::printf("p is nullptr!\n");
        return;
    }

    ProtocolType type = p->protocolType();
    switch(type) {
    case MONACO_XBEE:
    case MONACO_UDP:
    case MONACO_ESPNOW:
    case MONACO_BLE:
        ((MProtocol*)p)->setPacketSource(MPacket::PACKET_SOURCE_LEFT_REMOTE);
        ((MProtocol*)p)->setTransmittersArePrimary(!RemoteSubsys::inst.rightIsPrimary());
        ((MProtocol*)p)->setNodeCameAliveCB([this](const NodeAddr& a, const MPairingPacket& p){nodeCameAlive(a,p);});
        break;
    default:
        break;
    }

    // Sends two control packets per frame (ours and the right remote's) and receives as many: see setControlAcks()
    if(type == MONACO_XBEE) ((MXBProtocol*)p)->setControlAcks(false);

    RemoteSubsys::inst.interremoteProtocol()->setTelemetryReceivedCB(nullptr);
    p->setTelemetryReceivedCB([](Protocol* p, const NodeAddr& a, uint8_t s, const Telemetry& t) {UI::ui.visualizeFromTelemetry(p, a, s, t);});

    transmitter_ = p->createTransmitter();
    if(transmitter_ != nullptr) Input::inst.setupAxesFromTransmitter(transmitter_);

    if(p == RemoteSubsys::inst.interremoteProtocol()) {
        receiver_ = p->createReceiver();
        if(receiver_ != nullptr) {
            receiver_->setDataReceivedCallback([this](const NodeAddr& addr, uint8_t seqnum, const void* data, uint8_t len){dataReceivedCB(addr, seqnum, data, len);});
            // Required for every receiver. When the right remote goes silent we simply stop forwarding its packets.
            p->setCommTimeoutWatchdog(0.25, [](Protocol*, float) { bb::printf("Right remote: comm timeout\n"); });
        }
        interSetupComplete_ = true;
    }

    if(p->requiresConnection() && p->isConnected() == false) {
        bb::printf("Connecting\n");
        p->connect();
    }

    currentProto_ = p;
    bb::printf("Left remote now using new protocol of type %c\n", currentProto_->protocolType());
    bb::printf("Receiver: 0x%x, transmitter: 0x%x\n", receiver_, transmitter_);

    // Last: the request carries our roles (transmitter, receiver), and packets that arrive meanwhile (a droid's
    // COMEALIVE) need currentProto_
    if(type == MONACO_XBEE || type == MONACO_UDP || type == MONACO_ESPNOW || type == MONACO_BLE)
        p->rePairWithConnected(true, false, false);
}

void LeftSubsys::dataReceivedCB(const NodeAddr& addr, uint8_t seqnum, const void* data, uint8_t len) {
    static unsigned long lastDataReceivedMS = 0;

    lastDataReceivedMS = millis();
    if(transmitter_ == nullptr) return;
    if(RemoteSubsys::inst.interremoteProtocol() == nullptr) return;
    ProtocolType type = RemoteSubsys::inst.interremoteProtocol()->protocolType();
    if(type != MONACO_XBEE && type != MONACO_ESPNOW && type != MONACO_UDP && type != MONACO_BLE) {   // all carry MControlPacket
        bb::printf("Can't forward or visualize packets from protocol %c!\n", type);
        return;
    }

    if(len != sizeof(MControlPacket)) {
        bb::printf("Wrong packet size %d, MControlPacket is %d\n", len, sizeof(MControlPacket));
        return;
    }

    MControlPacket* p = (MControlPacket*)data;

    UI::ui.rightRemoteVis()->visualizeFromControlPacket(*p);
    UI::ui.updateRightSeqnum(seqnum);
    MControlPacket forward = *p;
    forward.primary = RemoteSubsys::inst.rightIsPrimary();   // the right remote doesn't know its role
    Actions::inst.processRightPacket(forward);   // its buttons with an action fire it here, and go out as not pressed
    ((MTransmitter*)transmitter_)->transmitRawControlPacket(forward);
} 

void LeftSubsys::nodeCameAlive(const NodeAddr& addr, const MPairingPacket& packet) {
    // During our channel change, paired nodes announce themselves on the new channel -- no re-pairing then.
    if(RemoteSubsys::inst.channelChangeInProgress()) return;
    // The right remote reports for duty: give it our settings (once it has settled).
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    if(inter != nullptr && inter->isPaired(addr)) RemoteSubsys::inst.requestRightSync(1500);
    if(currentProto_->isPaired(addr))
        currentProto_->rePairWithConnected(packet.pairingPayload.discovery.isReceiver, packet.pairingPayload.discovery.isTransmitter, packet.pairingPayload.discovery.isConfigurator);
    // A paired node came back with another protocol version (new firmware on one side): the library ignores it
    // from now on, so say which side needs the update.
    MProtocol::PairingError ve = ((MProtocol*)currentProto_)->versionError(addr);
    if(ve == MProtocol::PAIRING_ERROR_NONE && inter != nullptr && inter != currentProto_) ve = ((MProtocol*)inter)->versionError(addr);
    if(ve != MProtocol::PAIRING_ERROR_NONE) {
        bool droid = packet.pairingPayload.discovery.isReceiver;
        if(ve == MProtocol::PAIRING_ERROR_PEER_TOO_OLD) UI::ui.showMessage(droid ? "Droid firmware\ntoo old" : "Update the\nright remote", 0, Display::LIGHTRED1);   // no delay: the loop must keep running
        else UI::ui.showMessage(droid ? "Droid firmware\nnewer: update\nthis remote" : "Update this\nremote", 0, Display::LIGHTRED1);   // no delay: the loop must keep running
    }
}
