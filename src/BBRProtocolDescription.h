#if !defined(BBRPROTOCOLDESCRIPTION_H)
#define BBRPROTOCOLDESCRIPTION_H

#include <string>
#include <vector>
#include <utility>

#include "BBRTypes.h"

namespace bb {
namespace rmt {

/**
 * Plain description of a protocol, for showing it on a console or in a UI without caring where it came from:
 * - from a live protocol: `Protocol::describe()`,
 * - from storage, without creating or initializing a protocol: `ProtocolFactory::describeStoredProtocol()`.
 *
 * For the same protocol, both fill the shared fields identically. Fields marked "live only" stay empty for
 * stored protocols.
 */
struct ProtocolDescription {
    std::string storageName, nodeName;
    ProtocolType type = INVALID_PROTOCOL;
    bool isLive = false;                            //!< false: read from storage, never initialized

    std::vector<NodeDescription> pairedNodes;
    std::vector<NodeInputMixMapping> mappings;      //!< node address + input + mix, in storage order

    //! Protocol-specific settings, human readable, e.g. {"Packet source", "left remote"}, {"Primary", "yes"}.
    //! Key/value strings, so a UI can show any protocol type without knowing about it. Live descriptions may
    //! have more entries than stored ones (e.g. a UDP protocol's current address).
    std::vector<std::pair<std::string, std::string>> details;

    // Live only:
    std::vector<NodeDescription> discoveredNodes;
    bool hasTransmitter = false, hasReceiver = false, hasConfigurator = false;
};

//! Formats a description as printable, multi-line text ("\n" line ends), e.g. for a console stream.
std::string protocolDescriptionToString(const ProtocolDescription& desc);
//! Prints protocolDescriptionToString() to the console (Serial). Protocol::printInfo() uses it.
void printProtocolDescription(const ProtocolDescription& desc);

}; // rmt
}; // bb

#endif // BBRPROTOCOLDESCRIPTION_H
