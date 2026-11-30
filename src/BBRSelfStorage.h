#if !defined(BBRSELFSTORAGE_H)
#define BBRSELFSTORAGE_H

/**
 * @file BBRSelfStorage.h
 * Ready-made storage for Protocol::setStorageFunctions(), so a node keeps its pairing, its receiver mixes and
 * its protocol settings across restarts. Call one of these, then Protocol::restore():
 *
 *     protocol.init("MyDroid");
 *     rx = protocol.createReceiver();
 *     // ... addInput(), default setMix() ...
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
//! Stores the state in the ESP32's NVS (Preferences namespace "bbremotes") under the given key (max. 15 chars).
void useNVSStorage(Protocol& protocol, const char* key = "self");
#endif

#if defined(BBR_HOST)
//! Stores the state in a file.
void useFileStorage(Protocol& protocol, const std::string& path);
#endif

}; // rmt
}; // bb

#endif // BBRSELFSTORAGE_H
