#include "RemoteSubsys.h"
#include "Actions.h"
#include "UI/UI.h"
#include "BuilderID.h"
#include "Secrets.h"
#include <WiFi.h>
#include "nvs_flash.h"
#include "nvs.h"
#include <esp_wifi.h>
#include <esp_now.h>

extern bool isLeftRemote;

using namespace bb::rmt;

RemoteSubsys RemoteSubsys::inst;

const std::string RemoteSubsys::INTERREMOTE_PROTOCOL_NAME = "default";
// Type of the interremote protocol ("default"): XBee. Pairing needs the password, the traffic isn't encrypted (XBee
// encryption comes later). Not ESP-NOW for now: most builders' ESP32s have no external antenna, and the remotes'
// link was unreliable without one. A stored "default" of another type (ESP-NOW in 1.0.0) is replaced at boot; a
// droid paired on it is kept as a setup of its own.
// Override with -DINTERREMOTE_TYPE=\'E\' (ESP-NOW, encrypted) or \'U\' (UDP) in platformio.ini.
#if !defined(INTERREMOTE_TYPE)
#define INTERREMOTE_TYPE 'X'
#endif
// ESP-NOW TX power for the remotes' link while the droid link is XBee: the remotes are a meter apart, and less
// 2.4 GHz energy from the remote's own Wi-Fi radio leaves the XBee more room.
static const int INTERREMOTE_LOW_TX_DBM = 2;
static const ProtocolType INTERREMOTE_PROTOCOL_TYPE = ProtocolType(INTERREMOTE_TYPE);

// A failed attempt blocks for about a second (config request timeouts), so a right remote that is off isn't
// polled often: the retry normally comes with its COMEALIVE (LeftSubsys::nodeCameAlive), this is the fallback.
static const unsigned long RIGHT_SYNC_RETRY_MS = 5UL * 60 * 1000;

// "xbee", "espnow", "ble", "udp" or their letters; INVALID_PROTOCOL otherwise.
static ProtocolType satBridgeType(String w) {
    w.toLowerCase();
    if(w == "x" || w == "xbee") return MONACO_XBEE;
    if(w == "e" || w == "espnow") return MONACO_ESPNOW;
    if(w == "b" || w == "ble") return MONACO_BLE;
    if(w == "u" || w == "udp") return MONACO_UDP;
    return INVALID_PROTOCOL;
}


static const char* STORAGE_NAMESPACE = "rss";

static const char *HELP = 
"This subsystem encapsulates the BBRemote library.\n" \
"Commands:\n" \
"\tlist                                 List all stored protocols\n"\
"\tcreate <type>                        Shutdown current protocol (if not interremote) and create new of type <type> (X/E/B/U/S/D/d)\n"\
"\tload {current|inter} <name>          Shutdown current protocol and load the named one\n"\
"\tstore {current|inter} <name>         Store current protocol under the given name (written to flash)\n"\
"\terase {all|<name>}                   Erase storage under the given name (written to flash)\n"\
"\tdiscover {current|inter}             Run discovery on current\n"\
"\tinfo {current|inter}                 Print information on the given protocol (paired nodes, etc)\n"\
"\tpair {current|inter} {<name>|<addr>} [<password>]\n"\
"\t                                     Pair with a discovered node; with the droid's own password if given\n"\
"\tpassword [<password>]                Show whether a default password is set, or set it (only its key is kept)\n"
"\tprint_storage                        Print a description of storage contents\n"\
"\tcommit_storage                       Write storage to flash\n"\
"\tparams list [<group>]                List parameter groups and parameters (type, bounds, value)\n"\
"\tparams set <group> <name> <value>    Set a parameter (not saved until \"params save\")\n"\
"\tparams save                          Save all parameters to flash\n"\
"\tparams load                          Load all parameters from flash (unsaved changes are lost)\n"\
"\twifi                                 Show radio state (Wi-Fi mode, channel, power save, ESP-NOW peers)\n"\
"\twifi scan                            List visible Wi-Fi networks with signal strength\n"\
"\twifi ps {on|off}                     Wi-Fi modem sleep on or off (default) = parameter wifi.powerSave\n"\
"\twifi txpower <dBm>                   Maximum Wi-Fi/ESP-NOW TX power (2..20 dBm) = parameter wifi.txPower\n"\
"\tlinkstats                            Right remote link: packets received/missed since the last call\n"\
"\tspectrum {current|inter}             Measure how busy each radio channel is (interrupts the link briefly)\n"\
"\tsyncright                            Left remote: bring the right remote's settings in line now\n"\
"\tsatbridge {xbee|espnow|ble|udp} [<ch>]  Sat Bridge mode: radio <-> this USB port, until power cycle\n"\
"\ttestdrive {drive|turn} <speed> <s> [<n>]\n"\
"\t                                     Controller tuning: stick to +speed (max 0.4) for <s> (max 3) s, pause\n"\
"\t                                     2.5 s, -speed, pause; <n> times (max 5). Any stick or button input\n"\
"\t                                     ends it. \"testdrive stop\" ends it, \"testdrive\" shows it.\n"\
"\tincpos [reset|begin|end]             Incremental translation: position and last gesture, reset to 0, or a\n"\
"\t                                     gesture without the button (for tests)\n"\
"\tchannel {current|inter} [<ch>]       Show the channel, or move this node and all paired nodes to <ch>\n"\
"\tparams query {current|inter} {<name>|<addr>} [<group>]\n"\
"\t                                     Retrieve and list the parameters of a paired node over the network\n"\
"\tparams rset {current|inter} {<name>|<addr>} <group> <param> <value>\n"\
"\t                                     Set a parameter on a paired node (not saved there until rsave)\n"\
"\tparams rsave {current|inter} {<name>|<addr>}\n"\
"\t                                     Ask a paired node to save its parameters\n"\
"\ttelem channels                       List the droid's extended telemetry channels (current protocol)\n"\
"\ttelem dump <Hz> [<chan>|<group> ...]  Print the droid's telemetry as lines, until \"telem stop\": a header\n"\
"\t                                     $TH,<names...>, then per frame $TF,<remote ms>,<droid ms>,<frame>,\n"\
"\t                                     <complete>,<values...> (SI units; empty = packet lost). All channels\n"\
"\t                                     if none are given. On XBee keep it to 10-20 Hz.\n"\
"\ttelem stop                           Stop the telemetry dump\n";


// One NVS key per storage item: "proto_dir" for the directory, "proto_<n>" for the block in slot n.
static void storageKey(uint8_t index, char key[NVS_KEY_NAME_MAX_SIZE]) {
    if(index == ProtocolFactory::STORAGE_DIRECTORY_INDEX) snprintf(key, NVS_KEY_NAME_MAX_SIZE, "proto_dir");
    else snprintf(key, NVS_KEY_NAME_MAX_SIZE, "proto_%u", (unsigned int)index);
}

bool RemoteSubsys::memoryRead(uint8_t index, void* data, size_t size) {
    nvs_handle_t handle;
    esp_err_t err;
    char key[NVS_KEY_NAME_MAX_SIZE];
    storageKey(index, key);

    err = nvs_open(STORAGE_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) {
        bb::printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
        return false;
    }

    size_t storedSize = size; // in: buffer size, out: stored size
    err = nvs_get_blob(handle, key, data, &storedSize);
    nvs_close(handle);
    if (err != ESP_OK) {
        bb::printf("Reading %s: %s\n", key, esp_err_to_name(err));
        return false;
    }
    if (storedSize != size) {
        bb::printf("Reading %s: stored size %d, expected %d\n", key, storedSize, size);
        return false;
    }
    return true;
}

bool RemoteSubsys::memoryWrite(uint8_t index, const void* data, size_t size) {
    nvs_handle_t handle;
    esp_err_t err;
    char key[NVS_KEY_NAME_MAX_SIZE];
    storageKey(index, key);

    err = nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) {
        bb::printf("Error (%s) opening NVS handle!\n", esp_err_to_name(err));
        return false;
    }

    bb::printf("Saving %d bytes to %s...\n", size, key);
    err = nvs_set_blob(handle, key, data, size);
    if (err != ESP_OK) {
        bb::printf("Failed to write %s (%s)!\n", key, esp_err_to_name(err));
        nvs_close(handle);
        return false;
    }

    err = nvs_commit(handle);
    if (err != ESP_OK) {
        bb::printf("Failed to commit %s (%s)\n", key, esp_err_to_name(err));
        nvs_close(handle);
        return false;
    }

    nvs_close(handle);
    return true;
}

// Brings up WiFi for Monaco/UDP (called by MUDPProtocol::init(), see Secrets.h). Blocks up to 15 s while joining.
static bool udpNetworkSetup(MUDPProtocol& proto) {
    if(BBR_WIFI_AP_MODE) {
        if((WiFi.getMode() & WIFI_AP) == 0) {
            WiFi.mode(WIFI_AP_STA); // keep the station interface, ESP-NOW uses it
            if(!WiFi.softAP(BBR_WIFI_SSID, BBR_WIFI_PASSWORD)) {
                bb::printf("Could not start access point \"%s\"\n", BBR_WIFI_SSID);
                return false;
            }
            bb::printf("Access point \"%s\" started at %s\n", BBR_WIFI_SSID, WiFi.softAPIP().toString().c_str());
        }
        proto.setInterface(WiFi.softAPIP().toString().c_str());
        return true;
    }

    if(WiFi.status() != WL_CONNECTED) {
        if(strlen(BBR_WIFI_SSID) == 0) {
            bb::printf("No WiFi configured -- set BBR_WIFI_SSID in include/Secrets.h\n");
            return false;
        }
        bb::printf("Joining WiFi \"%s\"...", BBR_WIFI_SSID);
        WiFi.mode(WIFI_STA);
        RemoteSubsys::inst.applyRadioParams();   // before associating, e.g. reduced TX power
        WiFi.disconnect();   // a previous attempt may still be running ("sta is connecting, cannot set config")
        WiFi.begin(BBR_WIFI_SSID, BBR_WIFI_PASSWORD);
        for(int i=0; i<150 && WiFi.status() != WL_CONNECTED; i++) delay(100);
        if(WiFi.status() != WL_CONNECTED) {
            bb::printf(" failed (status %d), still trying in the background\n", WiFi.status());
            return false;
        }
        bb::printf(" connected, IP %s\n", WiFi.localIP().toString().c_str());
    }
    proto.setInterface(WiFi.localIP().toString().c_str());
    return true;
}

// Storage used to be one big blob under "proto_s" (up to ~90 KB). Remove it so it doesn't occupy NVS space
// next to the per-block keys. Its contents can't be read by the per-block format anyway.
static void removeLegacyStorage() {
    nvs_handle_t handle;
    if(nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return;
    if(nvs_erase_key(handle, "proto_s") == ESP_OK) {
        nvs_commit(handle);
        bb::printf("Removed legacy protocol storage blob\n");
    }
    nvs_close(handle);
}


static const char* PW_KEY_NAME = "pw_key";

static bool isMonacoType(ProtocolType t) {
    return t == MONACO_XBEE || t == MONACO_ESPNOW || t == MONACO_UDP || t == MONACO_BLE || t == MONACO_SAT;
}

// The default password's key, kept in NVS; protocols made afterwards start with it
static void loadPairingKey() {
    nvs_handle_t handle;
    if(nvs_open(STORAGE_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return;
    PairingKey key;
    size_t size = PairingKey::SIZE;
    if(nvs_get_blob(handle, PW_KEY_NAME, key.bytes, &size) == ESP_OK && size == PairingKey::SIZE) {
        key.valid = true;
        MProtocol::setDefaultPairingKey(key);
        bb::printf("Default password set (key ID %08x)\n", (unsigned)key.keyID());
    } else bb::printf("No default password: set one (\"rss password <password>\") to pair\n");
    nvs_close(handle);
}

bool RemoteSubsys::setPassword(const std::string& password) {
    if(password.empty()) return false;
    Runloop::runloop.excuseOverrun();   // PBKDF2 takes about a second
    return setPairingKey(PairingKey::fromPassword(password));
}

bool RemoteSubsys::setPairingKey(const PairingKey& key) {
    if(!key.valid) return false;
    nvs_handle_t handle;
    if(nvs_open(STORAGE_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
    bool ok = nvs_set_blob(handle, PW_KEY_NAME, key.bytes, PairingKey::SIZE) == ESP_OK && nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    if(!ok) return false;
    MProtocol::setDefaultPairingKey(key);
    if(interremote_ != nullptr && isMonacoType(interremote_->protocolType())) static_cast<MProtocol*>(interremote_)->setPairingKey(key);
    if(current_ != nullptr && current_ != interremote_ && isMonacoType(current_->protocolType())) static_cast<MProtocol*>(current_)->setPairingKey(key);
    requestRightSync();   // left remote only
    return true;
}

// A stored "default" of another type than INTERREMOTE_TYPE (the remotes' link was ESP-NOW in 1.0.0): a droid
// paired on it moves to a setup of its own (ConfigN), then "default" is erased and made anew. The remotes have to
// be paired again.
// A stored setup other than "default" with the interremote protocol's type: the factory has one protocol per
// type, so loading it would overwrite the remotes' link. Droids of that type are paired on "default" instead;
// such setups exist only from before the link changed type.
bool RemoteSubsys::sharesInterremoteType(const std::string& name) {
    if(interremote_ == nullptr || name.empty() || name == INTERREMOTE_PROTOCOL_NAME) return false;
    ProtocolDescription d;
    return ProtocolFactory::describeStoredProtocol(name, d) && d.type == interremote_->protocolType();
}

void RemoteSubsys::migrateInterremote() {
    ProtocolDescription d;
    if(!ProtocolFactory::describeStoredProtocol(INTERREMOTE_PROTOCOL_NAME, d) || d.type == INTERREMOTE_PROTOCOL_TYPE) return;
    bb::printf("Remotes' link \"%s\" is of type '%c', now '%c': replacing it -- pair the remotes again\n",
               INTERREMOTE_PROTOCOL_NAME.c_str(), d.type, INTERREMOTE_PROTOCOL_TYPE);
    std::string last = ProtocolFactory::lastUsedProtocolName();
    bool hasDroid = false;
    for(auto& n: d.pairedNodes) if(n.isReceiver) hasDroid = true;
    if(hasDroid) {
        std::vector<std::string> names = ProtocolFactory::storedProtocolNames();
        std::string name;
        for(int i = 1; i < 100; i++) {
            name = "Config" + std::to_string(i);
            if(std::find(names.begin(), names.end(), name) == names.end()) break;
        }
        Protocol* old = ProtocolFactory::loadProtocol(INTERREMOTE_PROTOCOL_NAME);
        if(old != nullptr) {
            // The partner remote stays on the new link only (unpairFrom() drops it here, whether it hears us or not)
            std::vector<NodeDescription> nodes = old->pairedNodes();
            for(auto& n: nodes) if(n.isTransmitter) old->unpairFrom(n, true, false, false);
            if(ProtocolFactory::storeProtocol(name, old)) bb::printf("Its droid is kept as setup \"%s\"\n", name.c_str());
            else bb::printf("Keeping its droid failed\n");
            ProtocolFactory::destroyProtocol(&old);
            if(last == INTERREMOTE_PROTOCOL_NAME) last = name;
        }
    }
    ProtocolFactory::eraseProtocol(INTERREMOTE_PROTOCOL_NAME);
    ProtocolFactory::setLastUsedProtocolName(last == INTERREMOTE_PROTOCOL_NAME ? "" : last);
    ProtocolFactory::commit();
}

Result RemoteSubsys::initialize() {
    if(operationStatus() != RES_SUBSYS_NOT_INITIALIZED) {
        bb::printf("Already initialized!\n");
        return RES_SUBSYS_ALREADY_INITIALIZED;
    }

    removeLegacyStorage();
    loadPairingKey();
    MUDPProtocol::setNetworkSetupCallback(udpNetworkSetup);
    ProtocolFactory::setMemoryReadFunction(memoryRead);
    ProtocolFactory::setMemoryWriteFunction(memoryWrite);
    Protocol::setTransmitFrequencyHz(25);

    // Radio parameters are needed before the protocols start Wi-Fi (e.g. a board that can't associate at full
    // TX power), so register and load them first. start() loads all groups again once all are registered.
    ParameterRegistry::global().setStorageFunctions(paramRead, paramWrite);
    ParameterRegistry::global().group("wifi").add("txPower", wifiTxPowerDbm_).range(2, 20)
        .help("Max Wi-Fi/ESP-NOW TX power in dBm")
        .onChange([this](bb::rmt::Parameter&, bb::rmt::Parameter::Source) { lastTxPowerCheckMs_ = 0; });
    ParameterRegistry::global().group("wifi").add("powerSave", wifiPowerSave_).range(0, 1)
        .help("Wi-Fi modem sleep: 0 = off (reliable broadcast/ESP-NOW), 1 = on")
        .onChange([this](bb::rmt::Parameter&, bb::rmt::Parameter::Source) { lastTxPowerCheckMs_ = 0; });
    // The default password, for the left remote to keep the right one in step (syncRightRemote()). Stored in NVS
    // by setPairingKey(), not with the parameters: loading assigns the stored "" to pairing.key, which is ignored.
    ParameterRegistry::global().group("pairing").addInt("keyID",
        []() { const PairingKey& k = MProtocol::defaultPairingKey(); return k.valid ? int32_t(k.keyID()) : int32_t(0); },
        [](int32_t) {}).readOnly().help("Fingerprint of the default password's key (0 = none)");
    ParameterRegistry::global().group("pairing").addString("key", []() { return std::string(); },
        [this](const std::string& hex) {
            if(hex.empty()) return;
            PairingKey k = PairingKey::fromHex(hex);
            if(!k.valid || k == MProtocol::defaultPairingKey()) return;
            if(setPairingKey(k)) bb::printf("Default password changed (key ID %08x)\n", (unsigned)k.keyID());
        }, 2 * PairingKey::SIZE).secret().help("The default password's key, 32 hex digits (set only)");
    ParameterRegistry::global().load(false);

    interremote_ = nullptr;
    current_ = nullptr;

    migrateInterremote();

    // first setup interremote
    bb::printf("Loading protocol \"%s\"\n", INTERREMOTE_PROTOCOL_NAME.c_str());
    interremote_ = ProtocolFactory::loadProtocol(INTERREMOTE_PROTOCOL_NAME);
    if(interremote_ == nullptr) {
        bb::printf("Loading failed, creating new\n");
        interremote_ = ProtocolFactory::getOrCreateProtocol(INTERREMOTE_PROTOCOL_TYPE);
        if(interremote_ == nullptr) {
            bb::printf("Couldn't load, get, or create protocol of type %c\n", INTERREMOTE_PROTOCOL_TYPE);
            return RES_SUBSYS_HW_DEPENDENCY_MISSING;
        }
        if(interremote_->nodeName().empty()) {
            bb::printf("Initializing interremote protocol at 0x%x\n", interremote_);
            interremote_->init(isLeftRemote ? "L Remote" : "R Remote");
        } else {
            bb::printf("Interremote protocol init already failed during loading, not retrying\n");
        }
    }
    // else: loadProtocol() only returns protocols that it has initialized successfully.

    if(sharesInterremoteType(ProtocolFactory::lastUsedProtocolName())) {
        bb::printf("Setup \"%s\" has the remotes' link type '%c' and can't be used next to it -- pair its droid again\n",
                   ProtocolFactory::lastUsedProtocolName().c_str(), interremote_->protocolType());
        current_ = interremote_;
    } else if(ProtocolFactory::lastUsedProtocolName() != INTERREMOTE_PROTOCOL_NAME && ProtocolFactory::lastUsedProtocolName() != "") {
        bb::printf("Loading protocol %s\n", ProtocolFactory::lastUsedProtocolName().c_str());
        current_ = ProtocolFactory::loadLastUsedProtocol();
        if(current_ == nullptr) {
            bb::printf("Loading failed, using interremote\n");
            current_ = interremote_;
            bb::rmt::ProtocolDescription d;
            if(ProtocolFactory::describeStoredProtocol(ProtocolFactory::lastUsedProtocolName(), d) && d.type == MONACO_UDP) {
                pendingLoadName_ = ProtocolFactory::lastUsedProtocolName();
                bb::printf("Will load \"%s\" once Wi-Fi is connected\n", pendingLoadName_.c_str());
            }
        }
    } else {
        bb::printf("Last stored protocol is interremote, so just using that.\n");
        current_ = interremote_;
    }

    std::vector<std::string> storedNames = ProtocolFactory::storedProtocolNames();   // one vector for find()
    if(std::find(storedNames.begin(), storedNames.end(), INTERREMOTE_PROTOCOL_NAME) == storedNames.end()) {
        bb::printf("Interremote protocol not stored, storing it now\n");
        if(storeInterremote() == false) {
            bb::printf("Storing interremote protocol failed\n");
            return RES_SUBSYS_HW_DEPENDENCY_MISSING;
        }
    }

    attachStorageCallbacks(interremote_);
    if(current_ != interremote_) attachStorageCallbacks(current_);

    interremote_->setBuilderId(BUILDER_ID);
    interremote_->setStationId(0);
    interremote_->setStationDetail(isLeftRemote ? PACKET_SOURCE_LEFT_REMOTE : PACKET_SOURCE_RIGHT_REMOTE);

    current_->setBuilderId(BUILDER_ID);
    current_->setStationId(0);
    current_->setStationDetail(isLeftRemote ? PACKET_SOURCE_LEFT_REMOTE : PACKET_SOURCE_RIGHT_REMOTE);

    // Parameters: stored in NVS, one entry per group (see paramRead/paramWrite), loaded in start() once all
    // groups (Display, Input) are registered.
    {
        ParameterGroup& g = ParameterRegistry::global().group("remote");
        auto apply = [this](bb::rmt::Parameter&, bb::rmt::Parameter::Source) { applyButtonParams(); };
        g.add("btn1Mode", buttonParams_.mode[0]).range(0, 1).help("0 = immediate, 1 = toggle").onChange(apply);
        g.add("btn2Mode", buttonParams_.mode[1]).range(0, 1).help("0 = immediate, 1 = toggle").onChange(apply);
        g.add("btn3Mode", buttonParams_.mode[2]).range(0, 1).help("0 = immediate, 1 = toggle").onChange(apply);
        g.add("btn4Mode", buttonParams_.mode[3]).range(0, 1).help("0 = immediate, 1 = toggle").onChange(apply);
        g.add("btnjoyMode", buttonParams_.mode[4]).range(0, 1).help("0 = immediate, 1 = toggle").onChange(apply);
        g.add("incrRotBtn", buttonParams_.incrRotBtn).range(0, Input::BUTTON_NONE)
            .help("0..3 = Button 1..4, 4 = Joy, 8 = none").onChange(apply);
        g.add("incrPosBtn", buttonParams_.incrPosBtn).range(0, Input::BUTTON_NONE)
            .help("Incremental translation: 0..3 = Button 1..4, 4 = Joy, 8 = none").onChange(apply);
    }
    if(isLeftRemote) {
        // The right remote's button settings, edited here and sent there -- same names as its group "remote".
        ParameterGroup& g = ParameterRegistry::global().group("rightbtn");
        g.add("btn1Mode", rightButtons_.mode[0]).range(0, 1).help("Right remote: 0 = immediate, 1 = toggle");
        g.add("btn2Mode", rightButtons_.mode[1]).range(0, 1).help("Right remote: 0 = immediate, 1 = toggle");
        g.add("btn3Mode", rightButtons_.mode[2]).range(0, 1).help("Right remote: 0 = immediate, 1 = toggle");
        g.add("btn4Mode", rightButtons_.mode[3]).range(0, 1).help("Right remote: 0 = immediate, 1 = toggle");
        g.add("btnjoyMode", rightButtons_.mode[4]).range(0, 1).help("Right remote: 0 = immediate, 1 = toggle");
        g.add("incrRotBtn", rightButtons_.incrRotBtn).range(0, Input::BUTTON_NONE).help("Right remote: incremental rotation button");
        g.add("incrPosBtn", rightButtons_.incrPosBtn).range(0, Input::BUTTON_NONE).help("Right remote: incremental translation button");
        g.add("known", rightButtonsKnown_).range(0, 1).help("0: take the right remote's button settings at the next sync");
        ParameterRegistry::global().group("remote").add("rightPrimary", rightPrimary_).range(0, 1)
            .help("0 = the left remote is primary (drives by default), 1 = the right one (left-handed)")
            .onChange([this](bb::rmt::Parameter&, bb::rmt::Parameter::Source) { rightPrimaryChanged(); });
        Actions::inst.registerParameters();   // actions on buttons: the left remote fires them for both
    }


    initialized_ = true;

    return Subsystem::initialize("rss", "Remote Subsystem",  HELP);
}

Result RemoteSubsys::start() {
    // All parameter groups are registered by now (Display, Input and we were initialized before start()).
    if(loadParams() == false) bb::printf("No stored parameters loaded\n");
    applyButtonParams();
    // The right remote may have been running all along (no COMEALIVE then): bring it in line soon after boot.
    if(isLeftRemote) requestRightSync(4000);
    return Subsystem::start();
}

Result RemoteSubsys::stop() {
    return Subsystem::stop();
}

bool RemoteSubsys::storeCurrent(const std::string& name) {
    currentName_ = name;
    return ProtocolFactory::storeProtocol(name, current_);
}

bool RemoteSubsys::storeInterremote() {
    return ProtocolFactory::storeProtocol(INTERREMOTE_PROTOCOL_NAME, interremote_);
}

bool RemoteSubsys::store() {
    if(storeCurrent(current_->storageName()) == false) return false;
    if(storeInterremote() == false) return false;
    return true;
}

Protocol* RemoteSubsys::createProtocol(ProtocolType type) {
    pendingLoadName_.clear();
    if(type == interremote_->protocolType()) {
        return nullptr;
    }
    // The factory keeps one instance per type, so the old current must go through destroyProtocol() (a plain
    // delete left a dangling factory entry that the next load of that type crashed on). If it has the type we
    // want, destroy it first -- getOrCreateProtocol() would hand it back otherwise.
    Protocol *old = (current_ != nullptr && current_ != interremote_) ? current_ : nullptr;
    bool fellBackToInter = false;
    if(old != nullptr && old->protocolType() == type) {
        ProtocolFactory::destroyProtocol(&old);
        current_ = interremote_;
        fellBackToInter = true;
    }
    Protocol *proto = ProtocolFactory::getOrCreateProtocol(type);
    if(proto == nullptr) {
        if(fellBackToInter && currentChangedCB_ != nullptr) currentChangedCB_(current_);
        return nullptr;
    }
    current_ = proto;
    if(!current_->init(isLeftRemote ? "LeftRemote" : "RightRemote")) {
        bb::printf("Warning: init of protocol type '%c' failed\n", type);
    }
    current_->setStorageName(nextProtocolName());
    attachStorageCallbacks(current_);

    if(currentChangedCB_ != nullptr) {
        currentChangedCB_(current_);
    }
    // after the switch, like loadCurrent(), so nobody still uses the old one
    if(old != nullptr) ProtocolFactory::destroyProtocol(&old);

    return current_;
}

std::string RemoteSubsys::nextProtocolName() {
    int idx = 1;
    std::string name;
    while(true) {
        name = "Config" + std::to_string(idx);
        std::vector<std::string> storedNames = ProtocolFactory::storedProtocolNames();
        bool found = false;
        for(auto n: storedNames) {
            if(n == name) {
                found = true;
                break;
            } 
        }
        if(current_->storageName() == name) {
            found = true;
        }
        if(!found) {
            return name;
        }
        idx++;
    }
}



// Apply wifi.txPower and wifi.powerSave if Wi-Fi runs (no-op otherwise). Protocols (re)starting Wi-Fi get full
// power and modem sleep, so this is called once a second from step() and right after starting Wi-Fi.
// Power rule: wifi.txPower while the droid link uses Wi-Fi too (ESP-NOW, UDP) or isn't XBee; the lowest power when
// the remotes talk ESP-NOW to each other and the droid link is XBee. The right remote only talks to the left one,
// so it always uses the lowest -- except as a SatBridge, where the radio is the bridge's.
int RemoteSubsys::wantedTxPowerDbm() const {
    if(satBridgeActive_) return wifiTxPowerDbm_;
    bool interESPNow = interremote_ != nullptr && interremote_->protocolType() == MONACO_ESPNOW;
    bool droidXBee = current_ != nullptr && current_ != interremote_ && current_->protocolType() == MONACO_XBEE;
    bool low = interESPNow && (droidXBee || !isLeftRemote);
    if(low && wifiTxPowerDbm_ > INTERREMOTE_LOW_TX_DBM) return INTERREMOTE_LOW_TX_DBM;
    return wifiTxPowerDbm_;
}

void RemoteSubsys::applyRadioParams() {
    int8_t q = 0;
    int dbm = wantedTxPowerDbm();
    if(esp_wifi_get_max_tx_power(&q) == ESP_OK && (q != appliedTxQ_ || appliedTxDbm_ != dbm)) {
        if(esp_wifi_set_max_tx_power(dbm * 4) == ESP_OK && esp_wifi_get_max_tx_power(&appliedTxQ_) == ESP_OK) {
            appliedTxDbm_ = dbm;
            if(appliedTxQ_ != q) bb::printf("Wi-Fi TX power set to %.2f dBm\n", appliedTxQ_ / 4.0);
        }
    }
    // Protocols (re)starting Wi-Fi get the default modem sleep -- apply wifi.powerSave.
    wifi_ps_type_t ps, want = wifiPowerSave_ ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE;
    if(esp_wifi_get_ps(&ps) == ESP_OK && ps != want) {
        if(esp_wifi_set_ps(want) == ESP_OK) bb::printf("Wi-Fi power save %s\n", wifiPowerSave_ ? "on" : "off");
    }
}

Result RemoteSubsys::step() {
    if(interremote_ == nullptr) return RES_SUBSYS_HW_DEPENDENCY_MISSING;
    if(useInterremote_) {
        useInterremote_ = false;
        Runloop::runloop.excuseOverrun();
        loadCurrent(INTERREMOTE_PROTOCOL_NAME);
    }
    // Protocols (re)start Wi-Fi at full power -- re-apply wifi.txPower once a second if it differs.
    if(lastTxPowerCheckMs_ == 0 || millis() - lastTxPowerCheckMs_ > 1000) {
        lastTxPowerCheckMs_ = millis();
        applyRadioParams();
        if(rightSyncPending_ && (long)(millis() - rightSyncAtMs_) >= 0) {
            rightSyncPending_ = !syncRightRemote();
            if(rightSyncPending_) rightSyncAtMs_ = millis() + RIGHT_SYNC_RETRY_MS;
        }
        // A UDP protocol that couldn't load at boot: load it once Wi-Fi is up, keep the station trying.
        if(!pendingLoadName_.empty()) {
            if(WiFi.status() == WL_CONNECTED) {
                std::string name = pendingLoadName_;
                pendingLoadName_.clear();
                bb::printf("Wi-Fi connected, loading \"%s\"\n", name.c_str());
                Runloop::runloop.excuseOverrun();
                if(loadCurrent(name) == false) bb::printf("Loading \"%s\" failed\n", name.c_str());
            } else if(millis() - lastWifiRetryMs_ > 30000 && WiFi.status() != WL_IDLE_STATUS) {
                lastWifiRetryMs_ = millis();
                WiFi.disconnect();
                WiFi.begin(BBR_WIFI_SSID, BBR_WIFI_PASSWORD);   // non-blocking; status is checked above
            }
        }
    }
    interremote_->step();
    if(current_ != nullptr && current_ != interremote_) {
        current_->step();
    }
    if(telemStream_ != nullptr) {
        if(telemProto_ != current_) {   // protocol replaced or reloaded: the callback went with the old one
            telemStream_->printf("Telemetry dump stopped: the protocol changed.\n");
            stopTelemDump();
        } else if(millis() - telemLastRenewMs_ > 2000) {   // the droid ends the stream after 5 s without renewal
            telemLastRenewMs_ = millis();
            telemProto_->sendTelemetryStreamRequest(telemNode_, telemRateHz_);
            if(telemLastFrameMs_ != 0 && millis() - telemLastFrameMs_ > 3000) {
                telemStream_->printf("$TW,no telemetry for %lu ms\n", millis() - telemLastFrameMs_);
            }
        }
    }
    return RES_OK;
}

// Lines for a host program (e.g. a logger or an EKF on a laptop): "$TH," header with the channel names, "$TF,"
// one per frame. The remote's clock comes first so a host can match frames with its own sensors; the droid's
// clock (16 bit, wraps every 65.5 s) and frame counter show gaps.
Result RemoteSubsys::handleTelemCommand(const std::vector<String>& words, ConsoleStream* stream) {
    if(words.size() < 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
    if(words[1] == "stop") {
        if(telemStream_ == nullptr) { stream->printf("No telemetry dump running.\n"); return RES_OK; }
        stopTelemDump();
        stream->printf("Telemetry dump stopped.\n");
        return RES_OK;
    }
    if(words[1] != "channels" && words[1] != "dump") return RES_CMD_INVALID_ARGUMENT;

    // An XBee droid is paired on the remotes' own link ("default", the interremote protocol), so that one counts
    // too. On the left remote its receivers are droids (the right remote pairs as a transmitter); on the right
    // remote the left one is a receiver, so only the left remote asks.
    if(!isLeftRemote) { stream->printf("Only on the left remote.\n"); return RES_CMD_FAILURE; }
    Protocol* proto = current_;
    if(proto == nullptr) { stream->printf("No droid protocol loaded.\n"); return RES_CMD_FAILURE; }
    const NodeDescription* droid = nullptr;
    for(auto& n: proto->pairedNodes()) if(n.isReceiver) { droid = &n; break; }
    if(droid == nullptr) { stream->printf("No droid paired on the current protocol.\n"); return RES_CMD_FAILURE; }
    NodeDescription node = *droid;

    if(telemStream_ != nullptr) stopTelemDump();   // the channel requests below would compete with the stream

    // Reading the channel list takes a few dozen requests (a second or two, the droid gets no control packets
    // meanwhile): "telem channels" always reads it, "telem dump" reuses it for the same droid.
    std::vector<RemoteTelemetryChannel> channels;
    bool cached = words[1] == "dump" && !telemChannels_.empty() && telemNode_.addr == node.addr;
    if(cached) channels = telemChannels_;
    bb::Runloop::runloop.excuseOverrun();
    if(!cached && !proto->retrieveTelemetryChannels(node, channels)) {
        stream->printf("Could not read the telemetry channels from \"%s\".\n", std::string(node.name).c_str());
        return RES_SUBSYS_COMM_ERROR;
    }

    if(words[1] == "channels") {
        telemChannels_ = channels;
        telemNode_ = node;
        stream->printf("%d channels on \"%s\":\n", channels.size(), std::string(node.name).c_str());
        for(auto& c: channels) {
            stream->printf("\t%2u %s.%s [%s] x %g\n", c.streamIndex, c.group.c_str(), c.name.c_str(), telemetryUnitName(c.unit), c.scale);
        }
        return RES_OK;
    }

    // dump <Hz> [selection...]
    if(words.size() < 3) return RES_CMD_INVALID_ARGUMENT_COUNT;
    int rate = words[2].toInt();
    if(rate < 1 || rate > 100) { stream->printf("Rate must be 1..100 Hz.\n"); return RES_CMD_INVALID_ARGUMENT; }

    std::vector<int> selected;
    if(words.size() == 3) {
        for(size_t i=0; i<channels.size(); i++) selected.push_back(i);
    } else {
        for(size_t w=3; w<words.size(); w++) {
            std::string sel = words[w].c_str();
            bool found = false;
            for(size_t i=0; i<channels.size(); i++) {
                if(sel == channels[i].group || sel == channels[i].group + "." + channels[i].name) { selected.push_back(i); found = true; }
            }
            if(!found) { stream->printf("No channel or group \"%s\" (see \"telem channels\").\n", sel.c_str()); return RES_CMD_INVALID_ARGUMENT; }
        }
    }

    uint8_t nch = 0, parts = 0;
    if(!proto->requestTelemetryStream(node, uint8_t(rate), &nch, &parts)) {
        stream->printf("\"%s\" refused the telemetry stream.\n", std::string(node.name).c_str());
        return RES_SUBSYS_COMM_ERROR;
    }

    telemProto_ = proto;
    telemNode_ = node;
    telemChannels_ = channels;
    telemSelected_ = selected;
    telemRateHz_ = uint8_t(rate);
    telemLastRenewMs_ = millis();
    telemLastFrameMs_ = 0;
    telemStream_ = stream;

    std::string header = "$TH";
    for(int i: telemSelected_) header += "," + telemChannels_[i].group + "." + telemChannels_[i].name;
    header += "\n";
    stream->printf("Telemetry dump: %d of %d channels in %d packets per frame at %d Hz. \"telem stop\" ends it.\n",
                   telemSelected_.size(), nch, parts, rate);
    stream->printfFinal(header.c_str());

    proto->setTelemetryFrameCallback([this](const NodeAddr& addr, const TelemetryFrame& f) {
        if(telemStream_ != nullptr && addr == telemNode_.addr) printTelemFrame(f);
    });
    return RES_OK;
}

void RemoteSubsys::stopTelemDump() {
    if(telemProto_ != nullptr && telemProto_ == current_) {
        telemProto_->setTelemetryFrameCallback(nullptr);
        telemProto_->sendTelemetryStreamRequest(telemNode_, 0);
    }
    telemStream_ = nullptr;
    telemProto_ = nullptr;
}

void RemoteSubsys::printTelemFrame(const TelemetryFrame& f) {
    telemLastFrameMs_ = millis();
    char buf[48];
    snprintf(buf, sizeof(buf), "$TF,%lu,%u,%u,%d", millis(), f.timestamp, f.frame, f.complete() ? 1 : 0);
    std::string line = buf;
    for(int i: telemSelected_) {
        const RemoteTelemetryChannel& c = telemChannels_[i];
        unsigned si = c.streamIndex;
        line += ",";
        if(si >= f.raw.size() || (f.receivedParts & (1u << (si / 6))) == 0) continue;   // its packet was lost
        snprintf(buf, sizeof(buf), "%g", f.raw[si] * c.scale);
        line += buf;
    }
    line += "\n";
    telemStream_->printfFinal(line.c_str());
}

Result RemoteSubsys::handleConsoleCommand(const std::vector<String>& words, ConsoleStream* stream) {
    if(words.size() == 0) return RES_CMD_INVALID_ARGUMENT;

    if(words[0] == "list") {
        std::vector<std::string> storedNames = ProtocolFactory::storedProtocolNames();
        stream->printf("Stored protocols: %d\n", storedNames.size());
        for(auto s: storedNames) stream->printf("\t\"%s\"\n", s.c_str());
        return RES_OK;
    }

    if(words[0] == "print_storage") {
        if(words.size() != 1) return RES_CMD_INVALID_ARGUMENT_COUNT;

        ProtocolFactory::printStorage();
        return RES_OK;
    }

    if(words[0] == "commit_storage") {
        if(words.size() != 1) return RES_CMD_INVALID_ARGUMENT_COUNT;

        ProtocolFactory::commit();
        return RES_OK;
    }

    if(words[0] == "erase") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;

        // Committed right away, like pairing changes -- only on explicit commands, so nothing writes flash cyclically.
        if(words[1] == "all") {
            if(ProtocolFactory::eraseAll() == true && ProtocolFactory::commit() == true) {
                return RES_OK;
            } else {
                return RES_SUBSYS_HW_DEPENDENCY_MISSING;
            }
        } else {
            if(ProtocolFactory::eraseProtocol(words[1].c_str()) == true && ProtocolFactory::commit() == true) {
                return RES_OK;
            } else {
                return RES_SUBSYS_HW_DEPENDENCY_MISSING;
            }
        }
    }

    if(words[0] == "create") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;

        ProtocolType type = (ProtocolType)words[1][0];
        if(type == interremote_->protocolType()) {
            stream->printf("Refuse to create new protocol of type '%c' as it's also the interremote protocol.\n", type);
            return RES_CMD_INVALID_ARGUMENT;
        }
        Protocol *proto = createProtocol(type);
        if(proto == nullptr) {
            stream->printf("createProtocol() returns nullptr\n");
            return RES_SUBSYS_RESOURCE_NOT_AVAILABLE;
        }
        return RES_OK;
    }

    if(words[0] == "load") {
        if(words.size() != 3) return RES_CMD_INVALID_ARGUMENT_COUNT;
        const String& name = words[2];
        
        if(words[1] == "current") {
            // same as the menu: switch, then destroy the old one, and remember it as last used
            if(loadCurrent(name.c_str()) == false) return RES_SUBSYS_RESOURCE_NOT_AVAILABLE;
        } else {
            stream->printf("Changing inter currently not implemented\n");
        }

        return RES_OK;
    }

    if(words[0] == "store") {
        if(words.size() != 3) return RES_CMD_INVALID_ARGUMENT_COUNT;

        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));
        const String& name = words[2];
        if(proto == nullptr) {
            stream->printf("Protocol is null\n");
            return RES_SUBSYS_RESOURCE_NOT_AVAILABLE;
        }

        if(ProtocolFactory::storeProtocol(name.c_str(), proto) == true && ProtocolFactory::commit() == true) return RES_OK;

        return RES_CMD_FAILURE;
    }

    if(words[0] == "discover") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;

        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));

        if(proto == nullptr) {
            stream->printf("Protocol is null\n");
            return RES_SUBSYS_RESOURCE_NOT_AVAILABLE;
        }
        if(!proto->discoverNodes()) {
            stream->printf("Discovery failed (see log above)\n");
            return RES_CMD_FAILURE;
        }
        stream->printf("%d nodes discovered\n", proto->numDiscoveredNodes());
        for(int i=0; i<proto->numDiscoveredNodes(); i++) {
            const NodeDescription& descr = proto->discoveredNode(i);
            stream->printf("    Name: %s Addr: %s (configurator: %s receiver: %s transmitter: %s)\n", 
                std::string(descr.name).c_str(), descr.addr.toString().c_str(),
                descr.isConfigurator ? "true" : "false",
                descr.isReceiver ? "true" : "false",
                descr.isTransmitter ? "true" : "false");
        }
        return RES_OK;
    }

    if(words[0] == "password") {
        if(words.size() == 1) {
            if(pairingKey().valid) stream->printf("Default password set (key ID %08x).\n", (unsigned)pairingKey().keyID());
            else stream->printf("No default password.\n");
            return RES_OK;
        }
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
        if(!setPassword(words[1].c_str())) { stream->printf("Could not store the password.\n"); return RES_SUBSYS_RESOURCE_NOT_AVAILABLE; }
        stream->printf("Default password set (key ID %08x).\n", (unsigned)pairingKey().keyID());
        return RES_OK;
    }

    if(words[0] == "pair") {
        if(words.size() != 3 && words.size() != 4) return RES_CMD_INVALID_ARGUMENT_COUNT;

        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));
        if(proto == nullptr) {
            stream->printf("%s is nullptr.\n", words[1].c_str());
            return RES_OK;
        }

        if(proto->numDiscoveredNodes() == 0) {
            stream->printf("%s has no discovered nodes.\n", words[1].c_str());
            return RES_OK;
        }

        NodeDescription nd; bool found = false;
        for(int i=0; i<proto->numDiscoveredNodes(); i++) {
            nd = proto->discoveredNode(i);
            if(nd.name == words[2] || nd.addr.toString() == words[2].c_str()) {
                found = true;
                break;
            }
        }
        if(found == false) {
            stream->printf("Couldn't find %s in list of discovered nodes - try \"info\".", words[2].c_str());
            return RES_OK;
        }
        if(words.size() == 4 && isMonacoType(proto->protocolType())) {
            Runloop::runloop.excuseOverrun();
            static_cast<MProtocol*>(proto)->setNextPairingKey(PairingKey::fromPassword(words[3].c_str()));
        }
        stream->printf("Pairing with %s... ", words[2].c_str());
        if(proto->pairWith(nd) == true) {
            stream->printf("Success.\n");
            return RES_OK;
        } else {
            stream->printf("Error");
            if(isMonacoType(proto->protocolType())) {
                MProtocol* mp = static_cast<MProtocol*>(proto);
                if(mp->lastPairingError() != MProtocol::PAIRING_ERROR_NONE) stream->printf(": %s", MProtocol::pairingErrorText(mp->lastPairingError()));
            }
            stream->printf(".\n");
            return RES_SUBSYS_COMM_ERROR;
        }
    }

    if(words[0] == "unpair") {
        if(words.size() != 3) return RES_CMD_INVALID_ARGUMENT_COUNT;

        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));
        if(proto == nullptr) {
            stream->printf("%s is nullptr.\n", words[1].c_str());
            return RES_OK;
        }

        const std::vector<NodeDescription>& pairedNodes = proto->pairedNodes();

        if(pairedNodes.empty()) {
            stream->printf("%s has no paired nodes.\n", words[1].c_str());
            return RES_OK;
        }

        NodeDescription nd; bool found = false;
        for(int i=0; i<pairedNodes.size(); i++) {
            nd = pairedNodes[i];
            if(nd.name == words[2] || nd.addr.toString() == words[2].c_str()) {
                found = true;
                break;
            }
        }
        if(found == false) {
            stream->printf("Couldn't find %s in list of paired nodes - try \"info\".", words[2].c_str());
            return RES_OK;
        }

        stream->printf("Unpairing from %s... ", words[2].c_str());
        if(proto->unpairFrom(nd) == true) {
            stream->printf("Success.\n");
            return RES_OK;
        } else {
            stream->printf("Error.\n");
            return RES_SUBSYS_COMM_ERROR;
        }
    }

    if(words[0] == "linkstats") {
        // right remote -> left remote control packets since the last call (left remote only)
        UI::LinkStats s = UI::ui.rightLinkStats(true);
        float secs = (millis() - s.sinceMs) / 1000.0f;
        unsigned long total = s.received + s.missed;
        stream->printf("Right remote link: %lu received, %lu missed (%.1f%% loss) in %.1f s = %.1f packets/s\n",
                       s.received, s.missed, total ? 100.0f * s.missed / total : 0.0f, secs, secs > 0 ? s.received / secs : 0.0f);
        return RES_OK;
    }

    if(words[0] == "wifi" && words.size() == 2 && words[1] == "scan") {
        // Visible networks with signal strength -- to compare the radios/antennas of two remotes side by side.
        bb::Runloop::runloop.excuseOverrun();
        if(WiFi.getMode() == WIFI_MODE_NULL) WiFi.mode(WIFI_STA);
        // a running connection attempt blocks scanning -- cancel it (a UDP protocol will have to reconnect)
        if(WiFi.status() != WL_CONNECTED) { WiFi.disconnect(); delay(100); }
        int n = WiFi.scanNetworks();
        if(n < 0) { stream->printf("Scan failed (%d).\n", n); return RES_CMD_FAILURE; }
        stream->printf("%d networks:\n", n);
        for(int i=0; i<n; i++) {
            stream->printf("  %-24s ch %2d  RSSI %4d dBm\n", WiFi.SSID(i).c_str(), WiFi.channel(i), WiFi.RSSI(i));
        }
        WiFi.scanDelete();
        return RES_OK;
    }

    if(words[0] == "wifi" && words.size() == 3 && words[1] == "ps") {
        // Modem sleep makes the station receive multicast/broadcast only at DTIM beacons -- for testing.
        if(words[2] != "on" && words[2] != "off") return RES_CMD_INVALID_ARGUMENT;
        wifiPowerSave_ = words[2] == "on" ? 1 : 0;   // the wifi.powerSave parameter; step() applies it
        lastTxPowerCheckMs_ = 0;
        stream->printf("Power save %s (\"params save\" keeps it).\n", words[2].c_str());
        return RES_OK;
    }

    if(words[0] == "wifi" && words.size() == 3 && words[1] == "txpower") {
        // Max TX power in dBm (2..20) -- some boards only transmit reliably below full power.
        int dbm = atoi(words[2].c_str());
        if(dbm < 2 || dbm > 20) return RES_CMD_INVALID_ARGUMENT;
        wifiTxPowerDbm_ = dbm;          // the wifi.txPower parameter; step() applies it
        lastTxPowerCheckMs_ = 0;
        stream->printf("Max TX power %d dBm (\"params save\" keeps it).\n", dbm);
        return RES_OK;
    }

    if(words[0] == "wifi") {
        int8_t txq = 0;
        if(esp_wifi_get_max_tx_power(&txq) == ESP_OK) stream->printf("Max TX power %.2f dBm%s\n", txq / 4.0,
            wantedTxPowerDbm() < wifiTxPowerDbm_ ? (isLeftRemote ? " (lowest: remotes on ESP-NOW, droid on XBee)" : " (lowest: right remote, talks to the left only)") : "");
        else stream->printf("Max TX power n/a (Wi-Fi off), wifi.txPower = %d dBm\n", wifiTxPowerDbm_);
        wifi_mode_t mode = WIFI_MODE_NULL;
        esp_wifi_get_mode(&mode);
        uint8_t primary = 0; wifi_second_chan_t second = WIFI_SECOND_CHAN_NONE;
        esp_wifi_get_channel(&primary, &second);
        wifi_ps_type_t ps = WIFI_PS_NONE;
        esp_wifi_get_ps(&ps);
        esp_now_peer_num_t peers = {0, 0};
        bool espnowInUse = (current_ != nullptr && current_->protocolType() == MONACO_ESPNOW) ||
                           (interremote_ != nullptr && interremote_->protocolType() == MONACO_ESPNOW);
        esp_err_t peerErr = espnowInUse ? esp_now_get_peer_num(&peers) : ESP_ERR_ESPNOW_NOT_INIT;
        const char* modes[] = {"NULL", "STA", "AP", "AP_STA"};
        const char* pss[] = {"none", "min modem", "max modem"};
        stream->printf("Wi-Fi mode %s, channel %u, power save %s, MAC %s, STA status %d\n",
                       mode <= WIFI_MODE_APSTA ? modes[mode] : "?", primary, ps <= WIFI_PS_MAX_MODEM ? pss[ps] : "?",
                       WiFi.macAddress().c_str(), (int)WiFi.status());
        if(peerErr == ESP_OK) stream->printf("ESP-NOW peers: %d (%d encrypted)\n", peers.total_num, peers.encrypt_num);
        else if(!espnowInUse) stream->printf("ESP-NOW: not in use\n");
        else stream->printf("ESP-NOW: %s\n", esp_err_to_name(peerErr));
        return RES_OK;
    }

    if(words[0] == "params") {
        return handleParamsCommand(words, stream);
    }

    if(words[0] == "satbridge") {
        if(words.size() != 2 && words.size() != 3) return RES_CMD_INVALID_ARGUMENT_COUNT;
        ProtocolType t = satBridgeType(words[1]);
        if(t == INVALID_PROTOCOL) { stream->printf("Protocol: xbee, espnow, ble or udp.\n"); return RES_CMD_INVALID_ARGUMENT; }
        uint8_t channel = words.size() == 3 ? atoi(words[2].c_str()) : 0;
        runSatBridge(t, channel, stream);   // only returns if it couldn't start
        return RES_CMD_FAILURE;
    }

    if(words[0] == "syncright") {
        if(!isLeftRemote) { stream->printf("Only on the left remote.\n"); return RES_CMD_FAILURE; }
        rightSyncPending_ = !syncRightRemote(stream);
        if(rightSyncPending_) rightSyncAtMs_ = millis() + RIGHT_SYNC_RETRY_MS;
        return rightSyncPending_ ? RES_CMD_FAILURE : RES_OK;
    }

    if(words[0] == "testdrive") {
        if(words.size() == 1) { Input::inst.printTestDrive(stream); return RES_OK; }
        if(words.size() == 2 && words[1] == "stop") { Input::inst.stopTestDrive("stopped from the console"); return RES_OK; }
        if(words.size() < 4 || words.size() > 5) return RES_CMD_INVALID_ARGUMENT_COUNT;
        Input::TestDriveAxis axis;
        if(words[1] == "drive") axis = Input::TESTDRIVE_DRIVE;
        else if(words[1] == "turn") axis = Input::TESTDRIVE_TURN;
        else return RES_CMD_INVALID_ARGUMENT;
        if(Input::inst.testDriveActive()) { stream->printf("A test drive is running -- \"testdrive stop\" first.\n"); return RES_CMD_FAILURE; }
        float speed = words[2].toFloat(), secs = words[3].toFloat();
        int n = words.size() == 5 ? words[4].toInt() : 1;
        if(n < 1) return RES_CMD_INVALID_ARGUMENT;
        if(!Input::inst.startTestDrive(axis, speed, secs, unsigned(n))) {
            stream->printf("Not started: speed 0..%.1f, legs 0..%.0f s, 1..%u repeats, and stick and buttons at rest.\n",
                           Input::TESTDRIVE_MAX_SPEED, Input::TESTDRIVE_MAX_LEG_S, Input::TESTDRIVE_MAX_REPEATS);
            return RES_CMD_INVALID_ARGUMENT;
        }
        return RES_OK;
    }

    if(words[0] == "incpos") {
        if(words.size() == 2 && words[1] == "reset") { Input::inst.resetIncrementalPos(); return RES_OK; }
        if(words.size() == 2 && (words[1] == "begin" || words[1] == "end")) {   // a gesture without the button, for tests
            if(Input::inst.incrementalPos() > Input::BUTTON_JOY) { stream->printf("Incremental translation is off.\n"); return RES_CMD_FAILURE; }
            Input::inst.consoleGesture(words[1] == "begin");
            return RES_OK;
        }
        if(words.size() != 1) return RES_CMD_INVALID_ARGUMENT_COUNT;
        IncTranslation& t = Input::inst.incTranslation();
        IncTranslation::Vec3 p = t.position();
        const IncTranslation::GestureStats& s = t.lastGesture();
        Input::Button b = Input::inst.incrementalPos();
        if(b > Input::BUTTON_JOY) stream->printf("Incremental translation is off (parameter remote.incrPosBtn).\n");
        else stream->printf("Incremental translation on button %d, range +-%.2f m%s\n", int(b) + 1, Input::inst.incPosRange(), t.active() ? ", gesture running" : "");
        stream->printf("Position (%.3f %.3f %.3f) m\n", p.x, p.y, p.z);
        stream->printf("Last gesture: %.2f s, rest %s (dev %.3f g, %.1f dps), v_end %.3f m/s, zupt %d, moved (%.3f %.3f %.3f) m\n",
                       s.durationS, s.restOK ? "ok" : "NOT ok", s.restAccelDevG, s.restGyroDevDps, s.vEnd.norm(), s.zuptCount,
                       s.gesture.x, s.gesture.y, s.gesture.z);
        return RES_OK;
    }

    if(words[0] == "spectrum" || words[0] == "channel") {
        if(words.size() < 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));
        if(proto == nullptr) return RES_CMD_INVALID_ARGUMENT;
        bb::Runloop::runloop.excuseOverrun();
        if(words[0] == "spectrum") {
            if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
            SpectrumMeasurement m;
            if(!proto->supportsSpectrumMeasurement() || !proto->measureSpectrum(m)) {
                stream->printf("No spectrum measurement on this protocol.\n");
                return RES_CMD_FAILURE;
            }
            stream->printf("Current channel %d, unit %s\n", m.currentChannel, m.unit == SpectrumMeasurement::UNIT_DBM ? "dBm" : "%");
            for(auto& c: m.channels) stream->printf("  ch %2d  %4d MHz  %6.1f%s\n", c.channel, c.centerMHz, c.value, c.channel == m.currentChannel ? "  <- current" : "");
            return RES_OK;
        }
        // channel {current|inter} [<ch>]
        if(words.size() == 2) {
            stream->printf("Channel %d%s, available:", proto->currentChannel(), proto->supportsChannelChange() ? "" : " (no channel change)");
            for(uint8_t c: proto->availableChannels()) stream->printf(" %d", c);
            stream->printf("\n");
            return RES_OK;
        }
        if(words.size() != 3) return RES_CMD_INVALID_ARGUMENT_COUNT;
        if(!proto->supportsChannelChange()) { stream->printf("No channel change on this protocol.\n"); return RES_CMD_FAILURE; }
        uint8_t ch = atoi(words[2].c_str()), old = proto->currentChannel();
        stream->printf("Moving this node and %d paired node(s) from channel %d to %d...\n", proto->pairedNodes().size(), old, ch);
        bool ok = changeChannel(proto, ch);
        stream->printf("%s -- now on channel %d.\n", ok ? "Success" : "Failed", proto->currentChannel());
        return ok ? RES_OK : RES_CMD_FAILURE;
    }

    if(words[0] == "telem") return handleTelemCommand(words, stream);

    if(words[0] == "info") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;

        bb::rmt::ProtocolDescription descr;

        Protocol *proto = (words[1]=="current" ? current_ : (words[1]=="inter" ? interremote_ : nullptr));
        if(proto != nullptr) {
            proto->describe(descr);
            stream->printf(protocolDescriptionToString(descr).c_str());
            return RES_OK;
        }

        if(ProtocolFactory::describeStoredProtocol(words[1].c_str(), descr) == true) {
            stream->printf(protocolDescriptionToString(descr).c_str());
            return RES_OK;
        }

        stream->printf("Protocol %s not found.\n", words[1].c_str());
        return RES_SUBSYS_NO_SUCH_SUBSYS;
    }

    return Subsystem::handleConsoleCommand(words, stream);
}


void RemoteSubsys::setCurrentChangedCB(std::function<void(Protocol*)> currentChangedCB) {
    currentChangedCB_ = currentChangedCB;
}

bool RemoteSubsys::loadCurrent(const std::string& name) {
    pendingLoadName_.clear();   // an explicit load replaces a load still waiting for Wi-Fi
    Protocol *proto;
    if(name == INTERREMOTE_PROTOCOL_NAME) proto = interremote_;
    else if(sharesInterremoteType(name)) {
        bb::printf("Setup \"%s\" has the remotes' link type -- its droid must be paired on the remotes' link\n", name.c_str());
        return false;
    }
    else proto = ProtocolFactory::loadProtocol(name.c_str());
    if(proto == nullptr) {
        bb::printf("Protocol is null\n");
        return false;
    }

    Protocol *needsDestruction = nullptr;

    if(current_ != proto && current_ != interremote_) {
        bb::printf("Current needs destruction\n");
        needsDestruction = current_;
    } else {
        if(current_ == proto) { bb::printf("not deleting, the new one is the current_\n"); }
        if(current_ == interremote_) { bb::printf("not deleting, the old one is the interremote_\n"); }
    }
    current_ = proto;
    attachStorageCallbacks(current_);
            
    if(currentChangedCB_ != nullptr) currentChangedCB_(current_);

    if(needsDestruction != nullptr) {
        ProtocolFactory::destroyProtocol(&needsDestruction);
        bb::printf("current destroyed\n");
    }

    if(ProtocolFactory::lastUsedProtocolName() != current_->storageName()) {
        bb::printf("Setting last used protocol name to \"%s\"\n", current_->storageName().c_str());
        ProtocolFactory::setLastUsedProtocolName(current_->storageName());
        ProtocolFactory::commit();
    }

    return true;
}

// Pairings and unpairings -- ours or the other node's -- are saved right away, for every protocol we use. Call
// whenever a protocol becomes interremote_ or current_ (created, or loaded from storage).
void RemoteSubsys::attachStorageCallbacks(Protocol* proto) {
    if(proto == nullptr) return;
    proto->setPairingCallback([this](Protocol* p, const NodeDescription& n) { protocolPairingChanged(p, n, true); });
    proto->setUnpairingCallback([this](Protocol* p, const NodeDescription& n) { protocolPairingChanged(p, n, false); });
    // Changes no callback above reports, e.g. a new link key from pairing again with a paired droid
    proto->setStoredStateChangedCallback([this](Protocol* p) { bb::printf("Protocol state changed, "); storeProtocolState(p); });
    // A committed channel change -- ours as configurator, or one a configurator moved us to -- is stored like a pairing.
    proto->setChannelChangedCallback([this](Protocol* p, uint8_t channel) {
        bb::printf("Channel changed to %d, ", channel);
        storeProtocolState(p);
    });
}

// The radio for the bridge: the current or interremote protocol if it has the type, else a stored one of that
// type (it brings its settings, e.g. the XBee channel of that network), else a new one. Then the channel.
Protocol* RemoteSubsys::satBridgeProtocol(ProtocolType type, uint8_t channel, String& why) {
    Protocol* p = nullptr;
    if(current_ != nullptr && current_->protocolType() == type) p = current_;
    else if(interremote_ != nullptr && interremote_->protocolType() == type) p = interremote_;
    else {
        Runloop::runloop.excuseOverrun();
        for(auto& name: ProtocolFactory::storedProtocolNames()) {
            bb::rmt::ProtocolDescription d;
            if(!ProtocolFactory::describeStoredProtocol(name, d) || d.type != type) continue;
            bb::printf("Loading stored protocol \"%s\"...\n", name.c_str());
            p = ProtocolFactory::loadProtocol(name);
            if(p != nullptr) break;
        }
        if(p == nullptr) {
            bb::printf("Setting up %s...\n", protocolTypeName(type));
            p = ProtocolFactory::getOrCreateProtocol(type);
            if(p != nullptr && p->nodeName().empty() && !p->init(isLeftRemote ? "LeftBridge" : "RightBridge")) p = nullptr;
        }
    }
    if(p == nullptr) { why = String("could not set up ") + protocolTypeName(type); return nullptr; }
    if(channel != 0 && channel != p->currentChannel()) {
        if(!p->supportsChannelChange() || !p->setChannel(channel)) {
            why = String("can't switch ") + protocolTypeName(type) + " to channel " + String(channel);
            return nullptr;
        }
    }
    return p;
}

bool RemoteSubsys::runSatBridge(ProtocolType type, uint8_t channel, ConsoleStream* stream) {
    satBridgeActive_ = true;   // full wifi.txPower for the bridge's radio (reset if it can't start)
    String why;
    Protocol* p = satBridgeProtocol(type, channel, why);
    if(p == nullptr) { stream->printf("Sat Bridge: %s, staying in normal mode.\n", why.c_str()); satBridgeActive_ = false; return false; }

    bb::rmt::SatBridge* bridge = new bb::rmt::SatBridge((MProtocol*)p, &Serial);
    if(!bridge->begin()) { stream->printf("Could not start the bridge, staying in normal mode.\n"); delete bridge; satBridgeActive_ = false; return false; }

    // From here on the runloop doesn't run: no console, no UI, no transmitting of our own. Commands still come
    // in as text lines on the serial side (outside [...] lines): "rss satbridge <radio> [<channel>]" switches
    // radios -- the Transmitter app sends it on every connect. Text outside [...] lines is ignored by
    // MSatProtocol, so our messages don't disturb the other end. The app waits for "Sat Bridge mode" or
    // "SatBridge:" (BBRemotes MSatProtocol::startRemoteBridge()) -- keep these texts.
    ProtocolType reqType = INVALID_PROTOCOL;
    uint8_t reqChannel = 0;
    bool request = false;
    auto announce = [&]() {
        bb::printf("Sat Bridge mode: %s <-> USB serial. The remote stays in this mode until it is power cycled.\n", protocolTypeName(type));
        if(isLeftRemote) UI::ui.showMessage(String("Sat Bridge\n") + protocolTypeName(type), 0, Display::YELLOW);
    };
    auto onText = [&](const std::string& line) {
        std::vector<String> w;
        String cur;
        for(char c: line) { if(c == ' ' || c == '\t') { if(cur.length()) { w.push_back(cur); cur = ""; } } else cur += c; }
        if(cur.length()) w.push_back(cur);
        if(!w.empty() && w[0] == "rss") w.erase(w.begin());
        if(w.size() < 2 || w.size() > 3 || w[0] != "satbridge") return;   // anything else: ignored
        ProtocolType t = satBridgeType(w[1]);
        if(t == INVALID_PROTOCOL) { bb::printf("Sat Bridge: unknown radio \"%s\"\n", w[1].c_str()); return; }
        uint8_t ch = w.size() == 3 ? atoi(w[2].c_str()) : 0;
        if(t == type && (ch == 0 || ch == p->currentChannel())) { announce(); return; }   // already: confirm again
        reqType = t; reqChannel = ch; request = true;
        bridge->end();   // step() returns right away; the switch happens below
    };
    bridge->setTextLineCallback(onText);
    announce();

    unsigned long lastStats = millis(), lastRadio = 0;
    while(true) {
        bridge->step();
        if(request) {
            request = false;
            delete bridge;
            String why;
            Protocol* np = satBridgeProtocol(reqType, reqChannel, why);
            if(np != nullptr) { p = np; type = reqType; }
            else bb::printf("Sat Bridge: %s, staying on %s\n", why.c_str(), protocolTypeName(type));
            bridge = new bb::rmt::SatBridge((MProtocol*)p, &Serial);
            if(!bridge->begin()) bb::printf("Sat Bridge: could not start on %s\n", protocolTypeName(type));
            bridge->setTextLineCallback(onText);
            announce();
            lastStats = 0;   // status line right away
        }
        if(millis() - lastRadio > 1000) { lastRadio = millis(); applyRadioParams(); }
        if(lastStats == 0 || millis() - lastStats > 5000) {
            lastStats = millis();
            bb::printf("SatBridge: %s ch %d, %lu to serial, %lu to radio, %lu invalid lines, %lu send failures\n",
                       protocolTypeName(type), p->currentChannel(), bridge->packetsToSerial(), bridge->packetsToRadio(),
                       bridge->invalidLines(), bridge->sendFailures());
            if(isLeftRemote) UI::ui.showMessage(String("Sat Bridge\n") + protocolTypeName(type) + "\n" + String(bridge->packetsToSerial()) +
                                                " > USB\n" + String(bridge->packetsToRadio()) + " > radio", 0, Display::YELLOW);
        }
        delay(1);
    }
    return true;   // not reached
}

bool RemoteSubsys::changeChannel(Protocol* proto, uint8_t channel) {
    if(proto == nullptr) return false;
    channelChangeInProgress_ = true;
    bb::Runloop::runloop.excuseOverrun();
    bool ok = proto->changeChannel(channel);
    bb::Runloop::runloop.excuseOverrun();
    channelChangeInProgress_ = false;
    return ok;
}

void RemoteSubsys::storeProtocolState(Protocol* proto) {
    if(proto == interremote_) {
        bb::printf("storing interremote\n");
        storeInterremote();
        ProtocolFactory::commit();
    } else if(proto == current_ && current_->storageName() != "") {
        bb::printf("storing current as \"%s\"\n", current_->storageName().c_str());
        storeCurrent(current_->storageName());
        ProtocolFactory::commit();
    } else {
        bb::printf("not stored (protocol neither interremote nor stored current)\n");
    }
}

void RemoteSubsys::protocolPairedCB(Protocol* proto, const NodeDescription& node) {
    protocolPairingChanged(proto, node, true);
}

void RemoteSubsys::protocolPairingChanged(Protocol* proto, const NodeDescription& node, bool paired) {
    const char* what = paired ? "paired" : "unpaired";
    if(proto == interremote_) {
        bb::printf("Node %s %s on interremote, storing\n", node.addr.toString().c_str(), what);
        storeInterremote();
        ProtocolFactory::commit();
        // The right remote's inputs go to the left one from now on, not to an older setup (done in step(): this is
        // called from within the protocol)
        if(!isLeftRemote && paired && current_ != interremote_) useInterremote_ = true;
    } else if(proto == current_) {
        bb::printf("Node %s %s on current, storing\n", node.addr.toString().c_str(), what);
        if(current_->storageName() == "") {
            bb::printf("Can't store current as storage name is \"\"\n");
        } else {
            storeCurrent(current_->storageName());
            ProtocolFactory::commit();
        }
    } else {
        bb::printf("Pairing change on protocol %x, which is neither current nor inter - ignoring\n", proto);
    }
}


// Sanitize and push the parameters into Input.
bool RemoteSubsys::normalizeButtonParams(ButtonParams& b) {
    for(int i=0; i<5; i++) if(b.mode[i] > Input::BUTTON_MODE_TOGGLE) b.mode[i] = Input::BUTTON_MODE_IMMEDIATE;
    // Only function buttons can do incremental rotation/translation, not Confirm/Left/Right; one function each.
    if(b.incrRotBtn > Input::BUTTON_JOY) b.incrRotBtn = Input::BUTTON_NONE;
    if(b.incrPosBtn > Input::BUTTON_JOY) b.incrPosBtn = Input::BUTTON_NONE;
    if(b.incrPosBtn == b.incrRotBtn) b.incrPosBtn = Input::BUTTON_NONE;
    return true;
}

void RemoteSubsys::applyButtonParams() {
    normalizeButtonParams(buttonParams_);
    for(int i=0; i<5; i++) Input::inst.setButtonMode(Input::Button(i), Input::ButtonMode(buttonParams_.mode[i]));
    Input::inst.setIncrementalRot(Input::Button(buttonParams_.incrRotBtn));
    Input::inst.setIncrementalPos(Input::Button(buttonParams_.incrPosBtn));
}

RemoteSubsys::ButtonFunction RemoteSubsys::buttonFunctionIn(const ButtonParams& b, Input::Button btn) {
    if(b.incrRotBtn == unsigned(btn)) return FUNCTION_INC_ROT;
    if(b.incrPosBtn == unsigned(btn)) return FUNCTION_INC_POS;
    return FUNCTION_NONE;
}

bool RemoteSubsys::setButtonFunctionIn(ButtonParams& b, Input::Button btn, Input::ButtonMode mode, ButtonFunction function) {
    if(btn > Input::BUTTON_JOY) return false;
    b.mode[btn] = mode;
    if(b.incrRotBtn == unsigned(btn)) b.incrRotBtn = Input::BUTTON_NONE;
    if(b.incrPosBtn == unsigned(btn)) b.incrPosBtn = Input::BUTTON_NONE;
    if(function == FUNCTION_INC_ROT) b.incrRotBtn = btn;
    if(function == FUNCTION_INC_POS) b.incrPosBtn = btn;
    return normalizeButtonParams(b);
}

RemoteSubsys::ButtonFunction RemoteSubsys::buttonFunction(Input::Button btn) { return buttonFunctionIn(buttonParams_, btn); }
RemoteSubsys::ButtonFunction RemoteSubsys::rightButtonFunction(Input::Button btn) { return buttonFunctionIn(rightButtons_, btn); }
Input::ButtonMode RemoteSubsys::rightButtonMode(Input::Button btn) {
    return btn <= Input::BUTTON_JOY ? Input::ButtonMode(rightButtons_.mode[btn]) : Input::BUTTON_MODE_IMMEDIATE;
}

bool RemoteSubsys::setButtonFunction(Input::Button btn, Input::ButtonMode mode, ButtonFunction function) {
    if(!setButtonFunctionIn(buttonParams_, btn, mode, function)) return false;
    applyButtonParams();
    return ParameterRegistry::global().save();   // the UI saves on OK
}

bool RemoteSubsys::setRightButtonFunction(Input::Button btn, Input::ButtonMode mode, ButtonFunction function) {
    if(!setButtonFunctionIn(rightButtons_, btn, mode, function)) return false;
    rightButtonsKnown_ = 1;   // edited here: from now on the left decides
    bool ok = ParameterRegistry::global().save();
    requestRightSync();
    return ok;
}

bool RemoteSubsys::setRightIsPrimary(bool yn) {
    if(!isLeftRemote) return false;
    if(yn == rightIsPrimary()) return true;
    rightPrimary_ = yn ? 1 : 0;
    rightPrimaryChanged();
    return ParameterRegistry::global().save();
}

// remote.rightPrimary changed, from wherever: the button settings go with the roles. Not saved here
// (the console saves with "rss params save"): until then the stored flag and the stored buttons still match.
void RemoteSubsys::rightPrimaryChanged() {
    if(loadingParams_) { buttonsForRightPrimary_ = rightPrimary_; return; }
    if(!isLeftRemote || rightPrimary_ == buttonsForRightPrimary_) return;
    std::swap(buttonParams_, rightButtons_);
    applyButtonParams();
    rightButtonsKnown_ = 1;
    Actions::inst.releaseButtonHolds();   // the actions are stored by role: they follow by themselves
    buttonsForRightPrimary_ = rightPrimary_;
    requestRightSync();
}

// Stored parameters, as saved together: the flag and the buttons match, so nothing is exchanged
bool RemoteSubsys::loadParams() {
    loadingParams_ = true;
    bool ok = ParameterRegistry::global().load(true);
    loadingParams_ = false;
    buttonsForRightPrimary_ = rightPrimary_;
    return ok;
}

void RemoteSubsys::requestRightSync(unsigned long delayMS) {
    if(!isLeftRemote) return;
    rightSyncPending_ = true;
    rightSyncAtMs_ = millis() + delayMS;
}

// One setting for the right remote: its group/name and the value it should have.
struct RightSetting { const char* group; const char* name; double value; };

bool RemoteSubsys::syncRightRemote(ConsoleStream* stream) {
    auto say = [stream](const char* fmt, auto... args) { if(stream) stream->printf(fmt, args...); else bb::printf(fmt, args...); };
    if(interremote_ == nullptr) return false;
    // The right remote: paired on the interremote protocol, transmitting to us.
    const NodeDescription* right = nullptr;
    for(auto& n: interremote_->pairedNodes()) if(n.isTransmitter) { right = &n; break; }
    if(right == nullptr) { say("Right remote sync: no right remote paired\n"); return true; }   // nothing to do
    NodeDescription node = *right;

    std::vector<RightSetting> want;
    ParameterRegistry& reg = ParameterRegistry::global();
    for(auto gn: { std::make_pair("input", "joyDeadband"), std::make_pair("display", "ledBrightness") }) {
        bb::rmt::Parameter* p = reg.find(gn.first, gn.second);
        if(p != nullptr) want.push_back({gn.first, gn.second, bb::rmt::Parameter::toDouble(p->type(), p->value())});
    }
    static const char* MODES[5] = {"btn1Mode", "btn2Mode", "btn3Mode", "btn4Mode", "btnjoyMode"};
    for(int i=0; i<5; i++) want.push_back({"remote", MODES[i], double(rightButtons_.mode[i])});
    // rotation before translation: the right remote drops a translation button that equals its rotation button
    want.push_back({"remote", "incrRotBtn", double(rightButtons_.incrRotBtn)});
    want.push_back({"remote", "incrPosBtn", double(rightButtons_.incrPosBtn)});

    Runloop::runloop.excuseOverrun();
    if(!interremote_->retrieveParameters(node)) {
        say("Right remote sync: %s not reachable, will retry\n", std::string(node.name).c_str());
        return false;
    }
    const auto& groups = interremote_->remoteParameters(node.addr);
    auto remoteValue = [&groups](const char* group, const char* name, double& v) {
        for(auto& g: groups) if(g.name == group) for(auto& p: g.parameters) if(p.name == name) { v = p.asDouble(); return true; }
        return false;
    };
    // First contact: the right remote's own button settings are kept and taken over here -- the left only
    // decides once they were edited on it.
    if(!rightButtonsKnown_) {
        double v;
        for(int i=0; i<5; i++) if(remoteValue("remote", MODES[i], v)) rightButtons_.mode[i] = unsigned(v);
        if(remoteValue("remote", "incrRotBtn", v)) rightButtons_.incrRotBtn = unsigned(v);
        if(remoteValue("remote", "incrPosBtn", v)) rightButtons_.incrPosBtn = unsigned(v);
        normalizeButtonParams(rightButtons_);
        rightButtonsKnown_ = 1;
        ParameterRegistry::global().save();
        for(auto& w: want) {   // nothing to send for the buttons now
            for(int i=0; i<5; i++) if(!strcmp(w.name, MODES[i])) w.value = rightButtons_.mode[i];
            if(!strcmp(w.name, "incrRotBtn")) w.value = rightButtons_.incrRotBtn;
            if(!strcmp(w.name, "incrPosBtn")) w.value = rightButtons_.incrPosBtn;
        }
        say("Right remote sync: took over its button settings\n");
    }
    int changed = 0;
    bool ok = true;
    // The default password: by its fingerprint, the key itself only if they differ (the link is encrypted).
    const PairingKey& key = MProtocol::defaultPairingKey();
    double rightID;
    if(key.valid && remoteValue("pairing", "keyID", rightID)) {
        if(int32_t(rightID) != int32_t(key.keyID())) {
            Runloop::runloop.excuseOverrun();
            if(interremote_->setRemoteStringParameter(node, "pairing", "key", key.toHex())) { changed++; say("Right remote sync: password sent\n"); }
            else { say("Right remote sync: sending the password failed\n"); ok = false; }
        }
    } else if(key.valid) say("Right remote sync: it has no pairing.keyID (older firmware?), password not sent\n");
    for(auto& w: want) {
        const RemoteParameter* rp = nullptr;
        for(auto& g: groups) if(g.name == w.group) for(auto& p: g.parameters) if(p.name == w.name) rp = &p;
        if(rp == nullptr) { say("Right remote sync: it has no %s.%s (older firmware?), skipped\n", w.group, w.name); continue; }
        if(fabs(rp->asDouble() - w.value) < 1e-6) continue;
        Runloop::runloop.excuseOverrun();
        if(interremote_->setRemoteParameter(node, w.group, w.name, w.value)) changed++;
        else { say("Right remote sync: setting %s.%s failed\n", w.group, w.name); ok = false; }
    }
    if(changed > 0) {
        Runloop::runloop.excuseOverrun();
        if(!interremote_->saveRemoteParameters(node)) { say("Right remote sync: saving failed\n"); ok = false; }
    }
    say("Right remote sync: %d setting(s) changed%s\n", changed, ok ? "" : ", not complete -- will retry");
    return ok;
}


// ---- Parameters (ParameterRegistry) ----

// NVS namespace of its own, so parameter keys can't collide with the protocol storage keys.
static const char* PARAM_NAMESPACE = "params";

int RemoteSubsys::paramRead(const std::string& key, void* data, size_t maxSize) {
    nvs_handle_t handle;
    if(nvs_open(PARAM_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) return -1;   // nothing stored yet
    size_t size = maxSize;
    esp_err_t err = nvs_get_blob(handle, key.c_str(), data, &size);
    nvs_close(handle);
    return err == ESP_OK ? int(size) : -1;
}

bool RemoteSubsys::paramWrite(const std::string& key, const void* data, size_t size) {
    nvs_handle_t handle;
    if(nvs_open(PARAM_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) return false;
    esp_err_t err = nvs_set_blob(handle, key.c_str(), data, size);
    if(err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    if(err != ESP_OK) bb::printf("Error (%s) writing parameters \"%s\"\n", esp_err_to_name(err), key.c_str());
    return err == ESP_OK;
}

static const char* paramTypeName(bb::rmt::Parameter::Type t) {
    switch(t) {
    case bb::rmt::Parameter::TYPE_BOOL: return "bool";
    case bb::rmt::Parameter::TYPE_INT: return "int";
    case bb::rmt::Parameter::TYPE_FLOAT: return "float";
    case bb::rmt::Parameter::TYPE_STRING: return "string";
    default: return "?";
    }
}

// One line per parameter: name, type, bounds (or max length for strings), value, flags, help.
// Shared by local parameters and those retrieved from another node.
static void printParameterLine(ConsoleStream* stream, const std::string& name, bb::rmt::Parameter::Type type,
                               bool hasMin, bool hasMax, ParameterValue min, ParameterValue max, uint8_t maxLen,
                               const std::string& valueStr, bool readOnly, bool secret, const std::string& help) {
    std::string bounds;
    char buf[64];
    if(type == bb::rmt::Parameter::TYPE_STRING) {
        snprintf(buf, sizeof(buf), "max %u chars", (unsigned)maxLen);
        bounds = buf;
    } else if(hasMin || hasMax) {
        auto fmt = [type](ParameterValue v) {
            char b[24];
            if(type == bb::rmt::Parameter::TYPE_FLOAT) snprintf(b, sizeof(b), "%g", v.f);
            else snprintf(b, sizeof(b), "%ld", (long)v.i);
            return std::string(b);
        };
        bounds = "[" + (hasMin ? fmt(min) : std::string("")) + ".." + (hasMax ? fmt(max) : std::string("")) + "]";
    }
    std::string value = secret ? "****" : (type == bb::rmt::Parameter::TYPE_STRING ? "\"" + valueStr + "\"" : valueStr);
    std::string flags;
    if(readOnly) flags += " read-only";
    if(secret) flags += " secret";
    stream->printf("  %-17s %-6s %-14s = %s%s%s%s\n", name.c_str(), paramTypeName(type), bounds.c_str(),
                   value.c_str(), flags.c_str(), help.empty() ? "" : "   # ", help.c_str());
}

static void printParameter(bb::rmt::Parameter& p, ConsoleStream* stream) {
    printParameterLine(stream, p.name(), p.type(), p.hasMin(), p.hasMax(), p.minValue(), p.maxValue(), p.maxLength(),
                       p.valueString(), p.isReadOnly(), p.isSecret(), p.helpText());
}

// Parameters of another node. Help texts aren't transmitted.
static void printRemoteParameter(const RemoteParameter& p, ConsoleStream* stream) {
    std::string valueStr;
    if(p.type == bb::rmt::Parameter::TYPE_STRING) {
        valueStr = p.stringValue;
    } else {
        char b[24];
        if(p.type == bb::rmt::Parameter::TYPE_FLOAT) snprintf(b, sizeof(b), "%g", p.value.f);
        else if(p.type == bb::rmt::Parameter::TYPE_BOOL) snprintf(b, sizeof(b), "%s", p.value.i ? "true" : "false");
        else snprintf(b, sizeof(b), "%ld", (long)p.value.i);
        valueStr = b;
    }
    printParameterLine(stream, p.name, p.type, p.hasMin, p.hasMax, p.min, p.max, p.maxLength(),
                       valueStr, p.readOnly, p.secret, "");
}

// Find a paired node of proto by name or address string.
bool RemoteSubsys::findPairedNode(Protocol* proto, const std::string& nameOrAddr, NodeDescription& node) {
    for(const NodeDescription& nd: proto->pairedNodes()) {
        if(nd.name == nameOrAddr || nd.addr.toString() == nameOrAddr) { node = nd; return true; }
    }
    return false;
}

Result RemoteSubsys::handleParamsCommand(const std::vector<String>& words, ConsoleStream* stream) {
    ParameterRegistry& reg = ParameterRegistry::global();
    if(words.size() < 2) return RES_CMD_INVALID_ARGUMENT_COUNT;

    if(words[1] == "list") {
        if(words.size() > 3) return RES_CMD_INVALID_ARGUMENT_COUNT;
        bool found = false;
        for(uint8_t gi=0; gi<reg.numGroups(); gi++) {
            ParameterGroup* g = reg.groupAt(gi);
            if(words.size() == 3 && g->name() != words[2].c_str()) continue;
            found = true;
            stream->printf("%s (%u parameters)\n", g->name().c_str(), (unsigned)g->numParameters());
            for(uint8_t pi=0; pi<g->numParameters(); pi++) printParameter(*g->parameterAt(pi), stream);
        }
        if(!found) stream->printf(words.size() == 3 ? "No group \"%s\".\n" : "No parameters.\n", words.size() == 3 ? words[2].c_str() : "");
        return RES_OK;
    }

    if(words[1] == "set") {
        if(words.size() < 5) return RES_CMD_INVALID_ARGUMENT_COUNT;
        bb::rmt::Parameter* p = reg.find(words[2].c_str(), words[3].c_str());
        if(p == nullptr) {
            stream->printf("No parameter \"%s\" in group \"%s\" -- try \"params list\".\n", words[3].c_str(), words[2].c_str());
            return RES_PARAM_NO_SUCH_PARAMETER;
        }
        // strings may contain spaces: take the rest of the line
        std::string value = words[4].c_str();
        for(size_t i=5; i<words.size(); i++) value += std::string(" ") + words[i].c_str();
        if(p->isReadOnly()) {
            stream->printf("%s.%s is read-only.\n", words[2].c_str(), words[3].c_str());
            return RES_PARAM_INVALID_VALUE;
        }
        bool ok = (p->type() == bb::rmt::Parameter::TYPE_STRING) ? p->setString(value) : p->setFromString(value);
        if(!ok) {
            stream->printf("Invalid value \"%s\" for %s.%s (%s).\n", value.c_str(), words[2].c_str(), words[3].c_str(),
                           p->description().c_str());
            return RES_PARAM_INVALID_VALUE;
        }
        printParameter(*p, stream);
        stream->printf("Not saved yet -- \"params save\" to keep it.\n");
        return RES_OK;
    }

    if(words[1] == "save") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
        if(!reg.save()) { stream->printf("Saving parameters failed.\n"); return RES_CMD_FAILURE; }
        stream->printf("Saved %u groups.\n", (unsigned)reg.numGroups());
        return RES_OK;
    }

    if(words[1] == "load") {
        if(words.size() != 2) return RES_CMD_INVALID_ARGUMENT_COUNT;
        if(!loadParams()) { stream->printf("Loading parameters failed (nothing stored?).\n"); return RES_CMD_FAILURE; }
        applyButtonParams();
        stream->printf("Loaded.\n");
        return RES_OK;
    }

    if(words[1] == "query") {
        if(words.size() < 4 || words.size() > 5) return RES_CMD_INVALID_ARGUMENT_COUNT;
        Protocol *proto = (words[2]=="current" ? current_ : (words[2]=="inter" ? interremote_ : nullptr));
        if(proto == nullptr) {
            stream->printf("Unknown protocol \"%s\" (current or inter).\n", words[2].c_str());
            return RES_CMD_INVALID_ARGUMENT;
        }
        NodeDescription node;
        if(!findPairedNode(proto, words[3].c_str(), node)) {
            stream->printf("No paired node \"%s\" -- try \"info %s\".\n", words[3].c_str(), words[2].c_str());
            return RES_CMD_INVALID_ARGUMENT;
        }

        stream->printf("Retrieving parameters from %s... ", std::string(node.name).c_str());
        bb::Runloop::runloop.excuseOverrun();    // waits for replies over the network
        if(!proto->retrieveParameters(node)) {
            stream->printf("failed (not reachable, or the protocol doesn't support parameters).\n");
            return RES_SUBSYS_COMM_ERROR;
        }
        stream->printf("done.\n");

        bool found = false;
        for(const RemoteParameterGroup& g: proto->remoteParameters(node.addr)) {
            if(words.size() == 5 && g.name != words[4].c_str()) continue;
            found = true;
            stream->printf("%s (%u parameters)\n", g.name.c_str(), (unsigned)g.parameters.size());
            for(const RemoteParameter& p: g.parameters) printRemoteParameter(p, stream);
        }
        if(!found) stream->printf(words.size() == 5 ? "No group \"%s\".\n" : "No parameters.\n", words.size() == 5 ? words[4].c_str() : "");
        return RES_OK;
    }

    if(words[1] == "rset" || words[1] == "rsave") {
        bool isSet = (words[1] == "rset");
        if(isSet ? words.size() < 7 : words.size() != 4) return RES_CMD_INVALID_ARGUMENT_COUNT;
        Protocol *proto = (words[2]=="current" ? current_ : (words[2]=="inter" ? interremote_ : nullptr));
        if(proto == nullptr) {
            stream->printf("Unknown protocol \"%s\" (current or inter).\n", words[2].c_str());
            return RES_CMD_INVALID_ARGUMENT;
        }
        NodeDescription node;
        if(!findPairedNode(proto, words[3].c_str(), node)) {
            stream->printf("No paired node \"%s\" -- try \"info %s\".\n", words[3].c_str(), words[2].c_str());
            return RES_CMD_INVALID_ARGUMENT;
        }
        bb::Runloop::runloop.excuseOverrun();    // waits for replies over the network

        if(!isSet) {
            if(!proto->saveRemoteParameters(node)) {
                stream->printf("Saving parameters on %s failed (not reachable, or we're not paired as configurator).\n",
                               std::string(node.name).c_str());
                return RES_SUBSYS_COMM_ERROR;
            }
            stream->printf("Parameters saved on %s.\n", std::string(node.name).c_str());
            return RES_OK;
        }

        // The set needs the parameter's type from the cache; fill it if this node hasn't been queried yet.
        std::string group = words[4].c_str(), name = words[5].c_str();
        auto findCached = [&]() -> const RemoteParameter* {
            for(const RemoteParameterGroup& g: proto->remoteParameters(node.addr)) {
                if(g.name != group) continue;
                for(const RemoteParameter& p: g.parameters) if(p.name == name) return &p;
            }
            return nullptr;
        };
        if(findCached() == nullptr && !proto->retrieveParameters(node)) {
            stream->printf("Retrieving parameters from %s failed.\n", std::string(node.name).c_str());
            return RES_SUBSYS_COMM_ERROR;
        }
        const RemoteParameter* p = findCached();
        if(p == nullptr) {
            stream->printf("%s has no parameter %s.%s -- try \"params query\".\n", std::string(node.name).c_str(),
                           group.c_str(), name.c_str());
            return RES_PARAM_NO_SUCH_PARAMETER;
        }
        if(p->readOnly) {
            stream->printf("%s.%s is read-only.\n", group.c_str(), name.c_str());
            return RES_PARAM_INVALID_VALUE;
        }

        // strings may contain spaces: take the rest of the line
        std::string value = words[6].c_str();
        for(size_t i=7; i<words.size(); i++) value += std::string(" ") + words[i].c_str();

        bool ok;
        if(p->type == bb::rmt::Parameter::TYPE_STRING) {
            ok = proto->setRemoteStringParameter(node, group, name, value);
        } else {
            double v;
            if(p->type == bb::rmt::Parameter::TYPE_BOOL && (value == "true" || value == "yes" || value == "on")) v = 1;
            else if(p->type == bb::rmt::Parameter::TYPE_BOOL && (value == "false" || value == "no" || value == "off")) v = 0;
            else {
                char* end = nullptr;
                v = strtod(value.c_str(), &end);
                if(end == value.c_str() || *end != '\0') {
                    stream->printf("\"%s\" is not a number.\n", value.c_str());
                    return RES_PARAM_INVALID_VALUE;
                }
            }
            ok = proto->setRemoteParameter(node, group, name, v);
        }
        if(!ok) {
            stream->printf("Setting %s.%s on %s failed (out of bounds, not reachable, or we're not paired as configurator).\n",
                           group.c_str(), name.c_str(), std::string(node.name).c_str());
            return RES_PARAM_INVALID_VALUE;
        }

        // read back what the node has now
        if(proto->retrieveParameterValues(node) && (p = findCached()) != nullptr) printRemoteParameter(*p, stream);
        stream->printf("Not saved on %s yet -- \"params rsave %s %s\" to keep it.\n", std::string(node.name).c_str(),
                       words[2].c_str(), words[3].c_str());
        return RES_OK;
    }

    stream->printf("Unknown params command \"%s\" (list, set, save, load, query, rset, rsave).\n", words[1].c_str());
    return RES_CMD_UNKNOWN_COMMAND;
}
