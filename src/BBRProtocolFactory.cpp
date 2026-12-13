#include "BBRProtocolFactory.h"
#include "BBRConfig.h"
#include "BBRProtocolRegistry.h"
#include <new>
#include <map>
#include "MCS/XBee/BBRMXBProtocol.h"
#include "MCS/Sat/BBRMSatProtocol.h"
#include "MCS/UDP/BBRMUDPProtocol.h"
#if BBR_HAS_ESPNOW
#include "MCS/ESP/BBRMESPProtocol.h"
#endif
#include "MCS/BLE/BBRMBLEProtocol.h"
#if BBR_HAS_COMMERCIAL_BLE
#include "CommercialBLE/DroidDepot/BBRDroidDepotProtocol.h"
#include "CommercialBLE/Sphero/BBRSpheroProtocol.h"
#endif

using namespace bb;
using namespace rmt;

static bool dummyReadFn(uint8_t, void*, size_t) { return false; }
static bool dummyWriteFn(uint8_t, const void*, size_t) { return false; }

static ProtocolFactory::MemoryReadFunction readFn_ = dummyReadFn;
static ProtocolFactory::MemoryWriteFunction writeFn_ = dummyWriteFn;
static std::vector<std::function<bool(Protocol*)>> newProtoCBs_;
static StorageDirectory directory_;   // the only storage structure kept in RAM permanently
static bool needsRead_ = true;
static std::map<ProtocolType, Protocol*> protocols_;

// Creates one of the library's own protocols; nullptr (with a message) if this target can't.
static Protocol* createBuiltIn(ProtocolType type) {
    switch(type) {
    case MONACO_SAT: return new MSatProtocol;
    case MONACO_XBEE: return new MXBProtocol;
#if BBR_HAS_ESPNOW
    case MONACO_ESPNOW: return new MESPProtocol;
#endif
#if BBR_HAS_UDP
    case MONACO_UDP: return new MUDPProtocol;
#endif
#if BBR_HAS_MONACO_BLE
    case MONACO_BLE: return new MBLEProtocol;
#endif
#if BBR_HAS_COMMERCIAL_BLE
    case SPHERO_BLE: return new SpheroProtocol;
    case DROIDDEPOT_BLE: return new DroidDepotProtocol;
#endif
    default:
        bb::rmt::printf("Error creating Protocol: %s is not available on this target\n", builtInProtocolName(type));
        return nullptr;
    }
}

static bool builtInAvailable(ProtocolType type) {
    switch(type) {
    case MONACO_SAT: case MONACO_XBEE: return true;
    case MONACO_ESPNOW: return BBR_HAS_ESPNOW;
    case MONACO_UDP: return BBR_HAS_UDP;
    case MONACO_BLE: return BBR_HAS_MONACO_BLE;
    case SPHERO_BLE: case DROIDDEPOT_BLE: return BBR_HAS_COMMERCIAL_BLE;
    default: return false;
    }
}

bool ProtocolFactory::registerProtocol(ProtocolType type, const std::string& name, CreateFunction create,
                                       DescribeStoredFunction describeStored) {
    int t = int(type);
    if(t < 0x21 || t > 0x7e || type == INVALID_PROTOCOL) {
        printf("Can't register protocol \"%s\": type 0x%02x is not a printable character other than '%c'\n",
               name.c_str(), t & 0xff, INVALID_PROTOCOL);
        return false;
    }
    if(name.empty() || !create) {
        printf("Can't register protocol type %c: it needs a name and a create function\n", type);
        return false;
    }
    if(isProtocolTypeRegistered(type)) {
        printf("Can't register protocol \"%s\": type %c is taken by \"%s\"\n", name.c_str(), type,
               protocolTypeName(type));
        return false;
    }
    protocolRegistry().push_back({type, name, create, describeStored});
    return true;
}

bool ProtocolFactory::unregisterProtocol(ProtocolType type) {
    if(builtInProtocolName(type) != nullptr) {
        printf("Can't unregister %s: it is one of the library's own protocols\n", builtInProtocolName(type));
        return false;
    }
    const ProtocolEntry* e = findRegisteredProtocol(type);
    if(e == nullptr) return false;
    auto live = protocols_.find(type);
    if(live != protocols_.end() && live->second != nullptr) {
        printf("Can't unregister %s while an instance exists\n", e->name.c_str());
        return false;
    }
    protocolRegistry().erase(protocolRegistry().begin() + (e - protocolRegistry().data()));
    return true;
}

bool ProtocolFactory::isProtocolTypeRegistered(ProtocolType type) {
    return builtInProtocolName(type) != nullptr || findRegisteredProtocol(type) != nullptr;
}

std::vector<ProtocolType> ProtocolFactory::availableProtocolTypes() {
    std::vector<ProtocolType> types;
    for(ProtocolType t: BUILT_IN_PROTOCOL_TYPES) if(builtInAvailable(t)) types.push_back(t);
    for(auto& e: protocolRegistry()) types.push_back(e.type);
    return types;
}

// Reads the directory through the user-supplied read function on first access, and validates it.
// An invalid or unreadable directory is replaced by an empty one, so we never interpret garbage.
static void ensureRead() {
    if(!needsRead_) return;
    needsRead_ = false;

    if(readFn_(ProtocolFactory::STORAGE_DIRECTORY_INDEX, &directory_, sizeof(directory_)) == false) {
        bb::rmt::printf("Could not read protocol storage directory -- starting with empty storage.\n");
        directory_.initialize();
        return;
    }

    const char* reason = nullptr;
    if(directory_.isValid(&reason) == false) {
        bb::rmt::printf("Discarding stored protocols: %s.\n", reason);
        directory_.initialize();
        return;
    }

    bb::rmt::printf("%u stored protocols, last used: '%s'\n", directory_.numUsed(), std::string(directory_.last).c_str());
}

// Heap-allocate a zeroed block. Blocks are several KB -- too big for the stack on most targets.
static StorageBlock* allocBlock() {
    StorageBlock* block = new (std::nothrow) StorageBlock();
    if(block == nullptr) {
        bb::rmt::printf("Out of memory allocating a %u byte storage block\n", (unsigned int)sizeof(StorageBlock));
        return nullptr;
    }
    memset((void*)block, 0, sizeof(StorageBlock));
    return block;
}

// Read and validate the block in the given slot. Returns false (with a message) if it can't be used.
static bool readBlock(int slot, StorageBlock& block) {
    if(readFn_(uint8_t(slot), &block, sizeof(StorageBlock)) == false) {
        bb::rmt::printf("Could not read storage block %d\n", slot);
        return false;
    }
    const char* reason = nullptr;
    if(block.isValid(&reason) == false) {
        bb::rmt::printf("Storage block %d is unusable: %s\n", slot, reason);
        return false;
    }
    if(!(block.storageName == std::string(directory_.slotName[slot]))) {
        bb::rmt::printf("Storage block %d holds '%s', but the directory says '%s'\n", slot,
                        std::string(block.storageName).c_str(), std::string(directory_.slotName[slot]).c_str());
        return false;
    }
    return true;
}

void ProtocolFactory::setMemoryReadFunction(MemoryReadFunction readFn) {
    readFn_ = readFn;
    needsRead_ = true;
}

void ProtocolFactory::setMemoryWriteFunction(MemoryWriteFunction writeFn) {
    writeFn_ = writeFn;
}

Protocol* ProtocolFactory::getOrCreateProtocol(ProtocolType type) {
    Protocol *proto = protocols_[type];
    if(proto != nullptr) return proto;

    std::string name;
    if(builtInProtocolName(type) != nullptr) {
        name = builtInProtocolName(type);
        proto = createBuiltIn(type);
        if(proto == nullptr) return nullptr;
    } else {
        const ProtocolEntry* e = findRegisteredProtocol(type);
        if(e == nullptr) {
            printf("Error creating Protocol: Unknown protocol type %c\n", type);
            return nullptr;
        }
        name = e->name;
        proto = e->create();
        if(proto == nullptr) {
            printf("Error creating Protocol: could not create %s\n", name.c_str());
            return nullptr;
        }
    }
    if(proto->protocolType() != type) {
        // destroyProtocol() and storage go by protocolType(): an instance under the wrong type would get lost
        printf("Error creating Protocol: %s was registered as type %c but says it is %c\n", name.c_str(),
               type, proto->protocolType());
        delete proto;
        return nullptr;
    }

    protocols_[type] = proto;
    return proto;
}

bool ProtocolFactory::destroyProtocol(Protocol** proto) {
    if(proto == nullptr || *proto == nullptr) {
        printf("Refuse to destroy a NULL protocol\n");
        return false;
    }

    ProtocolType type = (*proto)->protocolType();

    Protocol *proto2 = protocols_[type];
    if(proto2 != (*proto)) {
        printf("ProtocolFactory doesn't own this protocol, refuse to destroy it\n");
        return false;
    }
    
    protocols_[type] = nullptr;
    delete *proto;
    *proto = nullptr;
    return true;
}

Protocol* ProtocolFactory::loadLastUsedProtocol() {
    return loadProtocol(lastUsedProtocolName());
}


bool ProtocolFactory::describeStoredProtocol(const std::string& name, ProtocolDescription& desc) {
    ensureRead();

    int slot = directory_.findSlot(name);
    if(slot < 0) return false;

    StorageBlock* block = allocBlock();
    if(block == nullptr) return false;
    if(readBlock(slot, *block) == false) {
        delete block;
        return false;
    }

    desc = ProtocolDescription();
    desc.storageName = name;
    desc.nodeName = block->nodeName;
    desc.type = block->type;
    desc.isLive = false;
    // Clamped like Protocol::deserialize()
    unsigned int numNodes = block->numPairedNodes < StorageBlock::MAX_NUM_NODES ? block->numPairedNodes : StorageBlock::MAX_NUM_NODES;
    for(unsigned int i=0; i<numNodes; i++) desc.pairedNodes.push_back(block->pairedNodes[i]);
    unsigned int numMappings = block->numMappings < StorageBlock::MAX_NUM_MAPPINGS ? block->numMappings : StorageBlock::MAX_NUM_MAPPINGS;
    for(unsigned int i=0; i<numMappings; i++) desc.mappings.push_back(block->mapping[i]);

    // Protocol-specific settings, decoded by the class that defines their format (static, no instance), or
    // by the function a protocol from outside the library registered.
    switch(block->type) {
    case MONACO_XBEE:
    case MONACO_ESPNOW:
    case MONACO_UDP:
    case MONACO_SAT:
    case MONACO_BLE:
        MProtocol::describeStored(block->protocolSpecific, desc.details);
        break;
    default: {
        const ProtocolEntry* e = findRegisteredProtocol(block->type);
        if(e != nullptr && e->describeStored) e->describeStored(block->protocolSpecific, desc.details);
        break;
    }
    }

    delete block;
    return true;
}

Protocol* ProtocolFactory::loadProtocol(const std::string& name) {
    ensureRead();

    int slot = directory_.findSlot(name);
    if(slot < 0) {
        printf("Error: Couldn't find stored protocol \"%s\"\n", name.c_str());
        return nullptr;
    }

    StorageBlock* block = allocBlock();
    if(block == nullptr) return nullptr;
    if(readBlock(slot, *block) == false) {
        delete block;
        return nullptr;
    }

    ProtocolType type = block->type;
    Protocol *protocol = getOrCreateProtocol(type);
    if(protocol == nullptr) {
        printf("Error: Could not get or create protocol of type %c\n", type);
        delete block;
        return nullptr;
    }

    // Initialize with the node name stored with the protocol, not the storage name. Fall back to the
    // storage name for blocks stored without a node name.
    std::string nodeName = block->nodeName;
    if(nodeName.empty()) nodeName = name;
    if(protocol->init(nodeName) == false) {
        printf("Warning: Init returned false\n");
        delete block;
        return nullptr;
    }

    if(protocol->deserialize(*block) == false) {
        printf("Warning: Could not deserialize block %d into protocol\n", slot);
    }
    delete block;

    protocol->setStorageName(name);

    return protocol;
}

uint8_t ProtocolFactory::maxProtocolSlots() {
    return StorageDirectory::MAX_NUM_PROTOCOLS;
}

std::vector<std::string> ProtocolFactory::storedProtocolNames() {
    ensureRead();

    std::vector<std::string> retval;
    for(int i=0; i<StorageDirectory::MAX_NUM_PROTOCOLS; i++) {
        if(!(directory_.slotName[i] == std::string())) retval.push_back(directory_.slotName[i]);
    }
    return retval;
}

std::string ProtocolFactory::lastUsedProtocolName() {
    ensureRead();
    return std::string(directory_.last);
}

bool ProtocolFactory::setLastUsedProtocolName(const std::string& name) {
    ensureRead();
    directory_.last = name;
    return true;
}

bool ProtocolFactory::storeProtocol(const std::string& name, Protocol* proto) {
    if(proto == nullptr) {
        printf("Not storing nullptr\n");
        return false;
    }
    if(name.empty()) {
        printf("Not storing a protocol without a name\n");
        return false;
    }

    ensureRead();

    int slot = directory_.findSlot(name);
    if(slot >= 0) {
        printf("Storing into existing slot %d\n", slot);
    } else {
        slot = directory_.freeSlot();
        if(slot < 0) {
            printf("Storage exhausted (%d protocols)\n", StorageDirectory::MAX_NUM_PROTOCOLS);
            return false;
        }
        printf("Storing into new slot %d\n", slot);
    }

    StorageBlock* block = allocBlock();
    if(block == nullptr) return false;

    block->storageName = name;
    if(proto->serialize(*block) == false) {
        printf("Error serializing protocol\n");
        delete block;
        return false;
    }
    block->storageName = name; // in case serialize() touched it
    block->seal();

    bool ok = writeFn_(uint8_t(slot), block, sizeof(StorageBlock));
    ProtocolType type = block->type;
    delete block;
    if(ok == false) {
        printf("Error writing storage block %d\n", slot);
        return false;
    }

    directory_.slotName[slot] = name;
    directory_.slotType[slot] = type;
    proto->setStorageName(name);

    return setLastUsedProtocolName(name);
}

bool ProtocolFactory::eraseProtocol(const std::string& name) {
    ensureRead();

    int slot = directory_.findSlot(name);
    if(slot < 0) {
        printf("Can't erase protocol %s -- can't find it.\n", name.c_str());
        return false;
    }

    // Freeing the slot in the directory is enough; the stale block is never read again.
    directory_.slotName[slot] = "";
    directory_.slotType[slot] = 0;
    if(directory_.last == name) directory_.last = "";

    printf("Erased OK\n");
    return true;
}

bool ProtocolFactory::eraseAll() {
    needsRead_ = false; // whatever is in NVM is going to be overwritten on commit()
    directory_.initialize();
    return true;
}

bool ProtocolFactory::commit() {
    ensureRead(); // never write back a directory we haven't read -- that would lose stored protocols
    directory_.seal();
    if(writeFn_(STORAGE_DIRECTORY_INDEX, &directory_, sizeof(directory_)) == false) {
        printf("Error writing storage directory\n");
        return false;
    }

    printf("Stored OK\n");
    return true;
}

static void printBlock(const StorageBlock& block) {
    bb::rmt::printf("  Node name: '%s'\n", std::string(block.nodeName).c_str());
    bb::rmt::printf("  Protocol type: %c\n", block.type);
    bb::rmt::printf("  %d paired nodes\n", block.numPairedNodes);
    for(unsigned int j=0; j<block.numPairedNodes; j++) {
        bb::rmt::printf("  Paired node %d:\n", j);
        bb::rmt::printf("    Name: '%s'\n", std::string(block.pairedNodes[j].name).c_str());
        bb::rmt::printf("    Addr: %s\n", block.pairedNodes[j].addr.toString().c_str());
        bb::rmt::printf("    Is Configurator: %s\n", block.pairedNodes[j].isConfigurator ? "yes" : "no");
        bb::rmt::printf("    Is Transmitter: %s\n", block.pairedNodes[j].isTransmitter ? "yes" : "no");
        bb::rmt::printf("    Is Receiver: %s\n", block.pairedNodes[j].isReceiver ? "yes" : "no");
    }
    bb::rmt::printf("  %d input mappings\n", block.numMappings);
    for(unsigned int j=0; j<block.numMappings; j++) {
        const NodeInputMixMapping& m = block.mapping[j];
        bb::rmt::printf("  Input mapping %d:\n", j);
        bb::rmt::printf("    Addr: %s\n", m.addr.toString().c_str());
        bb::rmt::printf("    Input: %d\n", m.input);
        bb::rmt::printf("    Mix type: %d\n", m.mix.mixType);
        bb::rmt::printf("    Axis 1: %d\n", m.mix.axis1);
        bb::rmt::printf("    Axis 1 Interp: %d-%d-%d-%d-%d\n",
                        m.mix.interp1.i0, m.mix.interp1.i25, m.mix.interp1.i50, m.mix.interp1.i75, m.mix.interp1.i100);
        bb::rmt::printf("    Axis 2: %d\n", m.mix.axis2);
        bb::rmt::printf("    Axis 2 Interp: %d-%d-%d-%d-%d\n",
                        m.mix.interp2.i0, m.mix.interp2.i25, m.mix.interp2.i50, m.mix.interp2.i75, m.mix.interp2.i100);
    }
    bb::rmt::printf("  Protocol specific block: ");
    for(unsigned int j=0; j<sizeof(block.protocolSpecific); j++) {
        bb::rmt::printf("%02x ", block.protocolSpecific[j]);
        if(j%25 == 24) bb::rmt::printf("\n");
    }
    bb::rmt::printf("\n");
}

void ProtocolFactory::printStorage() {
    ensureRead();
    printf("%u of %d storage slots used\n", directory_.numUsed(), StorageDirectory::MAX_NUM_PROTOCOLS);
    printf("Last used protocol: '%s'\n", std::string(directory_.last).c_str());

    StorageBlock* block = nullptr;
    for(int i=0; i<StorageDirectory::MAX_NUM_PROTOCOLS; i++) {
        if(directory_.slotName[i] == std::string()) continue;
        printf("Slot %d: '%s'\n", i, std::string(directory_.slotName[i]).c_str());
        if(block == nullptr) block = allocBlock();
        if(block == nullptr) return;
        if(readBlock(i, *block)) printBlock(*block);
    }
    delete block;
}

void ProtocolFactory::addNewProtocolCB(std::function<bool(Protocol*)> newProtoFn) {
    newProtoCBs_.push_back(newProtoFn);
}
