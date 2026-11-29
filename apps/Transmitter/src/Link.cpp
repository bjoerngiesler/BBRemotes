#include "Link.h"

using namespace bb::rmt;

// Monaco transmitter axes (fixed 0..18) and where the gamepad goes. Same axis numbers as NewRemote's left
// remote, so droids set up for it (e.g. D-O's default mixes) work unchanged.
enum Axis : AxisID {
    AX_JOY_H = 0, AX_JOY_V = 1, AX_ROT_R = 2, AX_ROT_P = 3, AX_ROT_H = 4,
    AX_ACC_X = 5, AX_ACC_Y = 6, AX_ACC_Z = 7, AX_POT1 = 8, AX_POT2 = 9, AX_BATT = 10,
    AX_BTN1 = 11, AX_BTN2 = 12, AX_BTN3 = 13, AX_BTN4 = 14, AX_BTN_JOY = 15, AX_BTN_L = 16, AX_BTN_R = 17, AX_BTN_CONF = 18
};
static const char* const AXIS_NAMES[19] = {
    "JoyH", "JoyV", "RotR", "RotP", "RotH", "AccX", "AccY", "AccZ", "Pot1", "Pot2",
    "Batt", "Btn1", "Btn2", "Btn3", "Btn4", "BtnJoy", "BtnL", "BtnR", "BtnConf"
};

bool Link::start(const LinkOptions& options) {
    options_ = options;
    stop_ = false;
    thread_ = std::thread([this] { run(); });
    return true;
}

void Link::stop() {
    stop_ = true;
    if(thread_.joinable()) thread_.join();
}

void Link::setInput(const ControlInput& input) {
    std::lock_guard<std::mutex> l(mutex_);
    input_ = input;
    inputMs_ = millis();
}

void Link::requestDiscovery() {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back({DISCOVER, {}});
}

void Link::requestPairing(const DiscoveredNode& node) {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back({PAIR, node});
}

void Link::requestUnpairAll() {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back({UNPAIR_ALL, {}});
}

LinkStatus Link::status() {
    std::lock_guard<std::mutex> l(mutex_);
    LinkStatus s = status_;
    s.telemetryAgeMs = s.haveTelemetry ? millis() - telemetryMs_ : 0;
    return s;
}

bool Link::setupProtocol() {
    if(!options_.satDevice.empty()) {
        if(!satLink_.openDevice(options_.satDevice.c_str())) {
            std::lock_guard<std::mutex> l(mutex_);
            status_.error = "Could not open " + options_.satDevice;
            return false;
        }
        MSatProtocol* sat = new MSatProtocol;
        if(!sat->init(options_.name, &satLink_)) { delete sat; return false; }
        protocol_ = sat;
        std::lock_guard<std::mutex> l(mutex_);
        status_.transport = "SatBridge " + options_.satDevice;
    } else {
        MUDPProtocol* udp = new MUDPProtocol;
        if(!options_.udpInterface.empty()) udp->setInterface(options_.udpInterface.c_str());
        if(!udp->init(options_.name)) {
            delete udp;
            std::lock_guard<std::mutex> l(mutex_);
            status_.error = "Could not start UDP";
            return false;
        }
        protocol_ = udp;
        std::lock_guard<std::mutex> l(mutex_);
        status_.transport = "UDP " + udp->localAddress().toString();
    }

    tx_ = protocol_->createTransmitter();
    for(AxisID i = 0; i < 19; i++) tx_->setAxisName(i, AXIS_NAMES[i]);
    protocol_->setTelemetryReceivedCB([this](Protocol*, const NodeAddr&, uint8_t, const Telemetry& t) {
        std::lock_guard<std::mutex> l(mutex_);
        status_.telemetry = t;
        status_.haveTelemetry = true;
        telemetryMs_ = millis();
    });
    return true;
}

void Link::applyInput(const ControlInput& in) {
    tx_->setAxisValue(AX_JOY_H, in.leftX, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_JOY_V, in.leftY, UNIT_UNITY_CENTERED);
    // Right stick: up/down on axis 2, left/right on axis 4 -- where the Monaco remotes put the head pitch and
    // heading from their IMU, so D-O's head follows the right stick with its default mixes.
    tx_->setAxisValue(AX_ROT_R, in.rightY, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_ROT_P, 0, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_ROT_H, in.rightX, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_ACC_X, 0, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_ACC_Y, 0, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_ACC_Z, 0, UNIT_UNITY_CENTERED);
    tx_->setAxisValue(AX_POT1, in.triggerL, UNIT_UNITY);
    tx_->setAxisValue(AX_POT2, in.triggerR, UNIT_UNITY);
    tx_->setAxisValue(AX_BATT, 1, UNIT_UNITY);
    static const AxisID buttonAxes[ControlInput::NUM_BUTTONS] = { AX_BTN1, AX_BTN2, AX_BTN3, AX_BTN4, AX_BTN_JOY, AX_BTN_L, AX_BTN_R, AX_BTN_CONF };
    for(int b = 0; b < ControlInput::NUM_BUTTONS; b++) tx_->setAxisValue(buttonAxes[b], in.buttons[b] ? 1 : 0, UNIT_UNITY);
}

void Link::refreshPairedStatus() {
    std::lock_guard<std::mutex> l(mutex_);
    const auto& nodes = protocol_->pairedNodes();
    status_.paired = !nodes.empty();
    status_.pairedName = nodes.empty() ? "" : std::string(nodes[0].name);
    if(nodes.size() > 1) status_.pairedName += " +" + std::to_string(nodes.size() - 1);
}

void Link::run() {
    if(!setupProtocol()) return;
    {
        std::lock_guard<std::mutex> l(mutex_);
        status_.ready = true;
    }

    while(!stop_) {
        // Commands from the UI. They block this thread (discovery takes seconds), never the UI.
        Command cmd;
        bool haveCmd = false;
        {
            std::lock_guard<std::mutex> l(mutex_);
            if(!commands_.empty()) { cmd = commands_.front(); commands_.pop_front(); haveCmd = true; }
        }
        if(haveCmd) {
            if(cmd.type == DISCOVER) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Searching for droids..."; status_.discovered.clear(); }
                protocol_->discoverNodes(3);
                std::vector<DiscoveredNode> found;
                for(unsigned i = 0; i < protocol_->numDiscoveredNodes(); i++) {
                    const NodeDescription& d = protocol_->discoveredNode(i);
                    if(d.isReceiver) found.push_back({std::string(d.name), d});
                }
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = false;
                status_.discovered = found;
                status_.message = found.empty() ? "No droids found" : "Found " + std::to_string(found.size()) + " droid(s)";
            } else if(cmd.type == PAIR) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Pairing with " + cmd.node.name + "..."; }
                bool ok = protocol_->pairWith(cmd.node.descr);
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = false;
                status_.message = ok ? "Paired with " + cmd.node.name : "Pairing with " + cmd.node.name + " failed";
            } else if(cmd.type == UNPAIR_ALL) {
                std::vector<NodeDescription> nodes = protocol_->pairedNodes();
                for(auto& n: nodes) protocol_->unpairFrom(n);
                std::lock_guard<std::mutex> l(mutex_);
                status_.message = "Unpaired";
                status_.haveTelemetry = false;
            }
            refreshPairedStatus();
        }

        // Current input, or neutral values if the UI stopped delivering it.
        ControlInput in;
        bool stale;
        {
            std::lock_guard<std::mutex> l(mutex_);
            stale = inputMs_ == 0 || millis() - inputMs_ > INPUT_TIMEOUT_MS;
            if(!stale) in = input_;
            status_.inputStale = stale;
        }
        applyInput(in); // default-constructed = neutral

        protocol_->step();
        delay(2);
    }

    delete protocol_;
    protocol_ = nullptr;
}
