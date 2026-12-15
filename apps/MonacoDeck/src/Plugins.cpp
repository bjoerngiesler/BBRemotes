#include "Plugins.h"
#include "Link.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
static void* openLibrary(const std::filesystem::path& p, std::string& err) {
    HMODULE h = LoadLibraryW(p.wstring().c_str());
    if(h == nullptr) err = "can't load it (error " + std::to_string(GetLastError()) + ")";
    return (void*)h;
}
static void* librarySymbol(void* h, const char* name) { return (void*)GetProcAddress(HMODULE(h), name); }
static const char* LIB_EXT = ".dll";
#else
#include <dlfcn.h>
static void* openLibrary(const std::filesystem::path& p, std::string& err) {
    void* h = dlopen(p.c_str(), RTLD_NOW | RTLD_LOCAL);
    if(h == nullptr) { const char* e = dlerror(); err = e != nullptr ? e : "can't load it"; }
    return h;
}
static void* librarySymbol(void* h, const char* name) { return dlsym(h, name); }
#if defined(__APPLE__)
static const char* LIB_EXT = ".dylib";
#else
static const char* LIB_EXT = ".so";
#endif
#endif

namespace fs = std::filesystem;

namespace plugins {

static std::vector<Plugin> plugins_;
static std::vector<Transport> transports_;
static std::vector<bbdeck_plugin_shutdown_fn> shutdowns_;
static std::string userFolder_;

// key = value lines, as Deck's own files
static DeckSettings readSettings(const std::string& file) {
    DeckSettings s;
    std::ifstream in(file);
    std::string line;
    while(std::getline(in, line)) {
        size_t eq = line.find('=');
        if(line.empty() || line[0] == '#' || eq == std::string::npos) continue;
        auto trim = [](std::string v) { v.erase(0, v.find_first_not_of(" \t\r")); v.erase(v.find_last_not_of(" \t\r") + 1); return v; };
        s[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return s;
}

class Host final: public DeckHost {
public:
    Host(size_t index, const std::string& settingsDir, const std::string& version): index_(index), settingsDir_(settingsDir), version_(version) {}
    Plugin& plugin() { return plugins_[index_]; }
    void log(const std::string& line) override {
        printf("[plugin %s] %s\n", plugin().id.c_str(), line.c_str());
    }
    bool addTransport(const DeckTransport& t) override {
        std::string prefix = plugin().id + "/";
        std::string why = t.id.compare(0, prefix.size(), prefix) != 0 || t.id.size() == prefix.size() ? "its id must start with \"" + prefix + "\""
                        : findTransport(t.id) != nullptr ? "the id is taken"
                        : !bb::rmt::ProtocolFactory::isProtocolTypeRegistered(t.type) ? "its protocol type isn't registered"
                        : t.name.empty() ? "it has no name" : "";
        if(!why.empty()) { log("transport " + t.id + " refused: " + why); return false; }
        transports_.push_back({t, plugin().id});
        plugin().transports.push_back(t.id);
        return true;
    }
    DeckSettings pluginSettings() override {
        return settingsDir_.empty() ? DeckSettings() : readSettings(settingsFile());
    }
    bool savePluginSettings(const DeckSettings& settings) override {
        if(settingsDir_.empty()) return false;
        std::error_code ec;
        fs::create_directories(settingsDir_, ec);
        std::ofstream out(settingsFile() + ".new");
        for(auto& kv: settings) out << kv.first << " = " << kv.second << "\n";
        out.close();
        if(!out) return false;
        fs::rename(settingsFile() + ".new", settingsFile(), ec);
        return !ec;
    }
    std::vector<std::string> serialPorts() override { return Link::serialPorts(); }
    std::string deckVersion() override { return version_; }
private:
    std::string settingsFile() { return (fs::path(settingsDir_) / (plugin().id + ".txt")).string(); }
    size_t index_;
    std::string settingsDir_, version_;
};
static std::vector<std::unique_ptr<Host>> hosts_;

static void loadOne(const fs::path& file, const std::string& settingsDir, const std::string& version) {
    Plugin p;
    p.file = file.string();
    p.id = file.stem().string();
    if(p.id.compare(0, 3, "lib") == 0 && p.id.size() > 3) p.id = p.id.substr(3);
    for(auto& other: plugins_) if(other.id == p.id) {
        p.error = "another plugin of this name was loaded first (" + other.file + ")";
        plugins_.push_back(p);
        return;
    }
    void* h = openLibrary(file, p.error);
    auto refuse = [&](const std::string& why) { p.error = why; plugins_.push_back(p); printf("Plugin %s refused: %s\n", p.file.c_str(), why.c_str()); };
    if(h == nullptr) return refuse(p.error);
    auto abiFn = (bbdeck_plugin_abi_fn)librarySymbol(h, "bbdeck_plugin_abi");
    auto apiFn = (bbdeck_plugin_api_fn)librarySymbol(h, "bbdeck_plugin_api");
    auto init = (bbdeck_plugin_init_fn)librarySymbol(h, "bbdeck_plugin_init");
    auto shutdown = (bbdeck_plugin_shutdown_fn)librarySymbol(h, "bbdeck_plugin_shutdown");
    if(abiFn == nullptr || apiFn == nullptr || init == nullptr) return refuse("not a Monaco Deck plugin (BBDECK_PLUGIN_ABI or bbdeck_plugin_init missing)");
    // the plugin's build against ours, before anything else in it runs
    if(apiFn() != BBDECK_PLUGIN_API) return refuse("built for plugin interface " + std::to_string(apiFn()) + ", Deck has " + std::to_string(BBDECK_PLUGIN_API));
    const std::string hostAbi = bbr_abi();
    if(hostAbi != abiFn()) {
        // short for the list (the version, if that's it); both in full in the log
        const std::string mine = abiFn();
        auto version = [](const std::string& abi) { return abi.substr(0, abi.find(';')); };
        printf("Plugin %s: built against %s; Deck has %s\n", p.file.c_str(), mine.c_str(), hostAbi.c_str());
        return refuse(version(mine) != version(hostAbi) ? "built for " + version(mine) + ", Deck has " + version(hostAbi)
                                                       : "built against another BBRemotes build or compiler (details in the log)");
    }
    plugins_.push_back(p);
    const size_t index = plugins_.size() - 1;
    hosts_.push_back(std::make_unique<Host>(index, settingsDir, version));
    const char* name = nullptr;
    const char* error = nullptr;
    bool ok = init(hosts_.back().get(), hostAbi.c_str(), BBDECK_PLUGIN_API, &name, &error);
    Plugin& q = plugins_[index];
    q.name = name != nullptr ? name : q.id;
    if(!ok) {
        q.error = error != nullptr ? error : "its init failed";
        // what it registered stays (Deck never unloads); its transports aren't offered
        transports_.erase(std::remove_if(transports_.begin(), transports_.end(), [&](const Transport& t) { return t.plugin == q.id; }), transports_.end());
        q.transports.clear();
        printf("Plugin %s refused: %s\n", q.file.c_str(), q.error.c_str());
        return;
    }
    q.loaded = true;
    if(shutdown != nullptr) shutdowns_.push_back(shutdown);
    printf("Plugin %s (%s) loaded%s\n", q.name.c_str(), q.file.c_str(), q.transports.empty() ? "" : (", transports: " + [&] {
        std::string s; for(auto& t: q.transports) s += (s.empty() ? "" : ", ") + t; return s; }()).c_str());
}

void loadAll(const std::vector<std::string>& folders, const std::string& settingsDir, const std::string& deckVersion) {
    userFolder_ = settingsDir;
    for(const std::string& folder: folders) {
        std::error_code ec;
        std::vector<fs::path> files;
        for(auto& e: fs::directory_iterator(folder, ec)) if(e.path().extension() == LIB_EXT) files.push_back(e.path());
        std::sort(files.begin(), files.end());   // the same order every start
        for(auto& f: files) loadOne(f, settingsDir, deckVersion);
    }
}

void shutdownAll() {
    for(auto it = shutdowns_.rbegin(); it != shutdowns_.rend(); ++it) (*it)();
    shutdowns_.clear();
}

const std::vector<Plugin>& list() { return plugins_; }
std::string userFolder() { return userFolder_; }
const std::vector<Transport>& transports() { return transports_; }
const Transport* findTransport(const std::string& id) {
    for(auto& t: transports_) if(t.t.id == id) return &t;
    return nullptr;
}

std::string appFolder() {
    const char* b = SDL_GetBasePath();
    if(b == nullptr) return "plugins";
    fs::path base(b);
    // in a macOS bundle the base path is Contents/Resources: plugins go in Contents/PlugIns (signed with the app)
    fs::path parent = base.parent_path();   // (base ends with a separator)
    if(parent.filename() == "Resources" && parent.parent_path().filename() == "Contents") return (parent.parent_path() / "PlugIns").string();
    return (base / "plugins").string();
}

} // namespace plugins
