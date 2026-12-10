#include "Link.h"
#include "MCS/BBRMTransmitter.h"
#include <cerrno>
#include <cstring>
#include <algorithm>

using namespace bb::rmt;

// Axes: the library's default layout (AXIS_JOY_H ..., BBRTypes.h), as on Monaco Remotes, so droids set up for
// the remotes (e.g. D-O's default mixes) work unchanged.

bool Link::start(const LinkOptions& options) {
    options_ = options;
    stop_ = false;
    {
        std::lock_guard<std::mutex> l(mutex_);
        status_ = LinkStatus();
        status_.streamRateHz = telemRate_;
        commands_.clear();
        basePlayback_.setWraps({0, 0, 0, 360});   // speed, pitch, roll, heading
        channelPlayback_.clear();
        modelRequested_ = false;   // a new protocol: ask the droid again, and request the stream again
        telemRateSent_ = 0;
        frameMs_ = 0;
    }
    thread_ = std::thread([this] { run(); });
    return true;
}

void Link::stop() {
    stop_ = true;
    if(thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> l(mutex_);
    status_ = LinkStatus();
    status_.transport = "Not connected";
}

void Link::setInput(const ControlInput& input) {
    std::lock_guard<std::mutex> l(mutex_);
    input_ = input;
    inputMs_ = millis();
}

void Link::requestResetEstop() {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back({RESET_ESTOP, {}});
}

void Link::requestDiscovery() {
    std::lock_guard<std::mutex> l(mutex_);
    commands_.push_back({DISCOVER, {}});
}

void Link::requestPairing(const DiscoveredNode& node, const bb::rmt::PairingKey& key) {
    std::lock_guard<std::mutex> l(mutex_);
    Command c{PAIR, node};
    c.key = key;
    commands_.push_back(c);
}

void Link::setPairingKey(const bb::rmt::PairingKey& key) {
    std::lock_guard<std::mutex> l(mutex_);
    Command c{SET_KEY};
    c.key = key;
    commands_.push_back(c);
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
void Link::requestModelInfo() { Command c; c.type = GET_MODEL; push(c); }
void Link::requestActions() { Command c; c.type = GET_ACTIONS; push(c); }
// The battery for the main screen (link thread). Monaco: base telemetry, if it is current; a droid without a
// battery sensor sends status N/A, or OK with no voltage (3.0 V on the wire: the encoding's zero) -- shown as nothing.
void Link::updateBattery() {
    LinkStatus::BatteryLevel level = LinkStatus::BATTERY_NONE;
    float volts = 0;
    std::string text;
    if(protocol_ == nullptr && options_.commercial == SPHERO_BLE && proto_->isConnected()) {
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
    if(protocol_ != nullptr && status_.haveTelemetry && millis() - telemetryMs_ < 3000) {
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

void Link::requestSpectrum() { Command c; c.type = MEASURE; push(c); }
void Link::requestChannel(uint8_t channel) { Command c; c.type = SET_CHANNEL; c.a = channel; push(c); }

// What the radio can do with channels, and if it can't measure, why (for the Channels window)
void Link::refreshChannelStatus() {
    bool canMeasure = proto_->supportsSpectrumMeasurement(), canChange = proto_->supportsChannelChange();
    uint8_t channel = proto_->currentChannel();
    std::vector<uint8_t> available = canChange ? proto_->availableChannels() : std::vector<uint8_t>();
    std::string why;
    if(!canMeasure) {
        if(protocol_ == nullptr || options_.ble) why = "Bluetooth LE hops between channels by itself: there is no channel to pick.";
        else if(!options_.satDevice.empty()) {
            ProtocolType radio = static_cast<MSatProtocol*>(protocol_)->bridgeRadio();
            if(radio == INVALID_PROTOCOL) why = "The bridge hasn't reported in yet.";
            else if(radio == MONACO_BLE) why = "The bridge's radio is Bluetooth LE, which hops between channels by itself.";
            else if(radio == MONACO_UDP) why = "The bridge's radio is Wi-Fi (UDP): its network sets the channel.";
            else if(radio == MONACO_ESPNOW && !canChange) why = "The bridge's ESP-NOW channel follows its Wi-Fi network.";
            else if(radio == MONACO_XBEE && !canChange) why = "The bridge's XBee isn't in API mode: it can't measure.";
            else why = "The bridge's firmware can't measure yet. Update it (SatBridge or Monaco Remotes 1.1.1 or later).";
        } else why = "Over Wi-Fi (UDP) the computer's network sets the channel, and the Deck can't measure it. "
                     "A satellite transceiver can.";
    }
    std::lock_guard<std::mutex> l(mutex_);
    status_.canMeasure = canMeasure;
    status_.noMeasureReason = why;
    status_.canChangeChannel = canChange;
    status_.channel = channel;
    status_.availableChannels = available;
}
void Link::requestAction(uint8_t group, uint8_t index, ActionValue value) {
    Command c; c.type = DO_ACTION; c.a = group; c.b = index; c.value = value; push(c);
}
void Link::holdAction(uint8_t group, uint8_t index) {
    std::lock_guard<std::mutex> l(mutex_);
    holdGroup_ = group; holdIndex_ = index; holdMs_ = millis();
}

// Link thread: the actions as the droid tells them, into the status
void Link::loadActions(const NodeDescription& node) {
    std::vector<RemoteActionGroup> groups;
    bool ok = protocol_ != nullptr && protocol_->retrieveActions(node, groups);
    std::lock_guard<std::mutex> l(mutex_);
    status_.actionsLoaded = ok;
    status_.actions = ok ? groups : std::vector<RemoteActionGroup>();
}

// Link thread: the hold action the UI holds -- start, renew every 100 ms (the droid stops it after 300 ms
// without), stop once the UI stops saying so (150 ms: a few frames)
void Link::stepHold() {
    int g, i;
    unsigned long ms;
    { std::lock_guard<std::mutex> l(mutex_); g = holdGroup_; i = holdIndex_; ms = holdMs_; }
    bool wanted = g >= 0 && millis() - ms < 150;
    NodeDescription node;
    if(protocol_ == nullptr || !currentDroid(node)) { heldGroup_ = heldIndex_ = -1; return; }
    if(heldGroup_ >= 0 && (!wanted || g != heldGroup_ || i != heldIndex_)) {
        protocol_->performAction(node, heldGroup_, heldIndex_, ACTION_OFF);
        heldGroup_ = heldIndex_ = -1;
    }
    if(wanted && (heldGroup_ < 0 || millis() - heldRenewMs_ >= 100)) {
        bool ok = protocol_->performAction(node, g, i, ACTION_ON);
        heldGroup_ = g; heldIndex_ = i; heldRenewMs_ = millis();
        if(!ok) {
            std::lock_guard<std::mutex> l(mutex_);
            status_.message = "The droid refused the action (another remote drives, no link, or E-stop)";
        }
    }
}
void Link::setTelemetryRate(int hz) {
    std::lock_guard<std::mutex> l(mutex_);
    telemRate_ = hz;
    status_.streamRateHz = hz;
}

// A frame of the droid's stream: decode with the channels' scales, count for the statistics
void Link::onTelemetryFrame(const TelemetryFrame& f) {
    std::lock_guard<std::mutex> l(mutex_);
    unsigned long now = millis();
    framesInWindow_++;
    if(f.complete()) completeInWindow_++;
    for(uint16_t b = f.receivedParts; b; b &= b - 1) packetsInWindow_++;
    frameMs_ = now;
    status_.channelValues.resize(status_.channels.size(), 0.0f);
    for(size_t i = 0; i < status_.channels.size(); i++) {
        const RemoteTelemetryChannel& c = status_.channels[i];
        unsigned part = c.streamIndex / 6;
        if(c.streamIndex < f.raw.size() && (f.receivedParts & (1u << part))) status_.channelValues[i] = f.raw[c.streamIndex] * c.scale;
    }
    channelPlayback_.push(f.timestamp, now, status_.channelValues);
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

// Start, renew (every 2 s; the droid stops after 5 s without) or stop the stream as the UI asks. Link thread.
void Link::stepTelemetryStream() {
    int rate, sent;
    bool channels;
    unsigned long now = millis();
    {
        std::lock_guard<std::mutex> l(mutex_);
        rate = telemRate_; sent = telemRateSent_; channels = status_.channelsLoaded;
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
    if(protocol_ == nullptr || !currentDroid(droid) || !channels) return;
    if(rate == sent && (rate == 0 || now - telemRenewMs_ < 2000)) return;
    uint8_t ch = 0, parts = 0;
    bool ok = protocol_->requestTelemetryStream(droid, uint8_t(rate > 255 ? 255 : rate), &ch, &parts);
    std::lock_guard<std::mutex> l(mutex_);
    telemRenewMs_ = now;
    if(ok) telemRateSent_ = rate;
    status_.streamRunning = ok && rate > 0;
    status_.streamParts = parts;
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
    s.pending = int(commands_.size()) + (running_ ? 1 : 0);
    s.telemetryAgeMs = s.haveTelemetry ? millis() - telemetryMs_ : 0;
    return s;
}

bool Link::setupProtocol() {
    if(options_.commercial != INVALID_PROTOCOL) return setupCommercial();
    if(!options_.satDevice.empty()) {
        if(!satLink_.openDevice(options_.satDevice.c_str())) {
            int e = errno;
            std::lock_guard<std::mutex> l(mutex_);
            status_.error = "Could not open " + options_.satDevice + ": " + strerror(e);
#if defined(__linux__)
            if(e == EACCES) status_.error += " -- add yourself to the group \"dialout\" (see the README) and log in again";
#endif
            fprintf(stderr, "%s\n", status_.error.c_str());
            return false;
        }
        if(!options_.satCommand.empty()) {
            // A Monaco remote as the bridge: switch it into bridge mode with its radio (it may still be booting)
            ::printf("Sending to the bridge: %s\n", options_.satCommand.c_str());
            {
                std::lock_guard<std::mutex> l(mutex_);
                status_.transport = "Starting the bridge on " + options_.satDevice + "...";
            }
            bool ok = MSatProtocol::startRemoteBridge(&satLink_, options_.satCommand, 30,
                                                      [](const std::string& line) { ::printf("[bridge] %s\n", line.c_str()); });
            if(!ok) {
                std::lock_guard<std::mutex> l(mutex_);
                status_.error = "The remote on " + options_.satDevice + " didn't confirm bridge mode";
                ::printf("%s\n", status_.error.c_str());
                return false;
            }
        }
        MSatProtocol* sat = new MSatProtocol;
        if(!sat->init(options_.name, &satLink_)) { delete sat; return false; }
        // The bridge's own text (status and timing lines of a remote as the bridge) goes to the log
        sat->setOtherTextCallback([](char c) {
            static std::string line;
            if(c == '\n') { if(!line.empty()) ::printf("[bridge] %s\n", line.c_str()); line.clear(); }
            else if(c != '\r' && line.size() < 300) line += c;
        });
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

    proto_ = protocol_;
    protocol_->setPairingKey(options_.pairingKey);
    tx_ = protocol_->createTransmitter();
    for(AxisID i = 0; i < NUM_AXES; i++) tx_->setAxisName(i, defaultAxisName(i));
    if(!options_.stateFile.empty()) {
        // The pairing (and our copies of the droid's mixes) survive a restart; the protocol saves them on changes.
        useFileStorage(*protocol_, options_.stateFile);
        protocol_->restore();
        refreshPairedStatus();
    }
    protocol_->setTelemetryFrameCallback([this](const NodeAddr&, const TelemetryFrame& f) { onTelemetryFrame(f); });
    protocol_->setTelemetryReceivedCB([this](Protocol*, const NodeAddr& from, uint8_t, const Telemetry& t) {
        std::lock_guard<std::mutex> l(mutex_);
        telemetryFrom_ = from;
        status_.telemetry = t;
        status_.haveTelemetry = true;
        telemetryMs_ = millis();
        // no sender clock in base telemetry: rebuilt from the (steady) arrivals (heading wraps at 360 degrees)
        basePlayback_.pushRegular(telemetryMs_, {t.speed, t.imuPitch, t.imuRoll, t.imuHeading});
    });
    return true;
}

// A commercial droid over BLE (Droid Depot, Sphero). Its mixes live here, on our side: the transmitter has both
// halves' axes, 0..18 the left half (as for Monaco), 19..37 the right half ("R" + name).
bool Link::setupCommercial() {
    const bool sphero = options_.commercial == SPHERO_BLE;
    Protocol* p = sphero ? (Protocol*)new SpheroProtocol : (Protocol*)new DroidDepotProtocol;
    if(!p->init(options_.name)) {
        delete p;
        std::lock_guard<std::mutex> l(mutex_);
        status_.error = "Bluetooth LE for commercial droids is not available here (so far on Linux only)";
        return false;
    }
    proto_ = p;
    // what connecting is doing, for the status line (Bluetooth connects can take long)
    ((BLEProtocol*)p)->setProgressCallback([this](const std::string& what) {
        std::lock_guard<std::mutex> l(mutex_);
        status_.busyText = what;
    });
    tx_ = p->createTransmitter();
    // The commercial transmitters start without axes: add the left half's too (renaming only would fail, and
    // the right half would land on 0..18).
    for(AxisID i = 0; i < NUM_AXES; i++) if(!tx_->setAxisName(i, defaultAxisName(i))) tx_->addAxis(defaultAxisName(i), 8);
    for(AxisID i = 0; i < NUM_AXES; i++) tx_->addAxis(std::string("R") + defaultAxisName(i), 8);
    if(!options_.stateFile.empty()) {
        useFileStorage(*p, options_.stateFile);
        p->restore();
        for(auto& n: p->pairedNodes()) {
            if(p->mixManager(n.addr).numMixes() == 0) setCommercialMixes(n.addr);
            else if(sphero) {   // setups from before the stance and light buttons: map them too
                for(auto& b: spheroButtons()) {
                    InputID in = p->inputWithName(n.addr, b.first);
                    if(in != INPUT_INVALID && !p->mixManager(n.addr).mixForInput(in).isValid())
                        p->mixManager(n.addr).setMix(in, AxisMix(b.second, INTERP_LIN_POSITIVE));
                }
                // and BB-8 / BB-9E setups from before looking around: the right stick, as R2's dome
                SpheroProtocol* sp = static_cast<SpheroProtocol*>(p);
                InputID look = p->inputWithName(n.addr, INPUT_NAME_DOME_ANGLE);
                if(SpheroProtocol::isBall(sp->model(n.addr)) && look != INPUT_INVALID && !p->mixManager(n.addr).mixForInput(look).isValid())
                    p->mixManager(n.addr).setMix(look, AxisMix(AxisID(NUM_AXES + AXIS_JOY_H), INTERP_LIN_CENTERED));
            }
        }
        refreshPairedStatus();
        if(!p->pairedNodes().empty()) {   // the droid paired last time, if it is on
            { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Connecting..."; }
            bool ok = p->connect();
            std::lock_guard<std::mutex> l(mutex_);
            status_.busy = false;
            status_.message = ok ? "Connected" : "Droid not reachable -- trying again";
        }
    }
    {
        std::lock_guard<std::mutex> l(mutex_);
        status_.transport = sphero ? "Sphero (Bluetooth LE)" : "Droid Depot (Bluetooth LE)";
        // no model query: refreshPairedStatus() picks the model (Sphero by the droid's name, Droid Depot: R2)
    }
    refreshPairedStatus();
    return true;
}

// The handheld's default mapping for a commercial droid: left stick drives (up/down speed, left/right turn), the
// right stick turns the dome, A/B/X/Y (and the right stick's click) play sounds / animations; on Droid Depot
// A/B/X play the three sounds and Y is the accessory; on Sphero droids the left D-pad switches stance and lights
void Link::setCommercialMixes(const NodeAddr& addr) {
    const AxisID R = NUM_AXES;   // first axis of the right half
    MixManager& mm = proto_->mixManager(addr);
    auto set = [&](const char* input, AxisID axis, Interpolator ip) {
        InputID in = proto_->inputWithName(addr, input);
        if(in != INPUT_INVALID) mm.setMix(in, AxisMix(axis, ip));
    };
    set(INPUT_NAME_SPEED, AXIS_JOY_V, INTERP_LIN_CENTERED);
    // Droid Depot turns the other way round from the stick, Sphero doesn't (tested, as on Monaco Remotes)
    set(INPUT_NAME_TURN_RATE, AXIS_JOY_H, options_.commercial == DROIDDEPOT_BLE ? INTERP_LIN_CENTERED_INV : INTERP_LIN_CENTERED);
    // Sphero's dome only takes positions: the right stick sets the angle (and it springs back to the front). On BB-8
    // and BB-9E it looks around: standing, the droid turns up to 90 degrees, and back. Inputs a droid doesn't have
    // (BB-8, BB-9E: emotes) are skipped.
    if(options_.commercial == SPHERO_BLE) set(INPUT_NAME_DOME_ANGLE, R + AXIS_JOY_H, INTERP_LIN_CENTERED);
    else set(INPUT_NAME_DOME_RATE, R + AXIS_JOY_H, INTERP_LIN_CENTERED);
    const char* fourth = options_.commercial == DROIDDEPOT_BLE ? "Accessory" : INPUT_NAME_EMOTE_3;
    const char* emotes[] = {INPUT_NAME_EMOTE_0, INPUT_NAME_EMOTE_1, INPUT_NAME_EMOTE_2, fourth, INPUT_NAME_EMOTE_4};
    const AxisID buttons[] = {AxisID(R + AXIS_BTN1), AxisID(R + AXIS_BTN2), AxisID(R + AXIS_BTN3), AxisID(R + AXIS_BTN4), AxisID(R + AXIS_BTN_JOY)};
    for(int i = 0; i < 5; i++) set(emotes[i], buttons[i], INTERP_LIN_POSITIVE);
    // Sphero: the left D-pad. Down: R2 stance; right: light colour; left: R2 logic displays; up: R2 holoprojector /
    // BB-8 back light
    for(auto& b: spheroButtons()) set(b.first, b.second, INTERP_LIN_POSITIVE);
}

const std::vector<std::pair<const char*, AxisID>>& Link::spheroButtons() {
    static const std::vector<std::pair<const char*, AxisID>> B = {
        {SpheroProtocol::INPUT_NAME_STANCE, AXIS_BTN1}, {SpheroProtocol::INPUT_NAME_LIGHT_COLOR, AXIS_BTN2},
        {SpheroProtocol::INPUT_NAME_LIGHT_LOGIC, AXIS_BTN3}, {SpheroProtocol::INPUT_NAME_LIGHT_HOLO, AXIS_BTN4},
        {SpheroProtocol::INPUT_NAME_LIGHT_BACK, AXIS_BTN4}};
    return B;
}

void Link::applyInput(const ControlInput& in) {
    // A remote pair: the primary packet from one half, the secondary one from the other (axisValues())
    float v[2 * NUM_AXES];
    axisValues(in, v);
    if(protocol_ == nullptr) {   // a commercial droid: both halves on one transmitter
        for(int i = 0; i < 2 * NUM_AXES; i++) tx_->setAxisValue(AxisID(i), v[i], UNIT_UNITY);
        return;
    }
    for(int i = 0; i < NUM_AXES; i++) tx_->setAxisValue(AxisID(i), v[i], UNIT_UNITY);
    MTransmitter* mtx = (MTransmitter*)tx_;
    mtx->setSendsSecondary(true);
    for(int i = 0; i < NUM_AXES; i++) mtx->setSecondaryAxisValue(AxisID(i), v[NUM_AXES + i]);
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

void Link::refreshPairedStatus() {
    std::lock_guard<std::mutex> l(mutex_);
    const auto& nodes = proto_->pairedNodes();
    status_.paired = !nodes.empty();
    status_.pairedName = nodes.empty() ? "" : std::string(nodes[0].name);
    status_.suggestedName = status_.pairedName;
    if(nodes.size() > 1) status_.pairedName += " +" + std::to_string(nodes.size() - 1);
    // Sphero: R2 class (R2-D2, R2-Q5) or ball (BB-8, BB-9E), by the name of the droid the transmitter drives (the
    // first paired one). The models that come with the app: R2 and BB8.
    // Droid Depot: the droids all advertise the same name and don't tell R- from BB-unit: R2, in Droid Depot colours
    // (to tell it apart from a Sphero R2-D2; a builder recolours it with R2-colors.txt in the model folder)
    if(protocol_ == nullptr && options_.commercial == DROIDDEPOT_BLE) {
        status_.modelKnown = true;
        status_.droidType = DROID_TYPE_DIFFERENTIAL;
        status_.modelName = "R2";
        status_.modelColors = "blue = #b8322a\nsilver = #8d9299\ngrey = #3b3f45\n";
    }
    if(protocol_ == nullptr && options_.commercial == SPHERO_BLE && !nodes.empty()) {
        const SpheroProtocol::Model m = SpheroProtocol::modelForName(std::string(nodes[0].name));
        const bool ball = SpheroProtocol::isBall(m);
        status_.modelKnown = true;
        status_.droidType = ball ? DROID_TYPE_BALANCING_2AXIS : DROID_TYPE_DIFFERENTIAL;
        status_.modelName = ball ? "BB8" : "R2";
        // R2-D2 and BB-8 are what the models show; R2-Q5 is black and gold, BB-9E black and silver
        // (materials: R2 white, blue, silver, grey, black; BB8 white, orange, grey, black)
        status_.modelColors = m == SpheroProtocol::MODEL_R2Q5 ? "white = #1d1e21\nblue = #b8913a\nsilver = #2b2c30\ngrey = #b8913a\n"
                            : m == SpheroProtocol::MODEL_BB9E ? "white = #1d1e21\norange = #b4b8bf\ngrey = #6b6f75\n"
                            : "";
        status_.suggestedName = std::string(SpheroProtocol::modelDisplayName(m)) + " (" + std::string(nodes[0].name) + ")";
    }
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
            running_ = haveCmd;   // with the pop, so pending never reads 0 in between
        }
        if(haveCmd) {
            if(cmd.type == DISCOVER) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Searching for droids..."; status_.discovered.clear(); }
                proto_->discoverNodes(protocol_ ? 3 : 5);   // BLE scans need longer
                std::vector<DiscoveredNode> found;
                for(unsigned i = 0; i < proto_->numDiscoveredNodes(); i++) {
                    const NodeDescription& d = proto_->discoveredNode(i);
                    // Droids receive and don't transmit; a left remote, say, also receives (its right remote's packets)
                    if(d.isReceiver && !d.isTransmitter) found.push_back({std::string(d.name), d});
                }
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = false;
                status_.discovered = found;
                status_.message = found.empty() ? "No droids found" : "Found " + std::to_string(found.size()) + " droid(s)";
            } else if(cmd.type == PAIR) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Pairing with " + cmd.node.name + "..."; }
                if(protocol_ != nullptr && cmd.key.valid) protocol_->setNextPairingKey(cmd.key);
                bool ok = proto_->pairWith(cmd.node.descr);
                if(ok) modelRequested_ = false;   // ask the new droid for its model and channels
                if(ok && protocol_ == nullptr) setCommercialMixes(cmd.node.descr.addr);   // the handheld's mapping
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = false;
                status_.message = ok ? "Paired with " + cmd.node.name : "Pairing with " + cmd.node.name + " failed";
                // e.g. "Droid firmware too old" -- a droid with another Monaco protocol version
                if(!ok && protocol_ != nullptr && protocol_->lastPairingError() != MProtocol::PAIRING_ERROR_NONE)
                    status_.message += std::string(": ") + MProtocol::pairingErrorText(protocol_->lastPairingError());
                MProtocol::PairingError pe = protocol_ != nullptr ? protocol_->lastPairingError() : MProtocol::PAIRING_ERROR_NONE;
                status_.passwordFor = !ok && (pe == MProtocol::PAIRING_ERROR_WRONG_PASSWORD || pe == MProtocol::PAIRING_ERROR_NO_KEY) ? cmd.node.name : "";
                status_.pairedKey = ok && cmd.key.valid ? cmd.key.toHex() : "";
            } else if(cmd.type == SET_KEY) {
                if(protocol_ != nullptr) protocol_->setPairingKey(cmd.key);
            } else if(cmd.type == RESET_ESTOP) {
                NodeDescription droid;
                bool ok = protocol_ != nullptr && currentDroid(droid) && protocol_->resetRemoteEstop(droid);
                std::lock_guard<std::mutex> l(mutex_);
                status_.message = ok ? "E-stop reset -- center the sticks to drive" : "E-stop reset refused (the droid must allow remote reset)";
            } else if(cmd.type == GET_MODEL) {
                NodeDescription droid;
                if(protocol_ != nullptr && currentDroid(droid)) {
                    modelFrom_ = droid.addr;
                    { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Reading the droid's model and telemetry..."; }
                    uint8_t type = 0;
                    std::string model;
                    bool okModel = protocol_->retrieveModel(droid, type, model);
                    NodeVersion version;
                    bool okVersion = protocol_->retrieveVersion(droid, version);
                    loadActions(droid);
                    std::vector<RemoteTelemetryChannel> channels;
                    bool okChannels = protocol_->retrieveTelemetryChannels(droid, channels);
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.busy = false;
                    status_.modelKnown = okModel;
                    status_.droidType = okModel ? type : protocol_->discoveredDroidType(droid.addr);
                    status_.modelName = okModel ? model : "";
                    modelFailedMs_ = okModel ? 0 : millis();
                    status_.droidVersion = okVersion ? version.toString() : "";
                    status_.modelColors.clear();
                    status_.channelsLoaded = okChannels;
                    status_.channels = channels;
                    status_.channelValues.assign(channels.size(), 0.0f);
                    {   // angles in rad / degrees wrap (wheel angles, yaw): interpolate those the short way
                        std::vector<float> wraps;
                        for(auto& c: channels) wraps.push_back(c.unit == TELEM_UNIT_RAD ? 2 * float(M_PI) : c.unit == TELEM_UNIT_DEG ? 360.0f : 0.0f);
                        channelPlayback_.setWraps(wraps);
                    }
                    telemRateSent_ = -1;   // (re)start the stream at the chosen rate
                    status_.message = okModel ? "Droid model: " + (model.empty() ? std::string("none") : model) + ", " +
                                                std::to_string(channels.size()) + " telemetry channels"
                                              : "The droid doesn't tell its model (older firmware?)";
                }
            } else if(cmd.type == GET_ACTIONS || cmd.type == DO_ACTION) {
                NodeDescription node;
                if(protocol_ == nullptr || !currentDroid(node)) {
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.message = "Not paired with a droid that has actions";
                } else if(cmd.type == GET_ACTIONS) {
                    loadActions(node);
                } else {
                    bool state = false;
                    bool ok = protocol_->performAction(node, cmd.a, cmd.b, ActionValue(int(cmd.value)), &state);
                    std::lock_guard<std::mutex> l(mutex_);
                    if(ok && cmd.a < status_.actions.size() && cmd.b < status_.actions[cmd.a].actions.size())
                        status_.actions[cmd.a].actions[cmd.b].state = state;
                    if(!ok) status_.message = "The droid refused the action (another remote drives, no link, or E-stop)";
                }
            } else if(cmd.type >= GET_INPUTS && cmd.type <= SAVE_PARAMS) {
                NodeDescription node;
                if(protocol_ == nullptr) {
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.message = "Droid Depot and Sphero droids have fixed mappings and no parameters";
                } else if(!currentDroid(node)) {
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.message = "Not paired with a droid";
                } else {
                    // GET_INPUTS ... SAVE_PARAMS
                    static const char* busyTexts[] = {"Reading mappings...", "Sending mapping...", "Reading parameters...", "Setting parameter...", "Setting parameter...", "Saving on the droid..."};
                    static_assert(SAVE_PARAMS - GET_INPUTS + 1 == sizeof busyTexts / sizeof busyTexts[0], "busyTexts: one per command");
                    { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = busyTexts[cmd.type - GET_INPUTS]; }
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
            } else if(cmd.type == MEASURE) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = status_.measuring = true; status_.busyText = "Measuring the channels..."; }
                SpectrumMeasurement m;
                bool ok = proto_->supportsSpectrumMeasurement() && proto_->measureSpectrum(m);
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = status_.measuring = false;
                if(ok) { status_.spectrum = m; status_.haveSpectrum = true; }
                else status_.message = "Measuring the channels failed";
                status_.spectrumVersion++;
            } else if(cmd.type == SET_CHANNEL) {
                uint8_t from = proto_->currentChannel();
                size_t droids = proto_->pairedNodes().size();
                {
                    std::lock_guard<std::mutex> l(mutex_);
                    status_.busy = status_.measuring = true;
                    status_.busyText = "Moving " + std::string(droids ? "the droid " : "") + "to channel " + std::to_string(cmd.a) + "...";
                }
                bool ok = proto_->supportsChannelChange() && proto_->changeChannel(cmd.a);
                uint8_t now = proto_->currentChannel();
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = status_.measuring = false;
                if(ok) {
                    status_.message = "On channel " + std::to_string(now) + (droids ? " with " + status_.pairedName : "");
                    status_.channelChanges++;
                } else {
                    status_.message = "Channel " + std::to_string(cmd.a) + " failed" +
                                      (droids ? std::string(" (the droid didn't follow)") : std::string()) +
                                      " -- still on " + std::to_string(now ? now : from);
                }
            } else if(cmd.type == UNPAIR_ALL) {
                std::vector<NodeDescription> nodes = proto_->pairedNodes();
                for(auto& n: nodes) proto_->unpairFrom(n);
                std::lock_guard<std::mutex> l(mutex_);
                status_.message = "Unpaired";
                status_.haveTelemetry = false;
                status_.inputsLoaded = status_.paramsLoaded = false;
                status_.inputs.clear();
                status_.params.clear();
                status_.configVersion++;
                status_.modelKnown = status_.channelsLoaded = status_.streamRunning = false;
                status_.modelName.clear();
                status_.droidType = DROID_TYPE_UNKNOWN;
                status_.droidVersion.clear();
                status_.actionsLoaded = false;
                status_.actions.clear();
                status_.modelColors.clear();
                status_.channels.clear();
                status_.channelValues.clear();
                modelRequested_ = false;
            }
            refreshPairedStatus();
            refreshChannelStatus();
            std::lock_guard<std::mutex> l(mutex_);
            running_ = false;
        }
        // the bridge may report in or change its channel at any time
        if(millis() - channelStatusMs_ > 250) { refreshChannelStatus(); channelStatusMs_ = millis(); }

        // Current input, or neutral values if the UI stopped delivering it.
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

        // Link quality, for the status line (from the droid's telemetry and replies)
        if(protocol_ != nullptr && !protocol_->pairedNodes().empty()) {
            NodeAddr from;
            { std::lock_guard<std::mutex> l(mutex_); from = telemetryFrom_; }
            if(from.isZero()) from = protocol_->pairedNodes()[0].addr;
            LinkStats ls = protocol_->linkStats(from);
            MProtocol::PairingError ve = protocol_->versionError(from);
            std::lock_guard<std::mutex> l(mutex_);
            status_.link = ls;
            status_.versionError = MProtocol::pairingErrorText(ve);
        }

        // Once paired (also from storage): ask for the model and the telemetry channels, then keep the stream up
        // (Asked the wrong one -- an old pairing that isn't on? Then ask the node whose telemetry comes in.)
        // (Or the right one, but it wasn't on yet -- the Deck started first: ask again once its telemetry comes in.)
        bool askOther = false, askRetry = false;
        {
            std::lock_guard<std::mutex> l(mutex_);
            bool waiting = !status_.modelKnown && !status_.busy && !telemetryFrom_.isZero();
            askOther = waiting && !(telemetryFrom_ == modelFrom_);
            askRetry = waiting && telemetryFrom_ == modelFrom_ && modelFailedMs_ != 0 && telemetryMs_ > modelFailedMs_ &&
                       modelRetries_ < MODEL_RETRIES;
        }
        if(protocol_ != nullptr && !protocol_->pairedNodes().empty() && (!modelRequested_ || askOther || askRetry)) {
            if(!modelRequested_ || askOther) modelRetries_ = 0;
            else modelRetries_++;
            modelRequested_ = true;
            modelFailedMs_ = 0;   // until this query fails as well
            requestModelInfo();
        }
        stepTelemetryStream();
        stepHold();

        // a commercial droid that dropped the connection (switched off, out of range): try again now and then
        if(protocol_ == nullptr && !proto_->pairedNodes().empty() && !proto_->isConnected()) {
            static unsigned long lastTry = 0;
            if(millis() - lastTry > 5000) {
                { std::lock_guard<std::mutex> l(mutex_); status_.busy = true; status_.busyText = "Connecting..."; }
                bool ok = proto_->connect();
                lastTry = millis();
                std::lock_guard<std::mutex> l(mutex_);
                status_.busy = false;
                status_.message = ok ? "Connected" : "Droid not reachable -- trying again";
            }
        }

        updateBattery();

        // a Sphero droid with a weak battery (BB-8 goes to sleep right away then): say so, once per change
        if(protocol_ == nullptr && options_.commercial == SPHERO_BLE) {
            SpheroProtocol* sp = static_cast<SpheroProtocol*>(proto_);
            int key = proto_->isConnected() ? int(sp->batteryState()) * 2 + (sp->droidAsleep() ? 1 : 0) : -1;
            if(key != spheroReported_) {
                spheroReported_ = key;
                // e.g. "critical, 7.70 V (its limits: low 7.00 V, critical 6.50 V), 57 charges, last 1.2 h ago" (BB-8)
                std::string battery = sp->batteryDescription();
                std::lock_guard<std::mutex> l(mutex_);
                if(key >= 0 && sp->droidAsleep())
                    status_.message = "The droid went to sleep -- battery " + battery + ". Charge it.";
                else if(key >= 0 && (sp->batteryState() == SpheroProtocol::BATTERY_LOW || sp->batteryState() == SpheroProtocol::BATTERY_CRITICAL))
                    status_.message = "The droid reports its battery as " + battery + ": it may ignore commands. Charge it.";
            }
        }

        proto_->step();
        delay(2);
    }

    if(!options_.stateFile.empty()) proto_->saveNow(); // a change from the last second may still be pending
    delete proto_;
    proto_ = nullptr;
    protocol_ = nullptr;
    tx_ = nullptr;
    satLink_.end();
}
