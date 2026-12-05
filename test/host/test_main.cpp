// Host unit tests for the BBRemotes core: wire format, mixes, failsafe and arming, the no-failsafe refusal,
// builder ID filter, link statistics. No radio, no sockets: an in-memory transport records what is sent.
//
//   make -C test/host check
//   ./test/host/build/bbr_tests --print-golden     prints the current packet bytes (to update the golden values)
#include <LibBBRemotes.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace bb::rmt;

static int failures = 0, checks = 0;
#define CHECK(cond) do { checks++; if(!(cond)) { failures++; ::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)
#define CHECK_NEAR(a, b) do { checks++; float _a = (a), _b = (b); if(fabsf(_a - _b) > 0.002f) { failures++; \
    ::printf("FAIL %s:%d: %s = %f, expected %f\n", __FILE__, __LINE__, #a, _a, _b); } } while(0)

// ---------------------------------------------------------------------------------------------------------
// In-memory transport
class TestProtocol: public MProtocol {
public:
    struct Sent { NodeAddr addr; MPacket packet; bool broadcast; };
    std::vector<Sent> sent;
    virtual bool init(const std::string& name) override { nodeName_ = name; return true; }
    virtual bool acceptsPairingRequests() override { return true; }
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& p) override { sent.push_back({addr, p, false}); return true; }
    virtual bool transmitRawBroadcast(const MPacket& p) override { sent.push_back({NodeAddr(), p, true}); return true; }
    //! The answer to the next blocking request (pairing, config), if any; else it times out at once.
    bool haveAnswer = false;
    NodeAddr answerFrom;
    MPacket answer;
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn, NodeAddr& addr, MPacket& packet, bool, float) override {
        if(!haveAnswer || !fn(answer, answerFrom)) return false;
        haveAnswer = false;
        addr = answerFrom; packet = answer;
        return true;
    }
    //! Pair without the handshake (the base class part: adds the node, disarms the receiver, calls back).
    void addPaired(const NodeAddr& addr, bool transmitter, bool receiver, bool configurator) {
        NodeDescription d = {};
        d.addr = addr; d.name = "Peer"; d.isTransmitter = transmitter; d.isReceiver = receiver; d.isConfigurator = configurator;
        Protocol::pairWith(d);
    }
};

static NodeAddr addr(uint8_t last) { NodeAddr a = {}; for(int i = 0; i < 8; i++) a.byte[i] = 0x10 + i; a.byte[7] = last; return a; }

static MPacket controlPacket(float joyV, float joyH, bool btn1 = false, bool primary = true) {
    MPacket p = {};
    p.type = MPacket::PACKET_TYPE_CONTROL;
    for(int a = 0; a < 19; a++) p.payload.control.setAxis(a, a >= AXIS_BTN1 ? 0 : 0.5f, UNIT_UNITY);
    p.payload.control.setAxis(AXIS_JOY_V, joyV, UNIT_UNITY_CENTERED);
    p.payload.control.setAxis(AXIS_JOY_H, joyH, UNIT_UNITY_CENTERED);
    p.payload.control.setAxis(AXIS_BTN1, btn1 ? 1 : 0, UNIT_UNITY);
    p.payload.control.primary = primary;
    p.crc = p.calculateCRC();
    return p;
}

static std::string hex(const void* data, size_t len) {
    std::string s; char b[3];
    for(size_t i = 0; i < len; i++) { snprintf(b, sizeof b, "%02x", ((const uint8_t*)data)[i]); s += b; }
    return s;
}

// ---------------------------------------------------------------------------------------------------------
// Wire format: known packets serialize to exactly these bytes. Guards the bitfield layout (compiler, packing).
static bool printGolden = false;

static void checkGolden(const char* what, const MPacket& p, const char* expected) {
    std::string got = hex(&p, sizeof(p));
    if(printGolden) { ::printf("golden %-10s %s\n", what, got.c_str()); return; }
    checks++;
    if(got != expected) { failures++; ::printf("FAIL golden %s:\n  got      %s\n  expected %s\n", what, got.c_str(), expected); }
}

static void testWireFormat() {
    CHECK(sizeof(MPacket) == 18);
    CHECK(sizeof(MControlPacket) == 14);
    CHECK(sizeof(NodeAddr) == 8);
    CHECK(sizeof(AxisMix) == 12);

    TestProtocol p;
    p.init("Golden");
    p.setPacketSource(MPacket::PACKET_SOURCE_LEFT_REMOTE);
    NodeAddr to = addr(1);

    MPacket c = controlPacket(0.8f, -0.5f, true);
    p.sendPacket(to, c);                                    // stamps seqnum 0, source, CRC
    checkGolden("control", p.sent.back().packet, "00ff60fedf7ffffdfdfdfdfdbd8000000018");

    MPacket d = {};
    d.type = MPacket::PACKET_TYPE_PAIRING;
    d.payload.pairing.type = MPairingPacket::PAIRING_DISCOVERY_BROADCAST;
    d.payload.pairing.pairingPayload.discovery.builderId = 0x3e;
    d.payload.pairing.pairingPayload.discovery.isTransmitter = true;
    d.payload.pairing.pairingPayload.discovery.name = "Remote";
    p.sendPacket(to, d);                                    // seqnum 1
    checkGolden("pairing", p.sent.back().packet, "13003e00000152656d6f7465000000000078");

    MPacket cfg = {};
    cfg.type = MPacket::PACKET_TYPE_CONFIG;
    cfg.payload.config.type = MConfigPacket::CONFIG_SET_PARAM_VALUE;
    cfg.payload.config.cfgPayload.paramValue.group = 2;
    cfg.payload.config.cfgPayload.paramValue.index = 5;
    cfg.payload.config.cfgPayload.paramValue.type = Parameter::TYPE_FLOAT;
    cfg.payload.config.cfgPayload.paramValue.value = Parameter::fromDouble(Parameter::TYPE_FLOAT, 1.5).raw;
    p.sendPacket(to, cfg);                                  // seqnum 2
    checkGolden("config", p.sent.back().packet, "220b0205020000c03f000000000000000094");

    Telemetry t = {};
    t.batteryStatus = Telemetry::STATUS_OK; t.driveStatus = Telemetry::STATUS_DEGRADED;
    t.servoStatus = Telemetry::STATUS_ERROR; t.overallStatus = Telemetry::STATUS_NA;
    t.driveMode = Telemetry::DRIVE_VEL;
    t.speed = 1.25f; t.imuPitch = 10; t.imuRoll = -20; t.imuHeading = 90;
    t.batteryCurrent = 2.5f; t.batteryVoltage = 12.6f;
    p.setPacketSource(MPacket::PACKET_SOURCE_DROID);
    p.sendTelemetry(to, t);                                 // seqnum 3
    checkGolden("state", p.sent.back().packet, "39e401e2c4c1f10065600000000000000020");

    // And back: what was sent deserializes to the same values
    const MPacket& rc = p.sent[0].packet;
    CHECK(rc.crc == rc.calculateCRC());
    CHECK_NEAR(rc.payload.control.getAxis(AXIS_JOY_V, UNIT_UNITY_CENTERED), 0.8f);
    CHECK_NEAR(rc.payload.control.getAxis(AXIS_JOY_H, UNIT_UNITY_CENTERED), -0.5f);
    CHECK(rc.payload.control.getAxis(AXIS_BTN1, UNIT_UNITY) > 0.5f);
    CHECK(std::string(p.sent[1].packet.payload.pairing.pairingPayload.discovery.name) == "Remote");

    // Since protocol version 1: E-stop and heartbeat bits, version in discovery
    Transmitter* tx = p.createTransmitter();
    p.addPaired(to, false, true, false);
    tx->setAxisValue(AXIS_JOY_V, 0, UNIT_UNITY_CENTERED);
    tx->setEstop(true);
    tx->heartbeat();
    p.sent.clear();
    tx->transmit();                                         // seqnum 4
    checkGolden("estop", p.sent.back().packet, "48fffdf7df7ffffdfdfdfdfd3d80070000c6");
    CHECK(p.sent.back().packet.payload.control.estop);
    CHECK(p.sent.back().packet.payload.control.heartbeatActive);
    CHECK(p.sent.back().packet.payload.control.heartbeat == 1);
    tx->transmit();                                         // no heartbeat() since: the counter stays
    CHECK(p.sent.back().packet.payload.control.heartbeat == 1);
    tx->setEstop(false);
    tx->transmit();                                         // released, but less than ESTOP_MIN_MS ago: still sent
    CHECK(p.sent.back().packet.payload.control.estop);
    delay(Transmitter::ESTOP_MIN_MS + 20);
    tx->transmit();
    CHECK(!p.sent.back().packet.payload.control.estop);

    d.payload.pairing.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION;
    p.sendPacket(to, d);
    checkGolden("pairing1", p.sent.back().packet, "0b003e00000952656d6f74650000000000d8");
}

static void testSatLine() {
    MPacket c = controlPacket(0.3f, 0);
    NodeAddr a = addr(7);
    std::string line = serializeSatLine(a, c);
    CHECK(line.size() == SAT_LINE_LENGTH);
    NodeAddr a2; MPacket c2;
    CHECK(deserializeSatLine(line, a2, c2));
    CHECK(a2 == a);
    CHECK(memcmp(&c, &c2, sizeof(c)) == 0);

    std::string bad = line;                                 // one flipped hex digit in the packet: CRC fails
    bad[bad.size() - 4] = bad[bad.size() - 4] == '0' ? '1' : '0';
    CHECK(!deserializeSatLine(bad, a2, c2));
    CHECK(!deserializeSatLine(line.substr(0, line.size() - 1), a2, c2)); // truncated

    // The reader resyncs after garbage and a broken line
    SatLineReader r;
    std::string stream = "log text\n[0011" + line + "more log" + line;
    int complete = 0, valid = 0;
    for(char ch: stream) if(r.feed(ch)) { complete++; if(deserializeSatLine(r.line(), a2, c2)) valid++; }
    CHECK(valid == 2);
}

// ---------------------------------------------------------------------------------------------------------
static void testMixes() {
    AxisMix lin(AXIS_JOY_V);                                // INTERP_LIN_CENTERED
    CHECK_NEAR(lin.compute(0, 0, 1, 0, 0, 1), -1);
    CHECK_NEAR(lin.compute(0.25f, 0, 1, 0, 0, 1), -0.5f);
    CHECK_NEAR(lin.compute(0.5f, 0, 1, 0, 0, 1), 0);
    CHECK_NEAR(lin.compute(1, 0, 1, 0, 0, 1), 1);
    CHECK_NEAR(lin.compute(1.5f, 0, 1, 0, 0, 1), 1);       // clamped
    CHECK_NEAR(lin.compute(-0.5f, 0, 1, 0, 0, 1), -1);

    AxisMix inv(AXIS_JOY_V, INTERP_LIN_CENTERED_INV);
    CHECK_NEAR(inv.compute(0.75f, 0, 1, 0, 0, 1), -0.5f);

    AxisMix curve(AXIS_JOY_V, Interpolator{-100, -10, 0, 10, 100}); // 5-point curve: flat in the middle
    CHECK_NEAR(curve.compute(0.375f, 0, 1, 0, 0, 1), -0.05f);
    CHECK_NEAR(curve.compute(0.875f, 0, 1, 0, 0, 1), 0.55f);

    AxisMix add(AXIS_JOY_V, INTERP_LIN_CENTERED, AXIS_JOY_H, INTERP_LIN_CENTERED, MIX_ADD);
    CHECK_NEAR(add.compute(0.75f, 0, 1, 0.75f, 0, 1), 1.0f);
    AxisMix mult(AXIS_JOY_V, INTERP_LIN_CENTERED, AXIS_POT1, INTERP_LIN_POSITIVE, MIX_MULT);
    CHECK_NEAR(mult.compute(1, 0, 1, 0.5f, 0, 1), 0.5f);

    // Rest values: sticks centered, buttons released
    CHECK_NEAR(defaultAxisRestValue(AXIS_JOY_V), 0.5f);
    CHECK_NEAR(defaultAxisRestValue(AXIS_BTN1), 0);
    CHECK_NEAR(defaultAxisRestValue(AXIS_BTN_CONF + SECONDARY_ADD), 0);
    CHECK(!mixMovesAtRest(lin));
    CHECK(mixMovesAtRest(AxisMix(AXIS_JOY_V, INTERP_LIN_POSITIVE)));     // 0.5 at center
    CHECK(!mixMovesAtRest(AxisMix(AXIS_BTN1, INTERP_LIN_POSITIVE)));     // a button: 0 released
    CHECK(isDriveInputName(INPUT_NAME_SPEED));
    CHECK(!isDriveInputName(INPUT_NAME_DOME_ANGLE));
}

// ---------------------------------------------------------------------------------------------------------
// S1: a receiver without a failsafe refuses to operate
static void testRefuseWithoutFailsafe() {
    TestProtocol p;
    p.init("NoFailsafe");
    p.createReceiver();
    CHECK(p.step() == false);
    CHECK(p.sent.empty());                                  // not even the comealive went out

    p.setCommTimeoutWatchdog(0, [](Protocol*, float) {});   // rejected
    CHECK(p.step() == false);
    p.setCommTimeoutWatchdog(0.1f, nullptr);                // rejected
    CHECK(p.step() == false);
    CHECK(p.sent.empty());

    p.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) {});
    p.step();
    CHECK(!p.sent.empty());                                 // operating: comealive sent

    TestProtocol tx;                                        // transmitter only: not affected
    tx.init("TxOnly");
    tx.createTransmitter();
    tx.step();
    CHECK(!tx.sent.empty());
}

// ---------------------------------------------------------------------------------------------------------
// S2/S3: failsafe values on timeout (inputs first, then the callback), re-arm only at neutral
static void testFailsafeAndArming() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0, turn = 0, dome = 0, lights = 0, custom = 0;
    static float speedAtCallback = 99, turnAtCallback = 99;
    static int callbacks = 0;
    InputID speedI = rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    InputID turnI = rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);
    InputID domeI = rx->addInput(INPUT_NAME_DOME_ANGLE, dome, AXIS_JOY_V);     // not a drive input
    InputID lightsI = rx->addInput("Lights", lights, {AXIS_BTN1, INTERP_LIN_POSITIVE});
    InputID customI = rx->addInput("Custom", custom, AXIS_JOY_V);
    rx->setFailsafeHold(domeI);
    rx->setFailsafe(lightsI, 0.7f);
    CHECK(rx->requiresNeutralToArm(speedI));
    CHECK(rx->requiresNeutralToArm(turnI));
    CHECK(!rx->requiresNeutralToArm(domeI));
    CHECK(!rx->requiresNeutralToArm(customI));
    p.setCommTimeoutWatchdog(0.05f, [](Protocol*, float) { speedAtCallback = speed; turnAtCallback = turn; callbacks++; });

    NodeAddr remote = addr(2);
    p.addPaired(remote, true, false, false);

    // Boot with the stick deflected: drive inputs don't move, the others follow
    p.incomingPacket(remote, controlPacket(0.8f, 0.4f, true));
    CHECK_NEAR(speed, 0);
    CHECK_NEAR(turn, 0);
    CHECK(!rx->isArmed(speedI));
    CHECK_NEAR(dome, 0.8f);
    CHECK_NEAR(lights, 1);
    CHECK_NEAR(custom, 0.8f);

    // Centered: armed; then they follow
    p.incomingPacket(remote, controlPacket(0, 0));
    CHECK(rx->isArmed(speedI));
    CHECK(rx->isArmed(turnI));
    p.incomingPacket(remote, controlPacket(0.6f, -0.3f, true));
    CHECK_NEAR(speed, 0.6f);
    CHECK_NEAR(turn, -0.3f);

    // Link lost: failsafe values, inputs first, then the callback (once)
    delay(80);
    p.step();
    p.step();
    CHECK(callbacks == 1);
    CHECK_NEAR(speedAtCallback, 0);
    CHECK_NEAR(turnAtCallback, 0);
    CHECK_NEAR(speed, 0);
    CHECK_NEAR(dome, 0.6f);                                 // hold
    CHECK_NEAR(lights, 0.7f);                               // fixed value
    CHECK_NEAR(custom, 0);                                  // neutral
    CHECK(!rx->isArmed(speedI));

    // Link back with the stick deflected: no movement until centered (within the deadband)
    p.incomingPacket(remote, controlPacket(0.7f, 0));
    CHECK_NEAR(speed, 0);
    CHECK(rx->isArmed(turnI));                              // turn was centered in that packet
    p.incomingPacket(remote, controlPacket(0.08f, 0));      // outside the deadband (0.05)
    CHECK_NEAR(speed, 0);
    p.incomingPacket(remote, controlPacket(0.03f, 0));      // inside: arms, and follows from here
    CHECK(rx->isArmed(speedI));
    CHECK_NEAR(speed, 0.03f);
    p.incomingPacket(remote, controlPacket(0.5f, 0));
    CHECK_NEAR(speed, 0.5f);

    // Pairing another transmitter disarms
    p.addPaired(addr(3), true, false, false);
    CHECK(!rx->isArmed(speedI));
}

// A drive input whose mix isn't 0 at rest is accepted, but its failsafe is its rest value: that's what the
// warning (and the check in Deck) is for
static void testMovesAtRestMix() {
    TestProtocol p;
    p.init("Droid2");
    Receiver* rx = p.createReceiver();
    static float speed = 0;
    InputID speedI = rx->addInput(INPUT_NAME_SPEED, speed, {AXIS_JOY_V, INTERP_LIN_POSITIVE});
    CHECK_NEAR(rx->neutralValue(speedI), 0.5f);
    CHECK(mixMovesAtRest(rx->mixForInput(speedI)));
}

// ---------------------------------------------------------------------------------------------------------
// S4: E-stop latches, independent of the mixes; reset from the droid, or from a remote if allowed
static void testEstop() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0, dome = 0;
    static int estops = 0;
    InputID speedI = rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    rx->addInput(INPUT_NAME_DOME_RATE, dome, AXIS_JOY_H);
    rx->setEstopCallback([]() { estops++; });
    p.setCommTimeoutWatchdog(1.0f, [](Protocol*, float) {});
    NodeAddr remote = addr(8), other = addr(9);
    p.addPaired(remote, true, false, false);
    p.incomingPacket(remote, controlPacket(0, 0));
    p.incomingPacket(remote, controlPacket(0.6f, 0.4f));
    CHECK_NEAR(speed, 0.6f);

    MPacket e = controlPacket(0.6f, 0.4f);
    e.payload.control.estop = true;
    e.payload.control.primary = false;                      // also from a secondary packet
    p.incomingPacket(remote, e);
    CHECK(rx->estopLatched());
    CHECK(estops == 1);
    CHECK_NEAR(speed, 0);
    CHECK_NEAR(dome, 0);
    p.incomingPacket(remote, controlPacket(0.6f, 0.4f));    // ignored while latched
    CHECK_NEAR(speed, 0);

    // Telemetry carries the latched state
    p.addPaired(other, false, false, true);
    Telemetry t = {};
    p.sent.clear();
    p.sendTelemetry(other, t);
    CHECK(p.sent.back().packet.payload.state.estopLatched);

    // Remote reset: refused unless the droid allows it
    MPacket r = {};
    r.type = MPacket::PACKET_TYPE_CONFIG;
    r.payload.config.type = MConfigPacket::CONFIG_RESET_ESTOP;
    r.payload.config.reply = MConfigPacket::CONFIG_TRANSMIT_REPLY;
    p.sent.clear();
    p.incomingPacket(remote, r);
    CHECK(rx->estopLatched());
    rx->setRemoteEstopReset(true);
    p.incomingPacket(addr(10), r);                          // not paired: refused
    CHECK(rx->estopLatched());
    p.incomingPacket(remote, r);
    CHECK(!rx->estopLatched());

    // After a reset the drive inputs must see neutral again
    p.incomingPacket(remote, controlPacket(0.6f, 0));
    CHECK_NEAR(speed, 0);
    p.incomingPacket(remote, controlPacket(0, 0));
    p.incomingPacket(remote, controlPacket(0.6f, 0));
    CHECK_NEAR(speed, 0.6f);

    rx->triggerEstop();                                     // from the droid's own code
    CHECK(rx->estopLatched());
    rx->resetEstop();
    CHECK(!rx->estopLatched());
    CHECK(!rx->isArmed(speedI));
}

// S5: a transmitter whose radio keeps sending while its control loop is stuck counts as a lost link
static void testHeartbeat() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0;
    static int timeouts = 0;
    rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    p.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) { timeouts++; });
    NodeAddr remote = addr(11);
    p.addPaired(remote, true, false, false);
    auto hb = [](float v, uint8_t counter) {
        MPacket c = controlPacket(v, 0);
        c.payload.control.heartbeatActive = true;
        c.payload.control.heartbeat = counter;
        return c;
    };
    p.incomingPacket(remote, hb(0, 1));
    p.incomingPacket(remote, hb(0.5f, 2));
    CHECK_NEAR(speed, 0.5f);
    // The counter stops changing; the radio keeps sending every 20 ms
    for(int i = 0; i < 10; i++) { p.incomingPacket(remote, hb(0.5f, 2)); p.step(); delay(20); }
    CHECK(timeouts == 1);
    CHECK_NEAR(speed, 0);
    // Counter moves again: link alive, but the stick has to come back to neutral first
    p.incomingPacket(remote, hb(0.5f, 3));
    CHECK_NEAR(speed, 0);
    p.incomingPacket(remote, hb(0, 4));
    p.incomingPacket(remote, hb(0.5f, 5));
    CHECK_NEAR(speed, 0.5f);

    // Without heartbeatActive there is no supervision (transmitters that don't call heartbeat())
    timeouts = 0;
    for(int i = 0; i < 10; i++) { p.incomingPacket(remote, controlPacket(0.5f, 0)); p.step(); delay(20); }
    CHECK(timeouts == 0);
}

// V1: nodes with different protocol versions don't pair
static void testProtocolVersion() {
    TestProtocol droid;
    droid.init("Droid");
    MPacket req = {};
    req.type = MPacket::PACKET_TYPE_PAIRING;
    req.payload.pairing.type = MPairingPacket::PAIRING_REQUEST;
    req.payload.pairing.pairingPayload.request.pairingSecret = 0xbabeface;
    req.payload.pairing.pairingPayload.request.pairAsTransmitter = true;
    req.payload.pairing.pairingPayload.request.protocolVersion = 0; // firmware from before 1.0
    droid.incomingPacket(addr(12), req);
    CHECK(!droid.isPaired(addr(12)));
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.reply.res == MPairingPacket::PAIRING_REPLY_INCOMPATIBLE_VERSION);
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.reply.protocolVersion == MONACO_PROTOCOL_VERSION);
    req.payload.pairing.pairingPayload.request.protocolVersion = MONACO_PROTOCOL_VERSION;
    droid.incomingPacket(addr(12), req);
    CHECK(droid.isPaired(addr(12)));
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.reply.res == MPairingPacket::PAIRING_REPLY_OK);

    // Requester side: an old droid says OK with version 0 -- we don't pair
    TestProtocol remote;
    remote.init("Remote");
    remote.createTransmitter();
    NodeDescription d = {};
    d.addr = addr(13); d.isReceiver = true; d.name = "OldDroid";
    MPacket rep = {};
    rep.type = MPacket::PACKET_TYPE_PAIRING;
    rep.payload.pairing.type = MPairingPacket::PAIRING_REPLY;
    rep.payload.pairing.pairingPayload.reply.res = MPairingPacket::PAIRING_REPLY_OK;
    rep.payload.pairing.pairingPayload.reply.protocolVersion = 0;
    remote.haveAnswer = true; remote.answerFrom = d.addr; remote.answer = rep;
    CHECK(!remote.pairWith(d));
    CHECK(remote.lastPairingError() == MProtocol::PAIRING_ERROR_PEER_TOO_OLD);
    CHECK(remote.sent.back().packet.payload.pairing.pairingPayload.request.protocolVersion == MONACO_PROTOCOL_VERSION);
    rep.payload.pairing.pairingPayload.reply.res = MPairingPacket::PAIRING_REPLY_INCOMPATIBLE_VERSION;
    rep.payload.pairing.pairingPayload.reply.protocolVersion = MONACO_PROTOCOL_VERSION + 1;
    remote.haveAnswer = true; remote.answer = rep;
    CHECK(!remote.pairWith(d));
    CHECK(remote.lastPairingError() == MProtocol::PAIRING_ERROR_PEER_TOO_NEW);
    CHECK(!remote.pairWith(d));                             // nobody answers
    CHECK(remote.lastPairingError() == MProtocol::PAIRING_ERROR_TIMEOUT);
}

// ---------------------------------------------------------------------------------------------------------
static void testBuilderId() {
    TestProtocol droid;
    droid.init("Droid");
    droid.setBuilderId(7);
    MPacket d = {};
    d.type = MPacket::PACKET_TYPE_PAIRING;
    d.payload.pairing.type = MPairingPacket::PAIRING_DISCOVERY_BROADCAST;
    d.payload.pairing.pairingPayload.discovery.isTransmitter = true;

    d.payload.pairing.pairingPayload.discovery.builderId = 5;   // someone else's remote: no reply
    droid.incomingPacket(addr(4), d);
    CHECK(droid.sent.empty());
    d.payload.pairing.pairingPayload.discovery.builderId = 7;   // ours
    droid.incomingPacket(addr(4), d);
    CHECK(!droid.sent.empty());
    droid.sent.clear();
    d.payload.pairing.pairingPayload.discovery.builderId = 0;   // no builder ID: everyone
    droid.incomingPacket(addr(4), d);
    CHECK(!droid.sent.empty());

    CHECK(droid.builderIdMatches(0));
    CHECK(droid.builderIdMatches(7));
    CHECK(!droid.builderIdMatches(8));
    droid.setBuilderId(0);
    CHECK(droid.builderIdMatches(8));
}

static void testLinkStats() {
    TestProtocol p;
    p.init("Droid");
    p.createReceiver();
    p.setCommTimeoutWatchdog(1.0f, [](Protocol*, float) {});
    NodeAddr remote = addr(5);
    CHECK(!p.linkStats(remote).valid);
    p.addPaired(remote, true, false, false);
    p.incomingPacket(remote, controlPacket(0, 0));
    delay(120);
    p.incomingPacket(remote, controlPacket(0, 0));
    LinkStats s = p.linkStats(remote);
    CHECK(s.valid);
    CHECK(s.maxGapMS >= 110 && s.maxGapMS < 400);
    CHECK(s.ageMS < 50);
    CHECK(!p.linkStats(addr(6)).valid);                     // unpaired nodes aren't tracked
    p.incomingPacket(addr(6), controlPacket(0, 0));
    CHECK(!p.linkStats(addr(6)).valid);
}

int main(int argc, char** argv) {
    printGolden = argc > 1 && std::string(argv[1]) == "--print-golden";
    testWireFormat();
    if(printGolden) return 0;
    testSatLine();
    testMixes();
    testRefuseWithoutFailsafe();
    testFailsafeAndArming();
    testMovesAtRestMix();
    testEstop();
    testHeartbeat();
    testProtocolVersion();
    testBuilderId();
    testLinkStats();
    ::printf("%d checks, %d failed\n", checks, failures);
    if(failures == 0) ::printf("host tests PASSED\n");
    return failures == 0 ? 0 : 1;
}
