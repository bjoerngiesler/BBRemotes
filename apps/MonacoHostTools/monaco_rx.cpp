/*
  monaco_rx -- a Monaco receiver on a PC, over UDP, a SatBridge, or Bluetooth LE (see README.md)

  Behaves like a small droid: inputs "turn" and "vel" with default mixes from axes 0 and 1, accepts
  pairing requests, prints the inputs, and sends telemetry back to the paired transmitter.

  Parameter "telemetry.rateHz" (1..50, default 10) sets the telemetry rate; a paired configurator (e.g. a
  remote) can read, set and save it. The groups "drive", "lights", "wifi" and "status" hold example
  parameters of every type (float, bool, int, string, secret string, read-only) that only get printed when
  changed -- test material for configurators like Monaco Deck. So are the inputs "headPitch" and
  "sound" (default mixes from axes 2 and 11). Saved parameters go to the files monaco_rx_<name>_<group>.par in
  the working directory and are loaded at start; pairing and mixes to monaco_rx_<name>_<transport>_state.bin.

    ./monaco_rx [transport options] [name] [seconds]     defaults: UDP on this computer, "HostRx", run forever

  Transport options: see Transport.h (--udp, --lan, --if <ip>, --port <n>, --sat <device>, --ble).
*/
#include <LibBBRemotes.h>
#include "Transport.h"
#include <cstdio>

using namespace bb::rmt;

static float turn = 0, vel = 0, headPitch = 0, sound = 0;
static unsigned long packets = 0;
static float maxTurn = 0, maxVel = 0;
static int telemetryRateHz = 10;
static std::string storagePrefix;
// Example parameters (only printed when changed)
static float maxSpeed = 1.2f;
static bool invertTurn = false;
static int brightness = 60;
static std::string ssid = "DroidNet", wpaKey = "";
static unsigned int uptimeS = 0;

// Parameter storage: one file per group.
static bool writeParams(const std::string& key, const void* data, size_t size) {
    FILE* f = fopen((storagePrefix + key + ".par").c_str(), "wb");
    if(f == nullptr) return false;
    bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
    return ok;
}

static int readParams(const std::string& key, void* data, size_t maxSize) {
    FILE* f = fopen((storagePrefix + key + ".par").c_str(), "rb");
    if(f == nullptr) return -1;
    size_t n = fread(data, 1, maxSize, f);
    fclose(f);
    return int(n);
}

int main(int argc, char** argv) {
    if(wantsHelp(argc, argv)) {
        ::printf("monaco_rx -- a Monaco receiver that behaves like a small droid, for testing remotes and transmitters\n\n"
               "Usage: monaco_rx [options] [name] [seconds]\n\n"
               "  name                  what transmitters see when they search (default: HostRx)\n"
               "  seconds               stop after this long (default: run until Ctrl-C)\n\n"
               "It accepts pairing, prints the inputs \"turn\" and \"vel\" (mixes from axes 0 and 1), sends telemetry back\n"
               "(parameter telemetry.rateHz, default 10 Hz), and has example parameters of every type for configurators.\n"
               "Pairing and mixes: monaco_rx_<name>_<transport>_state.bin, parameters: monaco_rx_<name>_<group>.par,\n"
               "in the working directory.\n\n"
               "  --battery <volts>[,low|critical]   report this battery in its telemetry (default: none, status N/A)\n\n"
               "%s\n"
               "UDP stays on this computer unless --lan or --if is given.\n", transportHelp());
        return 0;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0); // line by line, also into a file: logs survive a crash
    TransportOptions transport;
    std::vector<std::string> all, args;
    if(!parseTransportOptions(argc, argv, transport, all)) return 1;
    float batteryV = 0;
    Telemetry::SubsysStatus batteryStatus = Telemetry::STATUS_NA;
    for(size_t i = 0; i < all.size(); i++) {
        if(all[i] == "--battery" && i + 1 < all.size()) {
            std::string v = all[++i];
            batteryV = atof(v.c_str());
            batteryStatus = v.find(",critical") != std::string::npos ? Telemetry::STATUS_ERROR :
                            v.find(",low") != std::string::npos ? Telemetry::STATUS_DEGRADED : Telemetry::STATUS_OK;
        } else args.push_back(all[i]);
    }
    std::string nameStr = args.size() > 0 ? args[0] : "HostRx";
    const char* name = nameStr.c_str();
    float seconds = args.size() > 1 ? atof(args[1].c_str()) : 0;

    MProtocol* proto = createTransport(transport, name, true);
    if(proto == nullptr) return 1;
    MProtocol& protocol = *proto;

    storagePrefix = std::string("monaco_rx_") + name + "_";
    ParameterRegistry& reg = ParameterRegistry::global();
    reg.group("telemetry").add("rateHz", telemetryRateHz).range(1, 50).help("Telemetry rate in Hz")
        .onChange([](Parameter& p, Parameter::Source s) {
            Serial.printf("Telemetry rate now %d Hz (%s)\n", p.asInt(), s == Parameter::SOURCE_NETWORK ? "network" : "local");
        });
    auto announce = [](Parameter& p, Parameter::Source s) {
        Serial.printf("Parameter %s now %s (%s)\n", p.name().c_str(), p.isSecret() ? "****" : p.valueString().c_str(),
                      s == Parameter::SOURCE_NETWORK ? "network" : "local");
    };
    reg.group("drive").add("maxSpeed", maxSpeed).range(0, 2).step(0.05).help("Top speed in m/s").onChange(announce);
    reg.group("drive").add("invertTurn", invertTurn).help("Swap left and right").onChange(announce);
    reg.group("lights").add("brightness", brightness).range(0, 100).step(5).help("LED brightness in %").onChange(announce);
    reg.group("wifi").add("ssid", ssid, 32).help("Network name").onChange(announce);
    reg.group("wifi").add("wpaKey", wpaKey, 32).secret().help("Network password").onChange(announce);
    reg.group("status").add("uptimeS", uptimeS).readOnly().help("Seconds since start");
    // Extended telemetry: a few test channels (8: two packets per frame), and the model
    TelemetryGroup& tg = TelemetryRegistry::global().group("test");
    tg.add("sine", TELEM_UNIT_RAD, 0.001f, [] { return sinf(millis() / 1000.0f); })
      .add("cosine", TELEM_UNIT_RAD, 0.001f, [] { return cosf(millis() / 1000.0f); })
      .add("uptime_s", TELEM_UNIT_NONE, 0.1f, [] { return millis() / 1000.0f; });
    TelemetryGroup& mg = TelemetryRegistry::global().group("motors");
    for(const char* n: {"left_pwm", "right_pwm", "left_cur", "right_cur", "spare"})
        mg.add(n, TELEM_UNIT_PWM, 1.0f, [] { return 100.0f; });
    protocol.setDroidType(DROID_TYPE_VIRTUAL);
    protocol.setModelName("HostRx");
    reg.setStorageFunctions(readParams, writeParams);
    FILE* saved = fopen((storagePrefix + ParameterRegistry::storageKey("telemetry") + ".par").c_str(), "rb");
    if(saved != nullptr) {
        fclose(saved);
        if(reg.load()) Serial.printf("Loaded saved parameters: telemetry rate %d Hz\n", telemetryRateHz);
    }
    Receiver* rx = protocol.createReceiver();
    rx->addInput("turn", turn, AXIS_JOY_H);
    static InputID velI = rx->addInput("vel", vel, AXIS_JOY_V);
    // Custom names, so arming isn't automatic (see Receiver): vel only moves once the stick was centered. turn
    // is left as is -- the test transmitter starts it fully deflected.
    rx->setRequiresNeutralToArm(velI, true);
    static Receiver* srx = rx;
    // E-stop: the library has set the inputs to their failsafe values. This test droid lets a remote reset it.
    rx->setEstopCallback([]() { Serial.printf("RX E-stop: vel=%.3f turn=%.3f\n", vel, turn); });
    rx->setRemoteEstopReset(true);
    // Actions (doors, arms on a real droid): here they only print, to try remotes and Monaco Deck against
    ActionRegistry& actions = ActionRegistry::global();
    actions.group("Test").addTrigger("Wave", []() { Serial.printf("RX action: Wave\n"); });
    actions.group("Test").addToggle("Door", [](bool open) { Serial.printf("RX action: Door %s\n", open ? "open" : "closed"); });
    actions.group("Test").addHold("Extend", [](bool on) { Serial.printf("RX action: Extend %s\n", on ? "started" : "stopped"); });
    static bool armCheck = getenv("BBR_ARM_CHECK") != nullptr;
    static unsigned long disarmedPackets = 0, violations = 0;
    static float maxVelAfterEstop = 0;
    rx->addInput("headPitch", headPitch, AXIS_ROT_R);
    rx->addInput("sound", sound, {AXIS_BTN1, INTERP_LIN_POSITIVE});
    // Pairing and mixes (also those a remote sets) survive a restart; the protocol saves them when they change.
    useFileStorage(protocol, std::string("monaco_rx_") + name + "_" + transportKey(transport) + "_state.bin");
    if(protocol.restore()) {
        for(auto& n: protocol.pairedNodes())
            Serial.printf("Still paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
        Serial.printf("vel mix: axis %d%s\n", rx->mixForInput(velI).axis1,
                      rx->mixForInput(velI).interp1.i0 > 0 ? ", inverted" : "");
    }

    rx->setDataFinishedCallback([](const NodeAddr& addr, uint8_t seqnum) {
        if(srx->estopLatched() && fabsf(vel) > maxVelAfterEstop) maxVelAfterEstop = fabsf(vel);
        if(armCheck && !srx->isArmed(velI)) { // disarmed: vel must stay at its failsafe value (neutral, 0)
            disarmedPackets++;
            if(fabsf(vel) > 0.001f) violations++;
        }
        if(fabsf(turn) > maxTurn) maxTurn = fabsf(turn);
        if(fabsf(vel) > maxVel) maxVel = fabsf(vel);
        if(packets++ % 25 == 0) Serial.printf("RX from %s: vel=%.3f turn=%.3f (%lu packets)\n", addr.toString().c_str(), vel, turn, packets);
    });
    // The library has set the inputs to their failsafe values (neutral) before it calls this
    protocol.setCommTimeoutWatchdog(0.25, [](Protocol*, float s) {
        Serial.printf("RX timeout (%.1f s without data): vel=%.3f turn=%.3f\n", s, vel, turn);
    });
    protocol.setUnpairingCallback([](Protocol* p, const NodeDescription& n) {
        Serial.printf("Unpaired from \"%s\"\n", std::string(n.name).c_str());
    });
    protocol.setPairingCallback([](Protocol* p, const NodeDescription& n) {
        Serial.printf("RX paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
    });

    Serial.printf("Receiver \"%s\" ready (%s).\n", name, transportDescription(transport, proto).c_str());
    unsigned long start = millis(), lastTelemetry = 0;
    while(seconds <= 0 || millis() - start < seconds * 1000) {
        protocol.step();
        uptimeS = (millis() - start) / 1000;
        if(millis() - lastTelemetry > 1000UL / telemetryRateHz) { // default 10 Hz, like a droid
            lastTelemetry = millis();
            Telemetry t = {};
            t.batteryStatus = batteryStatus;
            t.batteryVoltage = batteryV;
            t.batteryCurrent = batteryV > 0 ? 0.8f : 0;
            t.driveStatus = t.servoStatus = t.overallStatus = Telemetry::STATUS_OK;
            t.driveMode = Telemetry::DRIVE_VEL;
            t.speed = vel;           // pretend the droid follows the command
            t.imuHeading = 90.0f;
            protocol.sendTelemetry(t);
        }
        delay(2);
    }
    Serial.printf("RX done: %lu packets, max |vel| %.2f, max |turn| %.2f\n", packets, maxVel, maxTurn);
    if(srx->estopLatched()) Serial.printf("RX E-stop still latched at the end, max |vel| after it %.2f\n", maxVelAfterEstop);
    if(armCheck) Serial.printf("RX arm check: %lu packets while vel was disarmed, %lu with vel != 0\n", disarmedPackets, violations);
    // The transmitter sends vel = 0.8 sin(t), turn = 0.5 cos(t); with timed runs, check that this arrived.
    if(seconds > 0 && (packets < 10 || maxTurn < 0.45f || maxTurn > 0.55f)) return 2;
    return 0;
}
