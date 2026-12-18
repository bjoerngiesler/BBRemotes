// Test plugin that says it was built against another BBRemotes: Deck must refuse it without calling its init.
#include <MonacoDeckPlugin.h>
#include <cstdlib>

extern "C" BBDECK_EXPORT const char* bbdeck_plugin_abi() {
    static const std::string a = bb::rmt::abiDescription() + " (another build)";
    return a.c_str();
}
extern "C" BBDECK_EXPORT int bbdeck_plugin_api() { return BBDECK_PLUGIN_API; }

extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost*, const char*, int, const char**, const char**) {
    abort();   // never called
}
extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {}
