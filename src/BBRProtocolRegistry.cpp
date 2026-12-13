// The protocol types' names and the registry of protocols from outside the library, apart from the factory:
// protocolTypeName() is used all over the library, and a firmware that never creates protocols through the
// factory shouldn't link the factory and, through it, every protocol class (the BLE stack alone is over 100 KB).
// So no reference to the protocol classes and no global objects here.
#include "BBRProtocolRegistry.h"

using namespace bb;
using namespace bb::rmt;

const char* bb::rmt::builtInProtocolName(ProtocolType type) {
    switch(type) {
    case MONACO_XBEE: return "Monaco over XBee";
    case MONACO_ESPNOW: return "Monaco over ESPNow";
    case MONACO_BLE: return "Monaco over BLE";
    case MONACO_UDP: return "Monaco over UDP";
    case MONACO_SAT: return "Monaco Satellite";
    case SPHERO_BLE: return "Sphero over BLE";
    case DROIDDEPOT_BLE: return "DroidDepot over BLE";
    case SPEKTRUM_DSSS: return "Spektrum DSSS";
    default: return nullptr;
    }
}

const ProtocolType bb::rmt::BUILT_IN_PROTOCOL_TYPES[] = {
    MONACO_XBEE, MONACO_ESPNOW, MONACO_BLE, MONACO_UDP, MONACO_SAT, SPHERO_BLE, DROIDDEPOT_BLE, SPEKTRUM_DSSS
};

std::vector<ProtocolEntry>& bb::rmt::protocolRegistry() {   // built on first use: works from static constructors
    static std::vector<ProtocolEntry> reg;
    return reg;
}

ProtocolEntry* bb::rmt::findRegisteredProtocol(ProtocolType type) {
    for(auto& e: protocolRegistry()) if(e.type == type) return &e;
    return nullptr;
}

const char* bb::rmt::protocolTypeName(ProtocolType type) {
    const char* name = builtInProtocolName(type);
    if(name != nullptr) return name;
    const ProtocolEntry* e = findRegisteredProtocol(type);
    return e == nullptr ? "Unknown" : e->name.c_str();
}

