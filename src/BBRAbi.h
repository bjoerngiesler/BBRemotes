#if !defined(BBRABI_H)
#define BBRABI_H

#include "BBRConfig.h"

// PC builds only: what a Monaco Deck plugin and the BBRemotes shared library it runs against must agree on
// (apps/MonacoDeck/doc/plugins.md). A plugin subclasses library classes, so it depends on their memory layout,
// not only on function names: same library version, same compiler family and C++ runtime, same struct sizes.
#if defined(BBR_HOST)

#include "BBRProtocol.h"
#include "BBRTransmitter.h"
#include "BBRReceiver.h"
#include "MCS/BBRMProtocol.h"
#include "MCS/BBRMTransmitter.h"
#include "MCS/UDP/BBRMUDPProtocol.h"
#include <string>

namespace bb {
namespace rmt {

/**
 * The ABI as the code including this header sees it, e.g.
 * "bbremotes 1.2.0; clang libc++ 64; P=312 MP=1840 T=96 MT=1200 UDP=2010 S=24".
 * Inline on purpose: compiled into each side, so the library's `bbr_abi()` and a plugin's own copy can differ
 * exactly when they were built differently. Compiler and runtime by family: within one, the C++ ABI is stable
 * (libstdc++ keeps backward compatibility; plugins and Deck share one runtime at run time).
 */
inline std::string abiDescription() {
    std::string s = "bbremotes " + std::to_string(BBR_VERSION_MAJOR) + "." + std::to_string(BBR_VERSION_MINOR) + "." +
                    std::to_string(BBR_VERSION_PATCH);
#if defined(BBR_VERSION_PRERELEASE)
    s += std::string("-") + BBR_VERSION_PRERELEASE;
#endif
#if defined(__clang__)
    s += "; clang";
#elif defined(__GNUC__)
    s += "; gcc";
#elif defined(_MSC_VER)
    s += "; msvc";
#else
    s += "; other";
#endif
#if defined(_LIBCPP_VERSION)
    s += " libc++";
#elif defined(__GLIBCXX__)
    s += " libstdc++";
#if defined(_GLIBCXX_USE_CXX11_ABI) && _GLIBCXX_USE_CXX11_ABI
    s += "11";
#endif
#endif
#if defined(_UCRT)
    s += " ucrt";
#elif defined(__MINGW32__)
    s += " msvcrt";
#endif
    s += " " + std::to_string(sizeof(void*) * 8);
    s += "; P=" + std::to_string(sizeof(Protocol)) + " MP=" + std::to_string(sizeof(MProtocol)) +
         " T=" + std::to_string(sizeof(Transmitter)) + " MT=" + std::to_string(sizeof(MTransmitter)) +
         " R=" + std::to_string(sizeof(Receiver)) +
#if BBR_HAS_UDP
         " UDP=" + std::to_string(sizeof(MUDPProtocol)) +
#endif
         " S=" + std::to_string(sizeof(std::string));
    return s;
}

}; // namespace rmt
}; // namespace bb

//! The library's ABI (abiDescription() as the library was built). Exported with C linkage: a plugin can look
//! at it before anything else of the library.
extern "C" const char* bbr_abi();

#endif // BBR_HOST
#endif // BBRABI_H
