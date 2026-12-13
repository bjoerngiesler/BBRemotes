#if !defined(BBRPROTOCOLREGISTRY_H)
#define BBRPROTOCOLREGISTRY_H

// Internal to the library: the protocol types' names and the protocols registered with
// ProtocolFactory::registerProtocol(). Use ProtocolFactory and protocolTypeName() instead.

#include "BBRProtocolFactory.h"
#include <string>
#include <vector>

namespace bb {
namespace rmt {

//! Name of one of the library's own protocol types (also those this target can't build), else nullptr.
const char* builtInProtocolName(ProtocolType type);
//! The library's own protocol types.
extern const ProtocolType BUILT_IN_PROTOCOL_TYPES[8];

//! A protocol registered from outside the library.
struct ProtocolEntry {
    ProtocolType type;
    std::string name;
    ProtocolFactory::CreateFunction create;
    ProtocolFactory::DescribeStoredFunction describeStored;   // may be empty: nothing stored to describe
};
std::vector<ProtocolEntry>& protocolRegistry();
ProtocolEntry* findRegisteredProtocol(ProtocolType type);

}; // rmt
}; // bb

#endif // BBRPROTOCOLREGISTRY_H
