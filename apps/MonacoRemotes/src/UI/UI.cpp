#include "UI/UI.h"

static const uint8_t BATTERY_W = 20;   // top bar: the battery symbol (the fill says enough, no percentage)
#include "UI/Icons.h"
#include <algorithm>
#include "Todo/RRemote.h"
#include "RemoteSubsys.h"

UI UI::ui;

UI::UI() {
    message_ = make_shared<MessageWidget>();
    message_->setTitle("?");

    remoteVisL_ = make_shared<RemoteVisWidget>();
    remoteVisL_->setRepresentsLeftRemote(true);
    remoteVisL_->setName("Left");
    remoteVisR_ = make_shared<RemoteVisWidget>();
    remoteVisR_->setRepresentsLeftRemote(false);
    remoteVisR_->setName("Right");

    droidVis_ = make_shared<DroidVisWidget>();
    droidVis_->setName("Droid");

    mainVis_ = make_shared<RotaWidget>();
    mainVis_->addWidget(remoteVisL_);
    mainVis_->addWidget(remoteVisR_);
    mainVis_->addWidget(droidVis_);
    //mainVis_->showFirst();

    // Top bar: title on the left (scrolls if too long), battery on the right. Both draw their part of the
    // accent separator line below.
    const Theme& theme = Theme::current();
    battery_ = make_shared<BatteryWidget>();
    battery_->setSize(BATTERY_W, Display::CHAR_HEIGHT);
    battery_->setPosition(Display::DISPLAY_WIDTH - BATTERY_W, 0);
    battery_->setFrameColor(theme.accent);

    topLabel_ = make_shared<Label>();
    topLabel_->setSize(Display::DISPLAY_WIDTH - BATTERY_W, Display::CHAR_HEIGHT);
    topLabel_->setPosition(0, 0);
    topLabel_->setFrameType(Label::FRAME_BOTTOM);
    topLabel_->setFrameColor(theme.accent);
    topLabel_->setJustification(Label::LEFT_JUSTIFIED, Label::VER_CENTERED);
    topLabel_->setClipsText();
    topLabel_->setTitle("Top Label");

    lockedLabel_ = make_shared<Label>();
    lockedLabel_->setSize(Display::DISPLAY_WIDTH - BATTERY_W, Display::CHAR_HEIGHT);
    lockedLabel_->setPosition(0, 0);
    lockedLabel_->setFrameType(Label::FRAME_BOTTOM);
    lockedLabel_->setFrameColor(theme.accent);
    lockedLabel_->setBackgroundColor(Display::DARKBLUE);
    lockedLabel_->setTitle("LOCKED");
  
    bottomLabel_ = make_shared<Label>();
    bottomLabel_->setSize(Display::DISPLAY_WIDTH, Display::CHAR_HEIGHT+4);
    bottomLabel_->setPosition(0, Display::DISPLAY_HEIGHT-Display::CHAR_HEIGHT-3);
    bottomLabel_->setJustification(Label::LEFT_JUSTIFIED, Label::BOTTOM_JUSTIFIED);
    bottomLabel_->setFrameType(Label::FRAME_TOP);
    bottomLabel_->setFrameColor(theme.accent);
    bottomLabel_->setTitle("");
  
    // Bottom bar: current protocol, then link quality for the other remote and the droid.
    // (No bar for our own link -- if that's dead, we have bigger problems.)
    protocolIcon_ = make_shared<ProtocolIconWidget>();
    protocolIcon_->setSize(25, 11);
    protocolIcon_->setPosition(2, Display::DISPLAY_HEIGHT - 12);
    rightSignal_ = make_shared<SignalWidget>();
    droidSignal_ = make_shared<SignalWidget>();
    int sx = 29;
    for(auto& sig: {rightSignal_, droidSignal_}) {
        sig->setSize(25, 12);
        sig->setPosition(sx, Display::DISPLAY_HEIGHT - 12);
        sx += 27;
    }
    rightSignal_->setChar('R');
    droidSignal_->setChar('D');
  
    valueDialog_ = make_shared<Dialog>();
    valueDialog_->setTitle("Hi! :-)");
    valueDialog_->setValue(5);
    valueDialog_->setRange(0, 10);  

    mixCurveDialog_ = make_shared<MixCurveDialog>();
    mixDiagram_ = make_shared<MixDiagramWidget>();
    confirmDialog_ = make_shared<ConfirmDialog>();
    buttonModeDialog_ = make_shared<ButtonModeDialog>();
    paramEditDialog_ = make_shared<ParamEditDialog>();
    channelDialog_ = make_shared<ChannelDialog>();
}

void UI::start() {
    populateMenus();
    showMain();
    drawGUI();
    delay(10);
    if(mainWidget_ != nullptr)
        mainWidget_->setNeedsFullRedraw();
    protocolIcon_->setNeedsFullRedraw();
    droidSignal_->setNeedsFullRedraw();
    rightSignal_->setNeedsFullRedraw();
    topLabel_->setNeedsFullRedraw();
    bottomLabel_->setNeedsFullRedraw();
}

void UI::setMainWidget(Widget* widget) {
    mainWidget_ = widget;
    if(widget == nullptr) {
        setTopTitle("No main");
        return;
    }

    mainWidget_->setPosition(Display::MAIN_X, Display::MAIN_Y);
    mainWidget_->setSize(Display::MAIN_WIDTH, Display::MAIN_HEIGHT);
    Input::inst.clearCallbacks();
    mainWidget_->takeInputFocus();
    mainWidget_->setNeedsFullRedraw();
    mainWidget_->setNeedsContentsRedraw();

    setTopTitle(mainWidget_->name());
}

// ---- Menu structure (doc/menu-structure.md): the current droid setup, the stored setups, the remotes.
//
// A "setup" is a stored protocol: a transport, the paired droid and its mixes. The droid of a setup is its paired
// receiver; on the left remote the partner remote is paired as a transmitter, so this holds even when the droid
// shares the interremote protocol ("default").

static bool isMonaco(ProtocolType t) {
    return t == MONACO_XBEE || t == MONACO_ESPNOW || t == MONACO_UDP || t == MONACO_BLE;
}

static const char* transportName(ProtocolType t) {
    switch(t) {
    case MONACO_XBEE: return "XBee";
    case MONACO_ESPNOW: return "ESP-NOW";
    case MONACO_UDP: return "UDP";
    case MONACO_BLE: return "BLE";
    case SPHERO_BLE: return "Sphero";
    case DROIDDEPOT_BLE: return "Droid Depot";
    default: return "?";
    }
}

static std::vector<NodeDescription> receiversOf(Protocol* p) {
    std::vector<NodeDescription> v;
    if(p != nullptr) for(auto& n: p->pairedNodes()) if(n.isReceiver) v.push_back(n);
    return v;
}

//! The droids of the current setup.
static std::vector<NodeDescription> currentDroids() { return receiversOf(RemoteSubsys::inst.currentProtocol()); }

//! The partner remote, if one is paired.
static bool partnerRemote(NodeDescription& node) {
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    if(inter == nullptr) return false;
    for(auto& n: inter->pairedNodes()) if(n.isTransmitter) { node = n; return true; }
    return false;
}

static bool isInterremoteName(const std::string& name) { return name == RemoteSubsys::INTERREMOTE_PROTOCOL_NAME; }

//! What the menus call a stored setup: its name -- except "default" (the remotes' link), which is called after its
//! droid.
static String setupLabel(const std::string& name) {
    if(!isInterremoteName(name)) return String(name.c_str());
    auto droids = receiversOf(RemoteSubsys::inst.interremoteProtocol());
    return droids.empty() ? String("Remotes") : String(std::string(droids[0].name).c_str());
}

static bool setupNameTaken(const std::string& name) {
    if(isInterremoteName(name)) return true;
    auto names = ProtocolFactory::storedProtocolNames();
    return std::find(names.begin(), names.end(), name) != names.end();
}

//! `base` cut to the storage name length, with -2, -3, ... if it's taken.
static std::string uniqueSetupName(std::string base) {
    if(base.empty()) base = "Droid";
    std::string name = base.substr(0, NAME_MAXLEN);
    for(int i = 2; setupNameTaken(name) && i < 100; i++) {
        std::string suffix = "-" + std::to_string(i);
        name = base.substr(0, NAME_MAXLEN - suffix.size()) + suffix;
    }
    return name;
}

static std::string trimmed(const String& s) { String t = s; t.trim(); return std::string(t.c_str()); }

//! Store the current setup under `name` and erase it under its old name. Storing also makes it the last used one.
static bool renameCurrentSetup(const std::string& name) {
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    if(cur == nullptr || cur == RemoteSubsys::inst.interremoteProtocol()) return false;
    std::string old = cur->storageName();
    if(name == old) return true;
    bool wasStored = !old.empty() && setupNameTaken(old);
    if(!RemoteSubsys::inst.storeCurrent(name)) return false;
    if(wasStored) ProtocolFactory::eraseProtocol(old);
    return ProtocolFactory::commit();
}

//! The name dialog: `title`, prefilled with `value`; onOK gets the trimmed name, unless it's empty.
void UI::showNameDialog(const String& title, const String& value, std::function<void(const std::string&)> onOK) {
    valueDialog_->setTitle(title);
    valueDialog_->setPrintable(false);
    valueDialog_->setMaxLen(NAME_MAXLEN);
    valueDialog_->setValue(value);
    valueDialog_->setCancelCallback(nullptr);
    valueDialog_->setOKCallback([this, onOK](Dialog* d) {
        std::string name = trimmed(d->valueString());
        if(name.empty()) { showMessage("Invalid name", 2000, Display::LIGHTRED1); return; }
        onOK(name);
    });
    showDialog(valueDialog_.get());
}

static const unsigned PASSWORD_MAXLEN = 32;
static const unsigned PASSWORD_MIN_RECOMMENDED = 10;

void UI::showPasswordDialog(const String& title, std::function<void(const std::string&)> onOK) {
    valueDialog_->setTitle(title);
    valueDialog_->setPrintable(true);
    valueDialog_->setMaxLen(PASSWORD_MAXLEN);
    valueDialog_->setValue("");
    valueDialog_->setCancelCallback(nullptr);
    valueDialog_->setOKCallback([this, onOK](Dialog* d) {
        std::string pw = trimmed(d->valueString());
        if(pw.empty()) { showMessage("No password", 2000, Display::LIGHTRED1); return; }
        onOK(pw);
    });
    showDialog(valueDialog_.get());
}

// The default password: droids built with it pair with one press; the right remote gets it too.
void UI::showDefaultPasswordDialog() {
    showPasswordDialog("Default password", [this](const std::string& pw) {
        showMessage("Please wait");
        bb::Runloop::runloop.excuseOverrun();
        if(!RemoteSubsys::inst.setPassword(pw)) { showMessage("Storing failed", 2000, Display::LIGHTRED1); return; }
        if(pw.size() < PASSWORD_MIN_RECOMMENDED) showMessage("Password set\nShort -- choose\na longer one", 3000, Display::YELLOW);
        else showMessage("Password set", 1500, Display::LIGHTGREEN1);
    });
}

// Main menu: the current droid (or "New droid..." if there is none), the stored setups, the remotes.
void UI::populateMainMenu(Menu* menu) {
    menu->clear();
    menu->setName("Main Menu");
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    if(cur != nullptr && !currentDroids().empty()) {
        menu->addSubmenu(setupLabel(cur->storageName()) + "...", [this](Menu* m) { populateDroidMenu(m); }, nullptr, &Icons::DROID);
    } else {
        menu->addSubmenu("New droid...", [this](Menu* m) { populateNewDroidMenu(m); }, nullptr, &Icons::NEW);
    }
    menu->addSubmenu("Droids...", [this](Menu* m) { populateDroidsMenu(m); }, nullptr, &Icons::DROIDS);
    menu->addSubmenu("Remotes...", [this](Menu* m) { populateRemotesMenu(m); }, nullptr, &Icons::REMOTES);
}

// The current setup's droid: mixing, parameters, channel, info, rename, unpair.
void UI::populateDroidMenu(Menu* menu) {
    menu->clear();
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    if(cur == nullptr) return;
    menu->setName(setupLabel(cur->storageName()));
    auto droids = currentDroids();

    // Mixing and Parameters: straight to the droid if there is one, else pick it first.
    if(droids.size() == 1) {
        NodeDescription n = droids[0];
        menu->addSubmenu("Mixing...", [this, n](Menu* m) { populateMappingMenu(m, n); }, nullptr, &Icons::MIX);
    } else {
        menu->addSubmenu("Mixing...", [this, droids](Menu* m) {
            m->clear();
            m->setName("Mixing");
            for(auto& n: droids) m->addSubmenu(String(n.name), [this, n](Menu* mm) { populateMappingMenu(mm, n); }, nullptr, &Icons::DROID);
        }, nullptr, &Icons::MIX);
    }
    if(isMonaco(cur->protocolType())) {
        if(droids.size() == 1) {
            NodeDescription n = droids[0];
            menu->addSubmenu("Parameters...", [this, cur, n](Menu* m) { populateNodeVariablesMenu(m, cur, n); }, nullptr, &Icons::VARIABLES);
        } else {
            menu->addSubmenu("Parameters...", [this, cur, droids](Menu* m) {
                m->clear();
                m->setName("Params");
                for(auto& n: droids) m->addSubmenu(String(n.name), [this, cur, n](Menu* mm) { populateNodeVariablesMenu(mm, cur, n); }, nullptr, &Icons::DROID);
            }, nullptr, &Icons::VARIABLES);
        }
    }
    if(cur->supportsChannelChange()) {
        // A droid on the remotes' own link moves with them.
        String link = (cur == inter) ? "All" : "Droid";
        menu->addEntry("Channel...", [this, cur, link](Widget*) { showChannelDialog(cur, link); }, false, &Icons::CHANNEL);
    }
    menu->addEntry("Info...", [this](Widget*) { showSetupInfo(); }, false, &Icons::INFO);
    if(cur != inter) {
        menu->addEntry("Rename...", [this, menu](Widget*) {
            Protocol* c = RemoteSubsys::inst.currentProtocol();
            showNameDialog("Rename to", String(c->storageName().c_str()), [this, menu](const std::string& name) {
                if(name != RemoteSubsys::inst.currentProtocol()->storageName() && setupNameTaken(name)) {
                    showMessage("Name taken", 2000, Display::LIGHTRED1);
                } else if(!renameCurrentSetup(name)) {
                    showMessage("Renaming failed", 2000, Display::LIGHTRED1);
                } else {
                    showMessage("Renamed", 1000, Display::LIGHTGREEN1);
                }
                menu->enter();   // new name in the title
            });
        }, false, &Icons::RENAME);
    }
    menu->addEntry("Unpair...", [this, menu, droids](Widget*) {
        String what = droids.size() == 1 ? String(droids[0].name) : String("droids");
        showConfirmDialog(String("Unpair ") + what + "?", "Yes", "No", [this, menu, droids](bool yes) {
            if(!yes) return;
            Protocol* c = RemoteSubsys::inst.currentProtocol();
            bool ok = true;
            for(auto& n: droids) if(!c->unpairFrom(n)) ok = false;   // stored by the unpairing callback
            showMessage(ok ? "Unpaired" : "Unpairing failed", 2000, ok ? Display::LIGHTGREEN1 : Display::LIGHTRED1);
            menu->back();   // the main menu offers "New droid..." now
        });
    }, false, &Icons::UNPAIR);
}

// Info: the setup, its transport and channel, and every node paired in it (R/T/C: receiver, transmitter,
// configurator).
void UI::showSetupInfo() {
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    if(cur == nullptr) return;
    String s = setupLabel(cur->storageName()) + "\n" + transportName(cur->protocolType());
    if(cur->supportsChannelChange()) s += String(" ch") + String(cur->currentChannel());
    if(cur == RemoteSubsys::inst.interremoteProtocol()) s += "\n(remotes' link)";
    s += "\n";
    for(auto& n: cur->pairedNodes()) {
        s += "\n";
        s += n.isReceiver ? "R " : n.isTransmitter ? "T " : n.isConfigurator ? "C " : "? ";
        s += String(n.name);
        NodeVersion v;   // droids: library and firmware version (a short wait if one doesn't answer)
        if(n.isReceiver) bb::Runloop::runloop.excuseOverrun();
        if(n.isReceiver && cur->retrieveVersion(n, v)) {
            s += String("\n  ") + String(int(v.libMajor)) + "." + String(int(v.libMinor)) + "." + String(int(v.libPatch));
            if(!v.firmware.empty()) s += String(" fw ") + v.firmware.c_str();
        }
    }
    if(cur->pairedNodes().empty()) s += "\nNothing paired";
    showMessage(s, 5000);
}

// Stored setups: select one to use it; New droid, Copy, Delete. "default" only shows up if a droid shares the
// remotes' link. Icons: the transport; the current setup is green.
void UI::addSetupEntries(Menu* menu, std::function<void(const std::string&)> action) {
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    std::string curName = cur != nullptr ? cur->storageName() : "";
    std::vector<std::string> names = ProtocolFactory::storedProtocolNames();
    bool interDroid = !receiversOf(RemoteSubsys::inst.interremoteProtocol()).empty();
    for(auto& name: names) {
        ProtocolType type = INVALID_PROTOCOL;
        if(isInterremoteName(name)) {
            if(!interDroid) continue;
            type = RemoteSubsys::inst.interremoteProtocol()->protocolType();
        } else {
            ProtocolDescription d;
            if(ProtocolFactory::describeStoredProtocol(name, d)) type = d.type;
        }
        std::string n = name;
        auto entry = menu->addEntry(setupLabel(name), [action, n](Widget*) { action(n); }, false, Icons::transportIcon(type));
        if(name == curName) menu->setEntryColor(entry, Display::LIGHTGREEN1);
    }
}

void UI::populateDroidsMenu(Menu* menu) {
    menu->clear();
    menu->setName("Droids");
    showMessage("Please wait");
    bb::Runloop::runloop.excuseOverrun();
    addSetupEntries(menu, [this, menu](const std::string& name) {
        Protocol* cur = RemoteSubsys::inst.currentProtocol();
        if(cur != nullptr && cur->storageName() == name) { menu->back(); return; }
        // A setup of the remotes' own transport can't be loaded beside them (one protocol per transport).
        ProtocolDescription d;
        Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
        if(!isInterremoteName(name) && ProtocolFactory::describeStoredProtocol(name, d) && d.type == inter->protocolType()) {
            showMessage(String("Uses the remotes' ") + transportName(d.type) + " link", 2000, Display::LIGHTRED1);
            return;
        }
        showMessage(String("Loading ") + setupLabel(name) + "...");
        if(!RemoteSubsys::inst.loadCurrent(name)) {
            showMessage("Loading failed", 2000, Display::LIGHTRED1);
            menu->enter();
            return;
        }
        menu->back();   // the main menu, with the new droid on top
    });
    menu->addSubmenu("New droid...", [this](Menu* m) { populateNewDroidMenu(m); }, nullptr, &Icons::NEW);
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    if(cur != nullptr && cur != RemoteSubsys::inst.interremoteProtocol() && setupNameTaken(cur->storageName())) {
        menu->addEntry("Copy...", [this, menu](Widget*) {
            Protocol* c = RemoteSubsys::inst.currentProtocol();
            showNameDialog("Copy as", String(uniqueSetupName(c->storageName()).c_str()), [this, menu](const std::string& name) {
                if(setupNameTaken(name)) { showMessage("Name taken", 2000, Display::LIGHTRED1); return; }
                // storeCurrent() renames the current setup: from now on, changes go to the copy.
                if(!RemoteSubsys::inst.storeCurrent(name) || !ProtocolFactory::commit()) {
                    showMessage("Copying failed", 2000, Display::LIGHTRED1);
                } else {
                    showMessage(String("Now using ") + name.c_str(), 2000, Display::LIGHTGREEN1);
                }
                menu->enter();
            });
        }, false, &Icons::COPY);
    }
    menu->addSubmenu("Delete...", [this](Menu* m) { populateDeleteMenu(m); }, nullptr, &Icons::DELETE);
}

// Every stored setup, the current one in green. Deleting the current one switches to "default" (the remotes'
// link, with its droid if one is paired there).
void UI::populateDeleteMenu(Menu* menu) {
    menu->clear();
    menu->setName("Delete");
    showMessage("Please wait");
    bb::Runloop::runloop.excuseOverrun();
    addSetupEntries(menu, [this, menu](const std::string& name) {
        if(isInterremoteName(name)) {
            // The remotes' link stays; its droid goes.
            showMessage("Unpair it in its menu", 2000);
            return;
        }
        showConfirmDialog(String("Delete ") + name.c_str() + "?", "Yes", "No", [this, menu, name](bool yes) {
            if(!yes) return;
            Protocol* cur = RemoteSubsys::inst.currentProtocol();
            bool wasCurrent = cur != nullptr && cur->storageName() == name;
            if(wasCurrent) {
                cur->setStorageName("");   // so nothing stores it again under its old name
                RemoteSubsys::inst.loadCurrent(RemoteSubsys::INTERREMOTE_PROTOCOL_NAME);
            }
            if(!ProtocolFactory::eraseProtocol(name) || !ProtocolFactory::commit()) {
                showMessage("Deleting failed", 2000, Display::LIGHTRED1);
            } else {
                showMessage("Deleted", 1000, Display::LIGHTGREEN1);
            }
            menu->enter();
        });
    });
}

// New droid: pick the transport, then the droid. On the remotes' own transport the droid joins their link
// ("default"); otherwise a new setup is made, named after the droid. Backing out before pairing goes back to the
// setup that was current before.
void UI::populateNewDroidMenu(Menu* menu) {
    menu->clear();
    menu->setName("New droid");
    static const ProtocolType TYPES[] = { MONACO_XBEE, MONACO_ESPNOW, MONACO_UDP, DROIDDEPOT_BLE, SPHERO_BLE };
    for(ProtocolType t: TYPES) {
        menu->addSubmenu(transportName(t), [this, t](Menu* m) { populateDiscoveredDroids(m, t); }, nullptr, Icons::transportIcon(t));
    }
}

void UI::populateDiscoveredDroids(Menu* menu, ProtocolType type) {
    menu->clear();
    menu->setName(transportName(type));
    menu->setBackCallback(nullptr);
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    Protocol* cur = RemoteSubsys::inst.currentProtocol();
    if(inter == nullptr) return;
    std::string previous = (cur != nullptr && cur != inter) ? cur->storageName() : RemoteSubsys::INTERREMOTE_PROTOCOL_NAME;
    bool previousStored = isInterremoteName(previous) || setupNameTaken(previous);

    showMessage("Please wait");
    bb::Runloop::runloop.excuseOverrun();
    Protocol* p = nullptr;
    bool switched = false;
    if(type == inter->protocolType()) {
        if(cur != inter) { RemoteSubsys::inst.loadCurrent(RemoteSubsys::INTERREMOTE_PROTOCOL_NAME); switched = true; }
        p = inter;
    } else {
        p = RemoteSubsys::inst.createProtocol(type);
        switched = true;
    }
    if(p == nullptr) {
        showMessage(String("Can't start ") + transportName(type), 2000, Display::LIGHTRED1);
        if(switched && previousStored) RemoteSubsys::inst.loadCurrent(previous);
        return;
    }
    // Back without pairing: the previous setup again (a new one was never stored).
    auto paired = std::make_shared<bool>(false);
    if(switched && previousStored) {
        // Copies first: entering the parent repopulates it, which destroys this menu and this callback.
        menu->setBackCallback([menu, previous, paired]() {
            Menu* m = menu;
            std::string prev = previous;
            if(!*paired) RemoteSubsys::inst.loadCurrent(prev);
            if(m->parent() != nullptr) m->parent()->enter();
            else UI::ui.showMain();
        });
    }

    showMessage("Searching...");
    bb::Runloop::runloop.excuseOverrun();
    if(!p->discoverNodes()) { showMessage("Search failed", 2000, Display::LIGHTRED1); return; }
    int num = 0;
    for(unsigned i = 0; i < p->numDiscoveredNodes(); i++) {
        const NodeDescription n = p->discoveredNode(i);
        if(!n.isReceiver) continue;
        num++;
        if(p->isPaired(n.addr)) {
            menu->addEntry(String("*") + n.name, [this](Widget*) { showMessage("Already paired", 2000); }, false, &Icons::DROID);
            continue;
        }
        menu->addEntry(String(n.name), [this, menu, p, inter, n, paired](Widget*) {
            pairDroid(menu, p, inter, n, paired, true);
        }, false, &Icons::DROID);
    }
    if(num == 0) menu->addEntry("None found", [](Widget*) {}, false, &Icons::INFO);
}

void UI::pairDroid(Menu* menu, Protocol* p, Protocol* inter, const NodeDescription& n, std::shared_ptr<bool> paired, bool mayAsk) {
    showMessage("Pairing...");
    bb::Runloop::runloop.excuseOverrun();
    if(p != inter) p->setStorageName(uniqueSetupName(std::string(n.name)));   // the pairing stores it under this name
    if(!p->pairWith(n)) {
        // A droid with another Monaco protocol version: say which side needs an update
        bb::rmt::ProtocolType t = p->protocolType();
        bool monaco = t == MONACO_XBEE || t == MONACO_ESPNOW || t == MONACO_BLE || t == MONACO_UDP || t == MONACO_SAT;
        MProtocol::PairingError e = monaco ? ((MProtocol*)p)->lastPairingError() : MProtocol::PAIRING_ERROR_NONE;
        if(e == MProtocol::PAIRING_ERROR_PEER_TOO_OLD) showMessage("Pairing failed\nDroid firmware\ntoo old", 3000, Display::LIGHTRED1);
        else if(e == MProtocol::PAIRING_ERROR_PEER_TOO_NEW) showMessage("Pairing failed\nUpdate this\nremote", 3000, Display::LIGHTRED1);
        else if(e == MProtocol::PAIRING_ERROR_PEER_NO_KEY) showMessage("Droid has\nno password", 3000, Display::LIGHTRED1);
        else if(e == MProtocol::PAIRING_ERROR_WRONG_PASSWORD || e == MProtocol::PAIRING_ERROR_NO_KEY) {
            if(!mayAsk) { showMessage("Wrong password", 2000, Display::LIGHTRED1); return; }
            // Another builder's droid, or no default password yet: its password, for this pairing only.
            showMessage(e == MProtocol::PAIRING_ERROR_NO_KEY ? "No default\npassword" : "Droid uses\nanother\npassword", 2000, Display::YELLOW);
            NodeDescription node = n;
            showPasswordDialog(String("Password for ") + n.name, [this, menu, p, inter, node, paired](const std::string& pw) {
                showMessage("Please wait");
                bb::Runloop::runloop.excuseOverrun();   // PBKDF2 takes about a second
                ((MProtocol*)p)->setNextPairingPassword(pw);
                pairDroid(menu, p, inter, node, paired, false);
            });
        }
        else showMessage("Pairing failed", 2000, Display::LIGHTRED1);
        return;
    }
    *paired = true;
    menu->setBackCallback(nullptr);
    if(p == inter) {
        showMessage("Paired", 1500, Display::LIGHTGREEN1);
        UI::ui.mainMenu_->enter();
        return;
    }
    // Stored already; OK in the name dialog renames it.
    showNameDialog("Name", String(p->storageName().c_str()), [this](const std::string& name) {
        Protocol* c = RemoteSubsys::inst.currentProtocol();
        if(name != c->storageName() && setupNameTaken(name)) showMessage(String("Name taken, kept ") + c->storageName().c_str(), 2000, Display::LIGHTRED1);
        else if(!renameCurrentSetup(name)) showMessage("Storing failed", 2000, Display::LIGHTRED1);
        UI::ui.mainMenu_->enter();
    });
}

// The remotes: their buttons and shared settings, the link's channel, the partner remote's parameters, pairing.
void UI::populateRemotesMenu(Menu* menu) {
    menu->clear();
    menu->setName("Remotes");
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    menu->addSubmenu("Button Mode...", [this](Menu* m) { populateButtonModeMenu(m); }, nullptr, &Icons::BUTTONS);
    menu->addEntry("LED Brightness...", [this](Widget*) { showLEDBrightnessDialog(); }, false, &Icons::LED);
    menu->addEntry("Joystick Deadband...", [this](Widget*) { showJoyDeadbandDialog(); }, false, &Icons::DEADBAND);
    menu->addEntry("Password...", [this](Widget*) { showDefaultPasswordDialog(); }, false, &Icons::KEY);
    if(inter != nullptr && inter->supportsChannelChange()) {
        String link = (inter == RemoteSubsys::inst.currentProtocol()) ? "All" : "Remotes";
        menu->addEntry("Channel...", [this, inter, link](Widget*) { showChannelDialog(inter, link); }, false, &Icons::CHANNEL);
    }
    NodeDescription partner;
    if(partnerRemote(partner)) {
        if(isMonaco(inter->protocolType())) {
            menu->addSubmenu("Parameters...", [this, inter, partner](Menu* m) { populateNodeVariablesMenu(m, inter, partner); }, nullptr, &Icons::VARIABLES);
        }
        menu->addEntry(String("Unpair ") + partner.name + "...", [this, menu, inter, partner](Widget*) {
            showConfirmDialog(String("Unpair remote ") + partner.name + "?", "Yes", "No", [this, menu, inter, partner](bool yes) {
                if(!yes) return;
                bool ok = inter->unpairFrom(partner);   // stored by the unpairing callback
                showMessage(ok ? "Unpaired" : "Unpairing failed", 2000, ok ? Display::LIGHTGREEN1 : Display::LIGHTRED1);
                menu->enter();
            });
        }, false, &Icons::UNPAIR);
    } else {
        menu->addSubmenu("Pair remote...", [this](Menu* m) { populatePairRemoteMenu(m); }, nullptr, &Icons::PAIR);
    }
}

void UI::populatePairRemoteMenu(Menu* menu) {
    menu->clear();
    menu->setName("Pair remote");
    Protocol* inter = RemoteSubsys::inst.interremoteProtocol();
    if(inter == nullptr) return;
    showMessage("Searching...");
    bb::Runloop::runloop.excuseOverrun();
    if(!inter->discoverNodes()) { showMessage("Search failed", 2000, Display::LIGHTRED1); return; }
    int num = 0;
    for(unsigned i = 0; i < inter->numDiscoveredNodes(); i++) {
        const NodeDescription n = inter->discoveredNode(i);
        if(!n.isTransmitter) continue;
        num++;
        if(inter->isPaired(n.addr)) {
            menu->addEntry(String("*") + n.name, [this](Widget*) { showMessage("Already paired", 2000); }, false, &Icons::REMOTES);
            continue;
        }
        menu->addEntry(String(n.name), [this, menu, inter, n](Widget*) {
            showMessage("Pairing...");
            bb::Runloop::runloop.excuseOverrun();
            if(inter->pairWith(n)) showMessage("Paired", 2000, Display::LIGHTGREEN1);   // stored by the pairing callback
            else showMessage("Pairing failed", 2000, Display::LIGHTRED1);
            menu->back();
        }, false, &Icons::REMOTES);
    }
    if(num == 0) menu->addEntry("None found", [](Widget*) {}, false, &Icons::INFO);
}

// Retrieves the node's parameters over the network every time the menu is entered.
void UI::populateNodeVariablesMenu(Menu* menu, Protocol* proto, const NodeDescription& n) {
    menu->clear();
    menu->setName(String(n.name));
    showMessage("Retrieving...");
    bb::Runloop::runloop.excuseOverrun();
    if(!proto->retrieveParameters(n)) {
        showMessage("Retrieving failed", 2000, Display::LIGHTRED1);
        return;
    }
    const auto& groups = proto->remoteParameters(n.addr);
    for(uint8_t gi=0; gi<groups.size(); gi++) {
        menu->addSubmenu(String(groups[gi].name.c_str()), [proto, n, gi](Menu* m) {
            UI::ui.populateVariableGroupMenu(m, proto, n, gi);
        }, nullptr, &Icons::VARIABLES);
    }
    if(groups.empty()) menu->addEntry("No parameters", [](Widget*) {}, false, &Icons::INFO);
}

static String remoteValueString(const RemoteParameter& p) {
    char buf[24];
    switch(p.type) {
    case bb::rmt::Parameter::TYPE_BOOL: return p.value.i ? "On" : "Off";
    case bb::rmt::Parameter::TYPE_FLOAT: snprintf(buf, sizeof(buf), "%g", p.value.f); return buf;
    case bb::rmt::Parameter::TYPE_STRING: return p.secret ? String("****") : String(("\"" + p.stringValue + "\"").c_str());
    default: snprintf(buf, sizeof(buf), "%ld", (long)p.value.i); return buf;
    }
}

// One entry per variable, "name=value", from the cache filled when the node menu was entered.
void UI::populateVariableGroupMenu(Menu* menu, Protocol* proto, const NodeDescription& n, uint8_t group) {
    menu->clear();
    const auto& groups = proto->remoteParameters(n.addr);
    if(group >= groups.size()) return;
    const RemoteParameterGroup& g = groups[group];
    menu->setName(String(g.name.c_str()));
    for(uint8_t pi=0; pi<g.parameters.size(); pi++) {
        const RemoteParameter& p = g.parameters[pi];
        menu->addEntry(String(p.name.c_str()) + "=" + remoteValueString(p), [this, menu, proto, n, group, pi](Widget*) {
            editRemoteVariable(menu, proto, n, group, pi);
        });
    }
}

// Edit dialog for one variable. OK sets it on the node and asks the node to save (user interfaces save on OK),
// then shows the group again with the values read back from the node.
void UI::editRemoteVariable(Menu* groupMenu, Protocol* proto, const NodeDescription& n, uint8_t group, uint8_t index) {
    const auto& groups = proto->remoteParameters(n.addr);
    if(group >= groups.size() || index >= groups[group].parameters.size()) return;
    RemoteParameter p = groups[group].parameters[index];   // copy: the cache may be refreshed below

    if(p.readOnly) { showMessage(String(p.name.c_str()) + " is read-only", 2000); return; }
    if(p.type == bb::rmt::Parameter::TYPE_STRING) { showMessage("Edit strings on the console", 2000); return; }

    using bb::rmt::Parameter;
    paramEditDialog_->setup(String(p.name.c_str()), p.type, p.asDouble(),
                            p.hasMin, Parameter::toDouble(p.type, p.min), p.hasMax, Parameter::toDouble(p.type, p.max),
                            Parameter::toDouble(p.type, p.step));
    paramEditDialog_->setOKCallback([this, groupMenu, proto, n, group, index](double value) {
        showMessage("Setting...");
        bb::Runloop::runloop.excuseOverrun();
        if(!proto->setRemoteParameter(n, group, index, value)) {
            showMessage("Setting failed", 2000, Display::LIGHTRED1);
        } else if(!proto->saveRemoteParameters(n)) {
            showMessage("Saving failed", 2000, Display::LIGHTRED1);
        } else {
            showMessage("Saved", 1000, Display::LIGHTGREEN1);
        }
        proto->retrieveParameterValues(n);
        groupMenu->enter();   // repopulate from the refreshed cache
    });
    showDialog(paramEditDialog_.get());
}

void UI::showChannelDialog(Protocol* proto, const String& linkName) {
    channelDialog_->setup(proto, linkName);
    showDialog(channelDialog_.get());
}

// Button Mode: the left remote's buttons, and on the left remote also the right remote's (stored here, sent there).
void UI::populateButtonModeMenu(Menu* menu) {
    menu->clear();
    menu->setName("Button Mode");
    menu->addSubmenu("Left remote...", [this](Menu* m) { populateButtonList(m, false); }, nullptr, &Icons::REMOTE_LEFT);
    menu->addSubmenu("Right remote...", [this](Menu* m) { populateButtonList(m, true); }, nullptr, &Icons::REMOTE_RIGHT);
}

// Function buttons; the icon shows each one's mode and whether it does incremental rotation or translation.
// Left: parameter group "remote" (btnNMode, incrRotBtn, incrPosBtn); right: the same names in "rightbtn",
// sent to the right remote. Saved on OK.
void UI::populateButtonList(Menu* menu, bool right) {
    menu->clear();
    menu->setName(right ? "Right Buttons" : "Left Buttons");
    static const struct { Input::Button btn; const char* name; } BUTTONS[] = {
        {Input::BUTTON_1, "Button 1"}, {Input::BUTTON_2, "Button 2"}, {Input::BUTTON_3, "Button 3"},
        {Input::BUTTON_4, "Button 4"}, {Input::BUTTON_JOY, "Joy Btn"},
    };
    auto modeOf = [right](Input::Button b) { return right ? RemoteSubsys::inst.rightButtonMode(b) : Input::inst.buttonMode(b); };
    auto fnOf = [right](Input::Button b) { return right ? RemoteSubsys::inst.rightButtonFunction(b) : RemoteSubsys::inst.buttonFunction(b); };
    for(auto& b: BUTTONS) {
        Input::Button btn = b.btn;
        String name = b.name;
        bool toggle = modeOf(btn) == Input::BUTTON_MODE_TOGGLE;
        RemoteSubsys::ButtonFunction fn = fnOf(btn);
        menu->addEntry(name, [this, menu, btn, name, right, modeOf, fnOf](Widget*) {
            buttonModeDialog_->setup(name, fnOf(btn), modeOf(btn));
            buttonModeDialog_->setOKCallback([this, menu, btn, right](RemoteSubsys::ButtonFunction fn, Input::ButtonMode mode) {
                // Each function is on at most one button: checking it here moves it from any other button.
                bool ok = right ? RemoteSubsys::inst.setRightButtonFunction(btn, mode, fn)
                                : RemoteSubsys::inst.setButtonFunction(btn, mode, fn);
                if(!ok) showMessage("Storing failed", 2000, Display::LIGHTRED1);
                menu->enter();   // repopulate, so the icons are current
            });
            showDialog(buttonModeDialog_.get());
        }, false, Icons::buttonIcon(toggle, fn == RemoteSubsys::FUNCTION_INC_ROT, fn == RemoteSubsys::FUNCTION_INC_POS));
    }
}

void UI::populateMappingMenu(Menu* menu, const NodeDescription& n) {
    menu->clear();
    menu->setName(std::string(n.name).c_str());

    Protocol* current = RemoteSubsys::inst.currentProtocol();
    if(current == nullptr) return;

    Transmitter* tx = current->transmitter();
    if(tx == nullptr) return;

    bb::printf("Showing mapping menu for %s\n", String(n.name).c_str());

    if(current->receiverSideMixing()) {
        showMessage("Retrieving Inputs...", 0);
        if(current->retrieveInputs(n) == false) {
            showMessage("Failed", 2000, Display::LIGHTRED1);
            return;
        }
    }

    MixManager* mgr = &(current->mixManager(n.addr));
    for(unsigned int i=0; i<current->numInputs(n.addr); i++) {
        String title = current->inputName(n.addr, i).c_str();
        
        if(mgr->hasMixForInput(i)) {
            title = title + "*";
        }

        String inputName = current->inputName(n.addr, i).c_str();
        menu->addEntry(title, [this, menu, current, tx, mgr, i, inputName](Widget* w) {
            mixDiagram_->setup(menu, current, tx, mgr, i, inputName);
            setMainWidget(mixDiagram_.get());
            setTopTitle(inputName);
        });
    }
}

void UI::showMenu(const shared_ptr<Menu>& menu) {
    setMainWidget(menu.get());
    menu->resetCursor();
}
  
void UI::showMain() {
    mainVis_->showFirst();
    setMainWidget(mainVis_.get());
    Input::inst.setConfirmShortPressCallback([this]{ mainMenu_->enter(); });
    Input::inst.setConfirmLongPressCallback([]{UI::ui.toggleLockFaceButtons();});
}

void UI::populateMenus() {
    mainMenu_ = make_shared<Menu>();
    mainMenu_->setEnterCallback([this](Menu* m) { populateMainMenu(m); });   // rebuilt each time: the droid changes

#if 0
    mainMenu_.setName("Main Menu");

    pairMenu_.setName("Pair");
    leftRemoteMenu_.setName("Left Remote");
    rightRemoteMenu_.setName("Right Remote");
    bothRemotesMenu_.setName("Both Remotes");
    droidMenu_.setName("Droid");
    
    mainMenu_.clear();
    mainMenu_.addEntry("Config...", [=]() {showMenu(&configMenu_);});
#if 0
    if(!RRemote::remote.droidAddress().isZero()) mainMenu_.addEntry("Droid...", [=]() { showMenu(&droidMenu_); });
    mainMenu_.addEntry("Left Remote...", [=]() { showMenu(&leftRemoteMenu_); });
    if(!RRemote::remote.otherRemoteAddress().isZero()) mainMenu_.addEntry("Right Remote...", [=]() { showMenu(&rightRemoteMenu_); });
    mainMenu_.addEntry("Both Remotes...", [=](){showMenu(&bothRemotesMenu_);});
    mainMenu_.addEntry("Pair...", [=]() { showMenu(&pairMenu_); });
#endif
    mainMenu_.addEntry("<--", [=]() { showMain(); });

    configMenu_.clear();
    configMenu_.setName("Config");
    for(auto& n: ProtocolFactory::storedProtocolNames()) {
        if(n=="inter") 
            configMenu_.addEntry("D-O", [=]() {RemoteSubsys::inst.loadCurrent(n);});
        else
            configMenu_.addEntry(String(n.c_str()), [=]() {RemoteSubsys::inst.loadCurrent(n);});
    }
    configMenu_.addEntry("<--", [=]() { showMenu(&mainMenu_); });

    pairMenu_.clear();
    pairMenu_.addEntry("Right Remote...", [=]() { showPairRemoteMenu(); });
    pairMenu_.addEntry("Droid...", [=]() { showPairDroidMenu(); });
    pairMenu_.addEntry("<--", [=]() { showMenu(&mainMenu_); });

    droidMenu_.clear();
    droidMenu_.addEntry("<--", [=]() {showMenu(&mainMenu_);});

    lRIncrRotMenu_.clear();
    lRIncrRotMenu_.setName("Incr Rotation");
    lRIncrRotMenu_.addEntry("Disable", [=]{setIncrRotButtonCB(Input::BUTTON_NONE, true);showMain();}, Input::BUTTON_NONE);
    lRIncrRotMenu_.addEntry("Button 1", [=]{setIncrRotButtonCB(Input::BUTTON_1, true);showMain();}, Input::BUTTON_1);
    lRIncrRotMenu_.addEntry("Button 2", [=]{setIncrRotButtonCB(Input::BUTTON_2, true);showMain();}, Input::BUTTON_2);
    lRIncrRotMenu_.addEntry("Button 3", [=]{setIncrRotButtonCB(Input::BUTTON_3, true);showMain();}, Input::BUTTON_3);
    lRIncrRotMenu_.addEntry("Button 4", [=]{setIncrRotButtonCB(Input::BUTTON_4, true);showMain();}, Input::BUTTON_4);
    lRIncrRotMenu_.addEntry("<--", [=]{showMenu(&leftRemoteMenu_);});
    lRIncrRotMenu_.highlightWidgetsWithTag(RRemote::remote.incrRotButton(PACKET_SOURCE_LEFT_REMOTE));

    rRIncrRotMenu_.clear();
    rRIncrRotMenu_.setName("Incr Rotation");
    rRIncrRotMenu_.addEntry("Disable", [=]{setIncrRotButtonCB(Input::BUTTON_NONE, false);showMain();}, Input::BUTTON_NONE);
    rRIncrRotMenu_.addEntry("Button 1", [=]{setIncrRotButtonCB(Input::BUTTON_1, false);showMain();}, Input::BUTTON_1);
    rRIncrRotMenu_.addEntry("Button 2", [=]{setIncrRotButtonCB(Input::BUTTON_2, false);showMain();}, Input::BUTTON_2);
    rRIncrRotMenu_.addEntry("Button 3", [=]{setIncrRotButtonCB(Input::BUTTON_3, false);showMain();}, Input::BUTTON_3);
    rRIncrRotMenu_.addEntry("Button 4", [=]{setIncrRotButtonCB(Input::BUTTON_4, false);showMain();}, Input::BUTTON_4);
    rRIncrRotMenu_.addEntry("<--", [=]{showMenu(&rightRemoteMenu_);});
    rRIncrRotMenu_.highlightWidgetsWithTag(RRemote::remote.incrRotButton(PACKET_SOURCE_RIGHT_REMOTE));

    leftRemoteMenu_.clear();
    leftRemoteMenu_.addEntry("Incr Rot...", [=]{showMenu(&lRIncrRotMenu_);});
    leftRemoteMenu_.addEntry("Calib Joystick", [=]{RRemote::remote.startCalibration();});
    leftRemoteMenu_.addEntry("Set Primary", [=]{RRemote::remote.setLeftIsPrimary(true);showMain();}, 
                             (RRemote::remote.primary() == PACKET_SOURCE_LEFT_REMOTE)?1:0);
    leftRemoteMenu_.addEntry("Factory Reset", [=]{RRemote::remote.factoryReset();});
    leftRemoteMenu_.addEntry("<--", [=]() {showMenu(&mainMenu_);});
    leftRemoteMenu_.highlightWidgetsWithTag(1);

    rightRemoteMenu_.clear();
    rightRemoteMenu_.addEntry("Incr Rot...", [=]{showMenu(&rRIncrRotMenu_);});
    rightRemoteMenu_.addEntry("Calib Joystick", [=]{RRemote::remote.sendStartCalibration();});
    rightRemoteMenu_.addEntry("Set Primary", [=]{RRemote::remote.setLeftIsPrimary(false);showMain();}, 
                              (RRemote::remote.primary() == PACKET_SOURCE_LEFT_REMOTE)?0:1);
    rightRemoteMenu_.addEntry("Factory Reset", [=]() {RRemote::remote.sendFactoryReset();});
    rightRemoteMenu_.addEntry("<--", [=]() {showMenu(&mainMenu_);});
    rightRemoteMenu_.highlightWidgetsWithTag(1);

    bothRemotesMenu_.clear();
    bothRemotesMenu_.addEntry("LED Level", [=]{showLEDBrightnessDialog();});
    bothRemotesMenu_.addEntry("Joy Deadband", [=]{showJoyDeadbandDialog();});
    bothRemotesMenu_.addEntry("Send Repeats", [=]{showSendRepeatsDialog();});
    bothRemotesMenu_.addEntry("<--", [=]() {showMenu(&mainMenu_);});
#endif
}

void UI::drawGUI(int part) {
    // part 0..3 draws a quarter (one per runloop cycle, so a single cycle doesn't carry the whole screen over
    // the display UART); -1 draws everything.
    if(part < 0 || part == 1) {
        if(Input::inst.faceButtonsLocked()) {
            lockedLabel_->draw();
        } else {
            topLabel_->draw();
        }
        // The right remote's screen shows the right remote's battery (empty while it doesn't send)
        bool rightShown = mainWidget_ == mainVis_.get() && mainVis_->index() == 1;
        battery_->setLevel(rightShown ? remoteVisR_->otherBattery() : Input::inst.battery);
        battery_->draw();
        droidSignal_->draw();   // the two signal bars in different cycles: a bar change is ~5 display commands
    }
    if(part < 0 || part == 2) {
        bottomLabel_->draw();
        if(RemoteSubsys::inst.currentProtocol() != nullptr) protocolIcon_->setType(RemoteSubsys::inst.currentProtocol()->protocolType());
        protocolIcon_->draw();
    }
    if(part < 0 || part == 3) {
        rightSignal_->draw();
    }
    if(part < 0 || part == 0) {
        if(dialog_ != nullptr) dialog_->draw();
        else if(mainWidget_ != NULL) mainWidget_->draw();
    }
    needsScreensaverRedraw_ = true;
}

void UI::drawScreensaver() {
    if(needsScreensaverRedraw_) {
        Display::display.rect(0, 0, Display::DISPLAY_WIDTH, Display::DISPLAY_HEIGHT, Display::BLACK, true);
        topLabel_->setNeedsFullRedraw();
        battery_->setNeedsFullRedraw();
        bottomLabel_->setNeedsFullRedraw();
        protocolIcon_->setNeedsFullRedraw();
        rightSignal_->setNeedsFullRedraw();
        droidSignal_->setNeedsFullRedraw();
        if(dialog_ != nullptr) dialog_->setNeedsFullRedraw();
        if(mainWidget_ != nullptr) mainWidget_->setNeedsFullRedraw();
        needsScreensaverRedraw_ = false;
    }
}

void UI::setTopTitle(const String& title) {
    if(topLabel_ != nullptr){
        topLabel_->setTitle(title);
    } else {
        bb::printf("top label is NULL\n");
    }
}  



void UI::setIncrRotButtonCB(Input::Button button, bool left) {
    if(left) {
        if(RRemote::remote.incrRotButton(PACKET_SOURCE_LEFT_REMOTE) == button) return;
        Input::inst.setIncrementalRot(button);
        RRemote::remote.setIncrRotButton(PACKET_SOURCE_LEFT_REMOTE, button);
        lRIncrRotMenu_->highlightWidgetsWithTag(button);
        RRemote::remote.storeParams();
    } else {
        Input::Button tempBtn = RRemote::remote.incrRotButton(PACKET_SOURCE_RIGHT_REMOTE);
        if(tempBtn == button) return;
        RRemote::remote.setIncrRotButton(PACKET_SOURCE_RIGHT_REMOTE, button);
        rRIncrRotMenu_->highlightWidgetsWithTag(button);
        if(RRemote::remote.sendConfigToRightRemote() != RES_OK) {
            // couldn't send to right remote -- roll back to old setting
            RRemote::remote.setIncrRotButton(PACKET_SOURCE_RIGHT_REMOTE, tempBtn);
        } else {
            RRemote::remote.storeParams();
        }
    }
    needsMenuRebuild_ = true;
}
       
    
void UI::showMessage(const String& msg, unsigned int delayms, uint8_t color) {
    message_->setTitle(msg);
    message_->setForegroundColor(color);
    message_->setFrameColor(color);
    message_->draw();
    if(delayms != 0) delay(delayms);
    // Long messages grow beyond the main area and cover the top and bottom bars.
    setNeedsFullRedrawAll();
}

void UI::setNeedsFullRedrawAll() {
    topLabel_->setNeedsFullRedraw();
    battery_->setNeedsFullRedraw();
    lockedLabel_->setNeedsFullRedraw();
    bottomLabel_->setNeedsFullRedraw();
    protocolIcon_->setNeedsFullRedraw();
    rightSignal_->setNeedsFullRedraw();
    droidSignal_->setNeedsFullRedraw();
    if(dialog_ != nullptr) dialog_->setNeedsFullRedraw();
    if(mainWidget_ != nullptr) mainWidget_->setNeedsFullRedraw();
}
  
void UI::showDialog(Widget* dialog) {
    if(dialog == nullptr) return;

    dialog_ = dialog;
    dialog_->setNeedsFullRedraw();
    dialog_->takeInputFocus();
}
  
void UI::showMixCurveDialog(const Interpolator& inter, std::function<void(const Interpolator&)> onOK) {
    mixCurveDialog_->setInterpolator(inter);
    mixCurveDialog_->setCancelCallback(nullptr);
    mixCurveDialog_->setOKCallback([onOK](MixCurveDialog* d) { if(onOK) onOK(d->interpolator()); });
    showDialog(mixCurveDialog_.get());
}

void UI::showConfirmDialog(const String& question, const String& yes, const String& no, std::function<void(bool)> cb) {
    confirmDialog_->setQuestion(question);
    confirmDialog_->setAnswers(yes, no);
    confirmDialog_->setCallback(cb);
    showDialog(confirmDialog_.get());
}

void UI::hideDialog() {
    dialog_ = nullptr;
    setNeedsFullRedrawAll();
    if(mainWidget_ != nullptr) mainWidget_->takeInputFocus();
}
  
// A setting both remotes have (Remote Config menu): edit the local parameter, save, and send it to the right
// remote (RemoteSubsys::requestRightSync() -- now, or when it is reachable again).
void UI::editSharedParameter(const char* group, const char* name, const String& title) {
    bb::rmt::Parameter* p = bb::rmt::ParameterRegistry::global().find(group, name);
    if(p == nullptr) { showMessage(String("No ") + group + "." + name, 2000, Display::LIGHTRED1); return; }
    using bb::rmt::Parameter;
    paramEditDialog_->setup(title, p->type(), Parameter::toDouble(p->type(), p->value()),
                            p->hasMin(), Parameter::toDouble(p->type(), p->minValue()),
                            p->hasMax(), Parameter::toDouble(p->type(), p->maxValue()),
                            Parameter::toDouble(p->type(), p->stepValue()));
    paramEditDialog_->setOKCallback([this, p](double value) {
        if(!p->set(value)) { showMessage("Value not accepted", 2000, Display::LIGHTRED1); return; }
        if(!bb::rmt::ParameterRegistry::global().save()) { showMessage("Saving failed", 2000, Display::LIGHTRED1); return; }
        RemoteSubsys::inst.requestRightSync();
        showMessage("Saved", 1000, Display::LIGHTGREEN1);
    });
    showDialog(paramEditDialog_.get());
}

void UI::showLEDBrightnessDialog() { editSharedParameter("display", "ledBrightness", "LED Bright."); }

void UI::showJoyDeadbandDialog() { editSharedParameter("input", "joyDeadband", "Joy Deadband"); }
  
// Send repeats are gone: XBee MAC acknowledgements and retries do that job (BBRemotes TASK-xbee-acks.md).
void UI::showSendRepeatsDialog() { showMessage("Not needed: radio retries", 2000); }

void UI::showCalibration(PacketSource source) {
    switch(source) {
    case PACKET_SOURCE_LEFT_REMOTE:
        mainVis_->showIndex(0);
        remoteVisL_->crosshair()->setMinMax(1024, 4096-1024, 1024, 4096-1024);
        remoteVisL_->crosshair()->showMinMaxRect();
        remoteVisL_->crosshair()->setMinMaxRectColor(Display::RED);
        setTopTitle("Calib L");
        showMain();
        break;
    case PACKET_SOURCE_RIGHT_REMOTE:
        mainVis_->showIndex(1);
        remoteVisR_->crosshair()->setMinMax(1024, 4096-1024, 1024, 4096-1024);
        remoteVisR_->crosshair()->showMinMaxRect();
        remoteVisR_->crosshair()->setMinMaxRectColor(Display::RED);
        setTopTitle("Calib R");
        showMain();
        break;
    default:
        bb::printf("Error: showCalibration() called with argument %d\n", source);
    }
}

void UI::hideCalibration(PacketSource source) {
    switch(source) {
    case PACKET_SOURCE_LEFT_REMOTE:
        remoteVisL_->crosshair()->showMinMaxRect(false);
        break;
    case PACKET_SOURCE_RIGHT_REMOTE:
        remoteVisR_->crosshair()->showMinMaxRect(false);
        break;
    default:
        bb::printf("Error: showCalibration() called with argument %d\n", source);        
    }
}

void UI::setSeqnumState(bb::PacketSource source, bool active) {
    switch(source) {
    case PACKET_SOURCE_DROID: droidSignal_->setActive(active); break;
    case PACKET_SOURCE_LEFT_REMOTE: break;   // no bar for our own link
    case PACKET_SOURCE_RIGHT_REMOTE:
    default: rightSignal_->setActive(active); break;
    }
}

void UI::setNoComm(bb::PacketSource source, bool nocomm) {
    switch(source) {
        case PACKET_SOURCE_DROID:
            if(nocomm) droidSignal_->setNoComm();
            droidVis_->reset();
            break;
        case PACKET_SOURCE_LEFT_REMOTE:
            break;
        case PACKET_SOURCE_RIGHT_REMOTE:
        default:
            if(nocomm) rightSignal_->setNoComm();
            break;
        }
}

void UI::updateLeftSeqnum(uint8_t seqnum) {
    // No bar for our own link any more; the bottom bar shows the protocol instead.
}

UI::LinkStats UI::rightLinkStats(bool reset) {
    LinkStats s = rightStats_;
    if(reset) { rightStats_ = LinkStats(); rightStats_.sinceMs = millis(); }
    return s;
}

void UI::updateRightSeqnum(uint8_t seqnum) {
    unsigned long diff = WRAPPEDDIFF(seqnum, lastRightSeqnum_, 8);
    rightStats_.received++;
    if(diff>1) {
        rightStats_.missed += diff-1;
        missedRight_ += diff-1;
    }
    lastRightSeqnum_ = seqnum;
    reportMissed();
    rightSignal_->packetReceived(seqnum, 8);
}


void UI::visualizeFromTelemetry(Protocol* proto, const NodeAddr& addr, uint8_t seqnum, const Telemetry& telem) {
    // No loss count here: a node numbers all its packets in one sequence, not per recipient, so a droid that
    // also talks to others shows gaps that aren't losses. Several senders: only compare within one.
    if(addr == lastDroidAddr_) droidSignal_->packetReceived(seqnum, 8);
    lastDroidAddr_ = addr;
    lastDroidSeqnum_ = seqnum;

    droidVis_->visualizeFromTelemetry(telem);

    // The droid's E-stop is latched: say so, and again every few seconds (no delay: the loop must keep running)
    static bool wasLatched = false;
    static unsigned long lastShown = 0;
    if(telem.estopLatched && (!wasLatched || millis() - lastShown > 3000)) {
        showMessage("E-STOP\nlatched", 0, Display::LIGHTRED1);
        lastShown = millis();
    } else if(!telem.estopLatched && wasLatched) {
        setNeedsFullRedrawAll();
    }
    wasLatched = telem.estopLatched;

    // Another remote drives the droid: we are ignored until we take over by holding any button (2 s)
    static bool wasInactive = false;
    static unsigned long lastInactiveShown = 0;
    if(!telem.activeTransmitter && !telem.estopLatched && (!wasInactive || millis() - lastInactiveShown > 5000)) {
        showMessage("Not active\nHold any\nbutton 2s", 0, Display::YELLOW);
        lastInactiveShown = millis();
    } else if(telem.activeTransmitter && wasInactive) {
        setNeedsFullRedrawAll();
    }
    wasInactive = !telem.activeTransmitter;
}

void UI::reportMissed() {
    if(missedRight_ == 0) return;
    if(millis() - lastMissedReportMs_ < 10000) return;
    lastMissedReportMs_ = millis();
    bb::printf("Right remote: %lu packets missed since the last report (\"rss linkstats\" for details)\n", missedRight_);
    missedRight_ = 0;
}

void UI::toggleLockFaceButtons() {
    bb::printf("toggle lock face buttons\n");
    if(Input::inst.faceButtonsLocked()) {
        bb::printf("Unlocking!\n");
        Input::inst.setFaceButtonsLocked(false);
        topLabel_->setNeedsFullRedraw();
    } else {
        bb::printf("Locking!\n");
        Input::inst.setFaceButtonsLocked(true);
        lockedLabel_->setNeedsFullRedraw();
    }
}