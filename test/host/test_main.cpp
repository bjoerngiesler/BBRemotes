// Host unit tests for the BBRemotes core: wire format, mixes, failsafe and arming, the no-failsafe refusal,
// builder ID filter, link statistics, pairing, parameters, storage. No radio, no sockets: an in-memory transport
// records what is sent, and a Bus connects several such nodes so they can answer each other.
//
//   make -C test/host check
//   ./test/host/build/bbr_tests --print-golden     prints the current packet bytes (to update the golden values)
#include <LibBBRemotes.h>
#include "XBeeSim.h"
#include "MCS/ESP/BBRESPSendQueue.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <vector>

using namespace bb::rmt;

static int failures = 0, checks = 0;
#define CHECK(cond) do { checks++; if(!(cond)) { failures++; ::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while(0)
#define CHECK_NEAR(a, b) do { checks++; float _a = (a), _b = (b); if(fabsf(_a - _b) > 0.002f) { failures++; \
    ::printf("FAIL %s:%d: %s = %f, expected %f\n", __FILE__, __LINE__, #a, _a, _b); } } while(0)

// ---------------------------------------------------------------------------------------------------------
// In-memory transport
class TestProtocol;

//! Connects TestProtocols: what one sends is queued for the others and delivered when someone waits for a
//! reply (waitForPacket()) or steps -- like a radio, but deterministic. `tap` sees every packet before it is
//! delivered and can change it, or drop it by returning false.
struct Bus {
    struct Msg { TestProtocol* to; NodeAddr from; MPacket packet; };
    std::vector<TestProtocol*> nodes;
    std::deque<Msg> queue;
    std::function<bool(Msg&)> tap;
    void pump();                     //!< deliver everything queued, including what the deliveries send
};

class TestProtocol: public MProtocol {
public:
    struct Sent { NodeAddr addr; MPacket packet; bool broadcast; };
    std::vector<Sent> sent;
    Bus* bus = nullptr;
    NodeAddr self;
    bool pairingMode = true;
    void join(Bus& b, const NodeAddr& a) { bus = &b; self = a; b.nodes.push_back(this); }
    virtual bool init(const std::string& name) override { nodeName_ = name; return true; }
    virtual bool acceptsPairingRequests() override { return pairingMode; }
    // Pairing packets as broadcasts with a target (as ESP-NOW does), if set
    bool broadcastPairing = false;
    int keyChanges = 0;
    void setComealivePause(unsigned long ms) { comealivePauseMS_ = ms; }
    int comealives() const {
        int n = 0;
        for(auto& s: sent) if(s.broadcast && s.packet.type == MPacket::PACKET_TYPE_PAIRING && s.packet.payload.pairing.type == MPairingPacket::PAIRING_COMEALIVE) n++;
        return n;
    }
    virtual bool pairingByBroadcast() override { return broadcastPairing; }
    virtual bool isOwnAddressSuffix(const uint8_t s[3]) override { uint8_t o[3]; addressSuffix(self, o); return memcmp(o, s, 3) == 0; }
    virtual void linkKeysChanged() override { keyChanges++; }
    // Radio channels, if set: packets only reach nodes on the sender's channel (at the time of sending)
    bool channels = false;
    uint8_t channel = 1;
    virtual bool supportsChannelChange() override { return channels; }
    virtual uint8_t currentChannel() override { return channels ? channel : 0; }
    virtual std::vector<uint8_t> availableChannels() override {
        std::vector<uint8_t> c; if(channels) for(uint8_t i = 1; i <= 13; i++) c.push_back(i); return c;
    }
    virtual bool setChannel(uint8_t ch) override { if(!channels || ch < 1 || ch > 13) return false; channel = ch; return true; }
    bool hears(const TestProtocol* from) const { return !channels || !from->channels || channel == from->channel; }
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& p) override {
        sent.push_back({addr, p, false});
        if(bus) for(auto n: bus->nodes) if(n->self == addr && n->hears(this)) bus->queue.push_back({n, self, p});
        return true;
    }
    virtual bool transmitRawBroadcast(const MPacket& p) override {
        sent.push_back({NodeAddr(), p, true});
        if(bus) for(auto n: bus->nodes) if(n != this && n->hears(this)) bus->queue.push_back({n, self, p});
        return true;
    }
    virtual bool step() override { if(bus) bus->pump(); return MProtocol::step(); }
    void deliver(const NodeAddr& from, const MPacket& p) { incomingPacket(from, p); }
    //! Without a bus: the answer to the next blocking request (pairing, config), if any; else it times out at once.
    bool haveAnswer = false;
    NodeAddr answerFrom;
    MPacket answer;
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn, NodeAddr& addr, MPacket& packet, bool, float) override {
        if(bus) {
            // Deliver until our reply comes by; others' packets (and ours that aren't the reply) are handled
            // normally. An empty queue means nobody will answer: a timeout.
            while(!bus->queue.empty()) {
                Bus::Msg m = bus->queue.front();
                bus->queue.pop_front();
                if(bus->tap && !bus->tap(m)) continue;
                if(m.to == this && fn(m.packet, m.from)) { addr = m.from; packet = m.packet; return true; }
                m.to->deliver(m.from, m.packet);
            }
            return false;
        }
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
    void removePaired(const NodeAddr& addr) { removePairedNodeRoles(addr, true, true, true, true); }
};

void Bus::pump() {
    while(!queue.empty()) {
        Msg m = queue.front();
        queue.pop_front();
        if(tap && !tap(m)) continue;
        m.to->deliver(m.from, m.packet);
    }
}

//! The droids' and remotes' password in the tests (deriving takes a while with the sanitizers: once)
static const PairingKey& testKey() { static PairingKey k = PairingKey::fromPassword("droid password"); return k; }
static const PairingKey& otherKey() { static PairingKey k = PairingKey::fromPassword("another builder"); return k; }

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

// A centred stick has to arrive as exactly 0: 10 and 8 bit have no step for it, and a droid crept on the rest.
static void testAxisCentre() {
    MControlPacket c;
    AxisMix centred(AXIS_JOY_H, INTERP_LIN_CENTERED), inverted(AXIS_JOY_H, INTERP_LIN_CENTERED_INV);
    for(int a = 0; a < 10; a++) {
        memset((void*)&c, 0, sizeof(c));
        c.setAxis(a, 0, UNIT_UNITY_CENTERED);
        CHECK(c.getAxis(a, UNIT_UNITY_CENTERED) == 0);
        CHECK(c.getAxis(a, UNIT_UNITY) == 0.5f);
        CHECK(centred.compute(c.getAxis(a, UNIT_UNITY), 0, 1, 0, 0, 1) == 0);
        CHECK(inverted.compute(c.getAxis(a, UNIT_UNITY), 0, 1, 0, 0, 1) == 0);
        c.setAxis(a, -1, UNIT_UNITY_CENTERED); CHECK(c.getAxis(a, UNIT_UNITY_CENTERED) == -1);
        c.setAxis(a, 1, UNIT_UNITY_CENTERED);  CHECK(c.getAxis(a, UNIT_UNITY_CENTERED) == 1);
        float last = -2;                       // still strictly rising, one step at a time
        for(int raw = 0; raw < (a < 5 ? 1024 : 256); raw++) {
            c.setAxis(a, raw, UNIT_RAW);
            float v = c.getAxis(a, UNIT_UNITY_CENTERED);
            CHECK(v > last);
            last = v;
        }
    }
    for(int a = 10; a < 19; a++) {             // battery and buttons: 0 stays 0
        memset((void*)&c, 0, sizeof(c));
        CHECK(c.getAxis(a, UNIT_UNITY) == 0);
        c.setAxis(a, 1, UNIT_UNITY); CHECK(c.getAxis(a, UNIT_UNITY) == 1);
    }
}

static void testWireFormat() {
    CHECK(sizeof(MPacket) == 18);
    CHECK(sizeof(MControlPacket) == 14);
    CHECK(sizeof(NodeAddr) == 8);
    CHECK(sizeof(AxisMix) == 12);
    CHECK(wireFormatOK());   // the self-check every protocol's init() runs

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

#if BBR_HAS_COMMERCIAL_BLE
// Sphero BB-8 (API v1): what the transmitter sends with the Monaco Deck's mapping (Link::setCommercialMixes()).
// On BB-8, Roll with heading 0 and a positive speed rolls it forward, head first (tested 2026-12-10): so stick
// forward must send heading 0, stick back heading 180 (it turns round), and at rest speed 0, heading 0.
namespace {
struct RecordingCentral: BLECentral {
    std::vector<std::vector<uint8_t>> writes;
    bool begin(const std::string&) override { return true; }
    void end() override {}
    std::vector<Device> devices;   // what a scan finds
    bool scan(float, std::vector<Device>& found) override { found = devices; return true; }
    bool connect(const NodeAddr&, bool) override { return true; }
    void disconnect() override {}
    bool isConnected() override { return true; }
    int characteristic(const char*, const char*) override { return 1; }
    bool write(int, const uint8_t* d, size_t n, bool) override { writes.emplace_back(d, d + n); return true; }
};
struct FakeBB8: SpheroProtocol {
    void connectTo(BLECentral* c, const NodeDescription& n) {
        central_ = c; controlChar_ = 1; answerChar_ = -1; connectedModel_ = MODEL_BB8;
        pairedNodes_.push_back(n);
        syncInputs(n);
    }
    void poll() { answerChar_ = 1; pollAnswers(); }
};
}

// Commercial droids don't announce a droid type: discovery takes it from the name.
template<class P> struct ScanningBLE: P {
    void use(BLECentral* c) { this->central_ = c; }
};
static void testBLEDiscoveredTypes() {
    auto device = [](int i, const char* name) { BLECentral::Device d; d.addr = addr(i); d.name = name; return d; };
    auto devices = {device(1, "D2-0001"), device(2, "Q5-0002"), device(3, "BB-0003"), device(4, "GB-0004"), device(5, "DROID"), device(6, "TV")};
    ScanningBLE<SpheroProtocol> s;
    RecordingCentral* c = new RecordingCentral;   // the protocol deletes it
    c->devices = devices;
    s.use(c);
    CHECK(s.init("Remote") && s.discoverNodes());
    CHECK(s.numDiscoveredNodes() == 4);
    CHECK(s.discoveredDroidType(addr(1)) == DROID_TYPE_DIFFERENTIAL);
    CHECK(s.discoveredDroidType(addr(2)) == DROID_TYPE_DIFFERENTIAL);
    CHECK(s.discoveredDroidType(addr(3)) == DROID_TYPE_BALANCING_2AXIS);
    CHECK(s.discoveredDroidType(addr(4)) == DROID_TYPE_BALANCING_2AXIS);
    CHECK(s.discoveredDroidType(addr(6)) == DROID_TYPE_UNKNOWN);
    ScanningBLE<DroidDepotProtocol> dd;
    c = new RecordingCentral;
    c->devices = devices;
    dd.use(c);
    CHECK(dd.init("Remote") && dd.discoverNodes());
    CHECK(dd.numDiscoveredNodes() == 1 && dd.discoveredDroidType(addr(5)) == DROID_TYPE_DIFFERENTIAL);
}

// Its battery telemetry must not look like a droid that another remote drives (the "NOT ACTIVE" banner).
static void testSpheroTelemetry() {
    FakeBB8 p;
    NodeDescription n = {};
    n.addr = addr(42);
    n.name = "GB-91CC";
    p.connectTo(new RecordingCentral, n);   // the protocol deletes it
    int received = 0;
    Telemetry last;
    p.setTelemetryReceivedCB([&](Protocol*, const NodeAddr&, uint8_t, const Telemetry& t) { received++; last = t; });
    unsigned long start = millis();
    while(received == 0 && millis() - start < 3000) { p.poll(); delay(10); }
    CHECK(received == 1);
    CHECK(last.activeTransmitter && !last.estopLatched);
}

static void testSpheroBB8Roll() {
    RecordingCentral* central = new RecordingCentral;   // the protocol deletes it
    FakeBB8 p;
    NodeDescription n = {};
    n.addr = addr(42);
    n.name = "BB-91CC";
    p.connectTo(central, n);
    Transmitter* tx = p.createTransmitter();
    for(AxisID i = 0; i < NUM_DEFAULT_AXES; i++) if(!tx->setAxisName(i, defaultAxisName(i))) tx->addAxis(defaultAxisName(i), 8);
    for(AxisID i = 0; i < NUM_DEFAULT_AXES; i++) tx->addAxis(std::string("R") + defaultAxisName(i), 8);
    MixManager& mm = p.mixManager(n.addr);
    mm.setMix(p.inputWithName(n.addr, INPUT_NAME_SPEED), AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
    mm.setMix(p.inputWithName(n.addr, INPUT_NAME_TURN_RATE), AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED));
    mm.setMix(p.inputWithName(n.addr, INPUT_NAME_DOME_ANGLE), AxisMix(AxisID(NUM_DEFAULT_AXES + AXIS_JOY_H), INTERP_LIN_CENTERED));
    // stick up/down (0..1, the Deck's axisValues()) -> the Roll packet's speed and heading
    auto roll = [&](float joyV, float rightH, int& speed, int& heading) {
        for(int i = 0; i < 2 * NUM_DEFAULT_AXES; i++) tx->setAxisValue(AxisID(i), 0.5f, UNIT_UNITY);
        tx->setAxisValue(AXIS_JOY_V, joyV, UNIT_UNITY);
        tx->setAxisValue(AxisID(NUM_DEFAULT_AXES + AXIS_JOY_H), rightH, UNIT_UNITY);
        central->writes.clear();
        tx->transmit();
        speed = heading = -1;
        for(auto& w: central->writes)
            if(w.size() >= 11 && w[2] == 0x02 && w[3] == 0x30) { speed = w[6]; heading = (w[7] << 8) | w[8]; }
    };
    int s, h;
    roll(0.5f, 0.5f, s, h);  CHECK(s == 0 && h == 0);          // at rest: stays as it is (a centred 8-bit axis is a
                                                               // hair below 0: not "reverse", which turns it round)
    roll(1.0f, 0.5f, s, h);  CHECK(s == 255 && h == 0);        // forward: head first, no turn
    roll(0.0f, 0.5f, s, h);  CHECK(s == 255 && h == 180);      // back: turns round
    roll(0.5f, 1.0f, s, h);  CHECK(s == 0 && h == 90);         // standing, right stick right: looks right
    roll(0.5f, 0.0f, s, h);  CHECK(s == 0 && h == 270);        // and left
    roll(1.0f, 1.0f, s, h);  CHECK(s == 255 && h == 0);        // rolling: looking does nothing
}
#endif

// A SatBridge's "~spectrum" answer: both units, the longest (XBee, 16 channels), and what must be refused
static void testSpectrumLine() {
    SpectrumMeasurement m, back;
    m.unit = SpectrumMeasurement::UNIT_PERCENT;
    m.currentChannel = 6;
    for(uint8_t ch = 1; ch <= 13; ch++) m.channels.push_back({ch, uint16_t(2407 + 5 * ch), ch == 6 ? 100.0f : ch * 1.25f});
    std::string line = serializeSpectrumLine(m);
    CHECK(line.compare(0, 16, "~spectrum pct 6 ") == 0);
    CHECK(parseSpectrumLine(line, back));
    CHECK(back.unit == SpectrumMeasurement::UNIT_PERCENT && back.currentChannel == 6 && back.channels.size() == 13);
    CHECK(back.channels[0].channel == 1 && back.channels[0].centerMHz == 2412);
    CHECK(fabsf(back.channels[1].value - 2.5f) < 0.01f && fabsf(back.channels[5].value - 100.0f) < 0.01f);

    SpectrumMeasurement x;
    x.unit = SpectrumMeasurement::UNIT_DBM;
    x.currentChannel = 12;
    for(uint8_t ch = 11; ch <= 26; ch++) x.channels.push_back({ch, uint16_t(2405 + 5 * (ch - 11)), -float(100 - ch) - 0.04f});
    line = serializeSpectrumLine(x);
    CHECK(line.size() < 300);               // MSatProtocol keeps up to 320 characters of a text line
    CHECK(parseSpectrumLine(line, back));
    CHECK(back.unit == SpectrumMeasurement::UNIT_DBM && back.currentChannel == 12 && back.channels.size() == 16);
    CHECK(back.channels[15].channel == 26 && back.channels[15].centerMHz == 2480);
    CHECK(fabsf(back.channels[0].value - -89.0f) < 0.01f);   // -89.04 in tenths: -89.0

    back = m;
    CHECK(!parseSpectrumLine("~spectrum failed", back));
    CHECK(back.channels.size() == 13);      // left alone on failure
    CHECK(!parseSpectrumLine("~spectrum pct 6", back));            // no channels
    CHECK(!parseSpectrumLine("~spectrum pct 6 1:2412", back));     // no value
    CHECK(!parseSpectrumLine("~spectrum pct 6 1:2412:5x", back));  // garbage
    CHECK(!parseSpectrumLine("~spectrum foo 6 1:2412:5", back));   // unknown unit
    CHECK(parseSpectrumLine("~spectrum dbm 0 11:2405:-950", back) && back.channels[0].value < -94.9f);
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

// The secondary (right) remote: its packets feed the inputs only while the primary link is up, and its inputs go
// to failsafe when it goes silent (or its control loop stops) while the primary keeps sending
static void testSecondary() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0, dome = 0, nod = 0;
    static int timeouts = 0, rawPackets = 0;
    InputID speedI = rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    InputID domeI = rx->addInput(INPUT_NAME_DOME_RATE, dome, AxisID(AXIS_JOY_H + SECONDARY_ADD));  // drive input on the right remote
    rx->addInput("Nod", nod, AxisID(AXIS_JOY_V + SECONDARY_ADD));                                // not a drive input
    rx->setDataReceivedCallback([](const NodeAddr&, uint8_t, const void*, uint8_t) { rawPackets++; });
    p.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) { timeouts++; });
    NodeAddr remote = addr(12);
    p.addPaired(remote, true, false, false);
    auto sec = [](float v, float h) { return controlPacket(v, h, false, false); };

    // No primary yet: secondary packets don't reach the inputs
    p.incomingPacket(remote, sec(0.5f, 0));
    CHECK_NEAR(nod, 0);
    CHECK(rawPackets == 1);                                 // but the raw callback sees them (forwarding)

    // Primary up: both remotes drive (the drive input after neutral)
    p.incomingPacket(remote, controlPacket(0, 0));
    p.incomingPacket(remote, sec(0, 0));
    CHECK(rx->isArmed(domeI));
    p.incomingPacket(remote, controlPacket(0.3f, 0));
    p.incomingPacket(remote, sec(0.5f, 0.6f));
    CHECK_NEAR(speed, 0.3f);
    CHECK_NEAR(dome, 0.6f);
    CHECK_NEAR(nod, 0.5f);

    // The right remote goes silent, the left keeps sending: only the right remote's inputs go to failsafe
    for(int i = 0; i < 8; i++) { p.incomingPacket(remote, controlPacket(0.3f, 0)); p.step(); delay(20); }
    CHECK_NEAR(dome, 0);
    CHECK_NEAR(nod, 0);
    CHECK(!rx->isArmed(domeI));
    CHECK_NEAR(speed, 0.3f);
    CHECK(rx->isArmed(speedI));
    CHECK(timeouts == 0);                                   // not a lost link: the user's callback isn't called

    // It comes back with the stick deflected: the drive input waits for neutral
    p.incomingPacket(remote, sec(0.5f, 0.6f));
    CHECK_NEAR(nod, 0.5f);
    CHECK_NEAR(dome, 0);
    p.incomingPacket(remote, sec(0.5f, 0));
    p.incomingPacket(remote, sec(0.5f, 0.6f));
    CHECK_NEAR(dome, 0.6f);

    // Its control loop stops while its radio keeps sending: the same as silent
    auto secHb = [](float v, float h, uint8_t counter) {
        MPacket c = controlPacket(v, h, false, false);
        c.payload.control.heartbeatActive = true;
        c.payload.control.heartbeat = counter;
        return c;
    };
    p.incomingPacket(remote, secHb(0.5f, 0.6f, 1));
    for(int i = 0; i < 8; i++) {
        p.incomingPacket(remote, controlPacket(0.3f, 0));
        p.incomingPacket(remote, secHb(0.5f, 0.6f, 1));
        p.step(); delay(20);
    }
    CHECK_NEAR(dome, 0);
    CHECK_NEAR(nod, 0);
    CHECK(timeouts == 0);
    p.incomingPacket(remote, secHb(0, 0, 2));               // the counter moves again
    p.incomingPacket(remote, secHb(0.5f, 0.6f, 3));
    CHECK_NEAR(dome, 0.6f);

    // The left remote is lost while the right keeps sending: everything to failsafe, and the right remote can't
    // re-arm and drive on its own
    int rawBefore = rawPackets;
    for(int i = 0; i < 8; i++) { p.incomingPacket(remote, sec(0.5f, 0.6f)); p.step(); delay(20); }
    CHECK(timeouts == 1);
    CHECK_NEAR(speed, 0);
    CHECK_NEAR(dome, 0);
    CHECK_NEAR(nod, 0);
    p.incomingPacket(remote, sec(0, 0));                    // centered: would arm, if it got through
    p.incomingPacket(remote, sec(0.5f, 0.6f));
    CHECK_NEAR(dome, 0);
    CHECK_NEAR(nod, 0);
    CHECK(rawPackets > rawBefore);                          // still seen raw (a left remote keeps forwarding)

    // An E-stop from the right remote still counts
    MPacket e = sec(0, 0);
    e.payload.control.estop = true;
    p.incomingPacket(remote, e);
    CHECK(rx->estopLatched());
}

// A changed mix for an armed drive input: failsafe value, and neutral with the new mix before it follows again
static void testMixChange() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0, custom = 0;
    InputID speedI = rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    InputID customI = rx->addInput("Custom", custom, AXIS_JOY_V);
    p.setCommTimeoutWatchdog(1.0f, [](Protocol*, float) {});
    NodeAddr remote = addr(13);
    p.addPaired(remote, true, false, false);
    p.incomingPacket(remote, controlPacket(0, 0));
    p.incomingPacket(remote, controlPacket(0.6f, 0.5f));
    CHECK_NEAR(speed, 0.6f);

    rx->setMix(speedI, AxisMix(AXIS_JOY_V));                // the same mix again: nothing happens
    CHECK(rx->isArmed(speedI));
    CHECK_NEAR(speed, 0.6f);

    rx->setMix(speedI, AxisMix(AXIS_JOY_H));                // onto the horizontal axis, deflected right now
    CHECK(!rx->isArmed(speedI));
    CHECK_NEAR(speed, 0);
    p.incomingPacket(remote, controlPacket(0.6f, 0.5f));
    CHECK_NEAR(speed, 0);
    p.incomingPacket(remote, controlPacket(0.6f, 0));       // neutral with the new mix: arms
    p.incomingPacket(remote, controlPacket(0, 0.4f));
    CHECK_NEAR(speed, 0.4f);

    rx->setMix(customI, AxisMix(AXIS_JOY_H));               // inputs that don't require arming just switch
    CHECK(rx->isArmed(customI));
    p.incomingPacket(remote, controlPacket(0, 0.4f));
    CHECK_NEAR(custom, 0.4f);
}

// Several paired transmitters: one drives at a time; another takes over by holding any button
static void testActiveTransmitter() {
    TestProtocol p;
    p.init("Droid");
    Receiver* rx = p.createReceiver();
    static float speed = 0, sound = 0;
    static int timeouts = 0;
    rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
    rx->addInput("Sound", sound, {AXIS_BTN1, INTERP_LIN_POSITIVE});
    p.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) { timeouts++; });
    p.setTakeoverHoldTime(0.2f);
    NodeAddr a = addr(20), b = addr(21);
    p.addPaired(a, true, false, true);
    p.addPaired(b, true, false, true);
    CHECK(!p.hasActiveTransmitter());

    // The first one heard is active; the other one's packets don't reach the inputs
    p.incomingPacket(a, controlPacket(0, 0));
    CHECK(p.hasActiveTransmitter() && p.activeTransmitter() == a);
    p.incomingPacket(a, controlPacket(0.5f, 0));
    p.incomingPacket(b, controlPacket(0.9f, 0));
    CHECK_NEAR(speed, 0.5f);

    // Each one learns from the telemetry whether it is the active one
    p.sent.clear();
    Telemetry t = {};
    p.sendTelemetry(t);
    int toA = 0, toB = 0;
    for(auto& s: p.sent) {
        if(s.addr == a) { toA++; CHECK(s.packet.payload.state.activeTransmitter); }
        if(s.addr == b) { toB++; CHECK(!s.packet.payload.state.activeTransmitter); }
    }
    CHECK(toA == 1 && toB == 1);

    // The active one is lost: the other one keeps sending, but that doesn't count -- timeout, and A stays active
    for(int i = 0; i < 8; i++) { p.incomingPacket(b, controlPacket(0, 0)); p.step(); delay(20); }
    CHECK(timeouts == 1);
    CHECK_NEAR(speed, 0);
    CHECK(p.activeTransmitter() == a);

    // A short press doesn't take over; releasing restarts the hold
    p.incomingPacket(b, controlPacket(0, 0, true));
    delay(120);
    p.incomingPacket(b, controlPacket(0, 0, false));
    p.incomingPacket(b, controlPacket(0, 0, true));
    delay(120);
    p.incomingPacket(b, controlPacket(0, 0, true));
    CHECK(p.activeTransmitter() == a);
    // Held long enough: B takes over
    delay(120);
    p.incomingPacket(b, controlPacket(0, 0, true));
    CHECK(p.activeTransmitter() == b);
    CHECK_NEAR(speed, 0);
    // The button that was held doesn't fire its input; once released, B drives (drive inputs after neutral)
    p.incomingPacket(b, controlPacket(0, 0, true));
    CHECK_NEAR(sound, 0);
    p.incomingPacket(b, controlPacket(0, 0, false));
    p.incomingPacket(b, controlPacket(0.4f, 0));
    CHECK_NEAR(speed, 0.4f);
    p.incomingPacket(b, controlPacket(0.4f, 0, true));
    CHECK_NEAR(sound, 1);
    p.incomingPacket(b, controlPacket(0.4f, 0, false));

    // A comes back: ignored now
    p.incomingPacket(a, controlPacket(0.7f, 0));
    CHECK_NEAR(speed, 0.4f);

    // Holding the E-stop combo isn't a takeover, but the E-stop of an inactive transmitter counts
    MPacket e = controlPacket(0, 0, true);
    e.payload.control.estop = true;
    for(int i = 0; i < 4; i++) { p.incomingPacket(a, e); delay(80); }
    CHECK(p.activeTransmitter() == b);
    CHECK(rx->estopLatched());
    CHECK_NEAR(speed, 0);
    rx->resetEstop();

    // Unpairing the active transmitter: the next one heard becomes active
    p.removePaired(b);
    CHECK(!p.hasActiveTransmitter());
    p.incomingPacket(a, controlPacket(0, 0));
    CHECK(p.activeTransmitter() == a);
}

// V1: nodes with different protocol versions don't pair
static void testProtocolVersion() {
    TestProtocol droid;
    droid.init("Droid");
    droid.setPairingKey(testKey());
    MPacket req = {};
    req.type = MPacket::PACKET_TYPE_PAIRING;
    req.payload.pairing.type = MPairingPacket::PAIRING_REQUEST;
    req.payload.pairing.pairingPayload.request.pairAsTransmitter = true;
    req.payload.pairing.pairingPayload.request.protocolVersion = 0; // firmware from before 1.0
    droid.incomingPacket(addr(12), req);
    CHECK(!droid.isPaired(addr(12)));
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.reply.res == MPairingPacket::PAIRING_REPLY_INCOMPATIBLE_VERSION);
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.reply.protocolVersion == MONACO_PROTOCOL_VERSION);
    req.payload.pairing.pairingPayload.request.protocolVersion = MONACO_PROTOCOL_VERSION;
    droid.incomingPacket(addr(12), req);          // the right version: a challenge (pairing needs the proof)
    CHECK(!droid.isPaired(addr(12)));
    CHECK(droid.sent.back().packet.payload.pairing.type == MPairingPacket::PAIRING_CHALLENGE);
    CHECK(droid.sent.back().packet.payload.pairing.pairingPayload.challenge.keyID == testKey().keyID());

    // Requester side: an old droid says OK with version 0 -- we don't pair
    TestProtocol remote;
    remote.init("Remote");
    remote.setPairingKey(testKey());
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

// ---------------------------------------------------------------------------------------------------------
// Two nodes on a Bus: a remote (transmitter, pairs as configurator) and a droid (receiver)
struct RemoteAndDroid {
    Bus bus;
    TestProtocol remote, droid;
    Receiver* rx;
    float speed = 0, turn = 0;
    NodeDescription droidDescr = {};
    RemoteAndDroid() {
        remote.init("Remote"); remote.join(bus, addr(0x21)); remote.createTransmitter();
        droid.init("Droid"); droid.join(bus, addr(0x22));
        remote.setPairingKey(testKey()); droid.setPairingKey(testKey());
        rx = droid.createReceiver();
        rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
        rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);
    }
    bool discoverAndPair() {
        remote.discoverNodes(0.03f);
        for(unsigned i = 0; i < remote.numDiscoveredNodes(); i++) {
            const NodeDescription& n = remote.discoveredNode(i);
            if(n.addr == droid.self) { droidDescr = n; return remote.pairWith(n); }
        }
        return false;
    }
};

static const NodeDescription* pairedEntry(Protocol& p, const NodeAddr& a) {
    for(auto& n: p.pairedNodes()) if(n.addr == a) return &n;
    return nullptr;
}

// A droid without pairings repeats its COMEALIVE until its remote hears one and pairs again
static void testComealiveRepeat() {
    RemoteAndDroid t;
    CHECK(t.discoverAndPair());
    t.droid.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) {});
    t.remote.setNodeCameAliveCB([&t](const NodeAddr& a, const MPairingPacket&) { if(t.remote.isPaired(a)) t.remote.pairWith(t.droidDescr); });
    auto stepFor = [&t](unsigned long ms) { for(unsigned long s = millis(); millis() - s < ms; delay(1)) { t.droid.step(); t.bus.pump(); } };

    // The droid's pairing is gone (firmware upload) and the first two COMEALIVEs get lost
    t.droid.removePaired(t.remote.self);
    t.droid.sent.clear();
    t.droid.setComealivePause(20);
    int lost = 0;
    t.bus.tap = [&](Bus::Msg& m) { return !(m.from == t.droid.self && m.packet.type == MPacket::PACKET_TYPE_PAIRING && m.packet.payload.pairing.type == MPairingPacket::PAIRING_COMEALIVE && lost++ < 2); };
    stepFor(200);   // due at 0, 20, 60 ms; without the pairing another one at 140 ms
    CHECK(t.droid.comealives() == 3);
    CHECK(pairedEntry(t.droid, t.remote.self) != nullptr);

    // Unpaired on purpose: silent, although the remote would still answer
    t.droid.removePaired(t.remote.self);
    t.droid.sent.clear();
    stepFor(200);
    CHECK(t.droid.comealives() == 0);
    CHECK(t.droid.pairedNodes().empty());

    // Nobody there: the pauses double
    TestProtocol alone;
    alone.init("Alone"); alone.createReceiver(); alone.setComealivePause(20);
    alone.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) {});
    for(unsigned long s = millis(); millis() - s < 220; delay(1)) alone.step();   // 0, 20, 60, 140 ms, next at 300
    CHECK(alone.comealives() == 4);

    // Transmitters (remotes, Deck) announce themselves once
    TestProtocol tx;
    tx.init("Tx"); tx.createTransmitter(); tx.setComealivePause(5);
    for(unsigned long s = millis(); millis() - s < 50; delay(1)) tx.step();
    CHECK(tx.comealives() == 1);
}

static void testPairing() {
    RemoteAndDroid t;
    // Discovery: the droid answers, with name and roles
    CHECK(t.discoverAndPair());
    CHECK(std::string(t.droidDescr.name) == "Droid");
    CHECK(t.droidDescr.isReceiver && !t.droidDescr.isTransmitter);
    // Both sides store the other with the right roles: the remote is transmitter and configurator for the droid
    const NodeDescription* r = pairedEntry(t.droid, t.remote.self);
    const NodeDescription* d = pairedEntry(t.remote, t.droid.self);
    CHECK(r != nullptr && r->isTransmitter && r->isConfigurator && !r->isReceiver);
    CHECK(d != nullptr && d->isReceiver);
    CHECK(std::string(r != nullptr ? std::string(r->name) : "") == "Remote");

    // Now it drives: control packets reach the droid's inputs (after centering, see arming)
    Transmitter* tx = t.remote.transmitter();
    tx->setAxisValue(AXIS_JOY_V, 0, UNIT_UNITY_CENTERED); tx->transmit(); t.bus.pump();
    tx->setAxisValue(AXIS_JOY_V, 0.6f, UNIT_UNITY_CENTERED); tx->transmit(); t.bus.pump();
    CHECK_NEAR(t.speed, 0.6f);

    // Pairing again: the droid says "already paired", which counts as success; nothing is duplicated
    CHECK(t.remote.pairWith(t.droidDescr));
    CHECK(t.droid.pairedNodes().size() == 1 && t.remote.pairedNodes().size() == 1);

    // Unpair: the droid gets the info and drops the remote; its packets don't drive any more
    CHECK(t.remote.unpairFrom(t.droidDescr, true, true, true));
    t.bus.pump();
    CHECK(!t.droid.isPaired(t.remote.self));
    CHECK(!t.remote.isPaired(t.droid.self));
    MPacket c = controlPacket(-0.7f, 0);
    t.droid.deliver(t.remote.self, c);
    CHECK_NEAR(t.speed, 0.6f);   // unchanged (the failsafe would act on the timeout, not tested here)

    // Another password: the remote sees it in the challenge (key ID) and doesn't even send a proof
    t.remote.setPairingKey(otherKey());
    CHECK(!t.remote.pairWith(t.droidDescr));
    CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_WRONG_PASSWORD);
    CHECK(t.remote.lastChallengeKeyID() == testKey().keyID());
    CHECK(!t.droid.isPaired(t.remote.self) && !t.remote.isPaired(t.droid.self));
    t.remote.setPairingKey(testKey());

    // Droid not in pairing mode: no discovery reply, no pairing reply
    t.droid.pairingMode = false;
    t.remote.discoverNodes(0.03f);
    CHECK(t.remote.numDiscoveredNodes() == 0);
    CHECK(!t.remote.pairWith(t.droidDescr));
    CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_TIMEOUT);

    // Re-pair after unpairing
    t.droid.pairingMode = true;
    CHECK(t.discoverAndPair());
    CHECK(t.droid.isPaired(t.remote.self) && t.remote.isPaired(t.droid.self));

    // A lost pairing reply: the remote gives up (timeout) although the droid paired; pairing again works,
    // because "already paired" counts as success (with a new link key on both sides)
    t.remote.unpairFrom(t.droidDescr, true, true, true); t.bus.pump();
    t.bus.tap = [](Bus::Msg& m) { return !(m.packet.type == MPacket::PACKET_TYPE_PAIRING &&
                                           m.packet.payload.pairing.type == MPairingPacket::PAIRING_REPLY); };
    CHECK(!t.remote.pairWith(t.droidDescr));
    CHECK(t.droid.isPaired(t.remote.self));
    t.bus.tap = nullptr;
    CHECK(t.remote.pairWith(t.droidDescr));
    CHECK(t.remote.isPaired(t.droid.self));
    const PairingKey* lr = t.remote.linkKey(t.droid.self), *ld = t.droid.linkKey(t.remote.self);
    CHECK(lr != nullptr && ld != nullptr && *lr == *ld);
}

// Channels: discovery finds a droid on another channel; a new setup joins it there (the droid may be driven by
// others on its channel) and stores the channel; a protocol with other paired nodes moves the droid instead.
static void testChannels() {
    {
        RemoteAndDroid t;
        t.remote.channels = t.droid.channels = true;
        t.remote.channel = 1; t.droid.channel = 6;
        CHECK(t.discoverAndPair());
        CHECK(t.droidDescr.protoSpecific == 6);
        CHECK(t.remote.channel == 6 && t.droid.channel == 6);
        CHECK(t.droid.isPaired(t.remote.self) && t.remote.isPaired(t.droid.self));
        // stored with the protocol: a restored remote goes to channel 6
        StorageBlock b = {};
        CHECK(t.remote.serialize(b));
        TestProtocol r2; r2.init("Remote"); r2.channels = true; r2.channel = 1;
        CHECK(r2.deserialize(b));
        CHECK(r2.channel == 6);
    }
    {
        RemoteAndDroid t;
        t.remote.channels = t.droid.channels = true;
        t.remote.channel = 1; t.droid.channel = 9;
        t.remote.addPaired(addr(0x30), true, false, false);   // e.g. the other remote, on channel 1
        t.discoverAndPair();   // moving the droid (changeChannel's handshake) isn't modelled here: only who moves
        CHECK(t.droidDescr.protoSpecific == 9);
        CHECK(t.remote.channel == 1);                         // stays with the others
        CHECK(t.droid.isPaired(t.remote.self));
    }
}

// Pairing keys: the handshake proves the password without sending it; link keys; recorded packets don't help
static void testPairingKeys() {
    {
        // The same key as scripts/bbr_pairing_key.py (Python's hashlib) computes for the droid's build
        PairingKey k = PairingKey::fromPassword("bbr-test-pw");
        CHECK(k.toHex() == "3f0046cf142d6a7c67fda0b9defcee94");
        CHECK(k.keyID() == 0x7f764d7d);
    }
    {
        RemoteAndDroid t;
        std::vector<MPacket> pairing;   // everything a listener could record
        t.bus.tap = [&](Bus::Msg& m) { if(m.packet.type == MPacket::PACKET_TYPE_PAIRING) pairing.push_back(m.packet); return true; };
        // An app may store the state in the pairing callback: the link key must be there already
        bool remoteKeyInCB = false, droidKeyInCB = false;
        t.remote.setPairingCallback([&](Protocol*, const NodeDescription& n) { remoteKeyInCB = t.remote.linkKey(n.addr) != nullptr; });
        t.droid.setPairingCallback([&](Protocol*, const NodeDescription& n) { droidKeyInCB = t.droid.linkKey(n.addr) != nullptr; });
        CHECK(t.discoverAndPair());
        CHECK(remoteKeyInCB && droidKeyInCB);
        t.remote.setPairingCallback(nullptr);
        t.droid.setPairingCallback(nullptr);
        t.bus.tap = nullptr;
        // Both sides have the same link key, derived (not the droid's key itself), and it differs per pairing
        const PairingKey* lr = t.remote.linkKey(t.droid.self), *ld = t.droid.linkKey(t.remote.self);
        CHECK(lr != nullptr && ld != nullptr && *lr == *ld && *lr != testKey());
        PairingKey first = *lr;
        CHECK(t.remote.keyChanges > 0 && t.droid.keyChanges > 0);
        // Neither the key nor the link key appears in what went over the air
        bool leaked = false;
        for(auto& m: pairing) {
            std::string bytes((const char*)&m, sizeof m);
            for(size_t i = 0; i + 4 <= PairingKey::SIZE; i += 4) {
                if(bytes.find(std::string((const char*)testKey().bytes + i, 4)) != std::string::npos) leaked = true;
                if(bytes.find(std::string((const char*)first.bytes + i, 4)) != std::string::npos) leaked = true;
            }
        }
        CHECK(!leaked);
        // A recorded proof, replayed by a stranger after its own request: the droid's nonce is new, so it fails
        TestProtocol stranger;
        stranger.init("Remote"); stranger.join(t.bus, addr(0x21 + 0x10)); stranger.createTransmitter();
        MPacket req, proof;
        bool haveReq = false, haveProof = false;
        for(auto& m: pairing) {
            if(m.payload.pairing.type == MPairingPacket::PAIRING_REQUEST) { req = m; haveReq = true; }
            if(m.payload.pairing.type == MPairingPacket::PAIRING_PROOF) { proof = m; haveProof = true; }
        }
        CHECK(haveReq && haveProof);
        t.droid.sent.clear();
        t.droid.deliver(stranger.self, req);
        CHECK(!t.droid.sent.empty() && t.droid.sent.back().packet.payload.pairing.type == MPairingPacket::PAIRING_CHALLENGE);
        t.droid.deliver(stranger.self, proof);
        CHECK(!t.droid.isPaired(stranger.self));
        CHECK(t.droid.sent.back().packet.payload.pairing.pairingPayload.reply.res == MPairingPacket::PAIRING_REPLY_INVALID_KEY);
        // A proof without a challenge is ignored
        size_t n = t.droid.sent.size();
        t.droid.deliver(stranger.self, proof);
        CHECK(t.droid.sent.size() == n && !t.droid.isPaired(stranger.self));
        // Re-pairing (e.g. the remote lost its storage): a new link key on both sides
        CHECK(t.remote.pairWith(t.droidDescr));
        CHECK(*t.remote.linkKey(t.droid.self) == *t.droid.linkKey(t.remote.self));
        CHECK(*t.remote.linkKey(t.droid.self) != first);
        // Unpairing drops the link key
        t.remote.unpairFrom(t.droidDescr, true, true, true); t.bus.pump();
        CHECK(t.remote.linkKey(t.droid.self) == nullptr && t.droid.linkKey(t.remote.self) == nullptr);
    }
    {
        // Another builder's droid: the default password doesn't fit; the remote is told the key ID, then pairs
        // with that droid's password given for this pairing only. Its default stays.
        RemoteAndDroid t;
        t.droid.setPairingKey(otherKey());
        CHECK(!t.discoverAndPair());
        CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_WRONG_PASSWORD);
        CHECK(t.remote.lastChallengeKeyID() == otherKey().keyID());
        t.remote.setNextPairingKey(otherKey());
        CHECK(t.remote.pairWith(t.droidDescr));
        CHECK(t.remote.pairingKey() == testKey());
        // used up: a second droid with that password isn't paired with it automatically
        CHECK(t.remote.isPaired(t.droid.self));
    }
    {
        // No key on the droid, or on the remote: refused, with the reason
        RemoteAndDroid t;
        t.droid.setPairingKey(PairingKey());
        CHECK(!t.discoverAndPair());
        CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_PEER_NO_KEY);
        t.droid.setPairingKey(testKey());
        t.remote.setPairingKey(PairingKey());
        CHECK(!t.remote.pairWith(t.droidDescr));
        CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_NO_KEY);
    }
    {
        // An impostor answering in the droid's name without the key: its reply doesn't prove the key
        RemoteAndDroid t;
        CHECK(t.discoverAndPair());
        t.remote.unpairFrom(t.droidDescr, true, true, true); t.bus.pump();
        t.bus.tap = [](Bus::Msg& m) {
            if(m.packet.type == MPacket::PACKET_TYPE_PAIRING && m.packet.payload.pairing.type == MPairingPacket::PAIRING_REPLY)
                m.packet.payload.pairing.pairingPayload.reply.mac[0] ^= 1;
            return true;
        };
        CHECK(!t.remote.pairWith(t.droidDescr));
        CHECK(t.remote.lastPairingError() == MProtocol::PAIRING_ERROR_NOT_AUTHENTIC);
        CHECK(!t.remote.isPaired(t.droid.self));
    }
    {
        // Pairing packets as broadcasts (ESP-NOW): only the target reacts; two droids in pairing mode
        RemoteAndDroid t;
        TestProtocol droid2;
        droid2.init("Droid2"); droid2.join(t.bus, addr(0x23)); droid2.createReceiver(); droid2.setPairingKey(testKey());
        t.remote.broadcastPairing = t.droid.broadcastPairing = droid2.broadcastPairing = true;
        CHECK(t.discoverAndPair());
        CHECK(t.droid.isPaired(t.remote.self) && !droid2.isPaired(t.remote.self));
        CHECK(t.remote.isPaired(t.droid.self) && !t.remote.isPaired(droid2.self));
        bool unicast = false;
        for(auto& s: t.remote.sent) if(s.packet.type == MPacket::PACKET_TYPE_PAIRING && !s.broadcast &&
                                       s.packet.payload.pairing.type != MPairingPacket::PAIRING_UNPAIR_INFO) unicast = true;
        CHECK(!unicast);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Version query, and paired nodes whose protocol version changed (one side got new firmware)
static MPacket comealive(uint8_t version) {
    MPacket p = {};
    p.type = MPacket::PACKET_TYPE_PAIRING;
    p.payload.pairing.type = MPairingPacket::PAIRING_COMEALIVE;
    p.payload.pairing.pairingPayload.discovery.protocolVersion = version;
    return p;
}

static std::string readFile(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if(f == nullptr) return "";
    std::string s; char b[512]; size_t n;
    while((n = fread(b, 1, sizeof b, f)) > 0) s.append(b, n);
    fclose(f);
    return s;
}

static void testVersions(const std::string& dir) {
    RemoteAndDroid t;
    t.droid.setFirmwareVersion("0.9dev-x");
    CHECK(t.discoverAndPair());

    // The query: library, protocol and firmware version
    NodeVersion v;
    CHECK(t.remote.retrieveVersion(t.droidDescr, v));
    CHECK(v.libMajor == BBR_VERSION_MAJOR && v.libMinor == BBR_VERSION_MINOR && v.libPatch == BBR_VERSION_PATCH);
    CHECK(v.protocolVersion == MONACO_PROTOCOL_VERSION);
    CHECK(v.firmware == "0.9dev-x");
    TestProtocol stranger;                                  // not paired: no answer
    stranger.init("Stranger"); stranger.join(t.bus, addr(0x23)); stranger.createTransmitter();
    NodeDescription d = t.droidDescr;
    NodeVersion v2;
    CHECK(!stranger.retrieveVersion(d, v2));

    // The library version in the code is the one in library.json and library.properties
    char ver[32];
    snprintf(ver, sizeof ver, "%d.%d.%d%s%s", BBR_VERSION_MAJOR, BBR_VERSION_MINOR, BBR_VERSION_PATCH,
             BBR_VERSION_PRERELEASE[0] ? "-" : "", BBR_VERSION_PRERELEASE);
    std::string json = readFile(dir + "/../../../library.json"), props = readFile(dir + "/../../../library.properties");
    CHECK(!json.empty() && !props.empty());
    CHECK(json.find(std::string("\"version\": \"") + ver + "\"") != std::string::npos);
    CHECK(props.find(std::string("version=") + ver + "\n") != std::string::npos);

    // The droid gets newer firmware and says so when it comes alive: the remote ignores it until it matches
    static int telemetry = 0;
    t.remote.setTelemetryReceivedCB([](Protocol*, const NodeAddr&, uint8_t, const Telemetry&) { telemetry++; });
    Telemetry tm = {};
    t.droid.sendTelemetry(t.remote.self, tm);
    t.bus.pump();
    CHECK(telemetry == 1);
    t.remote.deliver(t.droid.self, comealive(MONACO_PROTOCOL_VERSION + 1));
    CHECK(t.remote.versionError(t.droid.self) == MProtocol::PAIRING_ERROR_PEER_TOO_NEW);
    t.droid.sendTelemetry(t.remote.self, tm);
    t.bus.pump();
    CHECK(telemetry == 1);
    t.remote.deliver(t.droid.self, comealive(MONACO_PROTOCOL_VERSION));
    CHECK(t.remote.versionError(t.droid.self) == MProtocol::PAIRING_ERROR_NONE);
    t.droid.sendTelemetry(t.remote.self, tm);
    t.bus.pump();
    CHECK(telemetry == 2);

    // A remote with old firmware: the droid takes neither control nor configuration from it
    t.droid.deliver(t.remote.self, comealive(0));
    CHECK(t.droid.versionError(t.remote.self) == MProtocol::PAIRING_ERROR_PEER_TOO_OLD);
    t.droid.deliver(t.remote.self, controlPacket(0, 0));
    t.droid.deliver(t.remote.self, controlPacket(0.5f, 0));
    CHECK_NEAR(t.speed, 0);
    CHECK(!t.remote.retrieveVersion(t.droidDescr, v2));
    t.droid.deliver(t.remote.self, comealive(MONACO_PROTOCOL_VERSION));
    t.droid.deliver(t.remote.self, controlPacket(0, 0));
    t.droid.deliver(t.remote.self, controlPacket(0.5f, 0));
    CHECK_NEAR(t.speed, 0.5f);
}

// Actions: listed by any paired node, performed only by the active transmitter (link up, no E-stop); holds stop
// without renewal, on link loss and on an E-stop; buttons in control packets fire nothing
static void testActions() {
    RemoteAndDroid t;
    ActionRegistry& reg = t.rx->actions();
    static int waves = 0;
    static bool door = false, extend = false;
    waves = 0; door = extend = false;
    reg.group("Arms").addTrigger("Wave", []() { waves++; });
    reg.group("Arms").addHold("Extend", [](bool a) { extend = a; });
    reg.group("Doors").addToggle("Utility", [](bool o) { door = o; });
    reg.group("Arms").addTrigger("bad name!", []() {});           // invalid: not added
    reg.group("Arms").addTrigger("Wave", []() {});                // duplicate: not added
    reg.group("Arms").addHold("Wiggle", [](bool) {});
    CHECK(reg.group("Arms").numActions() == 3);
    t.droid.setCommTimeoutWatchdog(0.1f, [](Protocol*, float) {});
    CHECK(t.discoverAndPair());
    const NodeDescription& d = t.droidDescr;

    // Listing
    std::vector<RemoteActionGroup> gs;
    CHECK(t.remote.retrieveActions(d, gs));
    CHECK(gs.size() == 2);
    if(gs.size() == 2) {
        CHECK(gs[0].name == "Arms" && gs[0].actions.size() == 3 && gs[1].name == "Doors");
        CHECK(gs[0].actions[0].name == "Wave" && gs[0].actions[0].type == ACTION_TRIGGER);
        CHECK(gs[0].actions[1].name == "Extend" && gs[0].actions[1].type == ACTION_HOLD);
        CHECK(gs[0].actions[2].name == "Wiggle");
        CHECK(gs[1].actions[0].type == ACTION_TOGGLE && !gs[1].actions[0].state);
    }

    // Performing: only the active transmitter -- the remote isn't before it has driven
    CHECK(!t.remote.performAction(d, 0, 0, ACTION_ON));
    CHECK(waves == 0);
    t.droid.deliver(t.remote.self, controlPacket(0, 0));
    CHECK(t.remote.performAction(d, 0, 0, ACTION_ON));
    CHECK(waves == 1);
    bool st = false;
    CHECK(t.remote.performAction(d, 1, 0, ACTION_FLIP, &st));
    CHECK(door && st);
    CHECK(t.remote.performAction(d, 1, 0, ACTION_OFF, &st));
    CHECK(!door && !st);
    CHECK(!t.remote.performAction(d, 0, 0, ACTION_OFF));         // a trigger can't be "off"
    CHECK(!t.remote.performAction(d, 5, 0, ACTION_ON));          // no such group

    // Buttons in control packets fire nothing
    MPacket b = controlPacket(0, 0);
    for(int axis = AXIS_BTN1; axis <= AXIS_BTN_CONF; axis++) b.payload.control.setAxis(AxisID(axis), 1, UNIT_UNITY);
    b.crc = b.calculateCRC();
    t.droid.deliver(t.remote.self, b);
    CHECK(waves == 1 && !door && !extend);
    t.droid.deliver(t.remote.self, controlPacket(0, 0));

    // A hold runs while renewed, and stops when it isn't
    CHECK(t.remote.performAction(d, 0, 1, ACTION_ON, &st));
    CHECK(extend && st);
    for(int i = 0; i < 6; i++) {                                 // renewed every 100 ms
        t.droid.deliver(t.remote.self, controlPacket(0, 0)); t.droid.step(); delay(20);
        if(i % 5 == 4) t.remote.performAction(d, 0, 1, ACTION_ON);
    }
    CHECK(extend);
    for(int i = 0; i < 20; i++) { t.droid.deliver(t.remote.self, controlPacket(0, 0)); t.droid.step(); delay(20); }
    CHECK(!extend);                                             // 400 ms without renewal
    CHECK(t.remote.performAction(d, 0, 1, ACTION_ON));
    CHECK(t.remote.performAction(d, 0, 1, ACTION_OFF, &st));
    CHECK(!extend && !st);                                      // stopped on request
    // sendAction: the same request without waiting for the answer (a remote's loop renewing a hold); the
    // node doesn't answer
    size_t before = t.droid.sent.size();
    CHECK(t.remote.sendAction(d, 0, 1, ACTION_ON));
    t.bus.pump();
    CHECK(extend);
    CHECK(t.droid.sent.size() == before);
    t.remote.step();
    CHECK(t.remote.sendAction(d, 0, 1, ACTION_OFF));
    t.bus.pump();
    t.remote.step();
    CHECK(!extend);
    CHECK(t.remote.performAction(d, 1, 0, ACTION_FLIP, &st) && st);   // waiting requests still get their answers
    CHECK(t.remote.performAction(d, 1, 0, ACTION_OFF, &st) && !st);

    // E-stop: the hold stops, and nothing can be performed while latched
    CHECK(t.remote.performAction(d, 0, 1, ACTION_ON));
    CHECK(extend);
    MPacket e = controlPacket(0, 0);
    e.payload.control.estop = true;
    e.crc = e.calculateCRC();
    t.droid.deliver(t.remote.self, e);
    CHECK(!extend);                                             // at once, not in the next step()
    t.droid.step();
    CHECK(!extend);
    CHECK(!t.remote.performAction(d, 0, 0, ACTION_ON));
    CHECK(waves == 1);
    t.rx->resetEstop();
    t.droid.deliver(t.remote.self, controlPacket(0, 0));
    CHECK(t.remote.performAction(d, 0, 0, ACTION_ON));
    CHECK(waves == 2);

    // Link loss: the hold stops, the toggle keeps its state; nothing can be performed without the link
    CHECK(t.remote.performAction(d, 1, 0, ACTION_ON));
    CHECK(t.remote.performAction(d, 0, 1, ACTION_ON));
    for(int i = 0; i < 8; i++) { t.droid.step(); delay(20); }
    CHECK(!extend);
    CHECK(door);
    CHECK(!t.remote.performAction(d, 0, 0, ACTION_ON));
    CHECK(waves == 2);

    // A node without a receiver (a remote) has no actions, and says so
    NodeDescription r = d;
    r.addr = t.remote.self;
    CHECK(t.droid.retrieveActions(r, gs));
    CHECK(gs.empty());
}

// ParameterRegistry::save() / load(): values by name, and a group that lost parameters in a firmware update (its
// stored record is larger than what the current group would save) still loads.
static void testParameterStorage() {
    std::map<std::string, std::vector<uint8_t>> store;
    auto read = [&](const std::string& key, void* data, size_t maxSize) -> int {
        auto it = store.find(key);
        if(it == store.end()) return -1;
        size_t n = it->second.size() < maxSize ? it->second.size() : maxSize;
        memcpy(data, it->second.data(), n);
        return int(n);
    };
    auto write = [&](const std::string& key, const void* data, size_t size) {
        store[key].assign((const uint8_t*)data, (const uint8_t*)data + size);
        return true;
    };

    float speed = 1.5f, gains[30];
    bool on = true;
    ParameterRegistry before;
    before.setStorageFunctions(read, write);
    before.group("Drive").add("speed", speed).range(0, 2);
    before.group("Drive").add("on", on);
    for(int i=0; i<30; i++) { gains[i] = float(i); before.group("Gains").add("g" + std::to_string(i), gains[i]); }
    CHECK(before.save());

    // After the update: "Gains" keeps one of its 30 parameters, "Drive" is unchanged
    float speed2 = 0, g29 = -1;
    bool on2 = false;
    ParameterRegistry after;
    after.setStorageFunctions(read, write);
    after.group("Drive").add("speed", speed2).range(0, 2);
    after.group("Drive").add("on", on2);
    after.group("Gains").add("g29", g29);
    CHECK(after.load());
    CHECK_NEAR(speed2, 1.5f);
    CHECK(on2 == true);
    CHECK_NEAR(g29, 29.0f);

    // A stored value out of the new bounds keeps the default
    float speed3 = 0.5f;
    ParameterRegistry narrower;
    narrower.setStorageFunctions(read, write);
    narrower.group("Drive").add("speed", speed3).range(0, 1);
    CHECK(narrower.load());
    CHECK_NEAR(speed3, 0.5f);

    // Stored with the protocol: restore() loads them, also when the protocol itself has no stored state
    float speed4 = 0;
    ParameterRegistry own;
    RemoteAndDroid t;
    t.droid.setParameterRegistry(&own);
    CHECK(&t.droid.parameters() == &own);
    t.droid.parameters().group("Drive").add("speed", speed4).range(0, 2);
    t.droid.restore();
    CHECK_NEAR(speed4, 0);                                      // not without storage functions
    CHECK(!own.hasStorageFunctions());
    t.droid.setParameterStorageFunctions(read, write);
    CHECK(own.hasStorageFunctions());
    CHECK(!t.droid.restore());
    CHECK_NEAR(speed4, 1.5f);

    // A registry with its own storage functions is left to the app: restore() doesn't overwrite unsaved values
    float speed5 = 0.7f;
    ParameterRegistry apart;
    apart.setStorageFunctions(read, write);
    apart.group("Drive").add("speed", speed5).range(0, 2);
    RemoteAndDroid t2;
    t2.droid.setParameterRegistry(&apart);
    t2.droid.restore();
    CHECK_NEAR(speed5, 0.7f);
}

// Parameter values from text (console, configurators) and bounds, per type
static void testParameterStrings() {
    static float f = 1.0f;
    static int i = 3;
    static bool b = false;
    f = 1.0f; i = 3; b = false;
    ParameterRegistry reg;
    ParameterGroup& g = reg.group("G");
    Parameter& pf = g.add("f", f).range(-1, 2);
    Parameter& pi = g.add("i", i).range(-5, 100000);
    Parameter& pb = g.add("b", b);
    CHECK(pf.setFromString("1.25") && f == 1.25f);
    CHECK(pf.setFromString("-0.5") && f == -0.5f);
    CHECK(!pf.setFromString("2.5") && f == -0.5f);    // above max
    CHECK(!pf.setFromString("1.0x") && !pf.setFromString("") && !pf.setFromString("nan"));
    CHECK(pi.setFromString("42") && i == 42);
    CHECK(pi.setFromString("-5") && i == -5);
    CHECK(pi.setFromString("7.0") && i == 7);          // whole number with a decimal point
    CHECK(pi.setFromString("1e3") && i == 1000);
    CHECK(!pi.setFromString("7.5") && i == 1000);      // not whole
    CHECK(!pi.setFromString("-6") && !pi.setFromString("100001") && i == 1000); // bounds
    CHECK(!pi.setFromString("99999999999") && !pi.setFromString("12abc"));
    CHECK(pb.setFromString("on") && b == true && pb.asBool());
    CHECK(pf.asFloat() == -0.5f && pi.asFloat() == 1000.0f && pi.asInt() == 1000);
}

static void testParameters() {
    RemoteAndDroid t;
    static float maxSpeed = 1.0f;
    static int count = 3;
    static bool enabled = false;
    static std::string label = "R2", password = "secret";
    maxSpeed = 1.0f; count = 3; enabled = false; label = "R2"; password = "secret";
    ParameterRegistry reg;
    ParameterGroup& g = reg.group("Drive");
    g.add("maxSpeed", maxSpeed).range(0, 2).step(0.1);
    g.add("count", count).min(0);
    g.add("enabled", enabled);
    ParameterGroup& n = reg.group("Net");
    n.add("label", label, 30);
    n.add("password", password, 20).secret();
    t.droid.setParameterRegistry(&reg);
    CHECK(t.discoverAndPair());

    // Retrieve: groups, names, types, bounds, values
    CHECK(t.remote.retrieveParameters(t.droidDescr));
    const std::vector<RemoteParameterGroup>& rp = t.remote.remoteParameters(t.droid.self);
    CHECK(rp.size() == 2);
    if(rp.size() != 2 || rp[0].parameters.size() != 3 || rp[1].parameters.size() != 2) { failures++; return; }
    CHECK(rp[0].name == "Drive" && rp[1].name == "Net");
    CHECK(rp[0].parameters[0].name == "maxSpeed" && rp[0].parameters[0].type == Parameter::TYPE_FLOAT);
    CHECK(rp[0].parameters[0].hasMin && rp[0].parameters[0].hasMax);
    CHECK_NEAR(rp[0].parameters[0].max.f, 2.0f);
    CHECK_NEAR(rp[0].parameters[0].asDouble(), 1.0f);
    CHECK(rp[0].parameters[1].type == Parameter::TYPE_INT && rp[0].parameters[1].value.i == 3);
    CHECK(rp[0].parameters[2].type == Parameter::TYPE_BOOL && rp[0].parameters[2].value.i == 0);
    CHECK(rp[1].parameters[0].type == Parameter::TYPE_STRING && rp[1].parameters[0].stringValue == "R2");
    CHECK(rp[1].parameters[0].maxLength() == 30);
    // Secret: known to exist, never read back
    CHECK(rp[1].parameters[1].secret && rp[1].parameters[1].stringValue.empty());
    for(auto& s: t.droid.sent) {
        if(s.packet.type != MPacket::PACKET_TYPE_CONFIG) continue;
        std::string bytes((const char*)&s.packet, sizeof(MPacket));
        CHECK(bytes.find("secret") == std::string::npos);
    }

    // Set: in bounds, out of bounds, wrong type is checked by the droid
    CHECK(t.remote.setRemoteParameter(t.droidDescr, 0, 0, 1.5));
    CHECK_NEAR(maxSpeed, 1.5f);
    CHECK(!t.remote.setRemoteParameter(t.droidDescr, 0, 0, 5.0));
    CHECK_NEAR(maxSpeed, 1.5f);
    CHECK(t.remote.setRemoteParameter(t.droidDescr, "Drive", "enabled", 1));
    CHECK(enabled);
    CHECK(!t.remote.setRemoteParameter(t.droidDescr, 0, 1, -1));   // min 0
    CHECK(count == 3);

    // Strings: several chunks, reassembled on the droid, applied after the last
    std::string longLabel = "Bavarian_R2_with_long_name_27";
    CHECK(t.remote.setRemoteStringParameter(t.droidDescr, 1, 0, longLabel));
    CHECK(label == longLabel);
    CHECK(t.remote.retrieveParameterValues(t.droidDescr));
    CHECK(t.remote.remoteParameters(t.droid.self)[1].parameters[0].stringValue == longLabel);
    CHECK(!t.remote.setRemoteStringParameter(t.droidDescr, 1, 0, std::string(31, 'x')));   // too long
    CHECK(label == longLabel);

    // A chunk corrupted on the way (the CRC wouldn't catch this): the checksum doesn't match, the value isn't applied
    int chunk = 0;
    t.bus.tap = [&chunk](Bus::Msg& m) {
        MConfigPacket& c = m.packet.payload.config;
        if(m.packet.type == MPacket::PACKET_TYPE_CONFIG && c.type == MConfigPacket::CONFIG_SET_PARAM_VALUE &&
           c.reply == MConfigPacket::CONFIG_TRANSMIT_REPLY && c.cfgPayload.paramString.offset == 9 && chunk++ == 0) {
            c.cfgPayload.paramString.data[0] ^= 0x20;
            m.packet.crc = m.packet.calculateCRC();
        }
        return true;
    };
    CHECK(!t.remote.setRemoteStringParameter(t.droidDescr, 1, 0, "Corrupted_on_the_way"));
    CHECK(label == longLabel);
    t.bus.tap = nullptr;

    // A lost chunk reply: the remote repeats the chunk, the droid acknowledges the repeat without appending it twice
    int dropped = 0;
    t.bus.tap = [&dropped](Bus::Msg& m) {
        MConfigPacket& c = m.packet.payload.config;
        return !(m.packet.type == MPacket::PACKET_TYPE_CONFIG && c.type == MConfigPacket::CONFIG_SET_PARAM_VALUE &&
                 c.reply == MConfigPacket::CONFIG_REPLY_OK && c.cfgPayload.paramString.offset == 9 && dropped++ == 0);
    };
    CHECK(t.remote.setRemoteStringParameter(t.droidDescr, 1, 0, "Repeated_chunk_reply"));
    CHECK(label == "Repeated_chunk_reply");
    CHECK(dropped >= 1);
    t.bus.tap = nullptr;

    // The value changes on the droid while the remote reads it: the remote notices and reads it again
    int changed = 0;
    t.bus.tap = [&changed](Bus::Msg& m) {
        MConfigPacket& c = m.packet.payload.config;
        if(m.packet.type == MPacket::PACKET_TYPE_CONFIG && c.type == MConfigPacket::CONFIG_GET_PARAM_VALUE &&
           c.reply == MConfigPacket::CONFIG_TRANSMIT_REPLY && c.cfgPayload.paramString.index == 0 &&
           c.cfgPayload.paramString.offset == 9 && changed++ == 0)
            label = "Changed_while_reading";
        return true;
    };
    CHECK(t.remote.retrieveParameterValues(t.droidDescr));
    CHECK(changed >= 1);
    CHECK(t.remote.remoteParameters(t.droid.self)[1].parameters[0].stringValue == "Changed_while_reading");
    t.bus.tap = nullptr;

    // Only configurators may set: a node paired only as transmitter can read but not write
    Bus bus2;
    TestProtocol droid2, txOnly;
    droid2.init("Droid2"); droid2.join(bus2, addr(0x31)); droid2.createReceiver(); droid2.setParameterRegistry(&reg);
    txOnly.init("TxOnly"); txOnly.join(bus2, addr(0x32));
    droid2.addPaired(txOnly.self, true, false, false);
    NodeDescription d2 = {}; d2.addr = droid2.self; d2.isReceiver = true;
    txOnly.addPaired(droid2.self, false, true, false);
    CHECK(txOnly.retrieveParameters(d2));
    CHECK(!txOnly.setRemoteParameter(d2, 0, 0, 0.5));
    CHECK_NEAR(maxSpeed, 1.5f);
}

// ---------------------------------------------------------------------------------------------------------
static void testStorage(const std::string& dir) {
    // In-memory storage block: pairing, mixes and the packet source survive a "restart" (a new protocol object)
    std::vector<uint8_t> block;
    auto read = [&block](void* data, size_t size) { if(block.size() != size) return false; memcpy(data, block.data(), size); return true; };
    auto write = [&block](const void* data, size_t size) { block.assign((const uint8_t*)data, (const uint8_t*)data + size); return true; };
    AxisMix potMix(AXIS_POT1, INTERP_LIN_POSITIVE);
    PairingKey savedLink;
    {
        RemoteAndDroid t;
        t.droid.setStorageFunctions(read, write);
        t.droid.setPacketSource(MPacket::PACKET_SOURCE_DROID);
        t.droid.setCommTimeoutWatchdog(5.0f, [](Protocol*, float) {});   // else step() refuses to run (no failsafe)
        CHECK(t.discoverAndPair());
        savedLink = *t.droid.linkKey(t.remote.self);
        // The remote can read the inputs; a mix changes (here locally; a remote's SET_MIX lands in the same
        // place). The droid saves SAVE_DELAY_MS after the last change, from step().
        CHECK(t.remote.retrieveInputs(t.droidDescr));
        t.rx->setMix(0, potMix);
        t.droid.storedStateChanged();
        delay(Protocol::SAVE_DELAY_MS + 20);
        t.droid.step();
        CHECK(block.size() == sizeof(StorageBlock));
    }
    {
        TestProtocol droid;
        droid.init("Droid");
        Receiver* rx = droid.createReceiver();
        float speed = 0, turn = 0;
        rx->addInput(INPUT_NAME_SPEED, speed, AXIS_JOY_V);
        rx->addInput(INPUT_NAME_TURN_RATE, turn, AXIS_JOY_H);
        droid.setStorageFunctions(read, write);
        CHECK(droid.restore());
        const NodeDescription* r = pairedEntry(droid, addr(0x21));
        CHECK(r != nullptr && r->isTransmitter && r->isConfigurator);
        CHECK(droid.linkKey(addr(0x21)) != nullptr && *droid.linkKey(addr(0x21)) == savedLink);   // the link key too
        CHECK(rx->mixForInput(0).axis1 == AXIS_POT1);
        CHECK(rx->mixForInput(1).axis1 == AXIS_JOY_H);
    }
    {
        // Other inputs (another firmware): the pairing is restored, the mixes aren't
        TestProtocol droid;
        droid.init("Droid");
        Receiver* rx = droid.createReceiver();
        float a = 0, b = 0;
        rx->addInput("Other", a, AXIS_JOY_V);
        rx->addInput(INPUT_NAME_TURN_RATE, b, AXIS_JOY_H);
        droid.setStorageFunctions(read, write);
        CHECK(droid.restore());
        CHECK(droid.isPaired(addr(0x21)));
        CHECK(rx->mixForInput(0).axis1 == AXIS_JOY_V);
    }
    {
        // A damaged block (CRC32-sealed) isn't restored: nothing paired
        std::vector<uint8_t> saved = block;
        block[block.size() / 2] ^= 0xff;
        TestProtocol droid;
        droid.init("Droid");
        droid.createReceiver();
        droid.setStorageFunctions(read, write);
        CHECK(!droid.restore());
        CHECK(droid.pairedNodes().empty());
        block = saved;
    }
    {
        // File storage on a host: written, read back
        std::string path = dir + "/storage_test.bin";
        remove(path.c_str());
        TestProtocol droid;
        droid.init("Droid");
        droid.createReceiver();
        useFileStorage(droid, path);
        CHECK(!droid.restore());                // nothing stored yet
        droid.addPaired(addr(0x41), true, false, true);
        CHECK(droid.saveNow());
        TestProtocol droid2;
        droid2.init("Droid");
        droid2.createReceiver();
        useFileStorage(droid2, path);
        CHECK(droid2.restore());
        CHECK(droid2.isPaired(addr(0x41)));
        remove(path.c_str());
    }
}

// A protocol from outside the library: registered with the factory, stored, loaded, described, and left alone
// in storage once this build no longer knows its type.
class ExternalProtocol: public TestProtocol {
public:
    ProtocolType type;
    ExternalProtocol(ProtocolType t): type(t) {}
    virtual ProtocolType protocolType() override { return type; }
};

static void testProtocolRegistration() {
    typedef ProtocolFactory PF;
    const ProtocolType EXT = ProtocolType('7');
    std::map<uint8_t, std::vector<uint8_t>> nvm;
    PF::setMemoryReadFunction([&nvm](uint8_t i, void* d, size_t n) {
        auto it = nvm.find(i); if(it == nvm.end() || it->second.size() != n) return false;
        memcpy(d, it->second.data(), n); return true;
    });
    PF::setMemoryWriteFunction([&nvm](uint8_t i, const void* d, size_t n) {
        nvm[i].assign((const uint8_t*)d, (const uint8_t*)d + n); return true;
    });
    PF::eraseAll();

    auto create = [EXT]() -> Protocol* { return new ExternalProtocol(EXT); };
    auto describe = [](const uint8_t*, std::vector<std::pair<std::string, std::string>>& d) { d.push_back({"Radio", "test"}); };
    // Taken or invalid types are refused
    CHECK(!PF::registerProtocol(MONACO_ESPNOW, "Fake ESP-NOW", create));      // the library's, even where not built
    CHECK(!PF::registerProtocol(SPEKTRUM_DSSS, "Spektrum", create));          // reserved
    CHECK(!PF::registerProtocol(INVALID_PROTOCOL, "Invalid", create));
    CHECK(!PF::registerProtocol(ProtocolType(0), "Zero", create));
    CHECK(!PF::registerProtocol(ProtocolType(' '), "Space", create));
    CHECK(!PF::registerProtocol(EXT, "", create));
    CHECK(!PF::registerProtocol(EXT, "No create", nullptr));
    CHECK(!PF::isProtocolTypeRegistered(EXT));
    CHECK(std::string(protocolTypeName(EXT)) == "Unknown");
    // Registered once; a second registration of the same type is refused
    CHECK(PF::registerProtocol(EXT, "External radio", create, describe));
    CHECK(!PF::registerProtocol(EXT, "Another radio", create));
    CHECK(PF::isProtocolTypeRegistered(EXT));
    CHECK(std::string(protocolTypeName(EXT)) == "External radio");
    CHECK(std::string(protocolTypeName(MONACO_XBEE)) == "Monaco over XBee");
    auto avail = PF::availableProtocolTypes();
    CHECK(std::find(avail.begin(), avail.end(), EXT) != avail.end());
    CHECK(std::find(avail.begin(), avail.end(), SPEKTRUM_DSSS) == avail.end());

    // Created, stored, loaded and described like the library's own
    Protocol* p = PF::getOrCreateProtocol(EXT);
    CHECK(p != nullptr && p->protocolType() == EXT);
    CHECK(PF::getOrCreateProtocol(EXT) == p);                                  // one instance per type
    if(p == nullptr) return;
    p->init("Ext");
    static_cast<ExternalProtocol*>(p)->addPaired(addr(0x51), true, false, true);
    CHECK(PF::storeProtocol("ext", p));
    CHECK(PF::commit());
    CHECK(!PF::unregisterProtocol(EXT));                                       // an instance exists
    CHECK(PF::destroyProtocol(&p));
    p = PF::loadProtocol("ext");
    CHECK(p != nullptr && p->protocolType() == EXT && p->isPaired(addr(0x51)));
    ProtocolDescription d;
    CHECK(PF::describeStoredProtocol("ext", d) && d.type == EXT);
    CHECK(d.details.size() == 1 && d.details[0].first == "Radio" && d.details[0].second == "test");
    if(p) PF::destroyProtocol(&p);

    // A build without the registration: the stored protocol stays, can't be loaded, is listed as unknown
    CHECK(!PF::unregisterProtocol(MONACO_XBEE));                               // the library's own stay
    CHECK(PF::unregisterProtocol(EXT));
    CHECK(PF::loadProtocol("ext") == nullptr);
    auto names = PF::storedProtocolNames();
    CHECK(std::find(names.begin(), names.end(), "ext") != names.end());
    ProtocolDescription d2;
    CHECK(PF::describeStoredProtocol("ext", d2) && d2.type == EXT && d2.details.empty());
    CHECK(std::string(protocolTypeName(d2.type)) == "Unknown");

    // An instance that says it is of another type is refused (it would get lost in destroy and storage)
    CHECK(PF::registerProtocol(ProtocolType('8'), "Liar", create));
    CHECK(PF::getOrCreateProtocol(ProtocolType('8')) == nullptr);
    CHECK(PF::unregisterProtocol(ProtocolType('8')));

    PF::eraseAll();
    PF::setMemoryReadFunction([](uint8_t, void*, size_t) { return false; });
    PF::setMemoryWriteFunction([](uint8_t, const void*, size_t) { return false; });
}

// ---------------------------------------------------------------------------------------------------------
// The XBee's start, against a simulated one, with a droid that keeps sending
static void testXBeeStart() {
    MPacket packet;
    memset(&packet, 0, sizeof(packet));
    packet.type = MPacket::PACKET_TYPE_STATE;
    packet.crc = packet.calculateCRC();
    const std::vector<uint8_t> radio((uint8_t*)&packet, (uint8_t*)&packet + sizeof(packet));

    struct { uint8_t bd, ap; const char* what; } cases[] = {{8, 0, "230400, transparent (set up by BBRemotes up to 1.1)"}, {3, 0, "new XBee"}};
    for(auto& c: cases) {
        ::printf("XBee: %s\n", c.what);
        XBeeSim xbee(c.bd, c.ap, radio);
        {
            MXBProtocol p;
            CHECK(p.init("A node name of over 20 characters", DEFAULT_RCHAN, DEFAULT_RPAN, &xbee.host));
            CHECK(xbee.plusses == 1);
            CHECK(xbee.saves == 1);
        }
        // from now on it starts in API mode, also after a power-up, without text mode and without saving again
        xbee.powerUp();
        MXBProtocol p;
        unsigned long start = millis();
        CHECK(p.init("Node", DEFAULT_RCHAN, DEFAULT_RPAN, &xbee.host));
        CHECK(millis() - start < 1000);
        CHECK(xbee.plusses == 1);
        CHECK(xbee.saves == 1);
        CHECK(p.hwAddress().addrHi() == 0x13a200 && p.hwAddress().addrLo() == 0x423e4b84);
        start = millis();
        while(millis() - start < 200) { p.step(); delay(5); }
        CHECK(p.transmitRawBroadcast(packet));
        CHECK(p.setChannel(uint8_t(0x0f)));
        CHECK(p.currentChannel() == 0x0f);
        CHECK(xbee.packetsSent > 0);
        xbee.powerDown();
        CHECK(xbee.saved().at("AP")[0] == 2 && xbee.saved().at("BD")[0] == 8 && xbee.saved().at("CH")[0] == DEFAULT_RCHAN);
        CHECK(xbee.saved().at("NI").size() == 20);
        CHECK(xbee.active().at("CH")[0] == 0x0f);
        CHECK(xbee.active().at("MY") == (std::vector<uint8_t>{0xff, 0xfe}));
        CHECK(xbee.active().at("NI") == (std::vector<uint8_t>{'N', 'o', 'd', 'e'}));
    }
}

// The search visits every channel and must end on ours, even if the XBee answers late or a command gets lost.
static void testXBeeSearch() {
    MPacket packet;
    memset(&packet, 0, sizeof(packet));
    packet.type = MPacket::PACKET_TYPE_PAIRING;
    MPairingPacket& d = packet.payload.pairing;
    d.type = MPairingPacket::PAIRING_DISCOVERY_REPLY;
    d.pairingPayload.discovery.isTransmitter = true;
    d.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION;
    d.pairingPayload.discovery.name = "R Remote";
    packet.crc = packet.calculateCRC();
    // The scan mask: every channel, or the factory default 12..23, where our own channel (26) isn't in the list
    struct { uint16_t mask; unsigned delay, lose, visited; } cases[] = {{0xffff, 300, 0, 0xffff}, {0xffff, 0, 2, 0xffff}, {0x1ffe, 0, 0, 0x9ffe}};
    for(auto& c: cases) {
        ::printf("XBee search: scan mask %04x, channel answers after %u ms, %u lost\n", c.mask, c.delay, c.lose);
        XBeeSim xbee(8, 2, std::vector<uint8_t>((uint8_t*)&packet, (uint8_t*)&packet + sizeof(packet)), c.mask);
        xbee.radioChannel = 0x15;   // the node is on another channel than we are
        struct PairedXBee: MXBProtocol { void addPaired(const NodeDescription& n) { pairedNodes_.push_back(n); } } p;
        CHECK(p.init("Node", DEFAULT_RCHAN, DEFAULT_RPAN, &xbee.host));
        NodeDescription droid = {};
        droid.addr.fromXBeeAddress(0x13a200, 0x41fee6ac);
        droid.isReceiver = true;
        p.addPaired(droid);
        Transmitter* tx = p.createTransmitter();
        xbee.channelDelay = c.delay;
        xbee.loseChannel = c.lose;
        xbee.channelsVisited = 0;
        CHECK(p.discoverNodes());
        CHECK(p.currentChannel() == DEFAULT_RCHAN);
        CHECK(xbee.channel == DEFAULT_RCHAN);
        ::printf("other packets to the droid: %u\n", (unsigned)xbee.otherUnicasts);
        CHECK(xbee.otherUnicasts <= 3);          // "I'm here", once
        CHECK(xbee.controlSent == 0);           // no control packets to the paired droid, which is switched off
        CHECK(xbee.channelsVisited == c.visited);
        CHECK(p.numDiscoveredNodes() == 1 && p.discoveredNode(0).protoSpecific == 0x15);
        unsigned long start = millis();
        while(xbee.controlSent == 0 && millis() - start < 1000) { p.step(); delay(5); }
        CHECK(xbee.controlSent > 0);            // and afterwards they go out again
        if(c.lose == 0) continue;
        // nor while pairing
        p.setNextPairingKey(PairingKey::fromPassword("password"));
        NodeDescription other = p.discoveredNode(0);
        xbee.controlSent = 0;
        xbee.loseChannel = 4;                    // the radio is busy for a while: the request waits for it
        CHECK(!p.pairWith(other));               // the simulated node doesn't answer
        CHECK(xbee.loseChannel == 0);
        CHECK(p.lastPairingError() == MProtocol::PAIRING_ERROR_TIMEOUT);
        CHECK(xbee.controlSent == 0 && p.currentChannel() == DEFAULT_RCHAN);
        xbee.controlSent = 0;
        tx->setEstop(true);
        CHECK(p.discoverNodes());
        CHECK(xbee.controlSent > 0);            // an E-stop is never held back
    }
}

// Control packets to a droid that is switched off mustn't queue up in the XBee.
// One packet at a time; a lost result and a stuck Wi-Fi library
static void testESPSendQueue() {
    typedef ESPSendQueue Q;
    auto pkt = [](MPacket::PacketType t, int mark, bool estop = false) { MPacket p(t, MPacket::PACKET_SOURCE_DROID, mark); if(t == MPacket::PACKET_TYPE_CONTROL) p.payload.control.estop = estop; return p; };
    const auto CTRL = MPacket::PACKET_TYPE_CONTROL, STATE = MPacket::PACKET_TYPE_STATE, CONFIG = MPacket::PACKET_TYPE_CONFIG;
    NodeAddr a, b; a.byte[0] = 1; b.byte[0] = 2;
    Q q; Q::Entry e;
    CHECK(q.idle() && !q.next(e, 0));
    q.push(a, pkt(CONFIG, 1)); q.push(a, pkt(CONFIG, 2)); q.push(b, pkt(STATE, 3));
    CHECK(q.next(e, 0) && e.packet.seqnum == 1);
    CHECK(!q.next(e, 1));                                     // the first one isn't done yet
    q.push(b, pkt(STATE, 4)); q.push(a, pkt(STATE, 5));       // 4 replaces 3, 5 goes to another node
    q.finished(); CHECK(q.next(e, 2) && e.packet.seqnum == 2);
    q.push(a, pkt(CTRL, 6, true)); q.push(a, pkt(CTRL, 7));   // an E-stop overtakes, and no later packet replaces it
    q.finished(); CHECK(q.next(e, 3) && e.packet.seqnum == 6 && e.packet.payload.control.estop);
    q.finished(); CHECK(q.next(e, 4) && e.packet.seqnum == 4 && e.addr == b);
    q.finished(); CHECK(q.next(e, 5) && e.packet.seqnum == 5 && e.addr == a);
    q.finished(); CHECK(q.next(e, 6) && e.packet.seqnum == 7);
    q.finished(); CHECK(q.idle());

    MPacket t0 = pkt(STATE, 1), t1 = pkt(STATE, 2);           // parts of extended telemetry don't replace each other
    t0.extended = t1.extended = 1; t1.payload.telemetry.part = 1;
    q.push(a, t0); q.push(a, t1);
    CHECK(q.next(e, 10) && e.packet.seqnum == 1); q.finished();
    CHECK(q.next(e, 10) && e.packet.seqnum == 2); q.finished();

    for(size_t i=0; i<Q::MAX_LENGTH; i++) CHECK(q.push(a, pkt(CONFIG, i)));
    CHECK(!q.push(a, pkt(CONFIG, 0)) && q.push(a, pkt(CTRL, 5, true)));   // full, but there's always room for an E-stop
    CHECK(q.next(e, 20) && e.packet.payload.control.estop);

    CHECK(!q.next(e, 20 + Q::LOST_MS - 1) && q.lost() == 0);  // a result that never comes
    unsigned long t = 20;
    for(int i=1; i<=5; i++) { t += Q::LOST_MS; CHECK(q.next(e, t) && q.lost() == unsigned(i)); CHECK(q.stuck(t) == (i == 5)); }
    q.finished(); CHECK(!q.stuck(t));
    q.next(e, t); q.failed(t); for(int i=0; i<3; i++) { q.next(e, t); q.failed(t); }   // refused
    CHECK(!q.stuck(t + Q::STUCK_MS - 1) && q.stuck(t + Q::STUCK_MS));
    q.clear(); CHECK(q.idle() && !q.stuck(t + Q::STUCK_MS));

    q.push(a, pkt(CONFIG, 1)); CHECK(q.next(e, 0xFFFFFFF0ul)); // millis() wraps around: no trouble on 32 bits either
    q.finished();
}

static void testXBeeAbsentDroid() {
    XBeeSim xbee(8, 2);
    struct PairedXBee: MXBProtocol { void addPaired(const NodeDescription& n) { pairedNodes_.push_back(n); } } p;
    CHECK(p.init("Node", DEFAULT_RCHAN, DEFAULT_RPAN, &xbee.host));
    NodeDescription droid = {};
    droid.addr.fromXBeeAddress(0x13a200, 0x41fee6ac);
    droid.isReceiver = true;
    p.addPaired(droid);
    Transmitter* tx = p.createTransmitter();
    unsigned wanted = 0;
    // 50 control packets per second, as from a left remote: step() sends its own 25, the others are forwarded
    auto run = [&](unsigned ms) {
        unsigned long start = millis(), next = start;
        xbee.controlSent = xbee.controlAcked = wanted = 0;
        while(millis() - start < ms) {
            if(millis() >= next) { next += 40; tx->transmit(); wanted += 2; }
            p.step();
            delay(1);
        }
    };
    run(500);
    CHECK(xbee.controlAcked == xbee.controlSent && xbee.controlSent > 15);   // droid there: all with ACK
    xbee.absent = true;
    run(4000);                               // notices it, and the queue built up until then goes out
    run(2000);
    ::printf("XBee, droid off: %u of %u control packets sent, %u with ACK\n", (unsigned)xbee.controlSent, wanted, (unsigned)xbee.controlAcked);
    CHECK(xbee.controlSent + 8 >= wanted && xbee.controlSent <= wanted + 8);
    CHECK(xbee.controlAcked >= 2 && xbee.controlAcked <= 6);
    tx->setEstop(true);
    unsigned long start = millis();
    run(300);
    ::printf("XBee, droid off: E-stop sent after %lu ms\n", xbee.estopMS == 0 ? 9999ul : xbee.estopMS - start);
    CHECK(xbee.estopMS != 0 && xbee.estopMS - start < 250);
    CHECK(xbee.estopUnacked == 0);
    tx->setEstop(false);
    run(3000);                               // the E-stop's queue goes out
    xbee.absent = false;
    run(1000);
    run(500);
    CHECK(xbee.controlAcked == xbee.controlSent && xbee.controlSent > 15);   // it's back: with ACK again
    CHECK(p.damagedFrames() == 0);

    p.setControlAcks(false);                 // like the left remote: none, but E-stops still with
    run(500);
    CHECK(xbee.controlAcked == 0 && xbee.controlSent > 15);
    xbee.estopUnacked = 0;
    tx->setEstop(true);
    run(300);
    CHECK(xbee.estopUnacked == 0 && xbee.controlAcked > 5);
}

int main(int argc, char** argv) {
    printGolden = argc > 1 && std::string(argv[1]) == "--print-golden";
    testWireFormat();
    if(printGolden) return 0;
    testSatLine();
    testSpectrumLine();
#if BBR_HAS_COMMERCIAL_BLE
    testSpheroBB8Roll();
    testSpheroTelemetry();
    testBLEDiscoveredTypes();
#endif
    testAxisCentre();
    testMixes();
    testRefuseWithoutFailsafe();
    testFailsafeAndArming();
    testMovesAtRestMix();
    testEstop();
    testHeartbeat();
    testSecondary();
    testMixChange();
    testActiveTransmitter();
    testProtocolVersion();
    testBuilderId();
    testLinkStats();
    testPairing();
    testComealiveRepeat();
    testPairingKeys();
    testChannels();
    testXBeeStart();
    testXBeeSearch();
    testXBeeAbsentDroid();
    testESPSendQueue();
    testParameters();
    testParameterStrings();
    testParameterStorage();
    std::string dir = argv[0];
    dir = dir.find_last_of("/\\") == std::string::npos ? "." : dir.substr(0, dir.find_last_of("/\\"));   // Windows: either
    testVersions(dir);
    testActions();
    testStorage(dir);
    testProtocolRegistration();
    ::printf("%d checks, %d failed\n", checks, failures);
    if(failures == 0) ::printf("host tests PASSED\n");
    return failures == 0 ? 0 : 1;
}
