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
    enum Button { A, B, X, Y, LEFT_STICK, L1, R1, START, NUM_BUTTONS };
    bool buttons[NUM_BUTTONS] = {};
};

struct LinkOptions {
    std::string name = "Handheld";   // our node name
    std::string satDevice;           // non-empty: Monaco through a SatBridge on this serial port
    std::string udpInterface;        // UDP: interface IP ("127.0.0.1" = this computer only); empty = LAN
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
    enum CommandType { DISCOVER, PAIR, UNPAIR_ALL };
    struct Command { CommandType type; DiscoveredNode node; };
    std::deque<Command> commands_;
    LinkStatus status_;
    unsigned long telemetryMs_ = 0;

    // owned by the link thread
    bb::rmt::MProtocol* protocol_ = nullptr;
    bb::rmt::Transmitter* tx_ = nullptr;
    HardwareSerial satLink_;
};
