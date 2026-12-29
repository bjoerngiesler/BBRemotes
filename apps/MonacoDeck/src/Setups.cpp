#include "Setups.h"
#include "Plugins.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

const char* const Setups::SAT_RADIOS[5] = {"", "espnow", "xbee", "ble", "udp"};
const char* const Setups::SAT_RADIO_NAMES[5] = {"SatBridge board (radio as flashed)", "Monaco remote with ESP-NOW",
                                                "Monaco remote with XBee", "Monaco remote with Bluetooth LE",
                                                "Monaco remote with UDP"};

static int satRadioIndex(const std::string& r) {
    for(int i = 0; i < 5; i++) if(r == Setups::SAT_RADIOS[i]) return i;
    return 0;
}

bool Setups::pluginMissing(const DroidSetup& s) {
    return s.transport == DroidSetup::PLUGIN && plugins::findTransport(s.plugin) == nullptr;
}

std::string Setups::transportName(const DroidSetup& s) {
    if(s.transport == DroidSetup::PLUGIN) {
        const plugins::Transport* t = plugins::findTransport(s.plugin);
        return t != nullptr ? t->t.name : s.plugin + " (plugin missing)";
    }
    switch(s.transport) {
    case DroidSetup::SATELLITE: return std::string("Satellite, ") + SAT_RADIO_NAMES[satRadioIndex(s.satRadio)];
    case DroidSetup::BLUETOOTH: return "Bluetooth";
    case DroidSetup::DROIDDEPOT: return "Droid Depot (Bluetooth)";
    case DroidSetup::SPHERO: return "Sphero (Bluetooth)";
    default: return "Wi-Fi";
    }
}

std::string Setups::transportBadge(const DroidSetup& s) {
    static const char* sat[5] = {"Sat", "Sat ESP-NOW", "Sat XBee", "Sat BLE", "Sat UDP"};
    if(s.transport == DroidSetup::PLUGIN) {
        const plugins::Transport* t = plugins::findTransport(s.plugin);
        return t == nullptr ? "Missing" : !t->t.badge.empty() ? t->t.badge : t->t.name;
    }
    switch(s.transport) {
    case DroidSetup::SATELLITE: return sat[satRadioIndex(s.satRadio)];
    case DroidSetup::BLUETOOTH: return "BLE";
    case DroidSetup::DROIDDEPOT: return "Droid Depot";
    case DroidSetup::SPHERO: return "Sphero";
    default: return "Wi-Fi";
    }
}

static const char* transportKey(int t) {
    switch(t) {
    case DroidSetup::SATELLITE: return "sat";
    case DroidSetup::BLUETOOTH: return "ble";
    case DroidSetup::DROIDDEPOT: return "droiddepot";
    case DroidSetup::SPHERO: return "sphero";
    case DroidSetup::PLUGIN: return "plugin";
    default: return "udp";
    }
}

static int transportFromKey(const std::string& v) {
    return v == "sat" ? DroidSetup::SATELLITE : v == "ble" ? DroidSetup::BLUETOOTH : v == "droiddepot" ? DroidSetup::DROIDDEPOT :
           v == "sphero" ? DroidSetup::SPHERO : v == "plugin" ? DroidSetup::PLUGIN : DroidSetup::NETWORK;
}

std::vector<DroidSetup> Setups::load(const std::string& dir) {
    std::vector<DroidSetup> out;
    std::error_code ec;
    for(auto& e: fs::directory_iterator(dir, ec)) {
        if(e.path().extension() != ".txt") continue;
        DroidSetup s;
        s.id = e.path().stem().string();
        std::ifstream f(e.path());
        std::string line;
        bool sawModel = false;
        while(std::getline(f, line)) {
            size_t eq = line.find('=');
            if(eq == std::string::npos) continue;
            std::string k = line.substr(0, eq), v = line.substr(eq + 1);
            if(k == "name") s.name = v;
            else if(k == "transport") s.transport = transportFromKey(v);
            else if(k == "satDevice") s.satDevice = v;
            else if(k == "satRadio") s.satRadio = v;
            else if(k == "satChannel") s.satChannel = atoi(v.c_str());
            else if(k == "pluginTransport") s.plugin = v;
            else if(k.compare(0, 7, "plugin.") == 0 && k.size() > 7) s.pluginSettings[k.substr(7)] = v;
            else if(k == "pairingKey") s.pairingKey = v;
            else if(k == "pinnedAction") s.pinnedActions.push_back(v);
            else if(k.size() == 13 && k.compare(0, 12, "paddleAction") == 0 && k[12] >= '1' && k[12] <= '4') s.paddleAction[k[12] - '1'] = v;
            else if(k == "model") { s.model = v; sawModel = true; }
            else if(k == "modelZUp") s.modelZUp = v == "1";
            else if(k == "modelTurns") s.modelTurns = atoi(v.c_str()) & 3;
            else if(k == "camera") s.camera = v == "1";
            else if(k == "cameraUrl") s.cameraUrl = v;
            else if(k == "skin") s.skin = v;
            else if(k == "droidModel") s.droidModel = v;
            else if(k == "droidVariant") s.droidVariant = v;
            else if(k == "droidName") s.droidName = v;
            else if(k == "droidType") s.droidType = atoi(v.c_str());
        }
        s.modelInherited = !sawModel;
        if(s.name.empty()) s.name = s.id;
        out.push_back(s);
    }
    std::sort(out.begin(), out.end(), [](const DroidSetup& a, const DroidSetup& b) { return a.name < b.name; });
    return out;
}

bool Setups::save(const std::string& dir, const DroidSetup& s) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::ofstream f(fs::path(dir) / (s.id + ".txt"));
    f << "name=" << s.name << "\ntransport=" << transportKey(s.transport) << "\nsatDevice=" << s.satDevice
      << "\nsatRadio=" << s.satRadio << "\nsatChannel=" << s.satChannel << "\n";
    if(s.transport == DroidSetup::PLUGIN) {
        f << "pluginTransport=" << s.plugin << "\n";
        for(auto& kv: s.pluginSettings) f << "plugin." << kv.first << "=" << kv.second << "\n";
    }
    if(!s.pairingKey.empty()) f << "pairingKey=" << s.pairingKey << "\n";
    for(auto& a: s.pinnedActions) f << "pinnedAction=" << a << "\n";
    for(int k = 0; k < 4; k++) if(!s.paddleAction[k].empty()) f << "paddleAction" << (k + 1) << "=" << s.paddleAction[k] << "\n";
    f << "model=" << s.model << "\nmodelZUp=" << (s.modelZUp ? 1 : 0) << "\nmodelTurns=" << s.modelTurns << "\n";
    f << "camera=" << (s.camera ? 1 : 0) << "\ncameraUrl=" << s.cameraUrl << "\n";
    if(!s.skin.empty()) f << "skin=" << s.skin << "\n";
    if(s.droidType >= 0) f << "droidModel=" << s.droidModel << "\ndroidVariant=" << s.droidVariant << "\ndroidType=" << s.droidType << "\n";
    if(!s.droidName.empty()) f << "droidName=" << s.droidName << "\n";
    return bool(f);
}

std::string Setups::pairingFile(const std::string& dir, const std::string& id) { return (fs::path(dir) / (id + ".bin")).string(); }

void Setups::remove(const std::string& dir, const std::string& id) {
    std::error_code ec;
    fs::remove(fs::path(dir) / (id + ".txt"), ec);
    fs::remove(pairingFile(dir, id), ec);
    fs::remove(fs::path(dir) / (id + "-loopback.bin"), ec);
}

bool Setups::copyPairing(const std::string& dir, const std::string& fromId, const std::string& toId) {
    std::error_code ec;
    return fs::copy_file(pairingFile(dir, fromId), pairingFile(dir, toId), fs::copy_options::overwrite_existing, ec);
}

std::string Setups::newId(const std::string& dir) {
    std::error_code ec;
    for(int n = 1;; n++) {
        std::string id = "setup" + std::to_string(n);
        if(!fs::exists(fs::path(dir) / (id + ".txt"), ec) && !fs::exists(pairingFile(dir, id), ec)) return id;
    }
}

std::string Setups::uniqueName(const std::vector<DroidSetup>& setups, const std::string& base, const std::string& exceptId) {
    auto taken = [&](const std::string& n) {
        for(auto& s: setups) if(s.id != exceptId && s.name == n) return true;
        return false;
    };
    std::string b = base.empty() ? "Droid" : base;
    if(!taken(b)) return b;
    for(int n = 2;; n++) if(!taken(b + "-" + std::to_string(n))) return b + "-" + std::to_string(n);
}

std::string Setups::migrate(const std::string& prefDir, const std::string& dir, const DroidSetup& legacy, bool haveLegacy) {
    static const struct { const char* file; int transport; } OLD[] = {
        {"pairing-udp.bin", DroidSetup::NETWORK}, {"pairing-sat.bin", DroidSetup::SATELLITE},
        {"pairing-ble.bin", DroidSetup::BLUETOOTH}, {"pairing-droiddepot.bin", DroidSetup::DROIDDEPOT},
        {"pairing-sphero.bin", DroidSetup::SPHERO},
    };
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::vector<DroidSetup> made;
    std::string current;
    for(auto& o: OLD) {
        fs::path old = fs::path(prefDir) / o.file;
        bool isLegacy = haveLegacy && legacy.transport == o.transport;
        if(!fs::exists(old, ec) && !isLegacy) continue;
        DroidSetup s = isLegacy ? legacy : DroidSetup();
        s.transport = o.transport;
        s.id = newId(dir);
        s.name = transportName(s);
        if(s.transport == DroidSetup::SATELLITE) s.name = "Satellite";
        save(dir, s);
        if(fs::exists(old, ec)) fs::rename(old, pairingFile(dir, s.id), ec);
        if(isLegacy) current = s.id;
        printf("Setup \"%s\" made from the old %s settings\n", s.name.c_str(), transportKey(s.transport));
    }
    fs::remove(fs::path(prefDir) / "pairing-loopback.bin", ec);
    return current;
}
