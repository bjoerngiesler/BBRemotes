#if !defined(PLUGINS_H)
#define PLUGINS_H

// Monaco Deck plugins (doc/plugins.md, plugin/MonacoDeckPlugin.h): found and loaded at startup, before the link
// starts, from the app's own plugins folder and from <settings>/plugins. Never unloaded while Deck runs.

#include "MonacoDeckPlugin.h"
#include <string>
#include <vector>

namespace plugins {

struct Plugin {
    std::string file;        // full path
    std::string id;          // the file name without "lib" and extension: settings file, transport ids
    std::string name;        // what the plugin calls itself (empty if refused before init)
    bool loaded = false;
    std::string error;       // refused: why
    std::vector<std::string> transports;   // ids of the transports it added
};

struct Transport {
    DeckTransport t;
    std::string plugin;      // the plugin's id
};

//! Loads every plugin in these folders (missing folders are skipped). settingsDir: where plugins/<id>.txt live
//! (empty: no plugin settings). Once, at startup.
void loadAll(const std::vector<std::string>& folders, const std::string& settingsDir, const std::string& deckVersion);
//! At exit, after the link has stopped.
void shutdownAll();

const std::vector<Plugin>& list();
const std::vector<Transport>& transports();
const Transport* findTransport(const std::string& id);

//! Your plugins folder (<settings>/plugins; also holds the plugins' settings). Empty before loadAll().
std::string userFolder();
//! The app's own plugins folder (Contents/PlugIns in the macOS bundle, else "plugins" next to the program).
std::string appFolder();

} // namespace plugins

#endif
