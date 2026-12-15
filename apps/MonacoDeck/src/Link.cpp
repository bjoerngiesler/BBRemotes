#include "Link.h"
#include "MCS/BBRMTransmitter.h"
#include <cerrno>
#include <cstring>
#include <algorithm>

using namespace bb::rmt;

// Axes: the library's default layout (AXIS_JOY_H ..., BBRTypes.h), as on Monaco Remotes, so droids set up for
// the remotes (e.g. D-O's default mixes) work unchanged.

// ================================================================================================
// UI thread: starting, stopping, requests
// ================================================================================================

bool Link::start(const LinkOptions& options) {
    options_ = options;
    stop_ = false;
    {
        std::lock_guard<std::mutex> l(mutex_);
        status_ = LinkStatus();
        status_.streamRateHz = telemRate_;
        droid_ = DroidInfo();
        droidChanged_ = true;
        commands_.clear();
        basePlayback_.setWraps({0, 0, 0, 360});   // speed, pitch, roll, heading
        channelPlayback_.clear();
        telemRateSent_ = 0;
        frameMs_ = 0;
    }
    modelRequested_ = false;   // a new protocol: ask the droid again, and request the stream again
    connectTryMs_ = 0;
    bridgeLine_.clear();
    thread_ = std::thread([this] { run(); });
    return true;
}

void Link::stop() {
    stop_ = true;
    if(thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> l(mutex_);
    status_ = LinkStatus();
    status_.transport = "Not connected";
    droid_ = DroidInfo();
    droidChanged_ = true;
}

void Link::setInput(const ControlInput& input) {
    std::lock_guard<std::mutex> l(mutex_);
    input_ = input;
    inputMs_ = millis();
}

void Link::push(const Command& c) {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back(c);
}

void Link::requestResetEstop() { Command c; c.type = RESET_ESTOP; push(c); }
void Link::requestDiscovery() { Command c; c.type = DISCOVER; push(c); }
void Link::requestPairing(const DiscoveredNode& node, const PairingKey& key) { Command c; c.type = PAIR; c.node = node; c.key = key; push(c); }
void Link::setPairingKey(const PairingKey& key) { Command c; c.type = SET_KEY; c.key = key; push(c); }
void Link::requestUnpairAll() { Command c; c.type = UNPAIR_ALL; push(c); }
void Link::requestInputs() { Command c; c.type = GET_INPUTS; push(c); }
void Link::requestSetMix(uint8_t input, const AxisMix& mix) { Command c; c.type = SET_MIX; c.a = input; c.mix = mix; push(c); }
void Link::requestParameters() { Command c; c.type = GET_PARAMS; push(c); }
void Link::requestSetParameter(uint8_t group, uint8_t index, double value) { Command c; c.type = SET_PARAM; c.a = group; c.b = index; c.value = value; push(c); }
void Link::requestSetStringParameter(uint8_t group, uint8_t index, const std::string& value) { Command c; c.type = SET_STRING_PARAM; c.a = group; c.b = index; c.text = value; push(c); }
void Link::requestSaveParameters() { Command c; c.type = SAVE_PARAMS; push(c); }
void Link::requestModelInfo() { Command c; c.type = GET_MODEL; push(c); }
void Link::requestActions() { Command c; c.type = GET_ACTIONS; push(c); }
void Link::requestAction(uint8_t group, uint8_t index, ActionValue value) { Command c; c.type = DO_ACTION; c.a = group; c.b = index; c.value = value; push(c); }
void Link::requestSpectrum() { Command c; c.type = MEASURE; push(c); }
void Link::requestChannel(uint8_t channel) { Command c; c.type = SET_CHANNEL; c.a = channel; push(c); }

void Link::holdAction(uint8_t group, uint8_t index) {
    std::lock_guard<std::mutex> l(mutex_);
    holdGroup_ = group; holdIndex_ = index; holdMs_ = millis();
}

void Link::setTelemetryRate(int hz) {
    std::lock_guard<std::mutex> l(mutex_);
    telemRate_ = hz;
    status_.streamRateHz = hz;
}

LinkStatus Link::status() {
    std::lock_guard<std::mutex> l(mutex_);
    if(droidChanged_ || !droidSnapshot_) {   // the droid's details changed: a new snapshot, the old one stays valid
        droidSnapshot_ = std::make_shared<const DroidInfo>(droid_);
        droidChanged_ = false;
    }
    LinkStatus s = status_;
    s.droid = droidSnapshot_;
    s.pending = int(commands_.size()) + (running_ ? 1 : 0);
    s.telemetryAgeMs = s.haveTelemetry ? millis() - telemetryMs_ : 0;
    return s;
}

bool Link::playbackChannels(unsigned long nowMs, std::vector<float>& values, float* delayMs) {
    std::lock_guard<std::mutex> l(mutex_);
    if(frameMs_ == 0 || nowMs - frameMs_ > 1000) return false;
    if(delayMs) *delayMs = channelPlayback_.delayMs();
    return channelPlayback_.sample(nowMs, values);
}

bool Link::playbackBase(unsigned long nowMs, Telemetry& t, float* delayMs) {
    std::lock_guard<std::mutex> l(mutex_);
    if(!status_.haveTelemetry || nowMs - telemetryMs_ > 1000) return false;
    std::vector<float> v;
    if(!basePlayback_.sample(nowMs, v) || v.size() < 4) return false;
    t = status_.telemetry;
    t.speed = v[0]; t.imuPitch = v[1]; t.imuRoll = v[2]; t.imuHeading = v[3];
    if(delayMs) *delayMs = basePlayback_.delayMs();
    return true;
}

std::vector<std::string> Link::serialPorts() {
    return hostSerialPorts();
}

const char* Link::axisName(int axis) { return axis >= 0 && axis < NUM_AXES ? defaultAxisName(AxisID(axis)) : ""; }

// The handheld as a Monaco remote pair: by default the left half is the primary remote (by default it drives),
// the right half the secondary one (the dome); in.rightPrimary swaps them, for the other hand. The orientation
// goes with the primary. Buttons 1-4 sit where A, B, X, Y sit: 1 bottom, 2 right, 3 left, 4 top -- on the left
// half the D-pad, on the right half the face buttons.
void Link::axisValues(const ControlInput& in, float out[2 * NUM_AXES]) {
    auto centered = [](float v) { return (v + 1) * 0.5f; };             // -1..1 -> 0..1
    auto degrees = [](float d) { return (d + 180.0f) / 360.0f; };       // -180..180 -> 0..1
    auto button = [&in](int b) { return in.buttons[b] ? 1.0f : 0.0f; };
    for(int i = 0; i < 2 * NUM_AXES; i++) out[i] = 0.5f;               // e.g. acceleration: untouched, neutral
    float* l = in.rightPrimary ? out + NUM_AXES : out;
    float* r = in.rightPrimary ? out : out + NUM_AXES;
    if(in.haveIMU) {
        out[AXIS_ROT_R] = degrees(in.roll);
        out[AXIS_ROT_P] = degrees(in.pitch);
        out[AXIS_ROT_H] = degrees(in.heading);
    }
    // Left half
    l[AXIS_JOY_H] = centered(in.leftX);
    l[AXIS_JOY_V] = centered(in.leftY);
    l[AXIS_POT1] = in.pots[0][0];
    l[AXIS_POT2] = in.pots[0][1];
    l[AXIS_BATT] = 1;
    l[AXIS_BTN1] = button(ControlInput::DPAD_DOWN);
    l[AXIS_BTN2] = button(ControlInput::DPAD_RIGHT);
    l[AXIS_BTN3] = button(ControlInput::DPAD_LEFT);
    l[AXIS_BTN4] = button(ControlInput::DPAD_UP);
    // Buttons 5-8 (stick button, then the three a remote has at the top): each half from its own side --
    // stick click, shoulder button, trigger (pressed past halfway), the upper back paddle. Start isn't a button
    // here: it is part of the E-stop combo (L1 + R1 + Start), and View opens the menu.
    l[AXIS_BTN_JOY] = button(ControlInput::LEFT_STICK);
    l[AXIS_BTN_L] = button(ControlInput::L1);
    l[AXIS_BTN_R] = in.triggerL > 0.5f ? 1.0f : 0.0f;
    l[AXIS_BTN_CONF] = button(ControlInput::PADDLE_L4);
    // Right half
    r[AXIS_JOY_H] = centered(in.rightX);
    r[AXIS_JOY_V] = centered(in.rightY);
    r[AXIS_POT1] = in.pots[1][0];
    r[AXIS_POT2] = in.pots[1][1];
    r[AXIS_BATT] = 1;
    r[AXIS_BTN1] = button(ControlInput::A);
    r[AXIS_BTN2] = button(ControlInput::B);
    r[AXIS_BTN3] = button(ControlInput::X);
    r[AXIS_BTN4] = button(ControlInput::Y);
    r[AXIS_BTN_JOY] = button(ControlInput::RIGHT_STICK);
    r[AXIS_BTN_L] = button(ControlInput::R1);
    r[AXIS_BTN_R] = in.triggerR > 0.5f ? 1.0f : 0.0f;
    r[AXIS_BTN_CONF] = button(ControlInput::PADDLE_R4);
}

// ================================================================================================
// Status helpers (any thread; they take the mutex)
// ================================================================================================

void Link::fail(const std::string& error) {
    fprintf(stderr, "%s\n", error.c_str());
    std::lock_guard<std::mutex> l(mutex_);
    status_.error = error;
}

void Link::setMessage(const std::string& message) {
    std::lock_guard<std::mutex> l(mutex_);
    status_.message = message;
}

void Link::setTransport(const std::string& transport) {
    std::lock_guard<std::mutex> l(mutex_);
    status_.transport = transport;
}

void Link::beginBusy(const std::string& text, bool measuring) {
    std::lock_guard<std::mutex> l(mutex_);
    status_.busy = true;
    status_.busyText = text;
    if(measuring) status_.measuring = true;
}

void Link::endBusy(const std::string& message) {
    std::lock_guard<std::mutex> l(mutex_);
    endBusyLocked(message);
}

void Link::endBusyLocked(const std::string& message) {
    status_.busy = status_.measuring = false;
    if(!message.empty()) status_.message = message;
}

DroidInfo& Link::editDroid() {
    droidChanged_ = true;
    return droid_;
}

// ================================================================================================
// Link thread: setting up the protocol
// ================================================================================================

// One path for every protocol: made by the transport's function, then set up by what the protocol says it does
// (a Monaco one: MProtocol; mixes on the droid or here; connections or not), not by which transport it is -- so a
// protocol from a plugin gets the same treatment as the built-in ones.
bool Link::setupProtocol() {
    if(!options_.unavailable.empty()) { fail(options_.unavailable); return false; }   // before touching the pairing file
    if(options_.protocol != INVALID_PROTOCOL) proto_ = setupFactory();
    else proto_ = !options_.satDevice.empty() ? setupSat() : options_.ble ? setupBLE() : setupUDP();
    if(proto_ == nullptr) return false;
    droidMixes_ = proto_->receiverSideMixing();
    proto_->setPairingKey(options_.pairingKey);   // protocols without keys ignore it

    // what connecting is doing, for the status line (Bluetooth connects can take long)
    if(BLEProtocol* ble = dynamic_cast<BLEProtocol*>(proto_)) ble->setProgressCallback([this](const std::string& what) {
        std::lock_guard<std::mutex> l(mutex_);
        status_.busyText = what;
    });
    tx_ = proto_->createTransmitter();
    if(tx_ == nullptr) { fail("The protocol has no transmitter"); return false; }
    if(droidMixes_) adoptDroidMixing();
    else adoptTransmitterMixing();
    proto_->setTelemetryReceivedCB([this](Protocol*, const NodeAddr& from, uint8_t, const Telemetry& t) {
        std::lock_guard<std::mutex> l(mutex_);
        telemetryFrom_ = from;
        status_.telemetry = t;
        status_.haveTelemetry = true;
        telemetryMs_ = millis();
        // no sender clock in base telemetry: rebuilt from the (steady) arrivals (heading wraps at 360 degrees)
        basePlayback_.pushRegular(telemetryMs_, {t.speed, t.imuPitch, t.imuRoll, t.imuHeading});
    });
    // no model query for droids that aren't Monaco: refreshPairedStatus() picks theirs (Sphero by the droid's
    // name, Droid Depot: R2)
    refreshPairedStatus();
    if(proto_->requiresConnection() && !proto_->pairedNodes().empty()) connectDroid();   // the droid paired last time, if it is on
    return true;
}

// Mixes live on the droid: our axes are one half's, named as the Monaco remotes' (a Monaco transmitter also sends
// the other half, as the secondary remote: applyInput())
void Link::adoptDroidMixing() {
    for(AxisID i = 0; i < NUM_AXES; i++) tx_->setAxisName(i, defaultAxisName(i));
    if(!options_.stateFile.empty()) {
        // The pairing (and our copies of the droid's mixes) survive a restart; the protocol saves them on changes.
        useFileStorage(*proto_, options_.stateFile);
        proto_->restore();
    }
    proto_->setTelemetryFrameCallback([this](const NodeAddr&, const TelemetryFrame& f) { onTelemetryFrame(f); });
}

// Mixes live here, on our side (the commercial droids): the transmitter has both halves' axes, 0..18 the left half
// (as for Monaco), 19..37 the right half ("R" + name). Default mixes for the droids we know; others start unmapped.
void Link::adoptTransmitterMixing() {
    // Transmitters may start without axes: add the left half's too (renaming only would fail, and the right half
    // would land on 0..18).
    for(AxisID i = 0; i < NUM_AXES; i++) if(!tx_->setAxisName(i, defaultAxisName(i))) tx_->addAxis(defaultAxisName(i), 8);
    for(AxisID i = 0; i < NUM_AXES; i++) tx_->addAxis(std::string("R") + defaultAxisName(i), 8);
    if(!options_.stateFile.empty()) {
        useFileStorage(*proto_, options_.stateFile);
        proto_->restore();
        for(auto& n: proto_->pairedNodes()) {
            if(proto_->mixManager(n.addr).numMixes() == 0) setCommercialMixes(n.addr);
            else addNewCommercialMixes(n.addr);
        }
    }
}

// A protocol by type, from ProtocolFactory: the commercial droids, or one a plugin registered
Protocol* Link::setupFactory() {
    const ProtocolType type = options_.protocol;
    if(!ProtocolFactory::isProtocolTypeRegistered(type)) { fail(std::string("No protocol of type '") + char(type) + "' (plugin missing?)"); return nullptr; }
    Protocol* p = ProtocolFactory::getOrCreateProtocol(type);
    const bool commercial = type == SPHERO_BLE || type == DROIDDEPOT_BLE;
    std::string error;
    if(p != nullptr && options_.configure && !options_.configure(p, error)) {
        ProtocolFactory::destroyProtocol(&p);
        fail(error.empty() ? std::string("Could not set up the protocol of type '") + char(type) + "'" : error);
        return nullptr;
    }
    if(p == nullptr || !p->init(options_.name)) {
        if(p != nullptr) ProtocolFactory::destroyProtocol(&p);
        fail(commercial ? "Bluetooth LE for commercial droids is not available here (so far on Linux only)"
                        : std::string("Could not start the protocol of type '") + char(type) + "'");
        return nullptr;
    }
    fromFactory_ = true;
    setTransport(type == SPHERO_BLE ? "Sphero (Bluetooth LE)" : type == DROIDDEPOT_BLE ? "Droid Depot (Bluetooth LE)"
                 : !options_.protocolName.empty() ? options_.protocolName : std::string("Protocol '") + char(type) + "'");
    return p;
}

// Monaco through a SatBridge on a serial port (a SatBridge board, or a Monaco remote switched to bridge mode)
MProtocol* Link::setupSat() {
    if(!satLink_.openDevice(options_.satDevice.c_str())) {
        int e = errno;
        std::string error = "Could not open " + options_.satDevice + ": " + strerror(e);
#if defined(__linux__)
        if(e == EACCES) error += " -- add yourself to the group \"dialout\" (see the README) and log in again";
#endif
        fail(error);
        return nullptr;
    }
    if(!options_.satCommand.empty()) {
        // A Monaco remote as the bridge: switch it into bridge mode with its radio (it may still be booting)
        ::printf("Sending to the bridge: %s\n", options_.satCommand.c_str());
        setTransport("Starting the bridge on " + options_.satDevice + "...");
        bool ok = MSatProtocol::startRemoteBridge(&satLink_, options_.satCommand, 30,
                                                  [](const std::string& line) { ::printf("[bridge] %s\n", line.c_str()); });
        if(!ok) {
            fail("The remote on " + options_.satDevice + " didn't confirm bridge mode");
            return nullptr;
        }
    }
    MSatProtocol* sat = new MSatProtocol;
    if(!sat->init(options_.name, &satLink_)) { delete sat; return nullptr; }
    // The bridge's own text (status and timing lines of a remote as the bridge) goes to the log
    sat->setOtherTextCallback([this](char c) {
        if(c == '\n') { if(!bridgeLine_.empty()) ::printf("[bridge] %s\n", bridgeLine_.c_str()); bridgeLine_.clear(); }
        else if(c != '\r' && bridgeLine_.size() < 300) bridgeLine_ += c;
    });
    setTransport("SatBridge " + options_.satDevice);
    return sat;
}

// Monaco over Bluetooth LE
MProtocol* Link::setupBLE() {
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
        fail("Bluetooth is not available");
        return nullptr;
    }
    setTransport("Bluetooth LE " + ble->nodeId().toString());
    return ble;
#else
    fail("This build has no Bluetooth LE");
    return nullptr;
#endif
}

// Monaco over UDP (droids or SimBridge on Wi-Fi, or this computer only)
MProtocol* Link::setupUDP() {
    MUDPProtocol* udp = new MUDPProtocol;
    if(!options_.udpInterface.empty()) udp->setInterface(options_.udpInterface.c_str());
    if(!udp->init(options_.name)) {
        delete udp;
        fail("Could not start UDP");
        return nullptr;
    }
    setTransport("UDP " + udp->localAddress().toString());
    return udp;
}

bool Link::connectDroid() {
    beginBusy("Connecting...");
    bool ok = proto_->connect();
    connectTryMs_ = millis();
    endBusy(ok ? "Connected" : "Droid not reachable -- trying again");
    return ok;
}

// The handheld's default mapping for a commercial droid (others: none, the user maps them): left stick drives (up/down speed, left/right turn), the
// right stick turns the dome, A/B/X/Y (and the right stick's click) play sounds / animations; on Droid Depot
// A/B/X play the three sounds and Y is the accessory; on Sphero droids the left D-pad switches stance and lights
void Link::setCommercialMixes(const NodeAddr& addr) {
    const ProtocolType type = proto_->protocolType();
    if(type != SPHERO_BLE && type != DROIDDEPOT_BLE) return;
    const AxisID R = NUM_AXES;   // first axis of the right half
    MixManager& mm = proto_->mixManager(addr);
    auto set = [&](const char* input, AxisID axis, Interpolator ip) {
        InputID in = proto_->inputWithName(addr, input);
        if(in != INPUT_INVALID) mm.setMix(in, AxisMix(axis, ip));
    };
    set(INPUT_NAME_SPEED, AXIS_JOY_V, INTERP_LIN_CENTERED);
    // Droid Depot turns the other way round from the stick, Sphero doesn't (tested, as on Monaco Remotes)
    set(INPUT_NAME_TURN_RATE, AXIS_JOY_H, type == DROIDDEPOT_BLE ? INTERP_LIN_CENTERED_INV : INTERP_LIN_CENTERED);
    // Sphero's dome only takes positions: the right stick sets the angle (and it springs back to the front). On BB-8
    // and BB-9E it looks around: standing, the droid turns up to 90 degrees, and back. Inputs a droid doesn't have
    // (BB-8, BB-9E: emotes) are skipped.
    if(type == SPHERO_BLE) set(INPUT_NAME_DOME_ANGLE, R + AXIS_JOY_H, INTERP_LIN_CENTERED);
    else set(INPUT_NAME_DOME_RATE, R + AXIS_JOY_H, INTERP_LIN_CENTERED);
    const char* fourth = type == DROIDDEPOT_BLE ? "Accessory" : INPUT_NAME_EMOTE_3;
    const char* emotes[] = {INPUT_NAME_EMOTE_0, INPUT_NAME_EMOTE_1, INPUT_NAME_EMOTE_2, fourth, INPUT_NAME_EMOTE_4};
    const AxisID buttons[] = {AxisID(R + AXIS_BTN1), AxisID(R + AXIS_BTN2), AxisID(R + AXIS_BTN3), AxisID(R + AXIS_BTN4), AxisID(R + AXIS_BTN_JOY)};
    for(int i = 0; i < 5; i++) set(emotes[i], buttons[i], INTERP_LIN_POSITIVE);
    // Sphero: the left D-pad. Down: R2 stance; right: light colour; left: R2 logic displays; up: R2 holoprojector /
    // BB-8 back light
    for(auto& b: spheroButtons()) set(b.first, b.second, INTERP_LIN_POSITIVE);
}

// A stored Sphero setup from before inputs were added: map those, leave the user's other mixes alone
void Link::addNewCommercialMixes(const NodeAddr& addr) {
    if(proto_->protocolType() != SPHERO_BLE) return;
    MixManager& mm = proto_->mixManager(addr);
    // the stance and light buttons
    for(auto& b: spheroButtons()) {
        InputID in = proto_->inputWithName(addr, b.first);
        if(in != INPUT_INVALID && !mm.mixForInput(in).isValid()) mm.setMix(in, AxisMix(b.second, INTERP_LIN_POSITIVE));
    }
    // BB-8 / BB-9E looking around: the right stick, as R2's dome
    SpheroProtocol* sp = static_cast<SpheroProtocol*>(proto_);
    InputID look = proto_->inputWithName(addr, INPUT_NAME_DOME_ANGLE);
    if(SpheroProtocol::isBall(sp->model(addr)) && look != INPUT_INVALID && !mm.mixForInput(look).isValid())
        mm.setMix(look, AxisMix(AxisID(NUM_AXES + AXIS_JOY_H), INTERP_LIN_CENTERED));
}

const std::vector<std::pair<const char*, AxisID>>& Link::spheroButtons() {
    static const std::vector<std::pair<const char*, AxisID>> B = {
        {SpheroProtocol::INPUT_NAME_STANCE, AXIS_BTN1}, {SpheroProtocol::INPUT_NAME_LIGHT_COLOR, AXIS_BTN2},
        {SpheroProtocol::INPUT_NAME_LIGHT_LOGIC, AXIS_BTN3}, {SpheroProtocol::INPUT_NAME_LIGHT_HOLO, AXIS_BTN4},
        {SpheroProtocol::INPUT_NAME_LIGHT_BACK, AXIS_BTN4}};
    return B;
}

// ================================================================================================
// Link thread: the loop
// ================================================================================================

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
            running_ = haveCmd;   // with the pop, so pending never reads 0 in between
        }
        if(haveCmd) {
            runCommand(cmd);
            refreshPairedStatus();
            refreshChannelStatus();
            std::lock_guard<std::mutex> l(mutex_);
            running_ = false;
        }
        // the bridge may report in or change its channel at any time
        if(millis() - channelStatusMs_ > 250) { refreshChannelStatus(); channelStatusMs_ = millis(); }

        stepInput();
        stepLinkStats();
        stepModelQuery();
        stepTelemetryStream();
        stepHold();
        stepConnection();
        updateBattery();

        proto_->step();
        delay(2);
    }

    if(!options_.stateFile.empty()) proto_->saveNow(); // a change from the last second may still be pending
    if(fromFactory_) ProtocolFactory::destroyProtocol(&proto_);
    else delete proto_;
    proto_ = nullptr;
    tx_ = nullptr;
    satLink_.end();
}

void Link::runCommand(const Command& c) {
    switch(c.type) {
    case DISCOVER:    cmdDiscover(); break;
    case PAIR:        cmdPair(c); break;
    case SET_KEY:     proto_->setPairingKey(c.key); break;
    case UNPAIR_ALL:  cmdUnpairAll(); break;
    case RESET_ESTOP: cmdResetEstop(); break;
    case GET_MODEL:   cmdGetModel(); break;
    case GET_ACTIONS:
    case DO_ACTION:   cmdActions(c); break;
    case GET_INPUTS:
    case SET_MIX:
    case GET_PARAMS:
    case SET_PARAM:
    case SET_STRING_PARAM:
    case SAVE_PARAMS: cmdConfig(c); break;
    case MEASURE:     cmdMeasure(); break;
    case SET_CHANNEL: cmdSetChannel(c.a); break;
    }
}

// Current input, or neutral values if the UI stopped delivering it
void Link::stepInput() {
    ControlInput in;
    bool stale;
    {
        std::lock_guard<std::mutex> l(mutex_);
        stale = inputMs_ == 0 || millis() - inputMs_ > INPUT_TIMEOUT_MS;
        if(!stale) in = input_;
        status_.inputStale = stale;
    }
    // E-stop: the button (one click: sent for at least ESTOP_MIN_MS) or L1+R1+Start (while held). While it
    // is on we also send neutral values -- commercial droids don't know the E-stop bit.
    bool combo = in.buttons[ControlInput::L1] && in.buttons[ControlInput::R1] && in.buttons[ControlInput::START];
    if(estopClick_.exchange(false)) tx_->setEstop(true);
    tx_->setEstop(combo);
    if(tx_->estopToSend()) in = ControlInput();
    { std::lock_guard<std::mutex> l(mutex_); status_.estopSending = tx_->estopToSend(); }
    // Heartbeat: only while the UI delivers input, so a hung UI counts as a lost link on the droid
    if(!stale) tx_->heartbeat();
    applyInput(in); // default-constructed = neutral
}

void Link::applyInput(const ControlInput& in) {
    // A remote pair: the primary packet from one half, the secondary one from the other (axisValues())
    float v[2 * NUM_AXES];
    axisValues(in, v);
    if(!droidMixes_) {   // mixes on our side: both halves on one transmitter
        for(int i = 0; i < 2 * NUM_AXES; i++) tx_->setAxisValue(AxisID(i), v[i], UNIT_UNITY);
        return;
    }
    for(int i = 0; i < NUM_AXES; i++) tx_->setAxisValue(AxisID(i), v[i], UNIT_UNITY);
    // A Monaco transmitter carries the other half too, as the secondary remote (one packet)
    if(MTransmitter* mtx = dynamic_cast<MTransmitter*>(tx_)) {
        mtx->setSendsSecondary(true);
        for(int i = 0; i < NUM_AXES; i++) mtx->setSecondaryAxisValue(AxisID(i), v[NUM_AXES + i]);
    }
}

// Link quality, for the status line (from the droid's telemetry and replies)
void Link::stepLinkStats() {
    if(proto_->pairedNodes().empty()) return;
    NodeAddr from;
    { std::lock_guard<std::mutex> l(mutex_); from = telemetryFrom_; }
    if(from.isZero()) from = proto_->pairedNodes()[0].addr;
    LinkStats ls = proto_->linkStats(from);
    Protocol::PairingError ve = proto_->versionError(from);
    std::lock_guard<std::mutex> l(mutex_);
    status_.link = ls;
    status_.versionError = Protocol::pairingErrorText(ve);
}

// Once paired (also from storage): ask for the model and the telemetry channels, then keep the stream up
// (Asked the wrong one -- an old pairing that isn't on? Then ask the node whose telemetry comes in.)
// (Or the right one, but it wasn't on yet -- the Deck started first: ask again once its telemetry comes in.)
void Link::stepModelQuery() {
    bool askOther = false, askRetry = false;
    {
        std::lock_guard<std::mutex> l(mutex_);
        bool waiting = !droid_.modelKnown && !status_.busy && !telemetryFrom_.isZero();
        askOther = waiting && !(telemetryFrom_ == modelFrom_);
        askRetry = waiting && telemetryFrom_ == modelFrom_ && modelFailedMs_ != 0 && telemetryMs_ > modelFailedMs_ &&
                   modelRetries_ < MODEL_RETRIES;
    }
    if(proto_->pairedNodes().empty() || !(!modelRequested_ || askOther || askRetry)) return;
    if(!modelRequested_ || askOther) modelRetries_ = 0;
    else modelRetries_++;
    modelRequested_ = true;
    modelFailedMs_ = 0;   // until this query fails as well
    requestModelInfo();
}

// Start, renew (every 2 s; the droid stops after 5 s without) or stop the stream as the UI asks
void Link::stepTelemetryStream() {
    int rate, sent;
    bool channels;
    unsigned long now = millis();
    {
        std::lock_guard<std::mutex> l(mutex_);
        rate = telemRate_; sent = telemRateSent_; channels = droid_.channelsLoaded;
        if(now - statsStartMs_ >= 1000) {   // statistics over the last second
            float dt = (now - statsStartMs_) / 1000.0f;
            status_.framesPerSec = framesInWindow_ / dt;
            status_.completePercent = framesInWindow_ ? 100.0f * completeInWindow_ / framesInWindow_ : 0;
            status_.packetsPerSec = packetsInWindow_ / dt;
            framesInWindow_ = completeInWindow_ = packetsInWindow_ = 0;
            statsStartMs_ = now;
        }
        status_.frameAgeMs = frameMs_ ? now - frameMs_ : 0;
    }
    NodeDescription droid;
    if(!currentDroid(droid) || !channels) return;
    if(rate == sent && (rate == 0 || now - telemRenewMs_ < 2000)) return;
    uint8_t ch = 0, parts = 0;
    bool ok = proto_->requestTelemetryStream(droid, uint8_t(rate > 255 ? 255 : rate), &ch, &parts);
    std::lock_guard<std::mutex> l(mutex_);
    telemRenewMs_ = now;
    if(ok) telemRateSent_ = rate;
    status_.streamRunning = ok && rate > 0;
    status_.streamParts = parts;
}

// A frame of the droid's stream (from proto_->step()): decode with the channels' scales, count for the statistics
void Link::onTelemetryFrame(const TelemetryFrame& f) {
    std::lock_guard<std::mutex> l(mutex_);
    unsigned long now = millis();
    framesInWindow_++;
    if(f.complete()) completeInWindow_++;
    for(uint16_t b = f.receivedParts; b; b &= b - 1) packetsInWindow_++;
    frameMs_ = now;
    const std::vector<RemoteTelemetryChannel>& channels = droid_.channels;
    status_.channelValues.resize(channels.size(), 0.0f);
    for(size_t i = 0; i < channels.size(); i++) {
        const RemoteTelemetryChannel& c = channels[i];
        unsigned part = c.streamIndex / 6;
        if(c.streamIndex < f.raw.size() && (f.receivedParts & (1u << part))) status_.channelValues[i] = f.raw[c.streamIndex] * c.scale;
    }
    channelPlayback_.push(f.timestamp, now, status_.channelValues);
}

// The hold action the UI holds -- start, renew every 100 ms (the droid stops it after 300 ms without), stop once
// the UI stops saying so (150 ms: a few frames)
void Link::stepHold() {
    int g, i;
    unsigned long ms;
    { std::lock_guard<std::mutex> l(mutex_); g = holdGroup_; i = holdIndex_; ms = holdMs_; }
    bool wanted = g >= 0 && millis() - ms < 150;
    NodeDescription node;
    if(!currentDroid(node)) { heldGroup_ = heldIndex_ = -1; return; }
    if(heldGroup_ >= 0 && (!wanted || g != heldGroup_ || i != heldIndex_)) {
        proto_->performAction(node, heldGroup_, heldIndex_, ACTION_OFF);
        heldGroup_ = heldIndex_ = -1;
    }
    if(wanted && (heldGroup_ < 0 || millis() - heldRenewMs_ >= 100)) {
        bool ok = proto_->performAction(node, g, i, ACTION_ON);
        heldGroup_ = g; heldIndex_ = i; heldRenewMs_ = millis();
        if(!ok) setMessage("The droid refused the action (another remote drives, no link, or E-stop)");
    }
}

// A protocol with connections: reconnect when the droid dropped it (switched off, out of range), now and then;
// and a Sphero droid with a weak battery (BB-8 goes to sleep right away then): say so, once per change
void Link::stepConnection() {
    if(!proto_->requiresConnection()) return;
    if(!proto_->pairedNodes().empty() && !proto_->isConnected() && millis() - connectTryMs_ > 5000) connectDroid();

    if(proto_->protocolType() != SPHERO_BLE) return;
    SpheroProtocol* sp = static_cast<SpheroProtocol*>(proto_);
    int key = proto_->isConnected() ? int(sp->batteryState()) * 2 + (sp->droidAsleep() ? 1 : 0) : -1;
    if(key == spheroReported_) return;
    spheroReported_ = key;
    if(key < 0) return;
    // e.g. "critical, 7.70 V (its limits: low 7.00 V, critical 6.50 V), 57 charges, last 1.2 h ago" (BB-8)
    std::string battery = sp->batteryDescription();
    if(sp->droidAsleep())
        setMessage("The droid went to sleep -- battery " + battery + ". Charge it.");
    else if(sp->batteryState() == SpheroProtocol::BATTERY_LOW || sp->batteryState() == SpheroProtocol::BATTERY_CRITICAL)
        setMessage("The droid reports its battery as " + battery + ": it may ignore commands. Charge it.");
}

// What the radio can do with channels, and if it can't measure, why (for the Channels window)
void Link::refreshChannelStatus() {
    bool canMeasure = proto_->supportsSpectrumMeasurement(), canChange = proto_->supportsChannelChange();
    uint8_t channel = proto_->currentChannel();
    std::vector<uint8_t> available = canChange ? proto_->availableChannels() : std::vector<uint8_t>();
    std::string why;
    if(!canMeasure) {
        const ProtocolType type = proto_->protocolType();
        if(type == MONACO_BLE || type == SPHERO_BLE || type == DROIDDEPOT_BLE) why = "Not available for Bluetooth LE";
        else if(MSatProtocol* sat = dynamic_cast<MSatProtocol*>(proto_)) {
            ProtocolType radio = sat->bridgeRadio();
            if(radio == INVALID_PROTOCOL) why = "Waiting for the bridge";
            else if(radio == MONACO_BLE) why = "Not available for Bluetooth LE";
            else if(radio == MONACO_UDP) why = "Not available for UDP";
            else if(radio == MONACO_ESPNOW && !canChange) why = "Not available: follows the bridge's Wi-Fi";
            else if(radio == MONACO_XBEE && !canChange) why = "Not available: XBee not in API mode";
            else why = "Not available: update the bridge (1.1.1+)";
        } else if(type == MONACO_UDP) why = "Not available for UDP";
        else why = "Not available for this radio";
    }
    std::lock_guard<std::mutex> l(mutex_);
    status_.canMeasure = canMeasure;
    status_.noMeasureReason = why;
    status_.canChangeChannel = canChange;
    status_.channel = channel;
    status_.availableChannels = available;
}

// The battery for the main screen. Monaco: base telemetry, if it is current; a droid without a battery sensor
// sends status N/A, or OK with no voltage (3.0 V on the wire: the encoding's zero) -- shown as nothing. Sphero:
// what the droid answers to the library's battery queries.
void Link::updateBattery() {
    LinkStatus::BatteryLevel level = LinkStatus::BATTERY_NONE;
    float volts = 0;
    std::string text;
    if(proto_->protocolType() == SPHERO_BLE && proto_->isConnected()) {
        SpheroProtocol* sp = static_cast<SpheroProtocol*>(proto_);
        switch(sp->batteryState()) {
        case SpheroProtocol::BATTERY_OK: level = LinkStatus::BATTERY_OK; break;
        case SpheroProtocol::BATTERY_LOW: level = LinkStatus::BATTERY_LOW; break;
        case SpheroProtocol::BATTERY_CRITICAL: level = LinkStatus::BATTERY_CRITICAL; break;
        case SpheroProtocol::BATTERY_CHARGING: level = LinkStatus::BATTERY_CHARGING; break;
        default: break;
        }
        volts = sp->batteryVoltage();
        if(level != LinkStatus::BATTERY_NONE || volts > 0) text = sp->batteryDescription();
    }
    std::lock_guard<std::mutex> l(mutex_);
    if(status_.haveTelemetry && millis() - telemetryMs_ < 3000) {
        const Telemetry& t = status_.telemetry;
        volts = t.batteryVoltage > 3.05f ? t.batteryVoltage : 0;
        level = t.batteryStatus == Telemetry::STATUS_ERROR ? LinkStatus::BATTERY_CRITICAL :
                t.batteryStatus == Telemetry::STATUS_DEGRADED ? LinkStatus::BATTERY_LOW :
                t.batteryStatus == Telemetry::STATUS_OK && volts > 0 ? LinkStatus::BATTERY_OK : LinkStatus::BATTERY_NONE;
        if(t.batteryStatus == Telemetry::STATUS_NA) volts = 0;
        if(level != LinkStatus::BATTERY_NONE) {
            char b[64];
            const char* word = level == LinkStatus::BATTERY_CRITICAL ? "critical" : level == LinkStatus::BATTERY_LOW ? "low" : "OK";
            if(volts > 0) snprintf(b, sizeof b, "%s, %.1f V, %.1f A", word, volts, t.batteryCurrent);
            else snprintf(b, sizeof b, "%s", word);
            text = b;
        }
    }
    status_.batteryLevel = level;
    status_.batteryVolts = volts;
    status_.batteryText = text;
}

bool Link::currentDroid(NodeDescription& node) {
    const auto& nodes = proto_->pairedNodes();
    if(nodes.empty()) return false;
    NodeAddr from;
    { std::lock_guard<std::mutex> l(mutex_); from = telemetryFrom_; }
    for(const auto& n: nodes) if(n.addr == from) { node = n; return true; }
    node = nodes.back();
    return true;
}

bool Link::currentDroidOr(NodeDescription& node, const char* notPaired) {
    if(!currentDroid(node)) { setMessage(notPaired); return false; }
    return true;
}

void Link::refreshPairedStatus() {
    const auto& nodes = proto_->pairedNodes();
    std::lock_guard<std::mutex> l(mutex_);
    status_.paired = !nodes.empty();
    status_.pairedName = nodes.empty() ? "" : std::string(nodes[0].name);
    status_.suggestedName = status_.pairedName;
    if(nodes.size() > 1) status_.pairedName += " +" + std::to_string(nodes.size() - 1);
    // Sphero: R2 class (R2-D2, R2-Q5) or ball (BB-8, BB-9E), by the name of the droid the transmitter drives (the
    // first paired one). The models that come with the app: R2 and BB8.
    // Droid Depot: the droids all advertise the same name and don't tell R- from BB-unit: R2, in Droid Depot colours
    // (to tell it apart from a Sphero R2-D2; a builder recolours it with R2-colors.txt in the model folder)
    if(proto_->protocolType() == DROIDDEPOT_BLE) {
        DroidInfo& d = editDroid();
        d.modelKnown = true;
        d.droidType = DROID_TYPE_DIFFERENTIAL;
        d.modelName = "R2";
        d.modelColors = "blue = #b8322a\nsilver = #8d9299\ngrey = #3b3f45\n";
    }
    if(proto_->protocolType() == SPHERO_BLE && !nodes.empty()) {
        const SpheroProtocol::Model m = SpheroProtocol::modelForName(std::string(nodes[0].name));
        const bool ball = SpheroProtocol::isBall(m);
        DroidInfo& d = editDroid();
        d.modelKnown = true;
        d.droidType = ball ? DROID_TYPE_BALANCING_2AXIS : DROID_TYPE_DIFFERENTIAL;
        d.modelName = ball ? "BB8" : "R2";
        // R2-D2 and BB-8 are what the models show; R2-Q5 is black and gold, BB-9E black and silver
        // (materials: R2 white, blue, silver, grey, black; BB8 white, orange, grey, black)
        d.modelColors = m == SpheroProtocol::MODEL_R2Q5 ? "white = #1d1e21\nblue = #b8913a\nsilver = #2b2c30\ngrey = #b8913a\n"
                      : m == SpheroProtocol::MODEL_BB9E ? "white = #1d1e21\norange = #b4b8bf\ngrey = #6b6f75\n"
                      : "";
        status_.suggestedName = std::string(SpheroProtocol::modelDisplayName(m)) + " (" + std::string(nodes[0].name) + ")";
    }
}

// ================================================================================================
// Link thread: the commands
// ================================================================================================

void Link::cmdDiscover() {
    beginBusy("Searching for droids...");
    { std::lock_guard<std::mutex> l(mutex_); status_.discovered.clear(); }
    proto_->discoverNodes(proto_->requiresConnection() ? 5 : 3);   // BLE scans need longer
    std::vector<DiscoveredNode> found;
    for(unsigned i = 0; i < proto_->numDiscoveredNodes(); i++) {
        const NodeDescription& d = proto_->discoveredNode(i);
        // Droids receive and don't transmit; a left remote, say, also receives (its right remote's packets)
        if(d.isReceiver && !d.isTransmitter) found.push_back({std::string(d.name), d});
    }
    std::lock_guard<std::mutex> l(mutex_);
    status_.discovered = found;
    endBusyLocked(found.empty() ? "No droids found" : "Found " + std::to_string(found.size()) + " droid(s)");
}

void Link::cmdPair(const Command& c) {
    beginBusy("Pairing with " + c.node.name + "...");
    if(c.key.valid) proto_->setNextPairingKey(c.key);
    bool ok = proto_->pairWith(c.node.descr);
    if(ok) modelRequested_ = false;   // ask the new droid for its model and channels
    if(ok && !droidMixes_) setCommercialMixes(c.node.descr.addr);   // the handheld's mapping
    Protocol::PairingError pe = proto_->lastPairingError();
    std::string msg = ok ? "Paired with " + c.node.name : "Pairing with " + c.node.name + " failed";
    // e.g. "Droid firmware too old" -- a droid with another Monaco protocol version
    if(!ok && pe != Protocol::PAIRING_ERROR_NONE) msg += std::string(": ") + Protocol::pairingErrorText(pe);
    std::lock_guard<std::mutex> l(mutex_);
    endBusyLocked(msg);
    status_.passwordFor = !ok && (pe == Protocol::PAIRING_ERROR_WRONG_PASSWORD || pe == Protocol::PAIRING_ERROR_NO_KEY) ? c.node.name : "";
    status_.pairedKey = ok && c.key.valid ? c.key.toHex() : "";
}

void Link::cmdResetEstop() {
    NodeDescription droid;
    // a Monaco request, which the droid grants only if it allows remote reset (Receiver::setRemoteEstopReset())
    MProtocol* monaco = dynamic_cast<MProtocol*>(proto_);
    bool ok = monaco != nullptr && currentDroid(droid) && monaco->resetRemoteEstop(droid);
    setMessage(ok ? "E-stop reset -- center the sticks to drive" : "E-stop reset refused (the droid must allow remote reset)");
}

// The droid's model, version, actions and telemetry channels, if the protocol can ask for them. One that can't
// (the commercial droids) answers none of the questions: the droid info stays as refreshPairedStatus() set it.
void Link::cmdGetModel() {
    NodeDescription droid;
    if(!currentDroid(droid)) return;
    modelFrom_ = droid.addr;
    beginBusy("Reading the droid's model and telemetry...");
    uint8_t type = 0;
    std::string model;
    bool okModel = proto_->retrieveModel(droid, type, model);
    NodeVersion version;
    bool okVersion = proto_->retrieveVersion(droid, version);
    std::vector<RemoteActionGroup> groups;
    bool okActions = proto_->retrieveActions(droid, groups);
    std::vector<RemoteTelemetryChannel> channels;
    bool okChannels = proto_->retrieveTelemetryChannels(droid, channels);
    if(!okModel && !okVersion && !okActions && !okChannels && !droidMixes_) {
        modelRetries_ = MODEL_RETRIES;   // no use asking again
        endBusy("");
        return;
    }
    modelFailedMs_ = okModel ? 0 : millis();
    std::lock_guard<std::mutex> l(mutex_);
    {
        DroidInfo& d = editDroid();
        d.actionsLoaded = okActions;
        d.actions = okActions ? groups : std::vector<RemoteActionGroup>();
    }
    endBusyLocked(okModel ? "Droid model: " + (model.empty() ? std::string("none") : model) + ", " +
                            std::to_string(channels.size()) + " telemetry channels"
                          : "The droid doesn't tell its model (older firmware?)");
    DroidInfo& d = editDroid();
    d.modelKnown = okModel;
    d.droidType = okModel ? type : proto_->discoveredDroidType(droid.addr);
    d.modelName = okModel ? model : "";
    d.droidVersion = okVersion ? version.toString() : "";
    d.modelColors.clear();
    d.channelsLoaded = okChannels;
    d.channels = channels;
    status_.channelValues.assign(channels.size(), 0.0f);
    // angles in rad / degrees wrap (wheel angles, yaw): interpolate those the short way
    std::vector<float> wraps;
    for(auto& ch: channels) wraps.push_back(ch.unit == TELEM_UNIT_RAD ? 2 * float(M_PI) : ch.unit == TELEM_UNIT_DEG ? 360.0f : 0.0f);
    channelPlayback_.setWraps(wraps);
    telemRateSent_ = -1;   // (re)start the stream at the chosen rate
}

void Link::cmdActions(const Command& c) {
    NodeDescription node;
    if(!currentDroidOr(node, "Not paired with a droid")) return;
    if(c.type == GET_ACTIONS) { loadActions(node); return; }
    bool state = false;
    bool ok = proto_->performAction(node, c.a, c.b, ActionValue(int(c.value)), &state);
    if(!ok) { setMessage("The droid refused the action (another remote drives, no link, or E-stop)"); return; }
    std::lock_guard<std::mutex> l(mutex_);
    if(c.a < droid_.actions.size() && c.b < droid_.actions[c.a].actions.size()) editDroid().actions[c.a].actions[c.b].state = state;
}

// The droid's mappings and parameters: read, change, save
void Link::cmdConfig(const Command& c) {
    NodeDescription node;
    if(!currentDroidOr(node, "Not paired with a droid")) return;
    if(!droidMixes_ && (c.type == GET_INPUTS || c.type == SET_MIX)) { setMessage("This droid's mappings are fixed (kept on the Deck)"); return; }
    static const char* busyTexts[] = {"Reading mappings...", "Sending mapping...", "Reading parameters...", "Setting parameter...", "Setting parameter...", "Saving on the droid..."};
    static_assert(SAVE_PARAMS - GET_INPUTS + 1 == sizeof busyTexts / sizeof busyTexts[0], "busyTexts: one per command");
    beginBusy(busyTexts[c.type - GET_INPUTS]);
    std::string msg;
    if(c.type == GET_INPUTS) {
        bool ok = proto_->retrieveInputs(node);
        if(ok) loadInputs(node);
        msg = ok ? "Mappings read" : "Could not read the mappings";
    } else if(c.type == SET_MIX) {
        // MProtocol::sendMixes() sends every mix without waiting for replies: read back to confirm.
        proto_->mixManager(node.addr).setMix(c.a, c.mix);
        proto_->sendMixes(node);
        for(int i = 0; i < 20; i++) { proto_->step(); delay(5); }
        bool ok = proto_->retrieveInputs(node);
        bool confirmed = ok && proto_->mixManager(node.addr).hasMixForInput(c.a);
        if(confirmed) {
            const AxisMix& m = proto_->mixManager(node.addr).mixForInput(c.a);
            confirmed = m.axis1 == c.mix.axis1 && m.axis2 == c.mix.axis2 && m.mixType == c.mix.mixType &&
                        m.interp1 == c.mix.interp1 && m.interp2 == c.mix.interp2;
        }
        if(ok) loadInputs(node);
        msg = confirmed ? "Mapping applied" : "The droid did not confirm the mapping";
    } else if(c.type == GET_PARAMS) {
        bool ok = proto_->retrieveParameters(node);
        if(ok) copyParams(node);
        msg = ok ? "Parameters read" : "Could not read the parameters (the droid may have none)";
    } else if(c.type == SET_PARAM || c.type == SET_STRING_PARAM) {
        bool ok = c.type == SET_PARAM ? proto_->setRemoteParameter(node, c.a, c.b, c.value)
                                      : proto_->setRemoteStringParameter(node, c.a, c.b, c.text);
        copyParams(node); // the cache holds the droid's actual value either way
        msg = ok ? "Parameter set" : "The droid rejected the value (out of range or read-only?)";
    } else if(c.type == SAVE_PARAMS) {
        msg = proto_->saveRemoteParameters(node) ? "Saved on the droid" : "Saving on the droid failed";
    }
    endBusy(msg);
}

void Link::cmdMeasure() {
    beginBusy("Measuring the channels...", true);
    SpectrumMeasurement m;
    bool ok = proto_->supportsSpectrumMeasurement() && proto_->measureSpectrum(m);
    std::lock_guard<std::mutex> l(mutex_);
    endBusyLocked(ok ? "" : "Measuring the channels failed");
    if(ok) { status_.spectrum = m; status_.haveSpectrum = true; }
    status_.spectrumVersion++;
}

void Link::cmdSetChannel(uint8_t channel) {
    uint8_t from = proto_->currentChannel();
    size_t droids = proto_->pairedNodes().size();
    beginBusy("Moving " + std::string(droids ? "the droid " : "") + "to channel " + std::to_string(channel) + "...", true);
    bool ok = proto_->supportsChannelChange() && proto_->changeChannel(channel);
    uint8_t now = proto_->currentChannel();
    std::lock_guard<std::mutex> l(mutex_);
    if(ok) status_.channelChanges++;
    endBusyLocked(ok ? "On channel " + std::to_string(now) + (droids ? " with " + status_.pairedName : "")
               : "Channel " + std::to_string(channel) + " failed" + (droids ? std::string(" (the droid didn't follow)") : std::string()) +
                 " -- still on " + std::to_string(now ? now : from));
}

void Link::cmdUnpairAll() {
    std::vector<NodeDescription> nodes = proto_->pairedNodes();
    for(auto& n: nodes) proto_->unpairFrom(n);
    modelRequested_ = false;
    std::lock_guard<std::mutex> l(mutex_);
    status_.message = "Unpaired";
    status_.haveTelemetry = false;
    status_.streamRunning = false;
    status_.channelValues.clear();
    unsigned version = droid_.configVersion;
    editDroid() = DroidInfo();               // nothing known about the next droid
    droid_.configVersion = version + 1;      // the UI drops its copies of inputs and parameters
}

// Our copy of the droid's inputs and their mixes
void Link::loadInputs(const NodeDescription& node) {
    std::vector<DroidInput> list;
    MixManager& mm = proto_->mixManager(node.addr);
    for(unsigned i = 0; i < proto_->numInputs(node.addr); i++) {
        DroidInput di;
        di.name = proto_->inputName(node.addr, i);
        di.hasMix = mm.hasMixForInput(i);
        if(di.hasMix) di.mix = mm.mixForInput(i);
        list.push_back(di);
    }
    std::lock_guard<std::mutex> l(mutex_);
    DroidInfo& d = editDroid();
    d.inputs = list;
    d.inputsLoaded = true;
    d.configVersion++;
}

void Link::copyParams(const NodeDescription& node) {
    std::vector<RemoteParameterGroup> groups = proto_->remoteParameters(node.addr);
    std::lock_guard<std::mutex> l(mutex_);
    DroidInfo& d = editDroid();
    d.params = groups;
    d.paramsLoaded = true;
    d.configVersion++;
}

// The actions as the droid tells them
void Link::loadActions(const NodeDescription& node) {
    std::vector<RemoteActionGroup> groups;
    bool ok = proto_->retrieveActions(node, groups);
    std::lock_guard<std::mutex> l(mutex_);
    DroidInfo& d = editDroid();
    d.actionsLoaded = ok;
    d.actions = ok ? groups : std::vector<RemoteActionGroup>();
}
