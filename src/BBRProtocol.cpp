#include "BBRProtocol.h"
#include <limits.h> // for ULONG_MAX
#include <new>
#include <string.h>
#include <stdarg.h>

using namespace bb;
using namespace rmt;

#if !defined(WRAPPEDDIFF)
#define WRAPPEDDIFF(a, b, max) ((a>=b) ? a-b : (max-b)+a)
#endif

static const std::string EMPTY("");

static unsigned long transmitUSGap_ = 1000000 / Protocol::DEFAULT_TRANSMIT_FREQUENCY_HZ;

// Default-constructed, not copied from MixManager::InvalidManager: that one lives in another
// translation unit and may not be constructed yet when this one is (static initialization order).
static MixManager invalidMgr;

void Protocol::setTransmitFrequencyHz(uint8_t transmitFrequencyHz) {
    if(transmitFrequencyHz == 0) {
        printf("Transmit frequency must not be 0 -- ignoring.\n");
        return;
    }
    transmitUSGap_ = 1000000 / transmitFrequencyHz;
}

Protocol::Protocol(): commTimeoutWD_(nullptr), telemReceivedCB_(nullptr), commTimeoutWDCalled_(false) {
}

Protocol::~Protocol() {
    // notify people we're going away
    for(auto cb: destroyCBs_) {
        cb(this);
    }

    if(transmitter_ != nullptr) {
        delete transmitter_;
        transmitter_ = nullptr;
    }
    
    if(receiver_ != nullptr) {
        delete receiver_;
        receiver_ = nullptr;
    }
    
    //deinit();
}

void Protocol::deinit() {
}

bool Protocol::serialize(StorageBlock& block) {
    block.nodeName = nodeName_;
    block.type = protocolType();

    if(pairedNodes_.size() > StorageBlock::MAX_NUM_NODES) {
        printf("Warning: Can only store %d of %d paired nodes due to memory limitation\n", 
               StorageBlock::MAX_NUM_NODES, pairedNodes_.size());
    }
    block.numPairedNodes = pairedNodes_.size() < StorageBlock::MAX_NUM_NODES ? pairedNodes_.size() : StorageBlock::MAX_NUM_NODES;
    for(int i=0; i<block.numPairedNodes; i++) {
        block.pairedNodes[i] = pairedNodes_[i];
    }
    
    // Mixes per paired node (a transmitter's copies of its receivers' mixes), then the receiver's own mixes
    // under the zero address. Stops at the storage limit instead of writing past it.
    unsigned int mixmapping = 0;
    bool full = false;
    auto add = [&](const NodeAddr& addr, InputID input, const AxisMix& mix) {
        if(mixmapping >= StorageBlock::MAX_NUM_MAPPINGS) { full = true; return; }
        block.mapping[mixmapping].addr = addr;
        block.mapping[mixmapping].input = input;
        block.mapping[mixmapping].mix = mix;
        mixmapping++;
    };
    for(auto& pair1: mixManagers_) {
        if(pair1.first.isZero()) continue; // no node lives there; the zero address marks our own mixes
        for(auto& pair2: pair1.second.mixes()) add(pair1.first, pair2.first, pair2.second);
    }
    block.inputsHash = 0;
    if(receiver_ != nullptr) {
        NodeAddr own = {};
        for(auto& m: receiver_->mixes()) add(own, m.first, m.second);
        block.inputsHash = receiver_->inputsHash();
    }
    if(full) printf("Warning: Can only store %d mix mappings due to memory limitation\n", StorageBlock::MAX_NUM_MAPPINGS);
    block.numMappings = mixmapping;

    return true;
}

bool Protocol::deserialize(StorageBlock& block) {
    if(protocolType() != block.type) {
        printf("Error: Can't load storage of type %c into %c\n",
               block.type, protocolType());
        return false;
    }

    unsigned int numNodes = block.numPairedNodes < StorageBlock::MAX_NUM_NODES ? block.numPairedNodes : StorageBlock::MAX_NUM_NODES;
    pairedNodes_.clear();
    for(unsigned int i=0; i<numNodes; i++) {
        pairedNodes_.push_back(block.pairedNodes[i]);
    }

    // Empty the existing managers in place instead of destroying them: callers may hold references to
    // them (std::map elements keep their address), e.g. a UI editing mixes.
    for(auto& m: mixManagers_) m.second.clearMixes();
    unsigned int numMappings = block.numMappings < StorageBlock::MAX_NUM_MAPPINGS ? block.numMappings : StorageBlock::MAX_NUM_MAPPINGS;
    // Our own receiver's mixes replace its current (default) ones -- but only if the inputs are still the ones
    // the mixes were made for: a firmware with other inputs keeps its defaults.
    unsigned int ownMixes = 0;
    for(unsigned int i=0; i<numMappings; i++) if(block.mapping[i].addr.isZero()) ownMixes++;
    bool restoreOwn = receiver_ != nullptr && ownMixes > 0 && block.inputsHash == receiver_->inputsHash();
    if(receiver_ != nullptr && ownMixes > 0 && !restoreOwn) {
        printf("Inputs changed since the mixes were stored -- keeping the default mixes\n");
    }
    if(restoreOwn) receiver_->clearMixes();
    for(unsigned int i=0; i<numMappings; i++) {
        const NodeInputMixMapping& m = block.mapping[i];
        if(m.addr.isZero()) {
            if(restoreOwn) receiver_->setMix(m.input, m.mix);
        } else {
            mixManager(m.addr).setMix(m.input, m.mix);
        }
    }

    return true;
}

void Protocol::setStorageFunctions(BlockReadFunction readFn, BlockWriteFunction writeFn) {
    storageReadFn_ = readFn;
    storageWriteFn_ = writeFn;
}

void Protocol::setParameterStorageFunctions(ParameterRegistry::ReadFunction readFn, ParameterRegistry::WriteFunction writeFn) {
    parameters().setStorageFunctions(readFn, writeFn);
    restoreParameters_ = true;
}

bool Protocol::restore() {
    if(restoreParameters_) parameters().load();
    if(storageReadFn_ == nullptr) return false;
    StorageBlock* block = new (std::nothrow) StorageBlock();
    if(block == nullptr) {
        printf("Out of memory allocating a %u byte storage block\n", (unsigned int)sizeof(StorageBlock));
        return false;
    }
    bool ok = false;
    const char* reason = nullptr;
    if(storageReadFn_(block, sizeof(StorageBlock)) == false) {
        printf("No stored state\n");
    } else if(block->isValid(&reason) == false) {
        printf("Stored state ignored: %s\n", reason);
    } else if(block->type != protocolType()) {
        printf("Stored state ignored: it is from another protocol type\n");
    } else {
        ok = deserialize(*block);
        if(ok) {
            unsigned int own = 0;
            for(unsigned int i=0; i<block->numMappings && i<StorageBlock::MAX_NUM_MAPPINGS; i++)
                if(block->mapping[i].addr.isZero()) own++;
            printf("Restored stored state: %d paired node(s), %d mix(es)\n", (int)pairedNodes_.size(), own);
        }
    }
    delete block;
    storageDirty_ = false; // restoring (e.g. switching to the stored channel) is no change to save
    return ok;
}

bool Protocol::saveNow() {
    storageDirty_ = false;
    if(storageWriteFn_ == nullptr) return false;
    StorageBlock* block = new (std::nothrow) StorageBlock();
    if(block == nullptr) {
        printf("Out of memory allocating a %u byte storage block\n", (unsigned int)sizeof(StorageBlock));
        return false;
    }
    memset((void*)block, 0, sizeof(StorageBlock));
    block->storageName = storageName_;
    bool ok = serialize(*block);
    if(ok) {
        block->seal();
        ok = storageWriteFn_(block, sizeof(StorageBlock));
        if(ok) printf("Stored state: %d paired node(s), %d mapping(s)\n", block->numPairedNodes, block->numMappings);
        else printf("Could not store state\n");
    }
    delete block;
    return ok;
}

void Protocol::storedStateChanged() {
    if(storageWriteFn_ == nullptr && storedStateCB_ == nullptr) return;
    storageDirty_ = true;
    storageDirtyMS_ = millis();
}

Transmitter* Protocol::createTransmitter(uint8_t transmitterType) { 
    return nullptr; 
}

Receiver* Protocol::createReceiver() { 
    return nullptr; 
}

unsigned int Protocol::numDiscoveredNodes() { 
    return discoveredNodes_.size(); 
}

const NodeDescription& Protocol::discoveredNode(unsigned int index) {
    static NodeDescription nil;
    if(index >= discoveredNodes_.size()) return nil;
    return discoveredNodes_[index];
}

bool Protocol::isDiscovered(const NodeAddr& addr) {
    for(const auto& n: discoveredNodes_) {
        if(n.addr == addr) return true;
    }
    return false;
}


bool Protocol::isPaired() { 
    return pairedNodes_.size() != 0;
}

bool Protocol::isPaired(const NodeAddr& addr) { 
    for(auto& d: pairedNodes_) {
        if(d.addr == addr) return true;
    }

    return false;
}

bool Protocol::pairWith(const NodeDescription& node) {
    if(isPaired(node.addr)) {
        printf("Already paired with %s\n", node.addr.toString().c_str());
        return true; // already paired
    }

    // A node that comes back at a new address and pairs again -- e.g. a UDP process restarted on another port,
    // or a new DHCP lease -- replaces its old entry instead of piling up unreachable ones. Its mixes and input
    // names move to the new address. Only for IP addresses with the same IP and name: MAC and XBee addresses
    // are fixed per device, and two different droids may share a name.
    if(node.addr.isIPAddress()) {
        for(auto it = pairedNodes_.begin(); it != pairedNodes_.end(); ) {
            if(it->addr.isIPAddress() && memcmp(it->addr.byte, node.addr.byte, 4) == 0 &&
               std::string(it->name) == std::string(node.name)) {
                printf("Replacing stale entry %s for \"%s\"\n", it->addr.toString().c_str(), std::string(node.name).c_str());
                MixManager& oldMgr = mixManager(it->addr);
                MixManager& newMgr = mixManager(node.addr);
                for(auto& m: oldMgr.mixes()) newMgr.setMix(m.first, m.second);
                oldMgr.clearMixes(); // keep the manager object, callers may hold references to it
                auto in = inputs_.find(it->addr);
                if(in != inputs_.end()) { inputs_[node.addr] = in->second; in->second.clear(); }
                it = pairedNodes_.erase(it);
            } else {
                ++it;
            }
        }
    }

    printf("Now paired with %s (configurator: %s receiver: %s transmitter: %s)\n", 
            node.addr.toString().c_str(), 
            node.isConfigurator ? "yes" : "no", 
            node.isReceiver ? "yes" : "no", 
            node.isTransmitter ? "yes" : "no");

    pairedNodes_.push_back(node);
    storedStateChanged();
    // A new transmitter must bring its sticks to neutral before it drives us (see Receiver, arming)
    if(node.isTransmitter && receiver_ != nullptr) receiver_->disarm();
    if(pairingCB_ != nullptr) pairingCB_(this, node);
    return true;
}

bool Protocol::setRemoteParameter(const NodeDescription& node, const std::string& group, const std::string& name, double value) {
    const std::vector<RemoteParameterGroup>& groups = remoteParameters(node.addr);
    for(size_t g=0; g<groups.size(); g++) {
        if(groups[g].name != group) continue;
        for(size_t i=0; i<groups[g].parameters.size(); i++) {
            if(groups[g].parameters[i].name == name) return setRemoteParameter(node, uint8_t(g), uint8_t(i), value);
        }
    }
    printf("Unknown parameter %s.%s on %s (retrieve parameters first)\n", group.c_str(), name.c_str(), node.addr.toString().c_str());
    return false;
}

bool Protocol::setRemoteStringParameter(const NodeDescription& node, const std::string& group, const std::string& name, const std::string& value) {
    const std::vector<RemoteParameterGroup>& groups = remoteParameters(node.addr);
    for(size_t g=0; g<groups.size(); g++) {
        if(groups[g].name != group) continue;
        for(size_t i=0; i<groups[g].parameters.size(); i++) {
            if(groups[g].parameters[i].name == name) return setRemoteStringParameter(node, uint8_t(g), uint8_t(i), value);
        }
    }
    printf("Unknown parameter %s.%s on %s (retrieve parameters first)\n", group.c_str(), name.c_str(), node.addr.toString().c_str());
    return false;
}

bool Protocol::unpairFrom(const NodeDescription& node, bool asTransmitter, bool asReceiver, bool asConfigurator) {
    // Our role as transmitter pairs with the node's role as receiver and vice versa. Our configurator role has
    // no flag in the node's entry here; it only counts for the complete removal.
    return removePairedNodeRoles(node.addr, asReceiver, asTransmitter, false, asTransmitter && asReceiver && asConfigurator);
}

bool Protocol::removePairedNodeRoles(const NodeAddr& addr, bool clearTransmitter, bool clearReceiver, bool clearConfigurator, bool removeAll) {
    for(auto it = pairedNodes_.begin(); it != pairedNodes_.end(); ++it) {
        if(it->addr != addr) continue;
        NodeDescription before = *it;
        bool changes = removeAll || (clearTransmitter && it->isTransmitter) || (clearReceiver && it->isReceiver) ||
                       (clearConfigurator && it->isConfigurator);
        if(!changes) return true; // e.g. a repeated unpair info -- nothing to do, no callback
        if(clearTransmitter) it->isTransmitter = false;
        if(hasActiveTx_ && activeTx_ == addr && (clearTransmitter || removeAll)) {
            hasActiveTx_ = false; // the next transmitter heard becomes active
            printf("Active transmitter %s unpaired\n", addr.toString().c_str());
        }
        if(clearReceiver) it->isReceiver = false;
        if(clearConfigurator) it->isConfigurator = false;
        if(removeAll || (!it->isTransmitter && !it->isReceiver && !it->isConfigurator)) {
            printf("Unpaired from %s (\"%s\")\n", addr.toString().c_str(), std::string(before.name).c_str());
            pairedNodes_.erase(it);
            mixManager(addr).clearMixes(); // keep the manager object, callers may hold references to it
            auto in = inputs_.find(addr);
            if(in != inputs_.end()) in->second.clear();
            remoteParameters_.erase(addr);
            linkCounters_.erase(addr);
            pairedNodeRemoved(addr);
        } else {
            printf("Partly unpaired from %s (configurator: %s receiver: %s transmitter: %s)\n", addr.toString().c_str(),
                   it->isConfigurator ? "yes" : "no", it->isReceiver ? "yes" : "no", it->isTransmitter ? "yes" : "no");
        }
        storedStateChanged();
        if(unpairingCB_ != nullptr) unpairingCB_(this, before);
        return true;
    }
    return false;
}

bool Protocol::rePairWithConnected(bool receivers, bool transmitters, bool configurators) {
    bool success = true;
    for(auto& n: pairedNodes_) {
        if((n.isTransmitter && transmitters) || (n.isReceiver && receivers) || (n.isConfigurator && configurators)) {
            bb::rmt::printf("Re-pairing with %s\n", n.addr.toString().c_str());
            if(pairWith(n) == false) success = false;
        }
    }
    return success;
}

    
bool Protocol::failsafeMissing() {
    if(receiver_ == nullptr || (commTimeoutWD_ != nullptr && commTimeoutSeconds_ > 0)) return false;
    unsigned long now = millis();
    if(!failsafeWarned_ || WRAPPEDDIFF(now, failsafeWarnedMS_, ULONG_MAX) >= 1000) {
        bb::rmt::printf("BBRemotes: no failsafe set. Call setCommTimeoutWatchdog() before step(). Refusing to operate.\n");
        failsafeWarned_ = true;
        failsafeWarnedMS_ = now;
    }
    return true;
}

bool Protocol::step() {
    if(failsafeMissing()) return false;
    //if(protocolType() == DROIDDEPOT_BLE) ::rmt::printf("step() in %c\n", protocolType());

    float secondsSinceLastComm = float(WRAPPEDDIFF(millis(), lastCommHappenedMS_, ULONG_MAX)) / 1000.0f;
    if(secondsSinceLastComm > commTimeoutSeconds_) {
        if(commTimeoutWD_ != nullptr && commTimeoutWDCalled_ == false) {
            if(receiver_ != nullptr) receiver_->applyFailsafe(); // inputs first, then the user's callback
            commTimeoutWD_(this, secondsSinceLastComm);
            commTimeoutWDCalled_ = true;
        }
    } else {
        commTimeoutWDCalled_ = false;
    }

    // The secondary (right) remote went silent while the primary keeps sending: its inputs to failsafe. (While the
    // primary is down, all inputs are at failsafe anyway and secondary packets don't reach them.)
    if(secondarySeen_ && receiver_ != nullptr) {
        float secondsSinceSecondary = float(WRAPPEDDIFF(millis(), lastSecondaryMS_, ULONG_MAX)) / 1000.0f;
        if(secondsSinceSecondary > commTimeoutSeconds_) {
            if(!secondaryTimeoutHandled_) {
                receiver_->applyFailsafeSecondary();
                bb::rmt::printf("No secondary control packets for %.2f s: its inputs to failsafe\n", secondsSinceSecondary);
                secondaryTimeoutHandled_ = true;
            }
        } else {
            secondaryTimeoutHandled_ = false;
        }
    }

    // Actions: holds that weren't renewed stop; nothing runs while the E-stop is latched
    if(receiver_ != nullptr) {
        receiver_->actions().step();
        if(receiver_->estopLatched()) receiver_->actions().stopAll();
    }

    if(storageDirty_ && WRAPPEDDIFF(millis(), storageDirtyMS_, ULONG_MAX) >= SAVE_DELAY_MS) {
        if(storageWriteFn_ != nullptr) saveNow();
        else {
            storageDirty_ = false;
            if(storedStateCB_ != nullptr) storedStateCB_(this);
        }
    }

    bool retval = true;
    // Fixed period: advance the schedule by one gap instead of restarting it at "now". step() runs once per
    // runloop cycle, so "now + gap" would always wait for the first cycle *past* the gap (25 Hz at a 9.6 ms
    // cycle became 20.8 Hz). Single gaps now vary by one cycle, the average is exact. After a stall (or at
    // the start, usLastTransmit_ == 0) resync to now instead of sending a burst.
    unsigned long now = micros();
    if(transmitter_ != nullptr && transmitsOwnPackets() && WRAPPEDDIFF(now, usLastTransmit_, ULONG_MAX) >= transmitUSGap_) {
        if(transmitter_->transmit() == false) retval = false;
        usLastTransmit_ += transmitUSGap_;
        if(WRAPPEDDIFF(now, usLastTransmit_, ULONG_MAX) > transmitUSGap_) usLastTransmit_ = now;
    }

    return retval;
}

bool Protocol::sendTelemetry(const Telemetry& telem) {
    bool success = (pairedNodes_.size() != 0);
    for(auto& n: pairedNodes_) {
        if(n.isConfigurator) {
            if(sendTelemetry(n.addr, telem) == false) success = false;
        }
    }
    return success;
}

bool Protocol::sendTelemetry(const NodeAddr& configuratorAddr, const Telemetry& telem) {
    bb::rmt::printf("Dummy send Telemetry -- if this is called you did something wrong\n");
    return false;
}

void Protocol::setTelemetryReceivedCB(std::function<void(Protocol*, const NodeAddr&, uint8_t, const Telemetry&)> cb) {
    telemReceivedCB_ = cb;
}

void Protocol::telemetryReceived(const NodeAddr& source, uint8_t seqnum, const Telemetry& telem) {
    if(telemReceivedCB_ != nullptr) telemReceivedCB_(this, source, seqnum, telem);
}


uint8_t Protocol::numInputs(const NodeAddr& addr) {
    for(auto& pair: inputs_) {
        if(addr == pair.first) {
            return pair.second.size();
        }
    }
    return 0;
}

const std::string& Protocol::inputName(const NodeAddr& addr, InputID input) {
    for(auto& pair: inputs_) {
        if(addr == pair.first) {
            if(input < pair.second.size()) return pair.second[input];
            return EMPTY;
        }
    }
    return EMPTY;
}

InputID Protocol::inputWithName(const NodeAddr& addr, const std::string& name) {
    for(auto& pair: inputs_) {
        if(addr == pair.first) {
            for(unsigned int i=0; i<pair.second.size(); i++) {
                if(pair.second[i] == name) return i;
            }
            return INPUT_INVALID;
        }
    }
    return INPUT_INVALID;
}

MixManager& Protocol::mixManager(const NodeAddr& addr) {
    return mixManagers_[addr];
}

MixManager& Protocol::mixManager() {
    if(pairedNodes_.size() != 1) {
        // Not exactly one paired node: hand out an empty dummy. Clear it every time, so whatever a caller
        // wrote into it last time neither survives nor leaks into another protocol.
        invalidMgr.clearMixes();
        return invalidMgr;
    }
    return mixManager(pairedNodes_[0].addr);
}

bool Protocol::retrieveInputs() {
    for(auto& d: pairedNodes_) {
        printf("Protocol: Retrieving inputs in %s\n", d.addr.toString().c_str());
        if(d.isReceiver) retrieveInputs(d);
    }
    return true;
}

bool Protocol::retrieveMixes() {
    for(auto& d: pairedNodes_) {
        if(d.isReceiver) retrieveMixes(d);
    }
    return true;
}

bool Protocol::sendMixes() {
    for(auto& d: pairedNodes_) {
        if(d.isReceiver) sendMixes(d);
    }
    return true;
}

void Protocol::addDestroyCB(std::function<void(Protocol*)> fn) {
    destroyCBs_.push_back(fn);
}

void Protocol::setPairingCallback(std::function<void(Protocol*,const NodeDescription&)> fn) {
    pairingCB_ = fn;
}

// printf-style append to a std::string, for building printable descriptions.
static void appendf(std::string& out, const char* format, ...) __attribute__((format(printf, 2, 3)));
static void appendf(std::string& out, const char* format, ...) {
    va_list args, args2;
    va_start(args, format);
    va_copy(args2, args);
    int len = vsnprintf(nullptr, 0, format, args);
    va_end(args);
    if(len > 0) {
        size_t old = out.size();
        out.resize(old + len + 1);
        vsnprintf(&out[old], len + 1, format, args2);
        out.resize(old + len);
    }
    va_end(args2);
}

static void appendNodeDescription(std::string& out, const NodeDescription& nd, const char* linePrefix) {
    appendf(out, "%sNode \"%s\" at %s: ", linePrefix, std::string(nd.name).c_str(), nd.addr.toString().c_str());
    if(nd.isTransmitter) out += "transmitter, ";
    if(nd.isReceiver) out += "receiver, ";
    if(nd.isConfigurator) out += "configurator, ";
    appendf(out, "protocol specific: 0x%x.\n", nd.protoSpecific);
}

void Protocol::describe(ProtocolDescription& desc) {
    desc = ProtocolDescription();
    desc.storageName = storageName_;
    desc.nodeName = nodeName_;
    desc.type = protocolType();
    desc.isLive = true;
    desc.pairedNodes = pairedNodes_;
    // Same order as serialize() writes them, so a stored description lists them identically.
    for(auto& mm: mixManagers_) {
        for(auto& m: mm.second.mixes()) {
            NodeInputMixMapping nm;
            nm.addr = mm.first;
            nm.input = m.first;
            nm.mix = m.second;
            desc.mappings.push_back(nm);
        }
    }
    desc.discoveredNodes = discoveredNodes_;
    desc.hasTransmitter = (transmitter_ != nullptr);
    desc.hasReceiver = (receiver_ != nullptr);
    desc.hasConfigurator = (configurator_ != nullptr);
    desc.details.push_back({"Input lists", std::to_string(inputs_.size())});
    desc.details.push_back({"Mix managers", std::to_string(mixManagers_.size())});
    desc.details.push_back({"Destroy callbacks", std::to_string(destroyCBs_.size())});
}

void Protocol::printInfo() {
    ProtocolDescription desc;
    describe(desc);
    printProtocolDescription(desc);
}

static void appendInterpolator(std::string& out, const Interpolator& i) {
    appendf(out, "[%d/%d/%d/%d/%d]", i.i0, i.i25, i.i50, i.i75, i.i100);
}

std::string bb::rmt::protocolDescriptionToString(const ProtocolDescription& desc) {
    std::string out;
    appendf(out, "Info on protocol type [%s], node name \"%s\", stored as \"%s\"%s:\n",
            protocolTypeName(desc.type), desc.nodeName.c_str(), desc.storageName.c_str(), desc.isLive ? "" : " (from storage, not loaded)");
    if(desc.pairedNodes.size() == 0) {
        out += "\tNo paired nodes\n";
    } else {
        appendf(out, "\t%d paired nodes:\n", (int)desc.pairedNodes.size());
        for(auto& nd: desc.pairedNodes) appendNodeDescription(out, nd, "\t\t");
    }
    if(desc.isLive) {
        if(desc.discoveredNodes.size() == 0) {
            out += "\tNo discovered nodes\n";
        } else {
            appendf(out, "\t%d discovered nodes:\n", (int)desc.discoveredNodes.size());
            for(auto& nd: desc.discoveredNodes) appendNodeDescription(out, nd, "\t\t");
        }
    }
    if(desc.mappings.size() == 0) {
        out += "\tNo input mappings\n";
    } else {
        appendf(out, "\t%d input mappings:\n", (int)desc.mappings.size());
        for(auto& m: desc.mappings) {
            appendf(out, "\t\tNode %s input %d: axis %d ", m.addr.toString().c_str(), m.input, m.mix.axis1);
            appendInterpolator(out, m.mix.interp1);
            if(m.mix.axis2 != AXIS_INVALID) {
                appendf(out, " & axis %d ", m.mix.axis2);
                appendInterpolator(out, m.mix.interp2);
            }
            appendf(out, ", mix type %d\n", m.mix.mixType);
        }
    }
    for(auto& d: desc.details) appendf(out, "\t%s: %s\n", d.first.c_str(), d.second.c_str());
    if(desc.hasTransmitter) out += "This protocol has a / is a transmitter.\n";
    if(desc.hasReceiver) out += "This protocol has a / is a receiver.\n";
    if(desc.hasConfigurator) out += "This protocol is a configurator.\n";
    return out;
}

void bb::rmt::printProtocolDescription(const ProtocolDescription& desc) {
    bb::rmt::printfFinal(protocolDescriptionToString(desc).c_str()); // as is -- no format parsing, no length limit
}

void Protocol::setCommTimeoutWatchdog(float seconds, std::function<void(Protocol*,float)> commTimeoutWD) {
    if(seconds <= 0 || commTimeoutWD == nullptr) {
        bb::rmt::printf("BBRemotes: setCommTimeoutWatchdog() needs a timeout > 0 and a callback. "
                        "A receiver refuses to operate without one.\n");
        commTimeoutWD_ = nullptr;
        commTimeoutSeconds_ = 0;
        return;
    }
    commTimeoutWD_ = commTimeoutWD;
    commTimeoutSeconds_ = seconds;
}

void Protocol::commHappened() {
    lastCommHappenedMS_ = millis();
    commEverHappened_ = true;
}

void Protocol::secondaryCommHappened() {
    lastSecondaryMS_ = millis();
    secondarySeen_ = true;
}

bool Protocol::controlLinkUp() const {
    if(!commEverHappened_ || commTimeoutSeconds_ <= 0) return false;
    return float(WRAPPEDDIFF(millis(), lastCommHappenedMS_, ULONG_MAX)) / 1000.0f <= commTimeoutSeconds_;
}

void Protocol::noteIncoming(const NodeAddr& addr) {
    unsigned long now = millis();
    LinkCounter& c = linkCounters_[addr];
    if(!c.valid) {
        c.valid = true;
        c.secondStartMS = c.gapWindowStartMS = now;
    } else {
        unsigned long gap = WRAPPEDDIFF(now, c.lastMS, ULONG_MAX);
        if(gap > c.maxGap) c.maxGap = gap;
    }
    c.lastMS = now;
    c.count++;
    if(WRAPPEDDIFF(now, c.secondStartMS, ULONG_MAX) >= 1000) {
        c.lastSecondCount = c.count;
        c.count = 0;
        c.secondStartMS = now;
    }
    if(WRAPPEDDIFF(now, c.gapWindowStartMS, ULONG_MAX) >= 2000) { // max gap over this and the previous window
        c.prevMaxGap = c.maxGap;
        c.maxGap = 0;
        c.gapWindowStartMS = now;
    }
}

LinkStats Protocol::linkStats(const NodeAddr& addr) const {
    LinkStats s;
    auto it = linkCounters_.find(addr);
    if(it == linkCounters_.end() || !it->second.valid) return s;
    const LinkCounter& c = it->second;
    unsigned long now = millis();
    s.valid = true;
    s.ageMS = WRAPPEDDIFF(now, c.lastMS, ULONG_MAX);
    // A silent node: its last second had no packets, and the gap it is in now counts too
    s.packetsPerSecond = s.ageMS >= 1000 ? 0 : c.lastSecondCount;
    s.maxGapMS = c.maxGap > c.prevMaxGap ? c.maxGap : c.prevMaxGap;
    if(s.ageMS > s.maxGapMS) s.maxGapMS = s.ageMS;
    return s;
}

const PairingKey& Protocol::pairingKey() const {
    static const PairingKey none;
    return none;
}

const char* Protocol::pairingErrorText(PairingError e) {
	switch(e) {
	case PAIRING_ERROR_NONE: return "";
	case PAIRING_ERROR_TIMEOUT: return "No answer";
	case PAIRING_ERROR_REFUSED: return "Pairing refused";
	case PAIRING_ERROR_PEER_TOO_OLD: return "Droid firmware too old -- update it to BBRemotes 1.0 or later";
	case PAIRING_ERROR_PEER_TOO_NEW: return "Droid firmware too new -- update this remote";
	case PAIRING_ERROR_WRONG_PASSWORD: return "The droid uses another password";
	case PAIRING_ERROR_NO_KEY: return "No password set on this remote";
	case PAIRING_ERROR_PEER_NO_KEY: return "The droid has no password set";
	case PAIRING_ERROR_NOT_AUTHENTIC: return "The droid's answer doesn't prove the password -- not the real droid?";
	case PAIRING_ERROR_TOO_MANY: return "The droid can't take another remote (encryption limit)";
	}
	return "";
}
