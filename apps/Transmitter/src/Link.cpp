#include "Link.h"
#include <glob.h>
#include <algorithm>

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
    {
        std::lock_guard<std::mutex> l(mutex_);
        status_ = LinkStatus();
        commands_.clear();
    }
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

void Link::push(const Command& c) {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back(c);
}

void Link::requestInputs() { Command c; c.type = GET_INPUTS; push(c); }
void Link::requestSetMix(uint8_t input, const AxisMix& mix) { Command c; c.type = SET_MIX; c.a = input; c.mix = mix; push(c); }
void Link::requestParameters() { Command c; c.type = GET_PARAMS; push(c); }
void Link::requestSetParameter(uint8_t group, uint8_t index, double value) { Command c; c.type = SET_PARAM; c.a = group; c.b = index; c.value = value; push(c); }
void Link::requestSetStringParameter(uint8_t group, uint8_t index, const std::string& value) { Command c; c.type = SET_STRING_PARAM; c.a = group; c.b = index; c.text = value; push(c); }
void Link::requestSaveParameters() { Command c; c.type = SAVE_PARAMS; push(c); }

std::vector<std::string> Link::serialPorts() {
    std::vector<std::string> ports;
    auto add = [&ports](const char* pattern) {
        glob_t g;
        if(glob(pattern, 0, nullptr, &g) == 0) for(size_t i = 0; i < g.gl_pathc; i++) ports.push_back(g.gl_pathv[i]);
        globfree(&g);
    };
#if defined(__APPLE__)
    add("/dev/cu.usbmodem*");
    add("/dev/cu.usbserial*");
    add("/dev/cu.wchusbserial*");
    add("/dev/cu.SLAB_USBtoUART*");
#else
    add("/dev/serial/by-id/*");      // stable, readable names (e.g. ...Espressif_USB_JTAG_serial_debug_unit...)
    if(ports.empty()) { add("/dev/ttyACM*"); add("/dev/ttyUSB*"); }
#endif
    std::sort(ports.begin(), ports.end());
    return ports;
}

const char* Link::axisName(int axis) { return axis >= 0 && axis < NUM_AXES ? AXIS_NAMES[axis] : ""; }

void Link::axisValues(const ControlInput& in, float out[NUM_AXES]) {
    auto centered = [](float v) { return (v + 1) * 0.5f; }; // -1..1 -> 0..1
    for(int i = 0; i < NUM_AXES; i++) out[i] = 0.5f;
    out[AX_JOY_H] = centered(in.leftX);
    out[AX_JOY_V] = centered(in.leftY);
    out[AX_ROT_R] = centered(in.rightY);
    out[AX_ROT_H] = centered(in.rightX);
    out[AX_POT1] = in.triggerL;
    out[AX_POT2] = in.triggerR;
    out[AX_BATT] = 1;
    static const AxisID buttonAxes[ControlInput::NUM_BUTTONS] = { AX_BTN1, AX_BTN2, AX_BTN3, AX_BTN4, AX_BTN_JOY, AX_BTN_L, AX_BTN_R, AX_BTN_CONF };
    for(int b = 0; b < ControlInput::NUM_BUTTONS; b++) out[buttonAxes[b]] = in.buttons[b] ? 1 : 0;
}

void Link::loadInputs(const NodeDescription& node) {
    std::vector<DroidInput> list;
    MixManager& mm = protocol_->mixManager(node.addr);
    for(unsigned i = 0; i < protocol_->numInputs(node.addr); i++) {
        DroidInput di;
        di.name = protocol_->inputName(node.addr, i);
        di.hasMix = mm.hasMixForInput(i);
        if(di.hasMix) di.mix = mm.mixForInput(i);
        list.push_back(di);
    }
    std::lock_guard<std::mutex> l(mutex_);
    status_.inputs = list;
    status_.inputsLoaded = true;
    status_.configVersion++;
}

void Link::copyParams(const NodeDescription& node) {
    std::vector<RemoteParameterGroup> groups = protocol_->remoteParameters(node.addr);
    std::lock_guard<std::mutex> l(mutex_);
    status_.params = groups;
    status_.paramsLoaded = true;
    status_.configVersion++;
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
    } else if(options_.ble) {
#if BBR_HAS_MONACO_BLE
        MBLEProtocol* ble = new MBLEProtocol;
        // Our node ID: created once, kept, so droids recognize us after a restart
        NodeAddr id = {};
        if(!options_.bleIdFile.empty()) {
            if(FILE* f = fopen(options_.bleIdFile.c_str(), "rb")) { if(fread(id.byte, 1, 6, f) != 6) id = NodeAddr(); fclose(f); }
            if(id.isZero()) {
                uint8_t b[6];
                for(auto& x: b) x = uint8_t(rand() >> 8);
                b[0] = (b[0] & 0xfc) | 0x02; // locally administered: can't clash with a real address
                id.fromMACAddress(b);
                if(FILE* f = fopen(options_.bleIdFile.c_str(), "wb")) { fwrite(id.byte, 1, 6, f); fclose(f); }
            }
        }
        ble->setNodeId(id);
        if(!ble->init(options_.name)) {
            delete ble;
            std::lock_guard<std::mutex> l(mutex_);
            status_.error = "Bluetooth is not available";
            return false;
        }
        protocol_ = ble;
        std::lock_guard<std::mutex> l(mutex_);
        status_.transport = "Bluetooth LE " + ble->nodeId().toString();
#else
        std::lock_guard<std::mutex> l(mutex_);
        status_.error = "This build has no Bluetooth LE";
        return false;
#endif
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
    if(!options_.stateFile.empty()) {
        // The pairing (and our copies of the droid's mixes) survive a restart; the protocol saves them on changes.
        useFileStorage(*protocol_, options_.stateFile);
        protocol_->restore();
        refreshPairedStatus();
    }
    protocol_->setTelemetryReceivedCB([this](Protocol*, const NodeAddr&, uint8_t, const Telemetry& t) {
        std::lock_guard<std::mutex> l(mutex_);
        status_.telemetry = t;
        status_.haveTelemetry = true;
        telemetryMs_ = millis();
    });
    return true;
}

void Link::applyInput(const ControlInput& in) {
    // Right stick: up/down on axis 2, left/right on axis 4 -- where the Monaco remotes put the head pitch and
    // heading from their IMU, so D-O's head follows the right stick with its default mixes. (axisValues())
    float v[NUM_AXES];
    axisValues(in, v);
    for(int i = 0; i < NUM_AXES; i++) tx_->setAxisValue(AxisID(i), v[i], UNIT_UNITY);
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
            } else if(cmd.type >= GET_INPUTS && cmd.type <= SAVE_PARAMS) {
                std::vector<NodeDescription> paired = protocol_->pairedNodes();
                if(paired.empty()) {
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.message = "Not paired with a droid";
                } else {
                    NodeDescription node = paired[0];
                    static const char* busyTexts[] = {"", "", "", "Reading mappings...", "Sending mapping...", "Reading parameters...", "Setting parameter...", "Setting parameter...", "Saving on the droid..."};
                    { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = busyTexts[cmd.type]; }
                    std::string msg;
                    if(cmd.type == GET_INPUTS) {
                        bool ok = protocol_->retrieveInputs(node);
                        if(ok) loadInputs(node);
                        msg = ok ? "Mappings read" : "Could not read the mappings";
                    } else if(cmd.type == SET_MIX) {
                        // MProtocol::sendMixes() sends every mix without waiting for replies: read back to confirm.
                        protocol_->mixManager(node.addr).setMix(cmd.a, cmd.mix);
                        protocol_->sendMixes(node);
                        for(int i = 0; i < 20; i++) { protocol_->step(); delay(5); }
                        bool ok = protocol_->retrieveInputs(node);
                        bool confirmed = ok && protocol_->mixManager(node.addr).hasMixForInput(cmd.a);
                        if(confirmed) {
                            const AxisMix& m = protocol_->mixManager(node.addr).mixForInput(cmd.a);
                            confirmed = m.axis1 == cmd.mix.axis1 && m.axis2 == cmd.mix.axis2 && m.mixType == cmd.mix.mixType &&
                                        m.interp1 == cmd.mix.interp1 && m.interp2 == cmd.mix.interp2;
                        }
                        if(ok) loadInputs(node);
                        msg = confirmed ? "Mapping applied" : "The droid did not confirm the mapping";
                    } else if(cmd.type == GET_PARAMS) {
                        bool ok = protocol_->retrieveParameters(node);
                        if(ok) copyParams(node);
                        msg = ok ? "Parameters read" : "Could not read the parameters";
                    } else if(cmd.type == SET_PARAM || cmd.type == SET_STRING_PARAM) {
                        bool ok = cmd.type == SET_PARAM ? protocol_->setRemoteParameter(node, cmd.a, cmd.b, cmd.value)
                                                        : protocol_->setRemoteStringParameter(node, cmd.a, cmd.b, cmd.text);
                        copyParams(node); // the cache holds the droid's actual value either way
                        msg = ok ? "Parameter set" : "The droid rejected the value (out of range or read-only?)";
                    } else if(cmd.type == SAVE_PARAMS) {
                        msg = protocol_->saveRemoteParameters(node) ? "Saved on the droid" : "Saving on the droid failed";
                    }
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.busy = false;
                    status_.message = msg;
                }
            } else if(cmd.type == UNPAIR_ALL) {
                std::vector<NodeDescription> nodes = protocol_->pairedNodes();
                for(auto& n: nodes) protocol_->unpairFrom(n);
                std::lock_guard<std::mutex> l(mutex_);
                status_.message = "Unpaired";
                status_.haveTelemetry = false;
                status_.inputsLoaded = status_.paramsLoaded = false;
                status_.inputs.clear();
                status_.params.clear();
                status_.configVersion++;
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

    if(!options_.stateFile.empty()) protocol_->saveNow(); // a change from the last second may still be pending
    delete protocol_;
    protocol_ = nullptr;
    tx_ = nullptr;
    satLink_.end();
}
