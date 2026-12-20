#if !defined(BBRPROTOCOL_H)
#define BBRPROTOCOL_H

#include <sys/types.h>
#include <string>
#include <vector>
#include <map>
#include <functional>

#include "BBRTransmitter.h"
#include "BBRReceiver.h"
#include "BBRMixManager.h"
#include "BBRTypes.h"
#include "BBRProtocolDescription.h"
#include "BBRParameters.h"
#include "BBRTelemetry.h"
#include "BBRActions.h"
#include "BBRCrypto.h"

namespace bb {
namespace rmt {

class Transmitter;
class Receiver;
class Configurator;

/**
 * Link quality towards one paired node, as measured from the packets we get from it: control packets on a
 * droid, telemetry and replies on a remote. For a status line that warns before the link drops, compare maxGapMS
 * with the comm timeout. (An exact loss figure needs a per-frame counter on the wire; the 3-bit sequence number
 * wraps too fast and counts packets to all nodes.)
 */
struct LinkStats {
    bool valid = false;              //!< false until a packet arrived from the node
    unsigned long ageMS = 0;         //!< time since the last packet
    unsigned packetsPerSecond = 0;   //!< packets in the last full second
    unsigned long maxGapMS = 0;      //!< longest time between two packets in the last 2..4 seconds
};

//! What retrieveVersion() tells about a node.
struct NodeVersion {
    uint8_t libMajor = 0, libMinor = 0, libPatch = 0; //!< BBRemotes library version
    uint8_t protocolVersion = 0;             //!< Monaco protocol version
    std::string firmware;                    //!< the node's own firmware version; may be empty
    //! E.g. "BBRemotes 1.0.0, firmware 0.9dev"
    std::string toString() const {
        std::string s = "BBRemotes " + std::to_string(libMajor) + "." + std::to_string(libMinor) + "." + std::to_string(libPatch);
        if(!firmware.empty()) s += ", firmware " + firmware;
        return s;
    }
};

//! Abstract protocol superclass. Cannot be instantiated directly.
class Protocol {
public:
    //! Return the protocol type.
    virtual ProtocolType protocolType() { return INVALID_PROTOCOL; }

    Protocol();
    virtual ~Protocol();

    //! Initialize the protocol. Implement this in your protocol subclass.
    virtual bool init(const std::string& nodeName) = 0;
    //! Deinitialize the protocol. Implement this in your protocol subclass, calling the superclass's `deinit()` from there.
    virtual void deinit();
    //! Return the node name the protocol has been initialized with.
    const std::string& nodeName() const { return nodeName_; } 

    //! This is the main handler function. Call this regularly from your `loop()` function.
    virtual bool step();

    //! Default for `setTransmitFrequencyHz()`.
    static const uint8_t DEFAULT_TRANSMIT_FREQUENCY_HZ = 25;
    //! Specify the frequency with which `transmit()` methods should be called from `step()`. Default 25 Hz.
    static void setTransmitFrequencyHz(uint8_t transmitFrequencyHz);

    /**
     * \defgroup storage Storing and loading protocols using non-volatile memory
     * @{
     * 
     * To store within non-volatile memory, protocols can __serialize__ themselves into structures of type `StorageBlock`.
     * These capture all relevant info -- paired nodes, receiver mixes, etc. The library does not implement the actual
     * storage process into NVM, because that is highly dependent on the microcontroller and its NVM support library.
     * 
     * You typically do not want to call these functions directly, rather rely on `ProtocolFactory` for that.
     */
    //! Serialize the protocol. Contains everything except the protocol specific block. Implement in your subclass, calling super's `serialize()`.
    virtual bool serialize(StorageBlock& block);
    //! Deserialize the protocol. Contains everything except the protocol specific block. Implement in your subclass, calling super's `deserialize()`.
    virtual bool deserialize(StorageBlock& block);

    //! Return the protocol's storage name.
    const std::string& storageName() const { return storageName_; } 
    //! Set the protocol's storage name.
    void setStorageName(const std::string& name) { storageName_ = name; }

    /**
     * Keeping a node's own state across restarts. A node -- typically a droid's receiver -- gives the protocol
     * two functions that read and write one `StorageBlock` (`size` is always `sizeof(StorageBlock)`; the read
     * function returns false if nothing of that size is stored), and calls `restore()` once, after creating
     * its receiver, adding its inputs and setting its default mixes. From then on the protocol saves itself
     * whenever its stored state changes: a node pairs or unpairs, a configurator sets a mix, the channel
     * changes. It saves SAVE_DELAY_MS after the last change, from `step()`, so a burst of changes (e.g. a
     * remote sending all mixes) is written once.
     *
     * The block holds the paired nodes, the receiver's mixes (restored only onto the same input names, see
     * Receiver::inputsHash()) and the protocol's settings (Monaco: channel, packet source). Ready-made
     * functions: BBRSelfStorage.h (ESP32 NVS, files on a host).
     */
    typedef std::function<bool(void* data, size_t size)> BlockReadFunction;
    typedef std::function<bool(const void* data, size_t size)> BlockWriteFunction;
    static const unsigned long SAVE_DELAY_MS = 1000;
    void setStorageFunctions(BlockReadFunction readFn, BlockWriteFunction writeFn);
    //! Load the stored state, and the parameters if they are stored with the protocol (see
    //! setParameterStorageFunctions(); useNVSStorage() does that). Returns false if there is no stored state, or it
    //! is invalid or of another protocol type; the parameters are loaded in any case.
    bool restore();
    //! Save the state right away (also clears a pending delayed save). Returns false if it could not be written.
    bool saveNow();
    //! Mark the stored state as changed, e.g. after changing mixes from the node's own UI. Saved after SAVE_DELAY_MS.
    void storedStateChanged();
    /**
     * For apps that store protocols themselves (e.g. through ProtocolFactory, as Monaco Remotes does) instead of
     * with setStorageFunctions(): called from `step()` SAVE_DELAY_MS after the stored state last changed -- also
     * for changes no pairing callback reports, such as a new link key when an already paired node pairs again.
     */
    void setStoredStateChangedCallback(std::function<void(Protocol*)> cb) { storedStateCB_ = cb; }
    /**
     * @}
     */

    /**
     * \defgroup tx_rx_handling Transmitter / Receiver handling
     * @{
     * 
     * The protocol creates transmitters and receivers (you cannot create them directly). Each protocol can only have one
     * transmitter and receiver. Remember these are abstractions for concepts in the node you are implementing, so having
     * a transmitter pointer means "I am a transmitter", and having a receiver pointer means "I am a receiver".
     * 
     * A protocol can have multiple transmitter **types** (eg a primary and secondary transmitter). 
     * 
     * **Note:** Not all protocols have transmitters, and not all protocols have receivers. Eg there is no DroidDepot receiver,
     * since that code is proprietary inside the DD droids; and there is no Spektrum DSSS transmitter, since that code is
     * proprietary to Spektrum. So `createTransmitter()` and `createReceiver()` can return `nullptr` if the protocol
     * does not support them.
     */

    //! Return the number of transmitter types a protocol can have
    virtual uint8_t numTransmitterTypes() = 0;
    //! Return the number of channels (on-the-wire axes) the given transmitter type provides, or 0 if the protocol has a dynamic number of axes.
    virtual uint8_t numChannels(uint8_t transmitterType) { return 0; }
    //! Create a transmitter. Can return `nullptr` if the protocol does not support it.
    virtual Transmitter* createTransmitter(uint8_t transmitterType=0);
    //! Return a transmitter that must have been created before.
    virtual Transmitter* transmitter() { return transmitter_; }

    //! Create a receiver. Can return `nullptr` if the protocol does not support it.
    virtual Receiver* createReceiver();
    //! Return a receiver that must have been created before.
    virtual Receiver* receiver() { return receiver_; }

    /**
     * @}
     */

    /**
     * \defgroup discovery_pairing Discovery and Pairing
     * @{
     */

    //! Searches for nodes for `timeout` seconds; 0: as long as this protocol's search usually needs (a Bluetooth
    //! scan longer than a broadcast). Callers that don't know the protocol pass 0.
    virtual bool discoverNodes(float timeout = 0) = 0;
    virtual unsigned int numDiscoveredNodes();
    const NodeDescription& discoveredNode(unsigned int index);
    virtual bool isDiscovered(const NodeAddr& node);

    virtual bool pairWith(const NodeDescription& node);
    virtual bool rePairWithConnected(bool receivers, bool transmitters, bool configurators);

    virtual bool isPaired();
    virtual bool isPaired(const NodeAddr& node);
    virtual bool acceptsPairingRequests() = 0;

    /**
     * Lift (part of) the pairing with a paired node. The flags name *our* roles towards the node, like
     * pairWith() does: asTransmitter ends "we transmit to it" (the node is no longer our receiver),
     * asReceiver ends "it transmits to us" (no longer our transmitter), asConfigurator ends "we configure it".
     * With all three (the default), the node is removed completely; otherwise it is removed once it has no
     * role left. Its mixes and input names are dropped with it. Protocols that can, tell the node first
     * (Monaco: PAIRING_UNPAIR_INFO), without waiting for a reply -- the node may not be reachable, and we
     * unpair either way. Returns false if the node isn't paired. Store the protocol afterwards to persist.
     */
    virtual bool unpairFrom(const NodeDescription& node, bool asTransmitter, bool asReceiver, bool asConfigurator);
    virtual bool unpairFrom(const NodeDescription& node) { return unpairFrom(node, true, true, true); }

    const std::vector<NodeDescription>& pairedNodes() { return pairedNodes_; }

    /**
     * @}
     */

    /**
     * \defgroup pairing_keys Pairing keys and encryption
     * @{
     *
     * Protocols that authenticate pairings and encrypt their links (Monaco, see BBRCrypto.h and doc/Security.md)
     * take a pairing key -- a password's -- and say why a pairing failed. `supportsPairingKeys()` tells whether a
     * protocol does; the others ignore the keys, and their pairings fail without a reason (PAIRING_ERROR_NONE).
     */
    virtual bool supportsPairingKeys() { return false; }
    //! This node's key: pairings prove it, the links' encryption comes from it.
    virtual void setPairingKey(const PairingKey& key) {}
    virtual const PairingKey& pairingKey() const;
    void setPairingPassword(const std::string& password) { setPairingKey(PairingKey::fromPassword(password)); }
    //! The key for the next pairWith() only: another builder's droid.
    virtual void setNextPairingKey(const PairingKey& key) {}
    void setNextPairingPassword(const std::string& password) { setNextPairingKey(PairingKey::fromPassword(password)); }

    //! Why the last pairWith() failed (PAIRING_ERROR_NONE if it succeeded, or the protocol doesn't say).
    enum PairingError { PAIRING_ERROR_NONE, PAIRING_ERROR_TIMEOUT, PAIRING_ERROR_REFUSED, PAIRING_ERROR_PEER_TOO_OLD, PAIRING_ERROR_PEER_TOO_NEW,
                        PAIRING_ERROR_WRONG_PASSWORD, PAIRING_ERROR_NO_KEY, PAIRING_ERROR_PEER_NO_KEY, PAIRING_ERROR_NOT_AUTHENTIC,
                        PAIRING_ERROR_TOO_MANY };
    virtual PairingError lastPairingError() const { return PAIRING_ERROR_NONE; }
    static const char* pairingErrorText(PairingError e);
    /**
     * A paired node that announced another protocol version: its packets are ignored until the versions match
     * again. PAIRING_ERROR_PEER_TOO_OLD / _TOO_NEW, or PAIRING_ERROR_NONE if it matches or isn't known.
     */
    virtual PairingError versionError(const NodeAddr& addr) const { return PAIRING_ERROR_NONE; }
    /**
     * @}
     */

    /**
     * \defgroup connection_handling Connection handling
     * @{
     * 
     * Some protocols require __connections__, i.e. a stateful link between nodes. Not all do, however -- 
     * the Monaco protocol is intentionally stateless. For protocols that do, `requiresConnection()` will
     * return true, and you need to check whether the protocol is connected, and connect if it isn't.
     */
    virtual bool requiresConnection() { return false; }
    virtual bool isConnected() { if(!requiresConnection()) return true; else return false; }
    virtual bool connect() { return false; }
    //! Told what connecting is doing ("Connecting to D2-A1A4...", "Unlocking..."), for a status line. Called from
    //! the thread that connects. Protocols that connect slowly (Bluetooth LE) call it; the others never do.
    virtual void setConnectionProgressCallback(std::function<void(const std::string&)> cb) {}
    /**
     * @}
     */

    /**
     * \defgroup mix_handling Axis/Input mix handling
     * @{ 
     * 
     * Protocols can do their Axis / Input mix handling either on the receiver side (preferred) or on the
     * transmitter side (if receiver side mixing is not possible, eg for Droid Depot or Sphero Protocols).
     * 
     * If mixes reside on the receiver side, and in order to list, inspect, and change them on the transmitter,
     * the protocol shoud implement communication paradigms that retrieve the mixes and inputs from the receiver,
     * and sends them back once done.
     * 
     * The methods in this group are used by subclasses for retrieval / sending. The protocol keeps one 
     * instance of `MixManager` per paired node, that can be used to work with the retrieved mixes, and one list of
     * inputs per paired node that can be used to inspect the retrieved list of inputs.
     */

    //! Returns `true` if the protocol does receiver side mixing.
    virtual bool receiverSideMixing() { return false; }

    //! Retrieves the full list of mixes from the given node.
    virtual bool retrieveMixes(const NodeDescription& descr) { return false; }
    //! Retrieves the full list of mixes from the first paired node (for convenience).
    virtual bool retrieveMixes();
    //! Sends the full list of mixes to the given node.
    virtual bool sendMixes(const NodeDescription& descr) { return false; }
    //! Sends the full list of mixes to the first paired node (for convenience).
    virtual bool sendMixes();

    //! Retrieves the full list of inputs from the given node.
    virtual bool retrieveInputs(const NodeDescription& descr) { return false; }
    //! Retrieves the full list of inputs from the first paired node (for convenience).
    virtual bool retrieveInputs();
    //! Returns the number of inputs retrieved for the given node.
    virtual uint8_t numInputs(const NodeAddr& addr);
    //! Returns the name of the given input retrieved for the given node.
    virtual const std::string& inputName(const NodeAddr& addr, InputID input);
    //! Returns the ID of the given input retrieved for the given node.
    virtual InputID inputWithName(const NodeAddr& addr, const std::string& name);

    //! Returns the mix manager for the given node.
    MixManager& mixManager(const NodeAddr& addr);
    //! Returns the mix manager for the first paired node (for convenience).
    MixManager& mixManager();
    /**
     * @}
     */

    /**
     * @defgroup telemetry Telemetry handling
     * @{
     */
    virtual bool sendTelemetry(const Telemetry& telem);
    virtual bool sendTelemetry(const NodeAddr& configuratorAddr, const Telemetry& telem);
    virtual void setTelemetryReceivedCB(std::function<void(Protocol*, const NodeAddr&, uint8_t seqnum, const Telemetry&)>);
    virtual void telemetryReceived(const NodeAddr& source, uint8_t seqnum, const Telemetry& telem);
    /**
     * @}
     */

    /**
     * \defgroup extended_telemetry Extended telemetry and model (see BBRTelemetry.h)
     * @{
     *
     * Serving: this node's channels come from a TelemetryRegistry (default: TelemetryRegistry::global()); paired
     * nodes can query them and subscribe to a stream, which the protocol sends from step(). The model -- droid
     * type and a model name, e.g. of a URDF model the display should use -- is answered from setDroidType() /
     * setModelName(). The droid type also goes out in discovery (the stationDetail byte).
     * Using: retrieve another node's channels and model, request its stream, receive the frames in a callback.
     * Not every protocol supports this (Monaco does).
     */
    void setTelemetryRegistry(TelemetryRegistry* registry) { telemetryRegistry_ = registry; }
    TelemetryRegistry* telemetryRegistry() { return telemetryRegistry_; }
    void setDroidType(uint8_t type) { stationDetail_ = type; }   //!< DroidType
    uint8_t droidType() const { return stationDetail_; }
    void setModelName(const std::string& name) { modelName_ = name; } //!< up to 17 chars of [A-Za-z0-9_]
    const std::string& modelName() const { return modelName_; }
    //! The droid type a node announced in discovery (DROID_TYPE_UNKNOWN if not discovered in this session)
    uint8_t discoveredDroidType(const NodeAddr& addr) const { auto it = discoveredTypes_.find(addr); return it == discoveredTypes_.end() ? 0 : it->second; }
    virtual bool retrieveTelemetryChannels(const NodeDescription& node, std::vector<RemoteTelemetryChannel>& channels) { return false; }
    virtual bool retrieveModel(const NodeDescription& node, uint8_t& droidType, std::string& modelName) { return false; }
    //! What the node is, in words, when the protocol knows it without asking, e.g. "R2-Q5" from a Sphero droid's
    //! advertised name; "" if it doesn't. Apps use it for a name to suggest and for the model's colours (a variant
    //! sharing a model: Deck reads colors-<variant>.txt in the model's folder, spaces left out).
    virtual std::string modelVariant(const NodeAddr& addr) { return ""; }
    //! Asks a paired droid to clear its latched E-stop. The droid decides: a Monaco receiver allows it only with
    //! Receiver::setRemoteEstopReset(true), off by default (doc/Safety.md). False if refused or not answered, and
    //! for protocols without such a request (the default).
    virtual bool requestEstopReset(const NodeDescription& node) { return false; }
    //! The node's library, protocol and firmware version (see NodeVersion). False if it didn't answer.
    virtual bool retrieveVersion(const NodeDescription& node, NodeVersion& version) { return false; }
    //! This node's own firmware version, for others to read with retrieveVersion(): up to 10 characters, any.
    void setFirmwareVersion(const std::string& version) { firmwareVersion_ = version; }
    const std::string& firmwareVersion() const { return firmwareVersion_; }
    //! Start (rate > 0, frames per second) or stop (0) a node's stream. The stream stops after 5 s unless this is
    //! repeated -- renew it every second or two. `channels` / `parts`: what the node will send per frame.
    virtual bool requestTelemetryStream(const NodeDescription& node, uint8_t rateHz, uint8_t* channels = nullptr, uint8_t* parts = nullptr) { return false; }
    //! The same without waiting for the answer, to renew a stream from a control loop (requestTelemetryStream()
    //! blocks for up to a second when packets get lost). Returns whether the request went out.
    virtual bool sendTelemetryStreamRequest(const NodeDescription& node, uint8_t rateHz) { return false; }
    //! Called for each frame received (also incomplete ones, when the next frame starts; see TelemetryFrame).
    void setTelemetryFrameCallback(std::function<void(const NodeAddr&, const TelemetryFrame&)> cb) { telemFrameCB_ = cb; }
    /** @} */

    /**
     * Register a watchdog to be called if communication has timed out (no primary control packet for `seconds`).
     * Required for every protocol that has a receiver (createReceiver()): without one, or with `seconds` <= 0,
     * step() prints an error and refuses to operate (no packet processing, no transmitting, no storage).
     *
     * Order on a timeout: first the receiver sets every input to its failsafe value (neutral by default, see
     * Receiver::setFailsafe()) and disarms the drive inputs, then `commTimeoutWD` is called. So the callback
     * already sees neutral inputs; use it to stop motors, brake, or log. It is called once per timeout, from
     * step() -- if the droid's loop blocks, it never fires (use the motor controller's own timeout as well).
     *
     * Secondary control packets (the secondary remote of a pair) are supervised separately: they only reach the
     * inputs while the primary link is up, and if they stop for `seconds` while the primary keeps going, the
     * inputs mixed from secondary axes go to their failsafe values (the callback isn't called for that).
     */
    virtual void setCommTimeoutWatchdog(float seconds, std::function<void(Protocol*,float)> commTimeoutWD);

    //! True while primary control packets arrive: one has come since boot, and the last is at most the comm
    //! timeout old.
    bool controlLinkUp() const;

    /**
     * One transmitter drives at a time. Several may be paired, but a receiver only takes control packets from its
     * active transmitter: the first one it hears after boot. It stays active through a lost link (the droid
     * waits for it, with the inputs at failsafe) until another paired transmitter takes over by holding any
     * button for the takeover hold time (default 2 s). On a takeover all inputs go to their failsafe values,
     * and the new transmitter's packets reach the inputs only once all its buttons are released (and the drive
     * inputs arm at neutral, as always). Inactive transmitters' E-stop is honoured. Each transmitter learns
     * whether it is the active one from the base telemetry (Telemetry::activeTransmitter).
     */
    bool hasActiveTransmitter() const { return hasActiveTx_; }
    const NodeAddr& activeTransmitter() const { return activeTx_; }
    void setTakeoverHoldTime(float seconds) { takeoverHoldMS_ = (unsigned long)(seconds * 1000); }

    //! Link quality towards a paired node (see LinkStats). Invalid for unknown nodes.
    LinkStats linkStats(const NodeAddr& addr) const;

    //! Register a callback this protocol will call as it's being destroyed.
    virtual void addDestroyCB(std::function<void(Protocol*)> fn);

    //! Register a callback this protocol will call when a node gets paired.
    virtual void setPairingCallback(std::function<void(Protocol*,const NodeDescription&)> fn);
    //! Called when a node was (partly) unpaired, by us or by the node itself; with the node as it was before.
    //! E.g. to store the protocol, as after pairing.
    virtual void setUnpairingCallback(std::function<void(Protocol*,const NodeDescription&)> fn) { unpairingCB_ = fn; }

    //! Print protocol info.
    /**
     * \defgroup remote_parameters Parameters of other nodes
     * @{
     *
     * This node's own parameters -- a droid's as well as a remote's -- are in parameters():
     *
     *     protocol.parameters().group("Drive").add("maxSpeed", maxSpeed).range(0, 2);
     *
     * By default that is ParameterRegistry::global(), which all protocols of a node share.
     * Another node's parameters are retrieved into a per-node cache and set one by one. Only paired
     * configurators may set or save parameters on a node. Not every protocol supports this (Monaco does).
     */
    /**
     * Actions of another node (see BBRActions.h; a droid's own are in its receiver, see Receiver::actions()): list them, perform one (only as its active transmitter, while the link is up and its E-stop
     * isn't latched). A hold started with performAction() stops unless renewed (performAction(..., ACTION_ON)
     * again) within HOLD_RENEW_MS.
     */
    virtual bool retrieveActions(const NodeDescription& node, std::vector<RemoteActionGroup>& groups) { return false; }
    //! `state`, if given: the toggle's / hold's state after the request.
    virtual bool performAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value, bool* state = nullptr) { return false; }
    //! The same request without waiting for the node's answer: for a loop that must keep running, like a remote
    //! renewing a hold every 100 ms. True if it was sent; whether the node did it, only the state tells.
    virtual bool sendAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value) { return performAction(node, group, index, value); }

    void setParameterRegistry(ParameterRegistry* registry) { parameterRegistry_ = registry; }
    ParameterRegistry* parameterRegistry() { return parameterRegistry_; }
    //! This node's own parameters (the global registry if none is set).
    ParameterRegistry& parameters() { return parameterRegistry_ != nullptr ? *parameterRegistry_ : ParameterRegistry::global(); }
    //! Storage for parameters(), which restore() then loads as well: add the parameters before calling it. They are
    //! saved when a remote asks for it, or with parameters().save().
    void setParameterStorageFunctions(ParameterRegistry::ReadFunction readFn, ParameterRegistry::WriteFunction writeFn);
    //! Retrieve all groups and parameters (names, info, values) of a node into the cache.
    virtual bool retrieveParameters(const NodeDescription& node) { return false; }
    //! Refresh only the values of the cached parameters.
    virtual bool retrieveParameterValues(const NodeDescription& node) { return false; }
    //! Set a parameter on a node (needs the cache for its type). Fails if out of bounds, read-only, or we are
    //! not a paired configurator there. On success, the cache holds the new value.
    virtual bool setRemoteParameter(const NodeDescription& node, uint8_t group, uint8_t index, double value) { return false; }
    bool setRemoteParameter(const NodeDescription& node, const std::string& group, const std::string& name, double value);
    //! Same for string parameters.
    virtual bool setRemoteStringParameter(const NodeDescription& node, uint8_t group, uint8_t index, const std::string& value) { return false; }
    bool setRemoteStringParameter(const NodeDescription& node, const std::string& group, const std::string& name, const std::string& value);
    //! Ask the node to save its parameters (explicit; e.g. when the user presses "OK").
    virtual bool saveRemoteParameters(const NodeDescription& node) { return false; }
    const std::vector<RemoteParameterGroup>& remoteParameters(const NodeAddr& addr) { return remoteParameters_[addr]; }
    /**
     * @}
     */

    /**
     * \defgroup channels Radio channels
     * @{
     *
     * Protocols on radios with selectable channels (Monaco over XBee and ESP-NOW) can measure how busy each
     * channel is and change channels. Changing the channel of a whole set of paired nodes goes through
     * changeChannel(), which only commits if every node arrives on the new channel, and otherwise returns
     * everyone to the old one. Discovery searches all channels.
     */
    virtual bool supportsSpectrumMeasurement() { return false; }
    //! One short line for the user about channels on this link when it can't measure them, e.g. "Not available for
    //! Bluetooth LE" or "Not available: XBee doesn't answer". "": nothing to say (the app says "Not available").
    virtual std::string channelInfo() { return ""; }
    //! Measure all channels. Blocks for a few seconds; the link is interrupted meanwhile.
    virtual bool measureSpectrum(SpectrumMeasurement& result) { return false; }
    virtual bool supportsChannelChange() { return false; }
    //! Whether this transport carries extended telemetry streams (see BBRTelemetry.h); a node on one that doesn't
    //! refuses stream requests and sends base telemetry only. All Monaco transports do; on XBee a stream competes
    //! with the control packets for 250 kbit/s, so it's the user's call.
    virtual bool supportsExtendedTelemetry() { return true; }
    //! The channel the radio is on now (0 if not applicable).
    virtual uint8_t currentChannel() { return 0; }
    virtual std::vector<uint8_t> availableChannels() { return std::vector<uint8_t>(); }
    //! Switch the radio, locally and right away. Not stored, and paired nodes are not told -- see changeChannel().
    virtual bool setChannel(uint8_t channel) { return false; }
    //! Move this node and all paired nodes to `channel` (we must be their configurator). Returns true if
    //! everyone arrived and the change was committed; otherwise everyone stays on / returns to the old channel.
    virtual bool changeChannel(uint8_t channel, float timeout = 3.0f) { return false; }
    //! Called when a channel change was committed (on either side) -- store the protocol then, as after pairing.
    void setChannelChangedCallback(std::function<void(Protocol*, uint8_t channel)> cb) { channelChangedCB_ = cb; }
    /**
     * @}
     */

    //! Fills a description of this (live) protocol. Subclasses call the base and append their `details`.
    virtual void describe(ProtocolDescription& desc);
    //! Prints describe() to the console.
    virtual void printInfo();

    //! Return the current packet sequence number.
    virtual uint8_t seqnum() { return seqnum_; }

    /**
     * Builder ID (0 = none, the default). Discovery ignores nodes whose builder ID is set and differs from ours, so
     * other builders' droids and remotes don't show up in the list. Not a security feature: it's one cleartext
     * byte, and pairing with a known address works regardless. Nodes with ID 0 see and are seen by everyone.
     */
    void setBuilderId(uint8_t builderId) { builderId_ = builderId; }
    //! True if a node with this builder ID may show up in our discovery (either ID is 0, or they are equal).
    bool builderIdMatches(uint8_t other) const { return builderId_ == 0 || other == 0 || other == builderId_; }
	uint8_t builderId() { return builderId_; }
	void setStationId(uint8_t stationId) { stationId_ = stationId; }
	uint8_t stationId() { return stationId_; }
	void setStationDetail(uint8_t stationDetail) { stationDetail_ = stationDetail; }
	uint8_t stationDetail() { return stationDetail_; }

protected:
    virtual bool connect(const NodeAddr& addr) { return false; }
    //! False while the node only relays others' packets (e.g. a SatBridge): step() then doesn't run its transmitter.
    virtual bool transmitsOwnPackets() { return true; }
    virtual void commHappened();
    //! A secondary control packet arrived (Monaco: the secondary remote of a pair); see setCommTimeoutWatchdog().
    void secondaryCommHappened();
    //! True (and prints a rate-limited error) if this protocol has a receiver but no comm timeout watchdog. Every
    //! step() calls it first and returns false without doing anything else if it's true.
    bool failsafeMissing();
    //! Protocols call this for every packet from a paired node; feeds linkStats().
    void noteIncoming(const NodeAddr& addr);
    struct LinkCounter {
        unsigned long lastMS = 0, secondStartMS = 0, gapWindowStartMS = 0;
        unsigned count = 0, lastSecondCount = 0;
        unsigned long maxGap = 0, prevMaxGap = 0;
        bool valid = false;
    };
    std::map<NodeAddr, LinkCounter> linkCounters_;

    std::vector<NodeDescription> discoveredNodes_;
    std::vector<NodeDescription> pairedNodes_;
    Transmitter* transmitter_ = nullptr;
    Receiver* receiver_ = nullptr;
    Configurator* configurator_ = nullptr;
    std::string nodeName_, storageName_;

    std::map<NodeAddr,std::vector<std::string>> inputs_;
    std::map<NodeAddr,MixManager> mixManagers_;
    std::map<NodeAddr,std::vector<RemoteParameterGroup>> remoteParameters_;
    ParameterRegistry* parameterRegistry_ = &ParameterRegistry::global();
    TelemetryRegistry* telemetryRegistry_ = &TelemetryRegistry::global();
    bool restoreParameters_ = false;   // restore() loads them too, see setParameterStorageFunctions()
    std::string modelName_, firmwareVersion_;
    std::map<NodeAddr, uint8_t> discoveredTypes_;
    std::function<void(const NodeAddr&, const TelemetryFrame&)> telemFrameCB_;
    std::vector<std::function<void(Protocol*)>> destroyCBs_;
    std::function<void(Protocol*,const NodeDescription&)> pairingCB_;
    std::function<void(Protocol*,const NodeDescription&)> unpairingCB_;
    std::function<void(Protocol*, uint8_t)> channelChangedCB_;

    //! Clears the given roles of a paired node; removes it (with its mixes and input names) if removeAll is
    //! set or no role is left. Calls the unpairing callback. Returns false if addr isn't paired.
    bool removePairedNodeRoles(const NodeAddr& addr, bool clearTransmitter, bool clearReceiver, bool clearConfigurator, bool removeAll);
    //! Called when a node is removed from the paired nodes entirely (e.g. to drop its link key)
    virtual void pairedNodeRemoved(const NodeAddr& addr) {}

    std::function<void(Protocol*,float)> commTimeoutWD_;
    std::function<void(Protocol*, const NodeAddr&, uint8_t seqnum, const Telemetry&)> telemReceivedCB_;
    float commTimeoutSeconds_ = 0;
    unsigned long lastCommHappenedMS_ = 0;
    bool commEverHappened_ = false;
    unsigned long lastSecondaryMS_ = 0;
    bool secondarySeen_ = false, secondaryTimeoutHandled_ = false;
    NodeAddr activeTx_ = {};
    bool hasActiveTx_ = false;
    unsigned long takeoverHoldMS_ = 2000;
    unsigned long usLastTransmit_ = 0;

    bool commTimeoutWDCalled_;
    bool failsafeWarned_ = false;
    unsigned long failsafeWarnedMS_ = 0;

    uint8_t builderId_ = 0, stationId_ = 0, stationDetail_ = 0;

    uint8_t seqnum_ = 0;

    BlockReadFunction storageReadFn_;
    BlockWriteFunction storageWriteFn_;
    std::function<void(Protocol*)> storedStateCB_;
    bool storageDirty_ = false;
    unsigned long storageDirtyMS_ = 0;
};

};
};

#endif // BBRPROTOCOL_H