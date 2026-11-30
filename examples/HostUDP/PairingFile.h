// Keeps a protocol's pairing in a file, so a host receiver still knows its transmitters after a restart.
// (Receivers only accept control and configuration from paired nodes.) The file holds the protocol's
// StorageBlock; it is checked by its CRC and ignored if it is broken or from another protocol type.
#pragma once

#include <LibBBRemotes.h>
#include <cstdio>
#include <memory>
#include <string>

inline bool savePairing(bb::rmt::Protocol& protocol, const std::string& file) {
    std::unique_ptr<bb::rmt::StorageBlock> block(new bb::rmt::StorageBlock());
    if(!protocol.serialize(*block)) return false;
    block->seal();
    FILE* f = fopen(file.c_str(), "wb");
    if(f == nullptr) return false;
    bool ok = fwrite(block.get(), sizeof(*block), 1, f) == 1;
    fclose(f);
    return ok;
}

inline bool loadPairing(bb::rmt::Protocol& protocol, const std::string& file) {
    FILE* f = fopen(file.c_str(), "rb");
    if(f == nullptr) return false;
    std::unique_ptr<bb::rmt::StorageBlock> block(new bb::rmt::StorageBlock());
    bool ok = fread(block.get(), sizeof(*block), 1, f) == 1;
    fclose(f);
    if(!ok || !block->isValid() || !protocol.deserialize(*block)) return false;
    for(auto& n: protocol.pairedNodes())
        Serial.printf("Still paired with \"%s\" at %s (from %s)\n", std::string(n.name).c_str(), n.addr.toString().c_str(), file.c_str());
    return true;
}
