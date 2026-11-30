// Link: the transmitter's network side. Runs BBRemotes in its own thread, so sending at 25 Hz never depends
// on the UI's frame rate, and discovery or pairing (which block) never freeze the UI.
//
// The UI thread hands over the current gamepad state with setInput() every frame. If that stops for more than
// INPUT_TIMEOUT_MS (UI hung, app in the background without input), the link sends neutral values instead --
// sticks centered, buttons released -- so a droid never keeps executing a stale command.
#pragma once

#include <LibBBRemotes.h>
#include <atomic>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ControlInput {
    float leftX = 0, leftY = 0;     // -1..1, right / up positive
    float rightX = 0, rightY = 0;   // -1..1, right / up positive
    float triggerL = 0, triggerR = 0; // 0..1
    enum Button { A, B, X, Y, LEFT_STICK, L1, R1, START, DPAD_DOWN, DPAD_RIGHT, DPAD_LEFT, DPAD_UP, RIGHT_STICK, NUM_BUTTONS };
    bool buttons[NUM_BUTTONS] = {};
    bool haveIMU = false;           // the handheld's orientation, from the gamepad's gyro and accelerometer
    float roll = 0, pitch = 0, heading = 0; // degrees, -180..180
    float pots[2][2] = {{0, 0}, {0, 0}};    // [left/right half][Pot1/Pot2], 0..1, from the on-screen sliders
};

struct LinkOptions {
    std::string name = "Handheld";   // our node name
    std::string satDevice;           // non-empty: Monaco through a SatBridge on this serial port
    std::string satCommand;          // sent to the bridge first, e.g. "rss satbridge espnow 6" for a Monaco remote
    std::string udpInterface;        // UDP: interface IP ("127.0.0.1" = this computer only); empty = LAN
    bool ble = false;                // Monaco over Bluetooth LE (instead of UDP)
    std::string bleIdFile;           // BLE: our node ID is kept here (droids pair with it); created if missing
    std::string stateFile;           // non-empty: pairing kept in this file, so the droid is still paired after a restart
};

//! One input of the paired droid and how it is computed from the transmitter axes (receiver-side mixing).
struct DroidInput {
    std::string name;
    bool hasMix = false;
    bb::rmt::AxisMix mix;
};

struct DiscoveredNode {
    std::string name;
    bb::rmt::NodeDescription descr;
};

struct LinkStatus {
    bool ready = false;
    std::string transport;           // e.g. "UDP 192.168.1.5:7710" or "SatBridge /dev/cu.usbmodem2101"
    std::string error;
    bool busy = false;               // discovering or pairing
    std::string busyText;
    std::vector<DiscoveredNode> discovered;
    bool paired = false;
    std::string pairedName;
    bool haveTelemetry = false;
    bb::rmt::Telemetry telemetry;
    unsigned long telemetryAgeMs = 0;
    bool inputStale = true;          // no fresh input from the UI: sending neutral values
    std::string message;             // last notable event, for the UI

    // Configuration of the (first) paired droid, retrieved on request
    bool inputsLoaded = false;
    std::vector<DroidInput> inputs;
    bool paramsLoaded = false;
    std::vector<bb::rmt::RemoteParameterGroup> params;
    unsigned configVersion = 0;      // bumped whenever inputs or params are (re)loaded
};

class Link {
public:
    static const unsigned long INPUT_TIMEOUT_MS = 200;

    bool start(const LinkOptions& options);
    void stop();

    void setInput(const ControlInput& input);
    void requestDiscovery();
    void requestPairing(const DiscoveredNode& node);
    void requestUnpairAll();

    // Configuration of the first paired droid. All asynchronous; results and errors show up in status().
    void requestInputs();
    void requestSetMix(uint8_t input, const bb::rmt::AxisMix& mix);
    void requestParameters();
    void requestSetParameter(uint8_t group, uint8_t index, double value);
    void requestSetStringParameter(uint8_t group, uint8_t index, const std::string& value);
    void requestSaveParameters();

    static const int NUM_AXES = 19;
    //! The axis values this input produces, as the droid sees them (UNIT_UNITY, 0..1): [0..18] the primary (left)
    //! packet, [19..37] the secondary (right) one, i.e. the axis numbers receivers use (SECONDARY_ADD = 19).
    static void axisValues(const ControlInput& in, float out[2 * NUM_AXES]);
    static const char* axisName(int axis);
    //! Serial ports a SatBridge may be plugged into (USB serial devices), for picking one.
    static std::vector<std::string> serialPorts();

    LinkStatus status();

private:
    void run();
    bool setupProtocol();
    void applyInput(const ControlInput& in);
    void refreshPairedStatus();

    LinkOptions options_;
    std::thread thread_;
    std::atomic<bool> stop_{false};

    std::mutex mutex_;               // guards everything below
    ControlInput input_;
    unsigned long inputMs_ = 0;
    enum CommandType { DISCOVER, PAIR, UNPAIR_ALL, GET_INPUTS, SET_MIX, GET_PARAMS, SET_PARAM, SET_STRING_PARAM, SAVE_PARAMS };
    struct Command {
        CommandType type;
        DiscoveredNode node;
        uint8_t a = 0, b = 0;        // input / group, index
        bb::rmt::AxisMix mix;
        double value = 0;
        std::string text;
    };
    void push(const Command& c);
    void loadInputs(const bb::rmt::NodeDescription& node);
    void copyParams(const bb::rmt::NodeDescription& node);
    std::deque<Command> commands_;
    LinkStatus status_;
    unsigned long telemetryMs_ = 0;

    // owned by the link thread
    bb::rmt::MProtocol* protocol_ = nullptr;
    bb::rmt::Transmitter* tx_ = nullptr;
    HardwareSerial satLink_;
};
