// Link: the transmitter's network side. Runs BBRemotes in its own thread, so sending at 25 Hz never depends
// on the UI's frame rate, and discovery or pairing (which block) never freeze the UI.
//
// The UI thread hands over the current gamepad state with setInput() every frame. If that stops for more than
// INPUT_TIMEOUT_MS (UI hung, app in the background without input), the link sends neutral values instead --
// sticks centered, buttons released -- so a droid never keeps executing a stale command.
#pragma once

#include <LibBBRemotes.h>
#include "TelemetryPlayback.h"
#include <atomic>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct ControlInput {
    float leftX = 0, leftY = 0;     // -1..1, right / up positive
    float rightX = 0, rightY = 0;   // -1..1, right / up positive
    float triggerL = 0, triggerR = 0; // 0..1
    enum Button { A, B, X, Y, LEFT_STICK, L1, R1, START, DPAD_DOWN, DPAD_RIGHT, DPAD_LEFT, DPAD_UP, RIGHT_STICK,
                  PADDLE_L4, PADDLE_L5, PADDLE_R4, PADDLE_R5, NUM_BUTTONS };   // paddles: the Steam Deck's back buttons
    bool buttons[NUM_BUTTONS] = {};
    bool haveIMU = false;           // the handheld's orientation, from the gamepad's gyro and accelerometer
    float roll = 0, pitch = 0, heading = 0; // degrees, -180..180
    float pots[2][2] = {{0, 0}, {0, 0}};    // [left/right half][Pot1/Pot2], 0..1, from the on-screen sliders
    bool rightPrimary = false;      // the right half is the primary remote (AppPrefs::rightPrimary), the left the secondary
};

struct LinkOptions {
    std::string name = "Handheld";   // our node name
    std::string satDevice;           // non-empty: Monaco through a SatBridge on this serial port
    std::string satCommand;          // sent to the bridge first, e.g. "rss satbridge espnow 6" for a Monaco remote
    std::string udpInterface;        // UDP: interface IP ("127.0.0.1" = this computer only); empty = LAN
    bool ble = false;                // Monaco over Bluetooth LE (instead of UDP)
    //! Not INVALID_PROTOCOL: this protocol, made by ProtocolFactory (instead of satDevice / ble / UDP). The commercial
    //! droids (DROIDDEPOT_BLE, SPHERO_BLE) or a type a plugin registered. Link goes by what the protocol says it
    //! does (Monaco or not, connections, where mixing happens), not by the type.
    bb::rmt::ProtocolType protocol = bb::rmt::INVALID_PROTOCOL;
    //! With `protocol`: on the link thread, after the protocol is made and before its init() (a plugin transport's
    //! settings, DeckTransport::configure). false: the link fails with the error.
    std::function<bool(bb::rmt::Protocol*, std::string& error)> configure;
    std::string protocolName;        // with `protocol`: what the status line calls it (a plugin transport's name)
    std::string unavailable;         // non-empty: don't start, fail with this (a setup whose plugin is missing)
    std::string bleIdFile;           // BLE: our node ID is kept here (droids pair with it); created if missing
    std::string stateFile;           // non-empty: pairing kept in this file, so the droid is still paired after a restart
    bb::rmt::PairingKey pairingKey;  // Monaco: the password's key droids are paired with (the setup's own or the default)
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

//! What the link knows about the (first) paired droid that changes only now and then: its configuration, model,
//! actions and telemetry channels. LinkStatus shares it as an immutable snapshot, so the UI's status() every frame
//! doesn't copy it.
struct DroidInfo {
    // Configuration, retrieved on request
    bool inputsLoaded = false;
    std::vector<DroidInput> inputs;
    bool paramsLoaded = false;
    std::vector<bb::rmt::RemoteParameterGroup> params;
    unsigned configVersion = 0;      // bumped whenever inputs or params are (re)loaded

    // Model and extended telemetry
    bool modelKnown = false;         // the droid answered the model query
    uint8_t droidType = 0;           // bb::rmt::DroidType
    std::string modelName;           // e.g. "DO": apps/models/DO/model.urdf
    std::string droidVersion;        // e.g. "BBRemotes 1.0.0, firmware 0.9dev"; empty if the droid didn't say
    bool actionsLoaded = false;      // the droid's actions (doors, arms, ...), read with the model
    std::vector<bb::rmt::RemoteActionGroup> actions;
    std::string modelColors;         // recolours the model by material, as a colors.txt ("name = #rrggbb" lines):
                                     // e.g. a Sphero R2-Q5 on the R2 model
    bool channelsLoaded = false;
    std::vector<bb::rmt::RemoteTelemetryChannel> channels;
};

struct LinkStatus {
    bool ready = false;
    std::string transport;           // e.g. "UDP 192.168.1.5:7710" or "SatBridge /dev/cu.usbmodem2101"
    std::string error;
    bool busy = false;               // discovering or pairing
    int pending = 0;                 // commands queued or running: 0 once everything asked for is done (headless mode)
    std::string busyText;
    std::vector<DiscoveredNode> discovered;
    bool paired = false;
    std::string pairedName;
    std::string suggestedName;       // for a new setup: the paired name, or e.g. "R2-D2 (D2-A1A4)" for a Sphero droid
    bool haveTelemetry = false;
    bb::rmt::Telemetry telemetry;
    unsigned long telemetryAgeMs = 0;
    bb::rmt::LinkStats link;         // from the packets the (first) paired droid sends us (telemetry, replies)
    std::string versionError;        // the paired droid announced another protocol version: what to update
    bool inputStale = true;          // no fresh input from the UI: sending neutral values
    bool estopSending = false;       // our control packets carry the E-stop bit (button, or L1+R1+Start)
    std::string message;             // last notable event, for the UI
    std::string passwordFor;         // pairing with this droid failed for the password: ask for its own
    std::string pairedKey;           // the last pairing used a password asked for (requestPairing with a key): its key, hex

    //! The (first) paired droid's configuration, model, actions and telemetry channels; never null
    std::shared_ptr<const DroidInfo> droid = std::make_shared<const DroidInfo>();

    // Extended telemetry of the (first) paired droid
    std::vector<float> channelValues;   // per droid->channels entry (same order), from the newest frame
    int streamRateHz = 0;            // what the UI asked for (0 = off)
    bool streamRunning = false;      // the droid accepted the stream request
    uint8_t streamParts = 0;         // packets per frame
    float framesPerSec = 0, completePercent = 0, packetsPerSec = 0;
    unsigned long frameAgeMs = 0;    // since the last frame (0: none yet)

    // Radio channels (the Channels window): what the link's radio can do, kept up by the link thread
    bool canMeasure = false;         // the protocol measures how busy each channel is (Protocol::measureSpectrum())
    std::string noMeasureReason;     // if it can't: why, for the UI
    bool canChangeChannel = false;
    uint8_t channel = 0;             // the radio's channel now (0: none / unknown)
    std::vector<uint8_t> availableChannels;
    bool measuring = false;          // a measurement or channel change is running
    bool haveSpectrum = false;       // the last measurement (requestSpectrum())
    bb::rmt::SpectrumMeasurement spectrum;
    unsigned spectrumVersion = 0;    // bumped with every measurement, failed ones too
    unsigned channelChanges = 0;     // bumped when a channel change (requestChannel()) is committed

    // The droid's battery, for the main screen: Monaco droids from their base telemetry, Sphero droids from their
    // own answers (asked every 30 s). Droid Depot droids don't tell.
    enum BatteryLevel { BATTERY_NONE, BATTERY_OK, BATTERY_LOW, BATTERY_CRITICAL, BATTERY_CHARGING };
    BatteryLevel batteryLevel = BATTERY_NONE;   // NONE: nothing known (no reading, or a droid that doesn't say)
    float batteryVolts = 0;          // 0: unknown
    std::string batteryText;         // in words, e.g. Sphero BB-8's limits and charge count
};

class Link {
public:
    static const unsigned long INPUT_TIMEOUT_MS = 200;

    bool start(const LinkOptions& options);
    void stop();

    void setInput(const ControlInput& input);
    //! E-STOP button: sends the E-stop bit (for at least Transmitter::ESTOP_MIN_MS). L1+R1+Start does the same
    //! for as long as they are held -- the same buttons as the remotes' top buttons + Confirm.
    void triggerEstop() { estopClick_ = true; }
    //! Asks the droid to reset its latched E-stop (works only if the droid allows remote reset).
    void requestResetEstop();
    void requestDiscovery();
    //! key: the droid's own password's key, for this pairing (invalid: the link's pairing key)
    void requestPairing(const DiscoveredNode& node, const bb::rmt::PairingKey& key = bb::rmt::PairingKey());
    //! The key for pairings from now on (the default password changed)
    void setPairingKey(const bb::rmt::PairingKey& key);
    void requestUnpairAll();

    // Configuration of the first paired droid. All asynchronous; results and errors show up in status().
    void requestInputs();
    void requestSetMix(uint8_t input, const bb::rmt::AxisMix& mix);
    void requestParameters();
    void requestSetParameter(uint8_t group, uint8_t index, double value);
    void requestSetStringParameter(uint8_t group, uint8_t index, const std::string& value);
    void requestSaveParameters();
    //! Extended telemetry stream of the paired droid: frames per second, 0 = off (kept up by the link thread)
    void setTelemetryRate(int hz);
    //! Ask the droid again for its model and telemetry channels
    void requestModelInfo();
    //! The droid's actions (BBRActions.h): read them, perform one (trigger / toggle), bind one to a button.
    void requestActions();
    void requestAction(uint8_t group, uint8_t index, bb::rmt::ActionValue value);
    //! A hold action: call every frame while its button is held. The link thread starts it and renews it every
    //! 100 ms, and stops it once the calls stop.
    void holdAction(uint8_t group, uint8_t index);
    //! Measure how busy each channel is (status().spectrum). The link is interrupted for about a second.
    void requestSpectrum();
    //! Move the link to `channel`, with the paired droids (Protocol::changeChannel(): if one doesn't arrive,
    //! everyone stays on the old channel). The channel is stored with the pairing.
    void requestChannel(uint8_t channel);

    static const int NUM_AXES = bb::rmt::NUM_DEFAULT_AXES;
    //! The axis values this input produces, as the droid sees them (UNIT_UNITY, 0..1): [0..18] the primary
    //! packet, [19..37] the secondary one, i.e. the axis numbers receivers use (SECONDARY_ADD = 19). The left
    //! half is the primary remote unless in.rightPrimary.
    static void axisValues(const ControlInput& in, float out[2 * NUM_AXES]);
    static const char* axisName(int axis);
    //! Serial ports a SatBridge may be plugged into (USB serial devices), for picking one.
    static std::vector<std::string> serialPorts();

    LinkStatus status();

    //! Telemetry for animation at local time nowMs, smoothed through jitter buffers (TelemetryPlayback): the extended
    //! channels (status().channels order; false without a running stream) and the base attitude/speed (false without
    //! base telemetry). Also tells the playback delays in ms.
    bool playbackChannels(unsigned long nowMs, std::vector<float>& values, float* delayMs = nullptr);
    bool playbackBase(unsigned long nowMs, bb::rmt::Telemetry& t, float* delayMs = nullptr);

private:
    // A request from the UI, carried out by the link thread
    enum CommandType { DISCOVER, PAIR, SET_KEY, UNPAIR_ALL, GET_INPUTS, SET_MIX, GET_PARAMS, SET_PARAM, SET_STRING_PARAM, SAVE_PARAMS, GET_MODEL, RESET_ESTOP,
                       GET_ACTIONS, DO_ACTION, MEASURE, SET_CHANNEL };
    struct Command {
        CommandType type;
        DiscoveredNode node;
        uint8_t a = 0, b = 0;        // input / group, index
        bb::rmt::AxisMix mix;
        double value = 0;
        std::string text;
        bb::rmt::PairingKey key;
    };

    // ---- link thread: the loop and its steps ----
    void run();
    void runCommand(const Command& c);
    void stepInput();                // the UI's input (or neutral values), E-stop, heartbeat
    void stepLinkStats();            // link quality and version mismatch of the droid we talk to
    void stepModelQuery();           // ask the paired droid for its model, again if it didn't answer
    void stepTelemetryStream();
    void stepHold();
    void stepConnection();           // a protocol with connections: reconnect; Sphero: report a weak battery
    void refreshChannelStatus();     // canMeasure, channel, ... from the protocol
    void updateBattery();            // status_.battery* from telemetry or the Sphero droid
    void refreshPairedStatus();
    //! The droid we talk to when there are several paired nodes: the one whose telemetry came last, else the
    //! one paired last. Returns false if nothing is paired.
    bool currentDroid(bb::rmt::NodeDescription& node);
    //! The current droid; else false, and the message says so
    bool currentDroidOr(bb::rmt::NodeDescription& node, const char* notPaired);

    // ---- link thread: setting up the protocol, one function per transport ----
    bool setupProtocol();
    bb::rmt::MProtocol* setupSat();
    bb::rmt::MProtocol* setupBLE();
    bb::rmt::MProtocol* setupUDP();
    bb::rmt::Protocol* setupFactory();   // options_.protocol, through ProtocolFactory
    void adoptDroidMixing();         // mixes on the droid: one half's axes (Monaco: both, as primary and secondary), telemetry frames
    void adoptTransmitterMixing();   // mixes on our side: both halves' axes on one transmitter, default mixes
    bool connectDroid();             // a protocol with connections, droid paired before: (re)connect, with status
    void setCommercialMixes(const bb::rmt::NodeAddr& addr);
    void addNewCommercialMixes(const bb::rmt::NodeAddr& addr);   // mixes for inputs added since a setup was stored
    //! Sphero: the left D-pad buttons' inputs (stance, lights) and axes
    static const std::vector<std::pair<const char*, bb::rmt::AxisID>>& spheroButtons();
    void applyInput(const ControlInput& in);

    // ---- link thread: commands, one handler each ----
    void cmdDiscover();
    void cmdPair(const Command& c);
    void cmdResetEstop();
    void cmdGetModel();
    void cmdActions(const Command& c);
    void cmdConfig(const Command& c);   // GET_INPUTS ... SAVE_PARAMS
    void cmdMeasure();
    void cmdSetChannel(uint8_t channel);
    void cmdUnpairAll();
    void loadInputs(const bb::rmt::NodeDescription& node);
    void copyParams(const bb::rmt::NodeDescription& node);
    void loadActions(const bb::rmt::NodeDescription& node);

    // ---- status helpers (they take the mutex) ----
    void fail(const std::string& error);                     // status_.error, also to stderr
    void setMessage(const std::string& message);
    void setTransport(const std::string& transport);
    void beginBusy(const std::string& text, bool measuring = false);
    void endBusy(const std::string& message);                // empty: keep the last message
    void endBusyLocked(const std::string& message);          // the same, with mutex_ held: results go with it
    DroidInfo& editDroid();          // droid_, for a change (under mutex_): status() takes a new snapshot

    LinkOptions options_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> estopClick_{false};

    std::mutex mutex_;               // guards everything from here to "link thread only"
    ControlInput input_;
    unsigned long inputMs_ = 0;
    void push(const Command& c);
    std::deque<Command> commands_;
    bool running_ = false;           // a command taken from commands_ is being carried out
    LinkStatus status_;              // all but status_.droid: that is droid_, snapshot taken by status()
    DroidInfo droid_;
    bool droidChanged_ = true;       // droid_ changed since the last snapshot
    std::shared_ptr<const DroidInfo> droidSnapshot_;
    unsigned long telemetryMs_ = 0;
    bb::rmt::NodeAddr telemetryFrom_ = {};
    // extended telemetry
    int telemRate_ = 0, telemRateSent_ = 0;
    unsigned long telemRenewMs_ = 0, frameMs_ = 0, statsStartMs_ = 0;
    unsigned framesInWindow_ = 0, completeInWindow_ = 0, packetsInWindow_ = 0;
    // hold action: what the UI holds and when it last said so
    int holdGroup_ = -1, holdIndex_ = -1;
    unsigned long holdMs_ = 0;
    TelemetryPlayback channelPlayback_, basePlayback_;
    void onTelemetryFrame(const bb::rmt::TelemetryFrame& f);

    // ---- link thread only ----
    bb::rmt::NodeAddr modelFrom_ = {};   // whom we asked for the model last
    bool modelRequested_ = false;
    // a model query the droid didn't answer (it wasn't on yet: the pairing came from storage): asked again once its
    // telemetry comes in, a few times (an old firmware without the query never answers)
    unsigned long modelFailedMs_ = 0;
    int modelRetries_ = 0;
    static const int MODEL_RETRIES = 3;
    int heldGroup_ = -1, heldIndex_ = -1;   // the hold action being sent
    unsigned long heldRenewMs_ = 0;
    int spheroReported_ = -1;        // the Sphero battery state / sleep we last told the user about (-1: none)
    unsigned long channelStatusMs_ = 0;   // when refreshChannelStatus() last ran
    unsigned long connectTryMs_ = 0;      // when connectDroid() last ran
    std::string bridgeLine_;         // the bridge's own text, collected into lines for the log

    // proto_: the protocol in use. Link goes by what it says it does (receiverSideMixing(), requiresConnection(),
    // the configuration calls' results), not by its class; fromFactory_: it belongs to ProtocolFactory.
    bb::rmt::Protocol* proto_ = nullptr;
    bb::rmt::Transmitter* tx_ = nullptr;
    bool fromFactory_ = false;
    bool droidMixes_ = false;        // proto_->receiverSideMixing(): mixes on the droid, else here
    HardwareSerial satLink_;
};
