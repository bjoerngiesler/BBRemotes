#include "BBRProtocolFactory.h"
#include "BBRConfig.h"
#include "MCS/XBee/BBRMXBProtocol.h"
#include "MCS/Sat/BBRMSatProtocol.h"
#if BBR_HAS_ESPNOW
#include "MCS/ESP/BBRMESPProtocol.h"
#endif
#if BBR_HAS_BLE
#include "CommercialBLE/DroidDepot/BBRDroidDepotProtocol.h"
#include "CommercialBLE/Sphero/BBRSpheroProtocol.h"
#endif

using namespace bb;
using namespace rmt;

static bool dummyReadFn(ProtocolStorage& storage) { return false; }
static bool dummyWriteFn(const ProtocolStorage& storage) { return false; }

static std::function<bool(ProtocolStorage&)> readFn_ = dummyReadFn;
static std::function<bool(const ProtocolStorage&)> writeFn_ = dummyWriteFn;
static std::vector<std::function<bool(Protocol*)>> newProtoCBs_;
static ProtocolStorage storage_;
static bool needsRead_ = true;
static std::map<ProtocolType, Protocol*> protocols_;

// Reads storage through the user-supplied read function on first access, and validates it.
// Invalid or unreadable storage is replaced by an empty one, so we never interpret garbage.
static void ensureRead() {
    if(!needsRead_) return;
    needsRead_ = false;

    if(readFn_(storage_) == false) {
        bb::rmt::printf("Could not read protocol storage -- starting with empty storage.\n");
        storage_.initialize();
        return;
    }

    const char* reason = nullptr;
    if(storage_.isValid(&reason) == false) {
        bb::rmt::printf("Discarding stored protocols: %s.\n", reason);
        storage_.initialize();
        return;
    }

    ProtocolFactory::printStorage();
}

void ProtocolFactory::setMemoryReadFunction(std::function<bool(ProtocolStorage&)> readFn) {
    readFn_ = readFn;
}

void ProtocolFactory::setMemoryWriteFunction(std::function<bool(const ProtocolStorage&)> writeFn) {
    writeFn_ = writeFn;
}

Protocol* ProtocolFactory::getOrCreateProtocol(ProtocolType type) {
    Protocol *proto = protocols_[type];
    if(proto != nullptr) return proto;

    switch(type) {
    case MONACO_SAT:
        proto = new MSatProtocol;
        break;

    case MONACO_XBEE:
        proto = new MXBProtocol;
        break;
    
    case MONACO_ESPNOW:
#if BBR_HAS_ESPNOW
        proto =  new MESPProtocol;
        break;
#else
        printf("Error creating Protocol: Target does not support ESPNow\n");
        return nullptr;
#endif

    case MONACO_UDP:
        printf("Error creating Protocol: MONACO_UDP not yet implemented\n");
        return nullptr;
        break;

    case MONACO_BLE:
        printf("Error creating Protocol: MONACO_BLE not yet implemented\n");
        return nullptr;
        
    case SPEKTRUM_DSSS:
        printf("Error creating Protocol: SPEKTRUM_DSSS protocol not yet implemented\n");
        return nullptr;
        break;

    case SPHERO_BLE:
#if BBR_HAS_BLE
        proto =  new SpheroProtocol;
        break;
#else
        printf("Error creating Protocol: Target does not support BLE\n");
        return nullptr;
#endif

    case DROIDDEPOT_BLE:
#if BBR_HAS_BLE
        proto =  new DroidDepotProtocol;
        break;
#else
        printf("Error creating Protocol: Target does not support BLE\n");
        return nullptr;
#endif

    default:
        printf("Error creating Protocol: Unknown protocol %c\n", type);
    }

    if(proto != nullptr) protocols_[type] = proto;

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


Protocol* ProtocolFactory::loadProtocol(const std::string& name) {
    ensureRead();

    unsigned int i=0;
    for(i=0; i<storage_.num; i++) {
        if(name == std::string(storage_.blocks[i].storageName)) break;
    }

    if(i>=storage_.num) { // not found 
        printf("Error: Couldn't find stored protocol \"%s\"\n", name.c_str());
        return nullptr;
    }

    ProtocolType type = storage_.blocks[i].type;
    Protocol *protocol = getOrCreateProtocol(type);

    if(protocol == nullptr) {
        printf("Error: Could not get or create protocol of type %c\n", type);
        return nullptr;
    }

    // Initialize with the node name stored with the protocol, not the storage name. Fall back to the
    // storage name for blocks stored without a node name.
    std::string nodeName = storage_.blocks[i].nodeName;
    if(nodeName.empty()) nodeName = name;
    if(protocol->init(nodeName) == false) {
        printf("Warning: Init returned false\n");
        return nullptr;
    }

    if(protocol->deserialize(storage_.blocks[i]) == false) {
        printf("Warning: Could not deserialize block %d into protocol\n", i);
    }

    protocol->setStorageName(name);

    return protocol;
}

std::vector<std::string> ProtocolFactory::storedProtocolNames() {
    ensureRead();

    std::vector<std::string> retval;
    for(int i=0; i<storage_.num; i++) {
        retval.push_back(storage_.blocks[i].storageName);
    }

    return retval;
}

std::string ProtocolFactory::lastUsedProtocolName() {
    ensureRead();

    return std::string(storage_.last);
}

bool ProtocolFactory::setLastUsedProtocolName(const std::string& name) {
    ensureRead();
    storage_.last = name;
    return true;
}


bool ProtocolFactory::storeProtocol(const std::string& name, Protocol* proto) {
    if(proto == nullptr) {
        printf("Not storing nullptr\n");
        return false;
    }

    ensureRead();
    bool bumpNum = false;
    
    StorageBlock *block = nullptr;
    for(unsigned int i=0; i<storage_.num; i++) {
        if(storage_.blocks[i].storageName == name) {
            block = &storage_.blocks[i];
            printf("Storing into existing block %d\n", i);
            break;
        }
    }
    if(block == nullptr) {
        if(storage_.num == ProtocolStorage::MAX_NUM_PROTOCOLS) {
            printf("Storage exhausted\n");
            return false;
        }
        printf("Storing into new block %d\n", storage_.num);
        block = &storage_.blocks[storage_.num];
        block->storageName = name;
        bumpNum = true;
    }

    block->storageName = name;
    if(proto->serialize(*block) == false) {
        printf("Error storing\n");
        return false;
    }

    proto->setStorageName(name);

    if(bumpNum == true) storage_.num++;

    return setLastUsedProtocolName(name);
}

bool ProtocolFactory::eraseProtocol(const std::string& name) {
    ensureRead();
    unsigned int i;

    for(i=0; i<storage_.num; i++) {
        if(storage_.blocks[i].storageName == name) {
            break;
        }
    }
    if(i >= storage_.num) {
        printf("Can't erase protocol %s -- can't find it.\n", name.c_str());
        return false;
    }

    // Close the gap. The regions overlap, so this must be memmove, not memcpy.
    memmove(&(storage_.blocks[i]), &(storage_.blocks[i+1]), sizeof(StorageBlock)*(storage_.num - i - 1));
    storage_.num--;
    memset((void*)&(storage_.blocks[storage_.num]), 0, sizeof(StorageBlock));

    if(storage_.last == name) storage_.last = "";

    printf("Erased OK\n");
    return true;
}

bool ProtocolFactory::eraseAll() {
    needsRead_ = false; // whatever is in NVM is going to be overwritten on commit()
    storage_.initialize();
    return true;
}

bool ProtocolFactory::commit() {
    ensureRead(); // never write back storage we haven't read -- that would wipe stored protocols
    storage_.seal();
    if(writeFn_(storage_) == false) {
        printf("Error storing\n");
        return false;
    }

    printf("Stored OK\n");
    return true;
}


void ProtocolFactory::printStorage() {
    ensureRead();
    printf("%d protocols\n", storage_.num);
    printf("Last used protocol: '%s'\n", String(storage_.last).c_str());
    for(unsigned int i=0; i<storage_.num; i++) {
        const StorageBlock& block = storage_.blocks[i];

        printf("Protocol %d:\n", i);
        printf("  Storage name: '%s'\n", String(block.storageName).c_str());
        printf("  Node name: '%s'\n", String(block.nodeName).c_str());
        printf("  Protocol type: %c\n", block.type);
        printf("  %d paired nodes\n", block.numPairedNodes);
        for(unsigned int j=0; j<block.numPairedNodes; j++) {
            printf("  Paired node %d:\n", j);
            printf("    Name: '%s'\n", String(block.pairedNodes[j].name).c_str());
            printf("    Addr: %s\n", block.pairedNodes[j].addr.toString().c_str());
            printf("    Is Configurator: %s\n", block.pairedNodes[j].isConfigurator ? "yes" : "no");
            printf("    Is Transmitter: %s\n", block.pairedNodes[j].isTransmitter ? "yes" : "no");
            printf("    Is Receiver: %s\n", block.pairedNodes[j].isReceiver ? "yes" : "no");
        }
        printf("  %d input mappings\n", block.numMappings);
        for(unsigned int j=0; j<block.numMappings; j++) {
            printf("  Input mapping %d:\n", j);
            printf("    Addr: %s\n", block.mapping[j].addr.toString().c_str());
            printf("    Input: %d\n", block.mapping[j].input);
            printf("    Mix type: %d\n", block.mapping[j].mix.mixType);
            printf("    Axis 1: %d\n", block.mapping[j].mix.axis1);
            printf("    Axis 1 Interp: %d-%d-%d-%d-%d\n", 
                   block.mapping[j].mix.interp1.i0, block.mapping[j].mix.interp1.i25, block.mapping[j].mix.interp1.i50,
                   block.mapping[j].mix.interp1.i75, block.mapping[j].mix.interp1.i100);
            printf("    Axis 2: %d\n", block.mapping[j].mix.axis2);
            printf("    Axis 2 Interp: %d-%d-%d-%d-%d\n", 
                   block.mapping[j].mix.interp2.i0, block.mapping[j].mix.interp2.i25, block.mapping[j].mix.interp2.i50,
                   block.mapping[j].mix.interp2.i75, block.mapping[j].mix.interp2.i100);
        }
        printf("  Protocol specific block: ");
        for(unsigned int j=0; j<sizeof(block.protocolSpecific); j++) {
            printf("%02x ", block.protocolSpecific[j]);
            if(j%25 == 0) printf("\n");
        }
        printf("\n");
    }
}

void ProtocolFactory::addNewProtocolCB(std::function<bool(Protocol*)> newProtoFn) {
    newProtoCBs_.push_back(newProtoFn);
}
