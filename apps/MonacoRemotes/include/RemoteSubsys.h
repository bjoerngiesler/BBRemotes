#if !defined(REMOTESUBSYS_H)
#define REMOTESUBSYS_H

#include "Input.h"
#include <LibBB.h>
#include <LibBBRemotes.h>

using namespace bb;
using namespace bb::rmt;

class RemoteSubsys: public Subsystem {
public:
    static const std::string INTERREMOTE_PROTOCOL_NAME;
    
    static RemoteSubsys inst;

    virtual Result initialize();
    virtual Result start();
    virtual Result stop();
    virtual Result step();

    virtual Result handleConsoleCommand(const std::vector<String>& words, ConsoleStream *stream);

    Protocol *currentProtocol() { return current_; }
    Protocol *interremoteProtocol() { return interremote_; }

    Protocol *createProtocol(ProtocolType type);

    std::string nextProtocolName();

    bool storeCurrent(const std::string& name);
    bool storeInterremote();
    bool store();

    void setCurrentChangedCB(std::function<void(Protocol*)> currentChangedCB);

    bool loadCurrent(const std::string& name);
    void applyRadioParams();       //!< wifi.txPower / wifi.powerSave, if Wi-Fi runs
    //! The TX power applied: wifi.txPower, or the lowest while the remotes' link is ESP-NOW and the droid's XBee
    int wantedTxPowerDbm() const;

    void protocolPairedCB(Protocol* proto, const NodeDescription& node);
    void protocolPairingChanged(Protocol* proto, const NodeDescription& node, bool paired);
    void attachStorageCallbacks(Protocol* proto);
    void storeProtocolState(Protocol* proto);   //!< store interremote or (stored) current, and commit
    //! Move `proto` and all its paired nodes to `channel` (Protocol::changeChannel()). While it runs, the nodes'
    //! COMEALIVEs on the new channel are part of the protocol -- channelChangeInProgress() tells LeftSubsys not
    //! to answer them with a re-pairing, which would block the change.
    bool changeChannel(Protocol* proto, uint8_t channel);
    bool channelChangeInProgress() { return channelChangeInProgress_; }

    //! Set a function button's mode and function, apply it to Input, and store it. For buttons 1..4 and Joy.
    //! What a function button does besides its state: nothing extra, incremental rotation, or incremental
    //! translation. Each of the two is on at most one button: giving it to one takes it from any other.
    enum ButtonFunction { FUNCTION_NONE = 0, FUNCTION_INC_ROT, FUNCTION_INC_POS };
    bool setButtonFunction(Input::Button btn, Input::ButtonMode mode, ButtonFunction function);
    ButtonFunction buttonFunction(Input::Button btn);
    //! The same for the right remote's buttons, on the left remote: stored here (group "rightbtn") and sent
    //! to the right remote (see requestRightSync()).
    bool setRightButtonFunction(Input::Button btn, Input::ButtonMode mode, ButtonFunction function);
    ButtonFunction rightButtonFunction(Input::Button btn);
    Input::ButtonMode rightButtonMode(Input::Button btn);

    //! Which remote is primary (parameter remote.rightPrimary, left remote only). The primary's packets carry
    //! the primary flag: by default it drives (speed and turn), the secondary does the dome. The right remote
    //! needn't know: the left remote sets the flag on its own packets and on the right's, which it forwards.
    bool rightIsPrimary() const { return rightPrimary_ != 0; }
    //! Swap the roles and save. However the parameter changes (this, the console, a configurator), the button
    //! settings are exchanged between the remotes as well, so that they stay with the role (P1 stays P1), and the
    //! right remote gets its new ones. Actions on buttons are stored by role (Actions) and follow by themselves.
    bool setRightIsPrimary(bool yn);

    //! Left remote: bring the right remote's settings in line -- input.joyDeadband and display.ledBrightness as
    //! on the left, its button settings from the group "rightbtn", and the default password (parameter
    //! pairing.key, sent if pairing.keyID differs; the left remote's password wins). Runs from step()
    //! after `delayMS`; if the right remote isn't reachable, again when it comes alive (or every 5 minutes).
    void requestRightSync(unsigned long delayMS = 0);
    bool syncRightRemote(ConsoleStream* stream = nullptr);

    //! The default password: droids built with it pair without asking. Only its key is kept (NVS "rss/pw_key").
    //! Applies to the protocols at once (pairings from now on; existing ones keep their link keys). On the left
    //! remote, also sent to the right remote (requestRightSync()). Parameters: pairing.keyID (read-only, the
    //! key's fingerprint, 0 without a key) and pairing.key (secret, 32 hex digits, set only).
    bool setPassword(const std::string& password);
    bool setPairingKey(const PairingKey& key);
    const PairingKey& pairingKey() const { return MProtocol::defaultPairingKey(); }

    //! Sat Bridge mode: forward everything between the radio protocol `type` (Monaco over XBee, ESP-NOW, BLE
    //! or UDP) and the USB serial port, where the other end runs MSatProtocol (see bb::rmt::SatBridge). Uses
    //! the current or interremote protocol if it has that type, else a stored one of that type (with its
    //! channel), else a new one. `channel` != 0 switches the radio there first. In bridge mode, the line
    //! "rss satbridge <radio> [<channel>]" on the serial side switches radios. Doesn't return -- the
    //! remote's normal operation (runloop, console, UI) stops until it is power cycled. Returns false only if
    //! the protocol couldn't be set up.
    bool runSatBridge(ProtocolType type, uint8_t channel, ConsoleStream* stream);
    Protocol* satBridgeProtocol(ProtocolType type, uint8_t channel, String& why);


protected:
    //! Button functions, exposed in the parameter group "remote" as btn1Mode..btn4Mode, btnjoyMode
    //! (0 = immediate, 1 = toggle) and incrRotBtn (Input::Button: 0..3 = Button 1..4, 4 = Joy, 8 = none).
    //! Saved with "rss params save" or by the Button Mode dialog.
    struct ButtonParams {
        unsigned int mode[5] = {0, 0, 0, 0, 0};    // index = Input::Button 0..4
        unsigned int incrRotBtn = Input::BUTTON_3;
        unsigned int incrPosBtn = Input::BUTTON_NONE;
    } buttonParams_, rightButtons_;
    bool rightSyncPending_ = false;
    unsigned int rightButtonsKnown_ = 0;
    unsigned int rightPrimary_ = 0;         // parameter remote.rightPrimary (left remote)
    // The button settings are stored per physical remote, as each remote applies its own (the left remote its
    // group "remote", the right one gets "rightbtn"). They belong to the roles of this value of rightPrimary_: a
    // change exchanges them.
    unsigned int buttonsForRightPrimary_ = 0;
    bool loadingParams_ = false;            // loading stored parameters: they are consistent, nothing to exchange
    void rightPrimaryChanged();
    bool loadParams();    // parameter rightbtn.known: 0 = adopt the right remote's button settings
    unsigned long rightSyncAtMs_ = 0;
    static bool normalizeButtonParams(ButtonParams& b);
    static bool setButtonFunctionIn(ButtonParams& b, Input::Button btn, Input::ButtonMode mode, ButtonFunction function);
    static ButtonFunction buttonFunctionIn(const ButtonParams& b, Input::Button btn);
    Result handleParamsCommand(const std::vector<String>& words, ConsoleStream* stream);
    static bool findPairedNode(Protocol* proto, const std::string& nameOrAddr, NodeDescription& node);
    static int paramRead(const std::string& key, void* data, size_t maxSize);
    static bool paramWrite(const std::string& key, const void* data, size_t size);
    void applyButtonParams();
    void migrateInterremote();
    bool sharesInterremoteType(const std::string& name);
    //! Parameter wifi.txPower: max Wi-Fi/ESP-NOW TX power in dBm, applied whenever Wi-Fi runs (see step()).
    //! Some boards only transmit reliably below full power.
    int wifiTxPowerDbm_ = 20;
    unsigned long lastTxPowerCheckMs_ = 0;
    //! Parameter wifi.powerSave: 0 (default) = modem sleep off. Modem sleep makes the station receive
    //! broadcast/multicast only at DTIM beacons and cost 2.5-4% UDP loss plus lost discovery replies in tests.
    int wifiPowerSave_ = 0;
    //! Last used protocol that couldn't be loaded at boot because Wi-Fi wasn't up (UDP); loaded once it is.
    bool useInterremote_ = false;   // right remote: paired with the left one, switch to their link
    std::string pendingLoadName_;
    bool channelChangeInProgress_ = false;
    bool satBridgeActive_ = false;
    unsigned long lastWifiRetryMs_ = 0;
    int8_t appliedTxQ_ = -128;      // what the radio reported after our last set (it rounds to supported levels)
    int appliedTxDbm_ = -1;         // wifiTxPowerDbm_ at that time

    Protocol *current_, *interremote_;

    // "telem dump": the droid's extended telemetry as lines on the console (see handleTelemCommand())
    Result handleTelemCommand(const std::vector<String>& words, ConsoleStream* stream);
    void stopTelemDump();
    void printTelemFrame(const TelemetryFrame& f);
    ConsoleStream* telemStream_ = nullptr;          // where the lines go; nullptr = no dump running
    Protocol* telemProto_ = nullptr;                // the protocol the stream was requested on
    NodeDescription telemNode_;
    std::vector<RemoteTelemetryChannel> telemChannels_;
    std::vector<int> telemSelected_;                // indices into telemChannels_, in output order
    uint8_t telemRateHz_ = 0;
    unsigned long telemLastRenewMs_ = 0, telemLastFrameMs_ = 0;
    MaxlenString currentName_;
    static bool memoryRead(uint8_t index, void* data, size_t size);
    static bool memoryWrite(uint8_t index, const void* data, size_t size);

    bool initialized_ = false;
    std::function<void(Protocol*)> currentChangedCB_ = nullptr;
};

#endif // REMOTESUBSYS_H