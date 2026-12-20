#if !defined(MONACODECKPLUGIN_H)
#define MONACODECKPLUGIN_H

// Monaco Deck plugins: shared libraries (.dylib, .so, .dll) Deck loads at startup. A plugin registers protocols with
// the BBRemotes ProtocolFactory and tells Deck how to set them up (a "transport"). How to build one, the rules and
// the safety part: doc/plugins.md. A minimal plugin:
//
//     #include <MonacoDeckPlugin.h>
//     BBDECK_PLUGIN_ABI
//
//     extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api,
//                                                      const char** name, const char** error) {
//         *name = "Hello";
//         host->log("hello from a plugin");
//         return true;
//     }
//     extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown() {}
//
// The plugin runs inside Deck's process and links the BBRemotes shared library Deck comes with (libbbremotes.dylib,
// libbbremotes.so, bbremotes.dll), so its protocols land in the same ProtocolFactory as Deck's own.

#include <LibBBRemotes.h>
#include <BBRAbi.h>
#include <functional>
#include <map>
#include <string>
#include <vector>

#if defined(_WIN32)
#define BBDECK_EXPORT __declspec(dllexport)
#else
#define BBDECK_EXPORT __attribute__((visibility("default")))
#endif

//! The version of this interface. Deck refuses plugins built for another one.
#define BBDECK_PLUGIN_API 1

//! One setting a transport needs, e.g. the serial port of a dongle. Deck draws it (gamepad and touch work, it looks
//! like the rest of Deck) and stores it with the droid's setup as plugin.<key>.
struct DeckSettingField {
    enum Kind { SERIAL_PORT, CHOICE, INTEGER, TEXT, CHECKBOX };
    Kind kind = TEXT;
    std::string key;                   // letters, digits, '_'
    std::string label, help;           // help: short, one line
    std::vector<std::pair<std::string, std::string>> choices;   // CHOICE: (key, label)
    int min = 0, max = 0;              // INTEGER
    std::string defaultValue;          // CHECKBOX: "0" or "1"
};
typedef std::map<std::string, std::string> DeckSettings;

//! A transport a plugin adds: one kind of droid setup, made with one protocol type.
struct DeckTransport {
    std::string id;                    // stable, stored in setups: "<plugin file name>/<transport>", e.g. "lora/sx1262"
    std::string name;                  // "LoRa dongle (SX1262)"
    std::string badge;                 // short, for lists: "LoRa"
    bb::rmt::ProtocolType type = bb::rmt::INVALID_PROTOCOL;   // registered with ProtocolFactory::registerProtocol() before
    std::vector<DeckSettingField> fields;
    //! On the link thread, after the protocol is created and before its init(): apply the setup's settings (open the
    //! serial port, set the frequency, ...). false: the link fails with `error`. May be empty.
    std::function<bool(bb::rmt::Protocol* proto, const DeckSettings& settings, std::string& error)> configure;
    bool experimental = true;          // shown as such in Deck
};

//! What Deck offers a plugin. One per plugin; valid until bbdeck_plugin_shutdown() returns. UI thread only.
class DeckHost {
public:
    //! A line in Deck's log, prefixed with the plugin's name.
    virtual void log(const std::string& line) = 0;
    //! Adds a transport. Refused (false, and logged) if the id is taken or doesn't start with "<plugin file name>/",
    //! or the protocol type isn't registered.
    virtual bool addTransport(const DeckTransport& transport) = 0;
    //! The plugin's own settings (not a droid's), kept by Deck in <settings>/plugins/<plugin file name>.txt.
    virtual DeckSettings pluginSettings() = 0;
    virtual bool savePluginSettings(const DeckSettings& settings) = 0;
    //! The serial ports Deck sees, as in its own lists.
    virtual std::vector<std::string> serialPorts() = 0;
    //! Deck's version, e.g. "v1.2.0".
    virtual std::string deckVersion() = 0;
protected:
    ~DeckHost() = default;
};

//! Put this in exactly one source file of the plugin: it exports what the plugin was built against, and Deck checks
//! that before calling anything else (a plugin built against another BBRemotes, compiler or runtime would crash).
#define BBDECK_PLUGIN_ABI \
    extern "C" BBDECK_EXPORT const char* bbdeck_plugin_abi() { static const std::string a = bb::rmt::abiDescription(); return a.c_str(); } \
    extern "C" BBDECK_EXPORT int bbdeck_plugin_api() { return BBDECK_PLUGIN_API; }

//! The plugin defines these two; they are declared here, so a definition with other parameters doesn't compile
//! (Deck finds them by name only and couldn't tell). BBDECK_PLUGIN_ABI defines the other two, bbdeck_plugin_abi()
//! and bbdeck_plugin_api().
//!
//! bbdeck_plugin_init (required): on the UI thread at Deck's start, after the ABI check. hostAbi and api are Deck's
//! (already checked; for messages). Register protocols with ProtocolFactory, then transports with
//! host->addTransport(). Set *name to the plugin's display name (a static string). false: refused, *error says why
//! (a static string); Deck lists the plugin as refused and calls nothing else in it.
//!
//! bbdeck_plugin_shutdown (optional): at Deck's exit, after the link has stopped. Deck never unloads a plugin while
//! it runs.
extern "C" BBDECK_EXPORT bool bbdeck_plugin_init(DeckHost* host, const char* hostAbi, int api, const char** name, const char** error);
extern "C" BBDECK_EXPORT void bbdeck_plugin_shutdown();

//! For Deck: the four entry points' types, to call them through the addresses it looks up
extern "C" {
typedef bool (*bbdeck_plugin_init_fn)(DeckHost* host, const char* hostAbi, int api, const char** name, const char** error);
typedef void (*bbdeck_plugin_shutdown_fn)();
typedef const char* (*bbdeck_plugin_abi_fn)();
typedef int (*bbdeck_plugin_api_fn)();
}

#endif // MONACODECKPLUGIN_H
