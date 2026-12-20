#if !defined(BBRSELFSTORAGE_H)
#define BBRSELFSTORAGE_H

/**
 * @file BBRSelfStorage.h
 * Ready-made storage for Protocol::setStorageFunctions(), so a node keeps its pairing, its receiver mixes and
 * its protocol settings across restarts. Call one of these, then Protocol::restore():
 *
 *     protocol.init("MyDroid");
 *     rx = protocol.createReceiver();
 *     // ... addInput(), default setMix(), parameters().group("Drive").add(...) ...
 *     bb::rmt::useNVSStorage(protocol);
 *     protocol.restore();
 *
 * Boards without these (e.g. the SAMD-based MKR WiFi 1010) pass their own functions, e.g. on top of LibBB's
 * ConfigStorage. Note that uploading firmware to an MKR erases its flash, and with it the stored state.
 */

#include "BBRConfig.h"
#include "BBRProtocol.h"
#include <string>

namespace bb {
namespace rmt {

#if defined(ESP32)
//! Stores the state in the ESP32's NVS (Preferences namespace "bbremotes") under the given key (max. 15 chars), and
//! the protocol's parameters() in the namespace "bbrparams", unless they already have storage functions.
void useNVSStorage(Protocol& protocol, const char* key = "self");
/**
 * Only for parameters stored apart from a protocol, or in another namespace (then call it first). Stores a
 * registry's values in the ESP32's NVS, one entry per group, in the given Preferences namespace (max. 15 chars). Then register the parameters and call `registry.load()`. The registry saves when a
 * remote asks it to (SAVE_PARAMS), or when the app calls `save()`:
 *
 *     bb::rmt::useNVSStorage(bb::rmt::ParameterRegistry::global());
 *     // ... group("Drive").add("maxSpeed", maxSpeed).range(0, 90) ...
 *     bb::rmt::ParameterRegistry::global().load();
 */
void useNVSStorage(ParameterRegistry& registry, const char* nameSpace = "bbrparams");
#endif

#if defined(BBR_HOST)
//! Stores the state in a file.
void useFileStorage(Protocol& protocol, const std::string& path);
#endif

}; // rmt
}; // bb

#endif // BBRSELFSTORAGE_H
