#include "BBRSelfStorage.h"

#if defined(ESP32)
#include <Preferences.h>
#endif
#if defined(BBR_HOST)
#include <cstdio>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX   // (MinGW's C++ library defines it too)
#endif
#include <windows.h>
#endif
#endif

using namespace bb;
using namespace bb::rmt;

#if defined(ESP32)
static const char* NVS_PARAMS = "bbrparams";

// Keyed items in a Preferences namespace, for the parameter registry
static std::function<int(const std::string&, void*, size_t)> nvsRead(const std::string& ns) {
    return [ns](const std::string& key, void* data, size_t maxSize) {
        Preferences prefs;
        if(!prefs.begin(ns.c_str(), true)) return -1;   // nothing stored yet
        size_t len = prefs.getBytesLength(key.c_str());
        int n = (len == 0 || len > maxSize) ? -1 : int(prefs.getBytes(key.c_str(), data, len));
        prefs.end();
        return n;
    };
}

static std::function<bool(const std::string&, const void*, size_t)> nvsWrite(const std::string& ns) {
    return [ns](const std::string& key, const void* data, size_t size) {
        Preferences prefs;
        if(!prefs.begin(ns.c_str(), false)) return false;
        bool ok = prefs.putBytes(key.c_str(), data, size) == size;
        prefs.end();
        return ok;
    };
}

void bb::rmt::useNVSStorage(Protocol& protocol, const char* key) {
    std::string k = key;
    protocol.setStorageFunctions(
        [k](void* data, size_t size) {
            Preferences prefs;
            if(!prefs.begin("bbremotes", true)) return false; // fails if the namespace doesn't exist yet
            bool ok = prefs.getBytesLength(k.c_str()) == size && prefs.getBytes(k.c_str(), data, size) == size;
            prefs.end();
            return ok;
        },
        [k](const void* data, size_t size) {
            Preferences prefs;
            if(!prefs.begin("bbremotes", false)) return false;
            bool ok = prefs.putBytes(k.c_str(), data, size) == size;
            prefs.end();
            return ok;
        });
    // Without storage of its own, the parameter registry is stored and restored with the protocol
    if(!protocol.parameters().hasStorageFunctions())
        protocol.setParameterStorageFunctions(nvsRead(NVS_PARAMS), nvsWrite(NVS_PARAMS));
}

void bb::rmt::useNVSStorage(ParameterRegistry& registry, const char* nameSpace) {
    registry.setStorageFunctions(nvsRead(nameSpace), nvsWrite(nameSpace));
}
#endif

#if defined(BBR_HOST)
// Replaces `to` with `from` in one step. POSIX rename() does that; Windows' rename() fails if `to` exists.
static bool replaceFile(const std::string& from, const std::string& to) {
#if defined(_WIN32)
    return MoveFileExA(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
    return rename(from.c_str(), to.c_str()) == 0;
#endif
}

void bb::rmt::useFileStorage(Protocol& protocol, const std::string& path) {
    protocol.setStorageFunctions(
        [path](void* data, size_t size) {
            FILE* f = fopen(path.c_str(), "rb");
            if(f == nullptr) return false;
            bool ok = fread(data, size, 1, f) == 1 && fgetc(f) == EOF; // exactly `size` bytes
            fclose(f);
            return ok;
        },
        [path](const void* data, size_t size) {
            std::string tmp = path + ".tmp"; // write and rename: a crash never leaves half a file
            FILE* f = fopen(tmp.c_str(), "wb");
            if(f == nullptr) return false;
            bool ok = fwrite(data, size, 1, f) == 1;
            ok = (fclose(f) == 0) && ok;
            return ok && replaceFile(tmp, path);
        });
}
#endif
