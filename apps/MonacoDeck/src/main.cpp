/*
  Monaco Deck -- drive Monaco droids from a PC or handheld (ROG Ally, Steam Deck) with a gamepad.

  One executable: the gamepad is read with SDL3, the UI is Dear ImGui, and BBRemotes runs in its own thread
  (Link) that sends at 25 Hz. Transports: UDP (droid or SimBridge on Wi-Fi) or a SatBridge on a serial port
  (ESP-NOW droids).

    MonacoDeck [--sat <serial device> [--sat-bridge <radio> [--sat-channel <n>]] | --ble | --droiddepot | --sphero] [--if <ip> | --loopback] [--name <node name>] [--fullscreen | --windowed] [--layout auto|gamepad|mouse]
    MonacoDeck --headless [--pair <droid name>] [--seconds <n>] [--script <file>] [transport options]   (tests, no window)
    --state <file> (headless): keep the pairing in this file; --expect-model <name> (headless): exit 4 unless the droid
    tells this model before --seconds are up (tests the model query, e.g. with a droid that comes up after the Deck).
    --script (also in window mode, instead of the gamepad, from pairing on): instead of the demo signal, timed inputs from a file (for tests on real droids: everything neutral
    unless the script sets it), and a log of base telemetry and all channels; see runScript().
    Window mode also takes --pair <droid> (pair at start), --demo (test signal instead of the gamepad),
    --screenshot <file.bmp> (save the window after --screenshot-after seconds, default 5), --seconds <n> and
    --model <model.urdf|file.obj|file.stl>, --settings connection|mappings|parameters|model (open the settings window on
    that tab), --channel <group.name>=<value> (a fixed telemetry value for the model, e.g. legs.mode=1 shows R2-D2 in
    3-leg stance; repeatable), --camera <azimuth>[,<elevation>] (start view, degrees; 0 = from the right side, 90 =
    from the front), --about (open the info popup) and --channels (open the Channels window). --version prints the build.
    Plugins (doc/plugins.md): --plugins <folder> loads the plugins there too (repeatable); --plugin-list prints what was
    loaded or refused and exits; --transport <plugin/transport> [--set <key>=<value> ...] drives through a plugin's
    transport (window mode: the first setup with it, a new one if there is none, with these settings).

  Controls: left stick drives, right stick moves the head, A/B/X/Y, L1/R1, left stick click, Start and the
  triggers go to the Monaco button and pot axes. View/Back (or C, or clicking the droid name) opens the connect
  panel; while it is open the droid keeps getting the live input and the menu works by touch or mouse ("Keep
  driving while this window is open", default on) -- or, with that off, the gamepad steers the menu and the droid
  gets neutral values. Without a gamepad:
  WASD = left stick, arrow keys = right stick, 1-4 = A/B/X/Y.
*/
#include "Link.h"
#include "DroidView.h"
#include "ModelAnimator.h"
#include "ModelFiles.h"
#include "SettingsUI.h"
#include "ChannelsUI.h"
#include "CameraFeed.h"
#include "AppIcon.h"
#include "About.h"
#include "Skin.h"
#include "Plugins.h"

#include <SDL3/SDL.h>
#include "imgui.h"
#include "SystemFont.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <mutex>
#include <cstring>
#include <string>

// ------------------------------------------------------------------------------------------------
// Options
// ------------------------------------------------------------------------------------------------

struct AppOptions {
    LinkOptions link;
    int fullscreen = -1;      // -1: as saved (default: full screen, except on macOS)
    int layout = -1;          // -1: as saved; else AppPrefs::layout
    bool headless = false;
    std::string satRadio;     // --sat-bridge: the bridge is a Monaco remote, switched into bridge mode with this radio
    int satChannel = 0;
    std::string pairWith;
    std::string password;     // --password: the default password (headless: the only one)
    float seconds = 0;
    bool demo = false;
    bool about = false;       // --about: open the info popup at start (screenshots)
    bool channelsWindow = false;   // --channels: open the Channels window at start (screenshots)
    std::string script;       // headless: timed inputs from this file instead of the demo signal
    bool configTest = false;  // headless: change a mapping and parameters on the paired droid, check, restore
    std::string expectModel;  // headless: fail unless the droid's model (the model query's answer) is this, in time
    std::string screenshot;
    float screenshotAfter = 5;
    std::string model;        // model file to show (overrides the saved choice)
    std::map<std::string, float> channels;   // --channel: fixed telemetry values for the model (previews, screenshots)
    float camAzimuth = NAN, camElevation = NAN;  // --camera: start view (degrees)
    std::string settingsTab;  // open the settings window on this tab at start
    std::string skin;         // --skin: this skin for every droid, not saved (previews, screenshots)
    std::string skinCheck;    // --skin-check: print the skin's warnings, exit 1 if it has any
    std::vector<std::string> pluginDirs;   // --plugins: also load the plugins in this folder (tests, plugin development)
    bool pluginList = false;  // --plugin-list: print the plugins and their transports, exit 1 if one was refused
    std::string transport;    // --transport: a plugin's transport (window mode: through a setup with it)
    std::map<std::string, std::string> transportSettings;   // --set key=value: its settings
};

static ControlInput demoInput(float t);

// A plugin transport's settings: its fields' defaults, then the given values
static DeckSettings pluginSettings(const plugins::Transport& t, const std::map<std::string, std::string>& values) {
    DeckSettings settings;
    for(auto& f: t.t.fields) settings[f.key] = f.defaultValue;
    for(auto& kv: values) settings[kv.first] = kv.second;
    return settings;
}

// The link through a plugin's transport: its protocol, made by ProtocolFactory, configured with these settings
static void usePluginTransport(LinkOptions& lo, const plugins::Transport& t, const DeckSettings& settings) {
    lo.protocol = t.t.type;
    lo.protocolName = t.t.name;
    auto configure = t.t.configure;
    if(configure) lo.configure = [configure, settings](bb::rmt::Protocol* p, std::string& error) { return configure(p, settings, error); };
    else lo.configure = nullptr;
}

static bool parseArgs(int argc, char** argv, AppOptions& o) {
    for(int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&](std::string& v) { if(i + 1 >= argc) return false; v = argv[++i]; return true; };
        std::string v;
        if(a == "--sat" && next(v)) o.link.satDevice = v;
        else if(a == "--sat-bridge" && next(v)) o.satRadio = v;
        else if(a == "--sat-channel" && next(v)) o.satChannel = atoi(v.c_str());
        else if(a == "--ble") o.link.ble = true;
        else if(a == "--droiddepot") o.link.protocol = bb::rmt::DROIDDEPOT_BLE;
        else if(a == "--sphero") o.link.protocol = bb::rmt::SPHERO_BLE;
        else if(a == "--if" && next(v)) o.link.udpInterface = v;
        else if(a == "--loopback") o.link.udpInterface = "127.0.0.1";
        else if(a == "--name" && next(v)) o.link.name = v;
        else if(a == "--fullscreen") o.fullscreen = 1;
        else if(a == "--windowed") o.fullscreen = 0;
        else if(a == "--layout" && next(v)) o.layout = v == "gamepad" ? 1 : v == "mouse" ? 2 : 0;
        else if(a == "--headless") o.headless = true;
        else if(a == "--pair" && next(v)) o.pairWith = v;
        else if(a == "--password" && next(v) && !v.empty()) { o.password = v; o.link.pairingKey = bb::rmt::PairingKey::fromPassword(v); }
        else if(a == "--seconds" && next(v)) o.seconds = atof(v.c_str());
        else if(a == "--demo") o.demo = true;
        else if(a == "--screenshot" && next(v)) o.screenshot = v;
        else if(a == "--screenshot-after" && next(v)) o.screenshotAfter = atof(v.c_str());
        else if(a == "--model" && next(v)) o.model = v;
        else if(a == "--camera" && next(v)) { o.camAzimuth = atof(v.c_str()); if(v.find(',') != std::string::npos) o.camElevation = atof(v.c_str() + v.find(',') + 1); }
        else if(a == "--channel" && next(v) && v.find('=') != std::string::npos) o.channels[v.substr(0, v.find('='))] = atof(v.c_str() + v.find('=') + 1);
        else if(a == "--config-test") o.configTest = true;
        else if(a == "--state" && next(v)) o.link.stateFile = v;        // headless: pairing kept in this file
        else if(a == "--expect-model" && next(v)) o.expectModel = v;
        else if(a == "--script" && next(v)) o.script = v;
        else if(a == "--about") o.about = true;
        else if(a == "--channels") o.channelsWindow = true;
        else if(a == "--version") { printf("Monaco Deck %s\n", about::version()); exit(0); }
        else if(a == "--settings" && next(v)) o.settingsTab = v;
        else if(a == "--skin" && next(v)) o.skin = v;
        else if(a == "--skin-check" && next(v)) o.skinCheck = v;
        else if(a == "--plugins" && next(v)) o.pluginDirs.push_back(v);
        else if(a == "--plugin-list") o.pluginList = true;
        else if(a == "--transport" && next(v)) o.transport = v;
        else if(a == "--set" && next(v) && v.find('=') != std::string::npos) o.transportSettings[v.substr(0, v.find('='))] = v.substr(v.find('=') + 1);
        else { fprintf(stderr, "Unknown option %s\n", a.c_str()); return false; }
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
// Headless mode: for tests and scripts. Pairs with a droid by name and sends a slow sine on the left stick.
// ------------------------------------------------------------------------------------------------

// --config-test: what the settings window does, without the window. Returns the number of failed checks.
static int runConfigTest(Link& link) {
    auto same = [](const bb::rmt::AxisMix& a, const bb::rmt::AxisMix& b) {
        return a.axis1 == b.axis1 && a.axis2 == b.axis2 && a.mixType == b.mixType && a.interp1 == b.interp1 && a.interp2 == b.interp2;
    };
    // until the link has carried out what was asked (busy alone isn't set until the link thread takes the command)
    auto wait = [&] { while(link.status().pending > 0) delay(10); return link.status(); };
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if(!ok) failures++; };

    link.requestInputs();
    LinkStatus st = wait();
    check(st.droid->inputsLoaded && !st.droid->inputs.empty(), "read " + std::to_string(st.droid->inputs.size()) + " inputs");
    if(st.droid->inputs.empty()) return failures + 1;
    bb::rmt::AxisMix original = st.droid->inputs[0].mix, changed(4, bb::rmt::INTERP_LIN_CENTERED_INV, 1, bb::rmt::INTERP_LIN_CENTERED, bb::rmt::MIX_ADD);
    link.requestSetMix(0, changed);
    st = wait();
    check(st.droid->inputs[0].hasMix && same(st.droid->inputs[0].mix, changed), "set mix of " + st.droid->inputs[0].name + ": " + st.message);
    link.requestSetMix(0, original);
    st = wait();
    check(same(st.droid->inputs[0].mix, original), "restored mix of " + st.droid->inputs[0].name);

    link.requestParameters();
    st = wait();
    check(st.droid->paramsLoaded, "read " + std::to_string(st.droid->params.size()) + " parameter groups");
    auto find = [&](const LinkStatus& s, const std::string& g, const std::string& n, int& gi, int& pi) {
        for(gi = 0; gi < (int)s.droid->params.size(); gi++) if(s.droid->params[gi].name == g)
            for(pi = 0; pi < (int)s.droid->params[gi].parameters.size(); pi++) if(s.droid->params[gi].parameters[pi].name == n) return true;
        return false;
    };
    int g, i;
    if(find(st, "drive", "maxSpeed", g, i)) {
        float old = st.droid->params[g].parameters[i].value.f;
        link.requestSetParameter(g, i, 0.8);
        st = wait();
        check(fabsf(st.droid->params[g].parameters[i].value.f - 0.8f) < 1e-4, "set drive.maxSpeed to 0.8: " + st.message);
        link.requestSetParameter(g, i, 5.0);  // out of range: the droid must refuse
        st = wait();
        check(fabsf(st.droid->params[g].parameters[i].value.f - 0.8f) < 1e-4, "out-of-range value refused: " + st.message);
        link.requestSetParameter(g, i, old);
        wait();
    }
    if(find(st, "wifi", "ssid", g, i)) {
        std::string old = st.droid->params[g].parameters[i].stringValue;
        link.requestSetStringParameter(g, i, "TestNet");
        st = wait();
        check(st.droid->params[g].parameters[i].stringValue == "TestNet", "set wifi.ssid: " + st.message);
        link.requestSetStringParameter(g, i, old);
        wait();
    }
    link.requestSaveParameters();
    st = wait();
    check(st.message.find("aved") != std::string::npos, "save: " + st.message);
    return failures;
}

// ------------------------------------------------------------------------------------------------
// Model choice: saved as key=value lines in the app's preferences folder
// ------------------------------------------------------------------------------------------------

static std::mutex dialogMutex;      // the file dialog's callback may come from another thread
static std::string dialogResult;

// legacy: the transport keys of versions before droid setups (Setups::migrate turns them into a setup)
static void loadPrefs(const std::string& file, AppPrefs& m, DroidSetup& legacy, bool& haveLegacy) {
    std::ifstream f(file);
    std::string line;
    while(std::getline(f, line)) {
        size_t eq = line.find('=');
        if(eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if(k == "model") m.appPath = v;
        else if(k == "modelZUp") m.appZUp = v == "1";
        else if(k == "modelTurns") m.appTurns = atoi(v.c_str()) & 3;
        else if(k == "fullscreen") m.fullscreen = v == "1";
        else if(k == "layout") m.layout = atoi(v.c_str()) % 3;
        else if(k == "rightPrimary") m.rightPrimary = v == "1";
        else if(k == "setup") m.current = v;
        else if(k == "transport") {
            legacy.transport = v == "sat" ? DroidSetup::SATELLITE : v == "ble" ? DroidSetup::BLUETOOTH : v == "droiddepot" ? DroidSetup::DROIDDEPOT :
                               v == "sphero" ? DroidSetup::SPHERO : DroidSetup::NETWORK;
            haveLegacy = true;
        }
        else if(k == "satDevice") legacy.satDevice = v;
        else if(k == "satRadio") legacy.satRadio = v;
        else if(k == "satChannel") legacy.satChannel = atoi(v.c_str());
        else if(k == "telemetryRate") m.telemetryRate = atoi(v.c_str());
        else if(k == "driveInMenu") m.driveInMenu = v == "1";
        else if(k == "pairingKey") m.defaultKey = v;
        else if(k == "skin") m.skin = v;
        else {
            for(int i = 0; i < 2; i++) {
                if(k == "label.stickTitle" + std::to_string(i)) m.stickTitle[i] = v;
                if(k == "label.stickY" + std::to_string(i)) m.stickY[i] = v;
                if(k == "label.stickX" + std::to_string(i)) m.stickX[i] = v;
            }
            for(int i = 0; i < 8; i++) if(k == "label.button" + std::to_string(i)) m.buttonLabel[i] = v;
        }
    }
}

static void savePrefs(const std::string& file, const AppPrefs& m) {
    std::ofstream f(file);
    f << "model=" << m.appPath << "\nmodelZUp=" << (m.appZUp ? 1 : 0) << "\nmodelTurns=" << m.appTurns << "\nfullscreen=" << (m.fullscreen ? 1 : 0) << "\nlayout=" << m.layout << "\nrightPrimary=" << (m.rightPrimary ? 1 : 0)
      << "\nsetup=" << (m.drafting ? m.draftPrevious : m.current)   // a setup being made isn't stored yet
      << "\ntelemetryRate=" << m.telemetryRate << "\ndriveInMenu=" << (m.driveInMenu ? 1 : 0) << "\nskin=" << m.skin << "\n";
    if(!m.defaultKey.empty()) f << "pairingKey=" << m.defaultKey << "\n";
    for(int i = 0; i < 2; i++) {
        f << "label.stickTitle" << i << "=" << m.stickTitle[i] << "\nlabel.stickY" << i << "=" << m.stickY[i]
          << "\nlabel.stickX" << i << "=" << m.stickX[i] << "\n";
    }
    for(int i = 0; i < 8; i++) f << "label.button" << i << "=" << m.buttonLabel[i] << "\n";
}

// The model choice belongs to the setup in use (or to the app without one): when the setup in use changes, its
// choice becomes the one shown and edited (prefs.path, zUp, turns)
static void loadModelChoice(AppPrefs& p) {
    if(p.modelFromCommandLine) return;
    const DroidSetup* s = p.currentSetup();
    std::string owner = s != nullptr ? s->id : "";
    if(owner == p.modelOwner) return;
    p.modelOwner = owner;
    p.path = s != nullptr ? s->model : p.appPath;
    p.zUp = s != nullptr ? s->modelZUp : p.appZUp;
    p.turns = s != nullptr ? s->modelTurns : p.appTurns;
}

// ... and a change in the settings window goes back to where it came from (not to a setup switched to meanwhile)
static void storeModelChoice(AppPrefs& p) {
    if(p.modelFromCommandLine) return;
    DroidSetup* s = p.currentSetup();
    if(s != nullptr && s->id == p.modelOwner) {
        if(s->model == p.path && s->modelZUp == p.zUp && s->modelTurns == p.turns) return;
        s->model = p.path; s->modelZUp = p.zUp; s->modelTurns = p.turns;
        if(!(p.drafting && s == &p.draft) && !p.setupsDir.empty()) Setups::save(p.setupsDir, *s);   // a draft: once named
    } else if(s == nullptr && p.modelOwner.empty()) {
        p.appPath = p.path; p.appZUp = p.zUp; p.appTurns = p.turns;
    }
}

static bool isUrdfPath(const std::string& p) { return p.size() > 5 && p.compare(p.size() - 5, 5, ".urdf") == 0; }

// The single-file model (and the fallback when no URDF model is found at all: the simple D-O)
static void applyModel(DroidView& droid, AppPrefs& m) {
    std::string error;
    if(m.path.empty() || isUrdfPath(m.path) || isModelName(m.path)) {   // URDF models: the stage loads them
        droid.loadSimpleDO();
        m.status = "D-O (simple, no model found)";
    } else if(droid.loadFile(m.path, m.zUp, m.turns, error)) {
        char n[32]; snprintf(n, sizeof n, "%zu", droid.triangles());
        m.status = std::filesystem::path(m.path).filename().string() + " (" + n + " triangles)";
    } else {
        m.status = error + (droid.loaded() ? " -- still showing the previous model" : "");
        fprintf(stderr, "%s\n", error.c_str());
    }
}

// --script <file>: timed inputs for tests on a real droid. Every line "<seconds> key=value ...": from that time
// on, the keys hold these values (they stay until changed); "#" starts a comment. Everything starts neutral
// (sticks centered, buttons released, pots 0, no IMU), so the droid only gets what the script sets. Keys:
// lx ly rx ry (-1..1), tl tr (0..1), roll pitch heading (degrees; setting one turns the IMU axes on), pot_l1
// pot_l2 pot_r1 pot_r2 (0..1), buttons a b x y l1 r1 start lstick rstick up down left right (0/1), and
// "end" (stop). "over=<s>" on a line ramps its values there linearly in that time instead of jumping (buttons
// still switch at once). Logs every 100 ms: base telemetry and the values of all extended telemetry channels.
class InputScript {
public:
    bool load(const std::string& file) {
        std::ifstream in(file);
        if(!in) { fprintf(stderr, "Cannot read %s\n", file.c_str()); return false; }
        std::string line;
        while(std::getline(in, line)) {
            line = line.substr(0, line.find('#'));
            std::istringstream ls(line);
            Step st;
            if(!(ls >> st.t)) continue;
            std::string kv;
            while(ls >> kv) {
                if(kv == "end") { st.end = true; continue; }
                size_t eq = kv.find('=');
                if(eq == std::string::npos) { fprintf(stderr, "Bad entry %s\n", kv.c_str()); return false; }
                std::string k = kv.substr(0, eq);
                if(k == "over") { st.over = (float)atof(kv.c_str() + eq + 1); continue; }
                if(!value(k) && !buttons().count(k)) { fprintf(stderr, "Unknown key %s\n", k.c_str()); return false; }
                st.set.push_back({k, (float)atof(kv.c_str() + eq + 1)});
            }
            steps_.push_back(st);
        }
        return true;
    }
    //! Applies the steps due at time t (s); false once "end" was reached (input then neutral)
    bool advance(float t) {
        while(!ended_ && next_ < steps_.size() && steps_[next_].t <= t) {
            const Step& st = steps_[next_++];
            std::string desc;
            for(auto& kv: st.set) {
                if(float* v = value(kv.first)) {
                    ramps_.erase(std::remove_if(ramps_.begin(), ramps_.end(), [v](const Ramp& r) { return r.v == v; }), ramps_.end());
                    if(st.over > 0) ramps_.push_back({v, *v, kv.second, st.t, st.over});
                    else *v = kv.second;
                    if(kv.first == "roll" || kv.first == "pitch" || kv.first == "heading") ci_.haveIMU = true;
                } else ci_.buttons[buttons().at(kv.first)] = kv.second > 0.5f;
                char b[64]; snprintf(b, sizeof(b), " %s=%g", kv.first.c_str(), kv.second); desc += b;
            }
            if(st.over > 0) { char b[32]; snprintf(b, sizeof(b), " over %gs", st.over); desc += b; }
            printf("%7.2f SET%s%s\n", t, desc.c_str(), st.end ? " end" : "");
            if(st.end) { ended_ = true; ci_ = ControlInput(); ramps_.clear(); }
        }
        // ramps: linear from the value at the step's time to the target
        for(size_t i = 0; i < ramps_.size(); i++) {
            Ramp& r = ramps_[i];
            float f = std::min(1.0f, std::max(0.0f, (t - r.t0) / r.dur));
            *r.v = r.from + (r.to - r.from) * f;
            if(f >= 1) { ramps_.erase(ramps_.begin() + i); i--; }
        }
        return !ended_;
    }
    const ControlInput& input() const { return ci_; }
    std::string lastSet() const { return next_ ? describe(steps_[next_ - 1]) : ""; }

private:
    struct Step { float t; std::vector<std::pair<std::string, float>> set; bool end = false; float over = 0; };
    struct Ramp { float* v; float from, to, t0, dur; };
    std::vector<Ramp> ramps_;
    static const std::map<std::string, int>& buttons() {
        static const std::map<std::string, int> b = {
            {"a", ControlInput::A}, {"b", ControlInput::B}, {"x", ControlInput::X}, {"y", ControlInput::Y},
            {"l1", ControlInput::L1}, {"r1", ControlInput::R1}, {"start", ControlInput::START},
            {"lstick", ControlInput::LEFT_STICK}, {"rstick", ControlInput::RIGHT_STICK}, {"up", ControlInput::DPAD_UP},
            {"down", ControlInput::DPAD_DOWN}, {"left", ControlInput::DPAD_LEFT}, {"right", ControlInput::DPAD_RIGHT},
            {"l4", ControlInput::PADDLE_L4}, {"l5", ControlInput::PADDLE_L5}, {"r4", ControlInput::PADDLE_R4}, {"r5", ControlInput::PADDLE_R5}};
        return b;
    }
    float* value(const std::string& k) {
        if(k == "lx") return &ci_.leftX;
        if(k == "ly") return &ci_.leftY;
        if(k == "rx") return &ci_.rightX;
        if(k == "ry") return &ci_.rightY;
        if(k == "tl") return &ci_.triggerL;
        if(k == "tr") return &ci_.triggerR;
        if(k == "roll") return &ci_.roll;
        if(k == "pitch") return &ci_.pitch;
        if(k == "heading") return &ci_.heading;
        if(k == "pot_l1") return &ci_.pots[0][0];
        if(k == "pot_l2") return &ci_.pots[0][1];
        if(k == "pot_r1") return &ci_.pots[1][0];
        if(k == "pot_r2") return &ci_.pots[1][1];
        return nullptr;
    }
    static std::string describe(const Step& st) {
        std::string d;
        char b[64];
        snprintf(b, sizeof(b), "t=%g", st.t); d = b;
        for(auto& kv: st.set) { snprintf(b, sizeof(b), " %s=%g", kv.first.c_str(), kv.second); d += b; }
        if(st.over > 0) { snprintf(b, sizeof(b), " over %gs", st.over); d += b; }
        return d + (st.end ? " end" : "");
    }
    std::vector<Step> steps_;
    size_t next_ = 0;
    bool ended_ = false;
    ControlInput ci_;
};

// One log line of a scripted run: base telemetry and all channel values (the header once channels are known)
static void logTelemetry(const LinkStatus& s, float t, bool& headerDone) {
    if(!headerDone && s.droid->channelsLoaded) {
        std::string h = "      t  pitch   roll heading |";
        for(auto& c: s.droid->channels) h += " " + c.group + "." + c.name;
        printf("%s\n", h.c_str());
        headerDone = true;
    }
    char b[64];
    snprintf(b, sizeof(b), "%7.2f %6.1f %6.1f %7.1f |", t, s.telemetry.imuPitch, s.telemetry.imuRoll, s.telemetry.imuHeading);
    std::string row = b;
    if(s.frameAgeMs > 0 && s.frameAgeMs < 1000)
        for(float v: s.channelValues) { snprintf(b, sizeof(b), " %.3f", v); row += b; }
    printf("%s%s\n", row.c_str(), s.haveTelemetry ? "" : " (no telemetry)");
}

static void printMixes(Link& link) {
    link.requestInputs();
    for(int i = 0; i < 1500 && !link.status().droid->inputsLoaded; i++) delay(20);
    LinkStatus st = link.status();   // keeps its snapshot of the droid alive for the loop
    if(!st.droid->inputsLoaded) printf("mixes not loaded: %s\n", st.message.c_str());
    for(auto& di: st.droid->inputs)
        if(di.hasMix) {
            auto c = [](const bb::rmt::Interpolator& p) { char b[40]; snprintf(b, sizeof(b), "%d/%d/%d/%d/%d", p.i0, p.i25, p.i50, p.i75, p.i100); return std::string(b); };
            ::printf("mix %-10s axis1 %d curve %s  axis2 %d curve %s  type %d\n", di.name.c_str(), int(di.mix.axis1), c(di.mix.interp1).c_str(),
                     int(di.mix.axis2), c(di.mix.interp2).c_str(), int(di.mix.mixType));
        }
}

static int runScript(Link& link, const std::string& file) {
    InputScript script;
    if(!script.load(file)) return 1;
    printMixes(link);   // so the log can be read against them
    unsigned long start = millis(), lastLog = 0;
    bool headerDone = false;
    while(script.advance((millis() - start) / 1000.0f)) {
        link.setInput(script.input());
        if(millis() - lastLog >= 100) { lastLog = millis(); logTelemetry(link.status(), (millis() - start) / 1000.0f, headerDone); }
        delay(10);
    }
    // neutral for a moment before the link goes away
    link.setInput(ControlInput());
    delay(300);
    return 0;
}

static int runHeadless(const AppOptions& o) {
    Link link;
    link.start(o.link);
    unsigned long start = millis();
    // A Monaco remote as the bridge first has to set up its radio (an XBee takes several seconds)
    unsigned long wait = o.link.satCommand.empty() ? 3000 : 35000;
    while(!link.status().ready && link.status().error.empty() && millis() - start < wait) delay(10);
    if(!link.status().ready) { fprintf(stderr, "Link failed: %s\n", link.status().error.c_str()); link.stop(); return 1; }
    printf("Monaco Deck ready on %s\n", link.status().transport.c_str());

    if(!o.pairWith.empty()) {
        bool paired = false;
        for(int attempt = 0; attempt < 3 && !paired; attempt++) {
            link.requestDiscovery();
            while(link.status().pending > 0) delay(20);
            for(auto& n: link.status().discovered) {
                if(n.name == o.pairWith) {
                    link.requestPairing(n);
                    while(link.status().pending > 0) delay(20);
                    paired = link.status().paired;
                    break;
                }
            }
        }
        printf("%s\n", paired ? ("Paired with " + o.pairWith).c_str() : ("Could not pair with " + o.pairWith).c_str());
        if(!paired) { link.stop(); return 2; }
    }

    if(o.configTest) {
        int failures = runConfigTest(link);
        printf("config test %s\n", failures ? "FAILED" : "PASSED");
        if(failures) { link.stop(); return 3; }
    }

    if(!o.script.empty()) {
        link.setTelemetryRate(10);
        int r = runScript(link, o.script);
        link.stop();
        return r;
    }

    unsigned long sendStart = millis(), lastPrint = 0;
    bool modelSeen = false;
    std::string batteryShown = "-";
    {   // what the Channels window would offer on this link (make check: none over UDP, and why)
        LinkStatus s = link.status();
        if(s.canMeasure) printf("radio channels: can measure, channel %u\n", (unsigned)s.channel);
        else printf("radio channels: no measurement -- %s\n", s.noMeasureReason.c_str());
    }
    while(o.seconds <= 0 || millis() - sendStart < o.seconds * 1000) {
        if(!o.expectModel.empty() && !modelSeen) {   // --expect-model: done once the droid has told it
            LinkStatus s = link.status();
            if(s.droid->modelKnown && s.droid->modelName == o.expectModel) {
                modelSeen = true;
                printf("model %s after %.1f s\n", s.droid->modelName.c_str(), (millis() - sendStart) / 1000.0f);
                break;
            }
        }
        float t = (millis() - sendStart) / 1000.0f;
        ControlInput in = demoInput(t);
        in.rightX = in.rightY = in.triggerL = 0;
        link.setInput(in);
        if(millis() - lastPrint > 1000) {
            lastPrint = millis();
            LinkStatus s = link.status();
            if(s.haveTelemetry) printf("telemetry: speed %.2f heading %.0f\n", s.telemetry.speed, s.telemetry.imuHeading);
            if(s.batteryText != batteryShown) {   // the main screen's battery badge, as it changes
                batteryShown = s.batteryText;
                printf("battery: %s\n", s.batteryText.empty() ? "none" : s.batteryText.c_str());
            }
        }
        delay(10);
    }
    if(!o.expectModel.empty() && !modelSeen) {
        LinkStatus s = link.status();
        printf("model %s expected, got %s\n", o.expectModel.c_str(), !s.droid->modelKnown ? "none (the droid didn't answer)" : s.droid->modelName.c_str());
        link.stop();
        return 4;
    }
    link.stop();
    return 0;
}

// ------------------------------------------------------------------------------------------------
// Drawing: the screen is designed at 1280x720 and scaled to the window (1.5x on a 1920x1080 handheld).
// ------------------------------------------------------------------------------------------------


struct Canvas {
    ImDrawList* dl;
    ImVec2 origin;
    float s;
    ImFont* font;
    float k = 1;   // the skin's font.scale
    ImVec2 P(float x, float y) const { return ImVec2(origin.x + x * s, origin.y + y * s); }
    void rect(float x, float y, float w, float h, ImU32 c, float r = 0) { dl->AddRectFilled(P(x, y), P(x + w, y + h), c, r * s); }
    void frame(float x, float y, float w, float h, ImU32 c, float r = 0, float t = 1) { dl->AddRect(P(x, y), P(x + w, y + h), c, r * s, 0, t * s); }
    void circle(float x, float y, float r, ImU32 c) { dl->AddCircleFilled(P(x, y), r * s, c, 48); }
    void ring(float x, float y, float r, ImU32 c, float t) { dl->AddCircle(P(x, y), r * s, c, 64, t * s); }
    void line(float x1, float y1, float x2, float y2, ImU32 c, float t) { dl->AddLine(P(x1, y1), P(x2, y2), c, t * s); }
    void text(float x, float y, float size, ImU32 c, const char* t) { dl->AddText(font, size * k * s, P(x, y), c, t); }
    float textWidth(float size, const char* t) { return font->CalcTextSizeA(size * k * s, FLT_MAX, 0, t).x / s; }
    void textCentered(float cx, float y, float size, ImU32 c, const char* t) { text(cx - textWidth(size, t) / 2, y, size, c, t); }
};

// Mouse and touch on the drive screen: the sticks and buttons drawn there can be dragged and pressed, like on a touch
// screen (the pots are dragged in drawPot). Filled while the screen is drawn, merged into the next frame's input.
struct PointerInput {
    bool stickHeld[2] = {};                          // [left/right stick]
    float stick[2][2] = {};                          // [left/right stick][x/y], -1..1, right / up positive
    bool buttons[ControlInput::NUM_BUTTONS] = {};
    bool triggerL = false, triggerR = false;         // L2 / R2 clicked: fully pulled

    //! Into the input from the gamepad or keyboard: a held stick replaces its axes, a held button adds to its button
    void applyTo(ControlInput& in) const {
        if(stickHeld[0]) { in.leftX = stick[0][0]; in.leftY = stick[0][1]; }
        if(stickHeld[1]) { in.rightX = stick[1][0]; in.rightY = stick[1][1]; }
        for(int b = 0; b < ControlInput::NUM_BUTTONS; b++) in.buttons[b] = in.buttons[b] || buttons[b];
        if(triggerL) in.triggerL = 1;
        if(triggerR) in.triggerR = 1;
    }
};

// An invisible button over an area of the canvas: true while it is held down (mouse button or finger)
static bool pressArea(Canvas& c, const char* id, float x, float y, float w, float h) {
    ImGui::SetNextWindowPos(c.P(x, y));
    ImGui::SetNextWindowSize(ImVec2(w * c.s, h * c.s));
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::SetCursorPos(ImVec2(0, 0));
    ImGui::InvisibleButton("press", ImVec2(w * c.s, h * c.s));
    bool held = ImGui::IsItemActive();
    ImGui::End();
    return held;
}

// Text that fits: the size, shrunk if needed so the text is at most maxW wide
static float fitSize(Canvas& c, float size, float maxW, const char* t) {
    float w = c.textWidth(size, t);
    return w > maxW && w > 0 ? fmaxf(size * 0.6f, size * maxW / w) : size;
}

// A pot: a vertical slider, dragged with a finger (touch screen) or the mouse; keeps its value like a real pot.
// The touch area is wider than the track, so a thumb finds it.
static void drawPot(Canvas& c, const char* id, float x, float y, float h, const char* label, float& value, ImU32 color) {
    const float w = 40;
    c.rect(x, y, w, h, ui::BG, 14);
    c.frame(x, y, w, h, ui::TRACK, 14);
    float fill = value * (h - 6);
    c.rect(x + 3, y + h - 3 - fill, w - 6, fill, (color & 0x00ffffff) | 0x66000000, 11);
    c.rect(x - 5, y + h - 3 - fill - 9, w + 10, 18, color, 8);
    c.textCentered(x + w / 2, y + h + 10, 20, ui::MUTED, label);
    ImGui::SetNextWindowPos(c.P(x - 14, y - 14));
    ImGui::SetNextWindowSize(ImVec2((w + 28) * c.s, (h + 28) * c.s));
    ImGui::Begin(id, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    ImGui::SetCursorPos(ImVec2(0, 0));
    ImGui::InvisibleButton("pot", ImVec2((w + 28) * c.s, (h + 28) * c.s));
    if(ImGui::IsItemActive()) {
        float my = (ImGui::GetIO().MousePos.y - c.origin.y) / c.s;
        value = fminf(1, fmaxf(0, 1 - (my - y - 3) / (h - 6)));
    }
    ImGui::End();
}

// Stick card, 320 x 366: title, the stick with a pot on each side, the two axis values
static const float CARD_W = 320, CARD_H = 366;
static void drawStickCard(Canvas& c, float x, float y, const char* title, const char* sub, float sx, float sy,
                          const char* l1, const char* v1, const char* l2, const char* v2, ImU32 color, float pots[2], int side,
                          PointerInput& pointer) {
    c.rect(x, y, CARD_W, CARD_H, ui::PANEL, 22);
    c.frame(x, y, CARD_W, CARD_H, ui::BORDER, 22);
    float subW = c.textWidth(20, sub);
    c.text(x + 18, y + 12, fitSize(c, 30, CARD_W - 54 - subW, title), ui::TEXT, title);
    c.text(x + CARD_W - 18 - subW, y + 20, 20, ui::MUTED, sub);
    float cx = x + CARD_W / 2, cy = y + 138, r = 80;
    c.circle(cx, cy, r, ui::BG);
    c.ring(cx, cy, r, ui::TRACK, 2);
    for(int i = 0; i < 24; i++) { // dashed inner ring
        float a0 = i * 2 * 3.14159f / 24, a1 = a0 + 0.13f;
        c.line(cx + 40 * cosf(a0), cy + 40 * sinf(a0), cx + 40 * cosf(a1), cy + 40 * sinf(a1), ui::BORDER, 1.5f);
    }
    c.line(cx - r, cy, cx + r, cy, ui::BORDER, 1.5f);
    c.line(cx, cy - r, cx, cy + r, ui::BORDER, 1.5f);
    float kx = cx + sx * (r - 22), ky = cy - sy * (r - 22);
    c.line(cx, cy, kx, ky, (color & 0x00ffffff) | 0x8c000000, 3);
    c.circle(kx, ky, 22, color);
    c.circle(kx, ky, 9, IM_COL32(255, 255, 255, 90));
    // dragged with the mouse or a finger: the knob follows (within the ring), and springs back when let go
    if(pressArea(c, side == 0 ? "##stickL" : "##stickR", cx - r, cy - r, 2 * r, 2 * r)) {
        ImVec2 m = ImGui::GetIO().MousePos;
        float vx = ((m.x - c.origin.x) / c.s - cx) / (r - 22), vy = -((m.y - c.origin.y) / c.s - cy) / (r - 22);
        float len = sqrtf(vx * vx + vy * vy);
        if(len > 1) { vx /= len; vy /= len; }
        pointer.stickHeld[side] = true;
        pointer.stick[side][0] = vx; pointer.stick[side][1] = vy;
    }
    const float bw = (CARD_W - 36 - 12) / 2, by = y + 250, bh = 100;
    for(int k = 0; k < 2; k++) {
        float bx = x + 18 + k * (bw + 12);
        const char* l = k ? l2 : l1;
        c.rect(bx, by, bw, bh, ui::PANEL2, 14);
        c.text(bx + 12, by + 10, fitSize(c, 22, bw - 24, l), ui::MUTED, l);
        c.text(bx + 12, by + 42, 42, ui::TEXT, k ? v2 : v1);
    }
    // Pot 1 left of the stick, Pot 2 right of it
    drawPot(c, side == 0 ? "##potL1" : "##potR1", x + 14, y + 60, 150, "Pot1", pots[0], color);
    drawPot(c, side == 0 ? "##potL2" : "##potR2", x + CARD_W - 14 - 40, y + 60, 150, "Pot2", pots[1], color);
}

// A small indicator for a button without a label (shoulder buttons, stick clicks, Start); returns whether it is
// held with the mouse or a finger
static bool drawChip(Canvas& c, float x, float y, float w, float h, const char* key, bool on) {
    c.rect(x, y, w, h, on ? ui::LIT : ui::PANEL, 14);
    c.frame(x, y, w, h, on ? ui::ACCENT : ui::BORDER, 14);
    float ks = fitSize(c, 24, w - 16, key);
    c.textCentered(x + w / 2, y + h / 2 - ks * 0.6f, ks, ui::LABEL, key);
    return pressArea(c, (std::string("##chip") + key).c_str(), x, y, w, h);
}

// Gamepad layout: a button as a small labelled chip that lights up while pressed -- it only shows that the
// gamepad registers it, it isn't a touch target. `level`: an analog trigger's travel, shown as a fill.
static void drawMiniChip(Canvas& c, float x, float y, float w, float h, const char* label, bool on, float level = 0) {
    c.rect(x, y, w, h, on ? ui::LIT : ui::PANEL, 10);
    if(level > 0.02f) c.rect(x + 2, y + h - 2 - level * (h - 4), w - 4, level * (h - 4), (ui::ACCENT & 0x00ffffff) | 0x55000000, 8);
    c.frame(x, y, w, h, on ? ui::ACCENT : ui::BORDER, 10);
    float ts = fitSize(c, 20, w - 8, label);
    c.textCentered(x + w / 2, y + h / 2 - ts * 0.6f, ts, ui::LABEL, label);
}

// One of buttons 1-4 of a remote, `h` high; returns whether it is held with the mouse or a finger
static bool drawActionButton(Canvas& c, float x, float y, float w, float h, const char* key, ImU32 badgeBg, ImU32 badgeFg, const char* label, bool on) {
    const float r = h * 0.3f, bx = x + h * 0.4f;
    c.rect(x, y, w, h, on ? ui::LIT : ui::PILL, h / 4);
    c.frame(x, y, w, h, on ? ui::ACCENT : ui::TRACK, h / 4, on ? 2.0f : 1.0f);
    c.circle(bx, y + h / 2, r, badgeBg);
    float ks = fitSize(c, r * 1.1f, r * 1.7f, key);
    c.textCentered(bx, y + h / 2 - ks * 0.6f, ks, badgeFg, key);
    float lx = bx + r + 10, ls = fitSize(c, h * 0.34f, x + w - 10 - lx, label);
    c.text(lx, y + h / 2 - ls * 0.6f, ls, ui::TEXT, label);
    return pressArea(c, (std::string("##button") + key).c_str(), x, y, w, h);
}

// Gamepad layout: one remote's half, small -- the stick (where the gamepad's is), its pots on each side (still
// dragged on the screen: the gamepad has none) and the two axis values
static const float SIDE_W = 236, SIDE_H = 240;
static void drawCompactSide(Canvas& c, float x, float y, const char* title, const char* role, float sx, float sy, ImU32 color, float pots[2], int side) {
    c.rect(x, y, SIDE_W, SIDE_H, ui::PANEL, 18);
    c.frame(x, y, SIDE_W, SIDE_H, ui::BORDER, 18);
    float roleW = c.textWidth(16, role);
    c.text(x + 14, y + 8, fitSize(c, 22, SIDE_W - 40 - roleW, title), ui::TEXT, title);
    c.text(x + SIDE_W - 14 - roleW, y + 13, 16, ui::MUTED, role);
    const float cx = x + SIDE_W / 2, cy = y + 112, r = 40;
    c.circle(cx, cy, r, ui::BG);
    c.ring(cx, cy, r, ui::TRACK, 2);
    c.line(cx - r, cy, cx + r, cy, ui::BORDER, 1);
    c.line(cx, cy - r, cx, cy + r, ui::BORDER, 1);
    float kx = cx + sx * (r - 12), ky = cy - sy * (r - 12);
    c.line(cx, cy, kx, ky, (color & 0x00ffffff) | 0x8c000000, 2);
    c.circle(kx, ky, 12, color);
    char v[32];
    snprintf(v, sizeof v, "%.2f  %.2f", sy, sx);
    c.textCentered(cx, cy + r + 6, 18, ui::MUTED, v);
    drawPot(c, side == 0 ? "##potL1" : "##potR1", x + 10, y + 40, 150, "Pot1", pots[0], color);
    drawPot(c, side == 0 ? "##potL2" : "##potR2", x + SIDE_W - 50, y + 40, 150, "Pot2", pots[1], color);
}

// ------------------------------------------------------------------------------------------------
// Input
// ------------------------------------------------------------------------------------------------

static float deadzone(float v) {
    const float dz = 0.08f;
    if(fabsf(v) < dz) return 0;
    return (v - copysignf(dz, v)) / (1 - dz);
}

static ControlInput readInput(SDL_Gamepad* pad) {
    ControlInput in;
    if(pad != nullptr) {
        auto axis = [&](SDL_GamepadAxis a) { return SDL_GetGamepadAxis(pad, a) / 32767.0f; };
        in.leftX = deadzone(axis(SDL_GAMEPAD_AXIS_LEFTX));
        in.leftY = -deadzone(axis(SDL_GAMEPAD_AXIS_LEFTY));
        in.rightX = deadzone(axis(SDL_GAMEPAD_AXIS_RIGHTX));
        in.rightY = -deadzone(axis(SDL_GAMEPAD_AXIS_RIGHTY));
        in.triggerL = SDL_clamp(axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER), 0.0f, 1.0f);
        in.triggerR = SDL_clamp(axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER), 0.0f, 1.0f);
        in.buttons[ControlInput::A] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
        in.buttons[ControlInput::B] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST);
        in.buttons[ControlInput::X] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST);
        in.buttons[ControlInput::Y] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_NORTH);
        in.buttons[ControlInput::LEFT_STICK] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_STICK);
        in.buttons[ControlInput::L1] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
        in.buttons[ControlInput::R1] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
        in.buttons[ControlInput::START] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
        in.buttons[ControlInput::RIGHT_STICK] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_STICK);
        in.buttons[ControlInput::DPAD_DOWN] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
        in.buttons[ControlInput::DPAD_RIGHT] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
        in.buttons[ControlInput::DPAD_LEFT] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        in.buttons[ControlInput::DPAD_UP] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
        in.buttons[ControlInput::PADDLE_L4] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_PADDLE1);
        in.buttons[ControlInput::PADDLE_L5] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_LEFT_PADDLE2);
        in.buttons[ControlInput::PADDLE_R4] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1);
        in.buttons[ControlInput::PADDLE_R5] = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2);
        return in;
    }
    // Keyboard fallback, for trying it out without a gamepad
    const bool* k = SDL_GetKeyboardState(nullptr);
    in.leftX = (k[SDL_SCANCODE_D] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_A] ? 1.0f : 0.0f);
    in.leftY = (k[SDL_SCANCODE_W] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_S] ? 1.0f : 0.0f);
    in.rightX = (k[SDL_SCANCODE_RIGHT] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_LEFT] ? 1.0f : 0.0f);
    in.rightY = (k[SDL_SCANCODE_UP] ? 1.0f : 0.0f) - (k[SDL_SCANCODE_DOWN] ? 1.0f : 0.0f);
    in.buttons[ControlInput::A] = k[SDL_SCANCODE_1];
    in.buttons[ControlInput::B] = k[SDL_SCANCODE_2];
    in.buttons[ControlInput::X] = k[SDL_SCANCODE_3];
    in.buttons[ControlInput::Y] = k[SDL_SCANCODE_4];
    in.buttons[ControlInput::DPAD_DOWN] = k[SDL_SCANCODE_K];
    in.buttons[ControlInput::DPAD_RIGHT] = k[SDL_SCANCODE_L];
    in.buttons[ControlInput::DPAD_LEFT] = k[SDL_SCANCODE_J];
    in.buttons[ControlInput::DPAD_UP] = k[SDL_SCANCODE_I];
    return in;
}

// The handheld's orientation from the gamepad's gyro and accelerometer (Steam Deck; ROG Ally where its controller
// shows up with sensors, e.g. through Bazzite's handheld daemon): roll and pitch from gravity, corrected by the gyro
// (complementary filter), heading integrated from the gyro, starting at 0. SDL's axes: +X right, +Y up, +Z towards
// the player; gyro in rad/s, counter-clockwise positive. Angles: roll about Z (steering wheel), pitch about X
// (tilting the top away or towards you), heading about Y.
struct Orientation {
    bool active = false, started = false;
    float roll = 0, pitch = 0, heading = 0;
    unsigned long lastMs = 0;

    void update(SDL_Gamepad* pad) {
        active = false;
        if(pad == nullptr || !SDL_GamepadHasSensor(pad, SDL_SENSOR_GYRO) || !SDL_GamepadHasSensor(pad, SDL_SENSOR_ACCEL)) {
            started = false;
            return;
        }
        if(!SDL_GamepadSensorEnabled(pad, SDL_SENSOR_GYRO)) SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_GYRO, true);
        if(!SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL)) SDL_SetGamepadSensorEnabled(pad, SDL_SENSOR_ACCEL, true);
        float g[3], a[3];
        if(!SDL_GetGamepadSensorData(pad, SDL_SENSOR_GYRO, g, 3) || !SDL_GetGamepadSensorData(pad, SDL_SENSOR_ACCEL, a, 3)) return;
        if(a[0] == 0 && a[1] == 0 && a[2] == 0) return; // no data yet
        const float R2D = 57.29578f;
        unsigned long now = millis();
        float dt = started ? fminf(0.1f, (now - lastMs) / 1000.0f) : 0;
        lastMs = now;
        float accRoll = atan2f(a[0], a[1]) * R2D, accPitch = atan2f(-a[2], a[1]) * R2D;
        if(!started) { roll = accRoll; pitch = accPitch; heading = 0; started = true; }
        auto blend = [](float angle, float rate, float dt, float measured) {
            float predicted = angle + rate * dt;
            float diff = remainderf(measured - predicted, 360.0f);  // shortest way, across +-180
            return remainderf(predicted + 0.02f * diff, 360.0f);
        };
        roll = blend(roll, g[2] * R2D, dt, accRoll);
        pitch = blend(pitch, g[0] * R2D, dt, accPitch);
        heading = remainderf(heading + g[1] * R2D * dt, 360.0f);
        active = true;
    }
};

// Test signal, for --demo and headless mode
static ControlInput demoInput(float t) {
    ControlInput in;
    in.leftY = 0.8f * sinf(t);
    in.leftX = 0.5f * cosf(t);
    in.rightX = 0.6f * sinf(t * 0.7f);
    in.rightY = 0.3f * cosf(t * 0.9f);
    in.triggerL = 0.5f + 0.5f * sinf(t * 0.5f);
    in.buttons[ControlInput::A] = fmodf(t, 2.0f) < 1.0f;
    in.buttons[ControlInput::R1] = fmodf(t, 3.0f) < 1.0f;
    return in;
}

static ImFont* loadFont(ImGuiIO& io) { return loadSystemFont(io, 16.0f); }   // SystemFont.h

// ------------------------------------------------------------------------------------------------
// Main
// ------------------------------------------------------------------------------------------------

// The app was called "Transmitter" until 2026-12: move its settings, pairing and models over once, from the
// sibling folder BBRTransmitter into the (still empty) MonacoDeck folder SDL_GetPrefPath() just created.
static void migratePrefDir(const std::string& prefDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if(prefDir.empty()) return;
    fs::path dir = fs::path(prefDir).parent_path();   // prefDir ends with a separator
    fs::path old = dir.parent_path() / "BBRTransmitter";
    if(!fs::is_directory(old, ec) || fs::is_empty(old, ec)) return;
    if(!fs::is_empty(dir, ec)) return;                 // already in use: leave both alone
    for(auto& e: fs::directory_iterator(old, ec)) fs::rename(e.path(), dir / e.path().filename(), ec);
    fs::remove(old, ec);
    printf("Moved the settings from %s to %s\n", old.string().c_str(), dir.string().c_str());
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0); // line by line, also into a file: logs survive a crash
    AppOptions opt;
    if(!parseArgs(argc, argv, opt)) return 1;
    if(!opt.satRadio.empty())   // headless uses it directly; the window applies it to the settings below
        opt.link.satCommand = "rss satbridge " + opt.satRadio + (opt.satChannel > 0 ? " " + std::to_string(opt.satChannel) : "");
    if(!opt.skinCheck.empty()) {   // a skin's folder name (looked for as always) or a path to its folder
        std::string folder = opt.skinCheck;
        while(folder.size() > 1 && folder.back() == '/') folder.pop_back();
        if(folder.find('/') != std::string::npos) {
            std::filesystem::path p(folder);
            skin::setUserDir(p.parent_path().string());
            folder = p.filename().string();
        }
        else if(char* pp = SDL_GetPrefPath("Bavarian Builders", "MonacoDeck")) { skin::setUserDir(std::string(pp) + "skins"); SDL_free(pp); }
        if(!skin::exists(folder)) { printf("skin %s: not found\n", folder.c_str()); return 1; }
        skin::Skin sk = skin::load(folder);
        for(auto& w: sk.warnings) printf("  %s\n", w.c_str());
        printf("skin %s (%s): %s\n", folder.c_str(), sk.name.c_str(), sk.warnings.empty() ? "OK" : (std::to_string(sk.warnings.size()) + " warnings").c_str());
        return sk.warnings.empty() ? 0 : 1;
    }
    // Plugins: before anything uses a protocol (doc/plugins.md)
    {
        std::string settingsDir;
        if(const char* d = getenv("MONACO_PREF_DIR")) settingsDir = std::string(d) + "/plugins";
        else if(char* pp = SDL_GetPrefPath("Bavarian Builders", "MonacoDeck")) { settingsDir = std::string(pp) + "plugins"; SDL_free(pp); }
        std::vector<std::string> folders = {plugins::appFolder()};
        if(!settingsDir.empty()) folders.push_back(settingsDir);
        folders.insert(folders.end(), opt.pluginDirs.begin(), opt.pluginDirs.end());
        plugins::loadAll(folders, settingsDir, about::version());
    }
    if(opt.pluginList) {
        bool refused = false;
        for(auto& p: plugins::list()) {
            printf("plugin %s (%s): %s\n", p.id.c_str(), p.name.empty() ? "-" : p.name.c_str(), p.loaded ? "loaded" : ("refused: " + p.error).c_str());
            for(auto& t: p.transports) printf("  transport %s\n", t.c_str());
            refused |= !p.loaded;
        }
        plugins::shutdownAll();
        return refused ? 1 : 0;
    }
    if(!opt.transport.empty()) {
        const plugins::Transport* t = plugins::findTransport(opt.transport);
        if(t == nullptr) { fprintf(stderr, "No plugin transport %s\n", opt.transport.c_str()); plugins::shutdownAll(); return 1; }
        usePluginTransport(opt.link, *t, pluginSettings(*t, opt.transportSettings));   // headless; the window uses a setup
    }
    if(opt.headless) { int r = runHeadless(opt); plugins::shutdownAll(); return r; }

    if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if(scale <= 0) scale = 1;
    // Saved settings: display mode and droid model (--fullscreen/--windowed and --model override them)
    std::string prefDir;
    // MONACO_PREF_DIR: another settings folder (tests and screenshots, without touching the user's)
    if(const char* d = getenv("MONACO_PREF_DIR")) { prefDir = d; if(!prefDir.empty() && prefDir.back() != '/') prefDir += '/'; }
    else if(char* pp = SDL_GetPrefPath("Bavarian Builders", "MonacoDeck")) { prefDir = pp; SDL_free(pp); }
    migratePrefDir(prefDir);
    AppPrefs prefs;
    prefs.modelsDir = prefDir + "models";
    std::error_code ec;
    std::filesystem::create_directories(prefs.modelsDir, ec);
    skin::setUserDir(prefDir + "skins");   // your own skins; made when you open the folder (Settings > Display)
    prefs.skinOverride = opt.skin;
#if defined(__APPLE__) || defined(_WIN32)
    prefs.fullscreen = false;  // the default on desktops (full screen on Linux, for the handhelds); a saved choice overrides it
#endif
    DroidSetup legacy;
    bool haveLegacy = false;
    loadPrefs(prefDir + "settings.txt", prefs, legacy, haveLegacy);
    // Droid setups; the first start of this version makes them from the old per-transport pairing files
    prefs.setupsDir = prefDir.empty() ? std::string() : prefDir + "setups";
    if(!prefDir.empty() && !std::filesystem::exists(prefs.setupsDir, ec)) {
        std::string made = Setups::migrate(prefDir, prefs.setupsDir, legacy, haveLegacy);
        if(!made.empty()) prefs.current = made;
    }
    prefs.setups = Setups::load(prefs.setupsDir);
    for(DroidSetup& s: prefs.setups) {   // setups from before models per droid: the model chosen for the app so far
        if(!s.modelInherited) continue;
        s.model = prefs.appPath; s.modelZUp = prefs.appZUp; s.modelTurns = prefs.appTurns; s.modelInherited = false;
        Setups::save(prefs.setupsDir, s);
    }
    if(!opt.model.empty()) { prefs.path = opt.model; prefs.modelFromCommandLine = true; }
    if(opt.fullscreen >= 0) prefs.fullscreen = opt.fullscreen == 1;
    if(opt.layout >= 0) prefs.layout = opt.layout;
    // Borderless full screen at the desktop resolution: covers panels, docks and the title bar
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (prefs.fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
    SDL_Window* window = SDL_CreateWindow("Monaco Deck", 1280, 720, flags);
    if(window == nullptr) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
    appicon::setWindowIcon(window);
    SDL_SetWindowFullscreenMode(window, nullptr);   // nullptr = desktop mode, no video mode switch
    SDL_SetWindowFullscreen(window, prefs.fullscreen);
    bool windowFullscreen = prefs.fullscreen;
    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if(renderer == nullptr) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return 1; }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 16; style.FrameRounding = 10; style.GrabRounding = 10;
    style.WindowPadding = ImVec2(20, 20); style.FramePadding = ImVec2(14, 10); style.ItemSpacing = ImVec2(10, 10);
    style.FrameBorderSize = 1;
    style.TabRounding = 10; style.ChildRounding = 12; style.PopupRounding = 10;
    ImFont* const systemFont = loadFont(io);
    ImFont* font = systemFont;   // the skin's
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    Link link;
    // Droid setup: as saved, unless a transport option was given: then the first setup with that transport (a new one
    // if there is none). Each setup keeps its own pairing file (through a satellite transceiver, droids see the
    // bridge's radio address, not ours).
    {
        int want = -1;
        if(!opt.link.satDevice.empty()) want = DroidSetup::SATELLITE;
        if(opt.link.ble) want = DroidSetup::BLUETOOTH;
        if(opt.link.protocol == bb::rmt::DROIDDEPOT_BLE) want = DroidSetup::DROIDDEPOT;
        if(opt.link.protocol == bb::rmt::SPHERO_BLE) want = DroidSetup::SPHERO;
        if(!opt.transport.empty()) want = DroidSetup::PLUGIN;
        if(want < 0 && !opt.link.udpInterface.empty()) want = DroidSetup::NETWORK;
        if(want >= 0) {
            DroidSetup* s = prefs.currentSetup();
            auto fits = [&](const DroidSetup& x) { return x.transport == want && (want != DroidSetup::PLUGIN || x.plugin == opt.transport); };
            if(s == nullptr || !fits(*s)) {
                s = nullptr;
                for(auto& x: prefs.setups) if(fits(x)) { s = &x; break; }
            }
            if(s == nullptr) {
                DroidSetup n;
                n.transport = want;
                n.plugin = want == DroidSetup::PLUGIN ? opt.transport : "";
                n.id = Setups::newId(prefs.setupsDir);
                n.name = Setups::uniqueName(prefs.setups, want == DroidSetup::SATELLITE ? "Satellite" : Setups::transportName(n));
                prefs.setups.push_back(n);
                s = &prefs.setups.back();
            }
            if(want == DroidSetup::SATELLITE) {
                s->satDevice = opt.link.satDevice;
                if(!opt.satRadio.empty()) { s->satRadio = opt.satRadio; s->satChannel = opt.satChannel; }
            }
            if(want == DroidSetup::PLUGIN) for(auto& kv: opt.transportSettings) s->pluginSettings[kv.first] = kv.second;
            if(!prefs.setupsDir.empty()) Setups::save(prefs.setupsDir, *s);
            prefs.current = s->id;
        }
        if(prefs.currentSetup() == nullptr && !prefs.setups.empty()) prefs.current = prefs.setups[0].id;
        if(!prefDir.empty()) savePrefs(prefDir + "settings.txt", prefs);   // the setup in use, also after a migration
    }
    auto linkOptions = [&opt, &prefs, &prefDir]() {
        LinkOptions lo = opt.link;
        if(!prefDir.empty()) lo.bleIdFile = prefDir + "ble-id.bin";
        const DroidSetup& su = *prefs.currentSetup();
        // the setup's transport, not one from the command line (--transport made or picked this setup)
        lo.protocol = bb::rmt::INVALID_PROTOCOL;
        lo.configure = nullptr;
        lo.protocolName.clear();
        if(su.transport == DroidSetup::PLUGIN) {
            if(const plugins::Transport* t = plugins::findTransport(su.plugin)) usePluginTransport(lo, *t, pluginSettings(*t, su.pluginSettings));
            else lo.unavailable = "Plugin missing: " + su.plugin;
        }
        bool sat = su.transport == DroidSetup::SATELLITE;
        lo.satDevice = sat ? su.satDevice : "";
        lo.satCommand = sat && !su.satRadio.empty() ? "rss satbridge " + su.satRadio + (su.satChannel > 0 ? " " + std::to_string(su.satChannel) : "") : "";
        lo.ble = su.transport == DroidSetup::BLUETOOTH;
        if(su.transport == DroidSetup::DROIDDEPOT) lo.protocol = bb::rmt::DROIDDEPOT_BLE;
        if(su.transport == DroidSetup::SPHERO) lo.protocol = bb::rmt::SPHERO_BLE;
        if(su.transport == DroidSetup::DROIDDEPOT || su.transport == DroidSetup::SPHERO) lo.protocolName = Setups::transportName(su);
        // --password: this run pairs with it (tests); else the setup's own password or the default one
        if(!opt.link.pairingKey.valid) lo.pairingKey = bb::rmt::PairingKey::fromHex(su.pairingKey.empty() ? prefs.defaultKey : su.pairingKey);
        bool loopback = su.transport == DroidSetup::NETWORK && lo.udpInterface == "127.0.0.1";  // tests keep their own pairing
        if(!prefs.setupsDir.empty())
            lo.stateFile = loopback ? (std::filesystem::path(prefs.setupsDir) / (su.id + "-loopback.bin")).string() : Setups::pairingFile(prefs.setupsDir, su.id);
        return lo;
    };
    auto startLink = [&]() { if(prefs.connected && prefs.currentSetup() != nullptr) link.start(linkOptions()); };
    link.setTelemetryRate(prefs.telemetryRate);
    startLink();

    DroidView droid;
    // The droid's camera (Settings > Display, per setup): its feed, the texture of its newest frame, and which of the
    // two -- 3D view or camera -- is the large one on the stage (tap the small one to swap)
    CameraFeed cameraFeed;
    SDL_Texture* camTex = nullptr;
    uint64_t camSeq = 0;
    int camW = 0, camH = 0;
    std::vector<uint8_t> camPixels;
    bool cameraBig = getenv("MONACO_CAMERA_LARGE") != nullptr;   // MONACO_CAMERA_LARGE=1: start with the camera large (screenshots)
    loadModelChoice(prefs);   // the model chosen for the setup in use
    applyModel(droid, prefs);
    // The animated (URDF) model: the one the droid names, else D-O; a model file chosen in the settings wins
    DroidView urdfView;
    ModelAnimator animator;
    std::string urdfPath, urdfFailed, urdfColors;   // urdfColors: the droid's palette the model was loaded with
    float previewHeading = 0;
    DroidView::Camera cam, camDefault;
    if(!std::isnan(opt.camAzimuth)) cam.azimuth = opt.camAzimuth;
    if(!std::isnan(opt.camElevation)) cam.elevation = opt.camElevation;
    DroidView::Pose pose;
    unsigned long lastFrameMs = millis();
    Orientation orientation;
    float pots[2][2] = {{0, 0}, {0, 0}};   // the on-screen sliders; they keep their values like real pots
    PointerInput pointer;                  // the on-screen sticks and buttons, as held in the last frame
    std::string shownModel = prefs.path + (prefs.zUp ? "|z" : "|y") + std::to_string(prefs.turns);

    SDL_Gamepad* pad = nullptr;
    bool panelOpen = !opt.settingsTab.empty(), done = false, aboutOpen = opt.about;
    if(panelOpen) SettingsUI::selectTab(opt.settingsTab);
    if(opt.channelsWindow) ChannelsUI::open();
    unsigned long appStart = millis();
    // --script: scripted input instead of the gamepad, started once paired (the gamepad is ignored meanwhile)
    InputScript script;
    bool scripted = !opt.script.empty(), scriptRunning = false, scriptHeader = false;
    unsigned long scriptStart = 0, scriptLastLog = 0;
    if(scripted && !script.load(opt.script)) return 1;
    if(scripted && prefs.telemetryRate == 0) link.setTelemetryRate(10);
    bool autoPairDiscovering = false, autoPairSawBusy = false, autoPairDone = opt.pairWith.empty(), screenshotDone = opt.screenshot.empty();
    while(!done) {
        if(opt.seconds > 0 && millis() - appStart > opt.seconds * 1000) done = true;
        // --pair: search once the link is up, then pair with the named droid
        if(!autoPairDone) {
            LinkStatus ps = link.status();
            if(autoPairDiscovering && ps.busy) autoPairSawBusy = true;
            if(ps.ready && !ps.busy && !autoPairDiscovering) { link.requestDiscovery(); autoPairDiscovering = true; }
            else if(ps.ready && !ps.busy && autoPairSawBusy) {
                for(auto& n: ps.discovered) if(n.name == opt.pairWith) link.requestPairing(n);
                autoPairDone = true;
            }
        }
        SDL_Event e;
        while(SDL_PollEvent(&e)) {
            ImGui_ImplSDL3_ProcessEvent(&e);
            if(e.type == SDL_EVENT_QUIT) done = true;
            if(e.type == SDL_EVENT_GAMEPAD_ADDED && pad == nullptr) pad = SDL_OpenGamepad(e.gdevice.which);
            if(e.type == SDL_EVENT_GAMEPAD_REMOVED && pad != nullptr && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
            if(e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) panelOpen = !panelOpen;
            if(e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_C && !io.WantTextInput) panelOpen = !panelOpen;
            if(e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE && panelOpen) panelOpen = false;
            // the window manager may change it too (e.g. its own full screen shortcut)
            if(e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN || e.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
                windowFullscreen = prefs.fullscreen = e.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN;
            }
            if(e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && (e.key.scancode == SDL_SCANCODE_F11 ||
               (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) { prefs.fullscreen = !prefs.fullscreen; prefs.changed = true; }
        }

        // While the connect panel is open, the gamepad navigates the menu and the droid gets neutral values.
        // (With "keep driving" the gamepad keeps driving instead, and the menu works by touch or mouse.)
        bool menuNeutral = panelOpen && !prefs.driveInMenu;
        if(menuNeutral) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        // `liveInput` is what the controls do right now; the settings window previews mappings with it.
        ControlInput liveInput = opt.demo ? demoInput((millis() - appStart) / 1000.0f) : readInput(pad);
        pointer.applyTo(liveInput);
        pointer = PointerInput();   // filled again while the screen is drawn
        orientation.update(pad);
        liveInput.haveIMU = orientation.active;
        liveInput.roll = orientation.roll;
        liveInput.pitch = orientation.pitch;
        liveInput.heading = orientation.heading;
        memcpy(liveInput.pots, pots, sizeof(pots));
        if(scripted) {
            if(!scriptRunning && link.status().paired) { scriptRunning = true; scriptStart = millis(); printf("Script started\n"); }
            float t = scriptRunning ? (millis() - scriptStart) / 1000.0f : 0;
            if(scriptRunning) script.advance(t);
            liveInput = script.input();   // neutral before the start and after the end
            if(scriptRunning && millis() - scriptLastLog >= 100) { scriptLastLog = millis(); logTelemetry(link.status(), t, scriptHeader); }
        }
        liveInput.rightPrimary = prefs.rightPrimary;
        ControlInput in = menuNeutral ? ControlInput() : liveInput;
        in.rightPrimary = prefs.rightPrimary;
        memcpy(in.pots, pots, sizeof(pots)); // pots keep their values, also while the menu is open
        LinkStatus st = link.status();
        // A paddle with an action (Settings > Actions) does the action, and doesn't go to the droid as a button
        if(const DroidSetup* su = prefs.currentSetup())
            for(int k = 0; k < 4; k++)
                if(!su->paddleAction[k].empty()) in.buttons[ControlInput::PADDLE_L4 + k] = false;
        link.setInput(in);

        {   // The skin: --skin, else the droid setup's, else your default skin, else Deck's own. Its files are checked
            // once a second, so a skin being made shows each change.
            static std::string active;
            static unsigned long lastCheck = 0;
            const DroidSetup* cur = prefs.currentSetup();
            std::string want = !opt.skin.empty() ? opt.skin : skin::choose(cur != nullptr ? cur->skin : "", prefs.skin);
            bool reload = prefs.reloadSkins;
            if(millis() - lastCheck > 1000) { lastCheck = millis(); reload = reload || skin::changedOnDisk(skin::get(active.empty() ? want : active)); }
            if(reload) { skin::forgetAll(); prefs.reloadSkins = false; }
            if(want != active || reload) {
                const skin::Skin& sk = skin::get(want);
                skin::apply(sk, style);
                font = skin::font(sk, io, systemFont);
                prefs.skinInUse = want; prefs.skinName = sk.name; prefs.skinWarnings = sk.warnings;
                for(auto& w: sk.warnings) fprintf(stderr, "skin: %s\n", w.c_str());
                active = want;
            }
        }
        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        // Full-window background layer with the drive screen
        ImVec2 ds = io.DisplaySize;
        float s = fminf(ds.x / 1280.0f, ds.y / 720.0f);
        Canvas c{ImGui::GetBackgroundDrawList(), ImVec2((ds.x - 1280 * s) / 2, (ds.y - 720 * s) / 2), s, font};
        c.k = skin::get(prefs.skinInUse).fontScale;
        c.dl->AddRectFilled(ImVec2(0, 0), ds, ui::BG);
        const bool haveImage = skin::drawBackground(skin::get(prefs.skinInUse), renderer, c.dl, ds);

        // Top bar
        c.line(0, 96, 1280, 96, ui::BORDER, 1);
        // Layout. With a gamepad, its controls are in your hands: the screen shows them small, only to show that
        // they register (the pots stay touch-sized -- the gamepad has none), and the action bar gets large touch
        // targets. Without one, the on-screen sticks and buttons are the input (mouse, touch), and share the room
        // with a smaller action bar.
        const bool padLayout = prefs.layout == 1 || (prefs.layout == 0 && pad != nullptr);
        const float sideW = padLayout ? SIDE_W : CARD_W, sideR = padLayout ? 18 : 22;   // the side cards' width and corners
        const float pillX = 16;   // the droid box: over the left card, as wide, same corners
        const DroidSetup* setup = prefs.currentSetup();
        std::string droidLabel = setup == nullptr || setup->name.empty() ? (st.paired ? st.pairedName : "No droid") : setup->name;
        std::string droidSub = setup == nullptr ? "press View to set one up" : !prefs.connected ? "not connected" :
                               st.paired ? (st.pairedName == droidLabel ? "paired" : "paired with " + st.pairedName) :
                               (st.ready ? "not paired - press View" : "starting...");
        // status: what the link is doing (connecting over Bluetooth can take long), then its message for a while
        {
            static std::string lastMessage;
            static unsigned long messageMs = 0;
            if(st.message != lastMessage) { lastMessage = st.message; messageMs = millis(); }
            if(st.busy && !st.busyText.empty()) droidSub = st.busyText;
            else if(!st.message.empty() && millis() - messageMs < 8000) droidSub = st.message;
        }
        // the droid's battery after its name: a small battery, filled and coloured by its state, and the voltage
        std::string battText;
        ImU32 battColor = ui::MUTED;
        float battFill = 0;
        if(prefs.connected && st.batteryLevel != LinkStatus::BATTERY_NONE) {
            char b[24];
            static const char* WORDS[] = {"", "OK", "low", "critical", "charging"};
            if(st.batteryVolts > 0) snprintf(b, sizeof b, "%.1f V", st.batteryVolts);
            else snprintf(b, sizeof b, "%s", WORDS[st.batteryLevel]);
            battText = b;
            battColor = st.batteryLevel == LinkStatus::BATTERY_CRITICAL ? ui::WARN : st.batteryLevel == LinkStatus::BATTERY_LOW ? ui::LOW :
                        st.batteryLevel == LinkStatus::BATTERY_CHARGING ? ui::CHARGING : ui::OK;
            battFill = st.batteryLevel == LinkStatus::BATTERY_CRITICAL ? 0.15f : st.batteryLevel == LinkStatus::BATTERY_LOW ? 0.4f : 0.85f;
        }
        const float battW = battText.empty() ? 0 : 16 + 30 + 6 + c.textWidth(20, battText.c_str());
        const float pillW = sideW;
        const float nameSize = fitSize(c, 26, pillW - 76 - 14 - battW, droidLabel.c_str()), subSize = fitSize(c, 20, pillW - 76 - 14, droidSub.c_str());
        c.rect(pillX, 12, pillW, 72, ui::PILL, sideR);
        c.frame(pillX, 12, pillW, 72, ui::TRACK, sideR);
        c.circle(pillX + 36, 48, 26, ui::RAISED);
        c.circle(pillX + 36, 53, 10, ui::SHELL); c.circle(pillX + 36, 53, 3.5f, ui::ACCENT);
        c.text(pillX + 76, 17, nameSize, ui::TEXT, droidLabel.c_str());
        if(!battText.empty()) {
            float bx = pillX + 76 + c.textWidth(nameSize, droidLabel.c_str()) + 16, by = 24;
            c.frame(bx, by, 26, 14, battColor, 3, 1.5f);
            c.rect(bx + 26, by + 4, 3, 6, battColor, 1);
            c.rect(bx + 3, by + 3, 20 * battFill, 8, battColor, 1.5f);
            c.text(bx + 36, 21, 20, battColor, battText.c_str());
        }
        c.text(pillX + 76, 50, subSize, ui::MUTED, droidSub.c_str());
        // the pill opens the connect panel when clicked or tapped
        ImGui::SetNextWindowPos(c.P(pillX, 12)); ImGui::SetNextWindowSize(ImVec2(pillW * s, 72 * s));
        ImGui::Begin("##pill", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
        ImGui::SetCursorPos(ImVec2(0, 0));
        if(ImGui::InvisibleButton("droid", ImVec2(pillW * s, 72 * s))) panelOpen = !panelOpen;
        ImGui::End();

        // info button (circled i) at the right end: the About popup
        {
            const float ix = 1280 - 24 - 26, iy = 48, ir = 26;
            c.circle(ix, iy, ir, ui::PILL);
            c.ring(ix, iy, ir, ui::TRACK, 2);
            c.circle(ix, iy - 11, 3.5f, ui::MUTED);
            c.rect(ix - 3, iy - 3, 6, 18, ui::MUTED, 2);
            ImGui::SetNextWindowPos(c.P(ix - ir - 6, iy - ir - 6)); ImGui::SetNextWindowSize(ImVec2((2 * ir + 12) * s, (2 * ir + 12) * s));
            ImGui::Begin("##info", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
            ImGui::SetCursorPos(ImVec2(0, 0));
            if(ImGui::InvisibleButton("info", ImVec2((2 * ir + 12) * s, (2 * ir + 12) * s))) aboutOpen = true;
            ImGui::End();
        }
        const float rightEdge = 1280 - 24 - 52 - 20;   // the link and input lines end left of the info button
        std::string linkText = st.error.empty() ? st.transport : st.error;
        bool live = st.haveTelemetry && st.telemetryAgeMs < 1000;
        // Weak link: the droid still answers, but with gaps -- 4 lost telemetry packets in a row at the usual
        // 10 Hz. Warns before the link drops (the droid's own failsafe acts on the control packets).
        bool weak = st.error.empty() && st.link.valid && st.link.ageMS < 1000 && st.link.maxGapMS > 400;
        if(weak) linkText += "  -  weak link (" + std::to_string(st.link.maxGapMS) + " ms gap)";
        if(!st.versionError.empty()) { linkText = st.versionError; weak = true; }   // the droid is ignored until updated
        float rightW = rightEdge - (pillX + pillW + 24);   // what's left of the top bar for the link and input lines
        float ls = fitSize(c, 22, rightW - 24, linkText.c_str());
        c.circle(rightEdge - c.textWidth(ls, linkText.c_str()) - 18, 33, 7, !st.error.empty() || weak ? ui::WARN : live ? ui::OK : ui::MUTED);
        c.text(rightEdge - c.textWidth(ls, linkText.c_str()), 22, ls, ui::MUTED, linkText.c_str());
        std::string scriptText = "Script: " + (scriptRunning ? script.lastSet() : std::string("waiting for pairing"));
        const char* inputText = scripted ? scriptText.c_str() : opt.demo ? "Demo signal" : pad ? SDL_GetGamepadName(pad) : "Keyboard (no gamepad)";
        float is = fitSize(c, 20, rightW, inputText);
        c.text(rightEdge - c.textWidth(is, inputText), 54, is, ui::FAINT, inputText);

        const float stageX = 16 + sideW + 16, stageW = 1280 - 2 * stageX;   // between the sides
        const float stageBottom = padLayout ? 560 : 536, estopY = stageBottom - 70;
        const float wellY = padLayout ? 566 : 616, wellH = 712 - wellY;   // the Actions box along the bottom
        const float barY = wellY + 26, barH = wellH - 26 - 8;                // its buttons, under the title
        bool paddles[4] = {};   // the Steam Deck's back buttons L4, L5, R4, R5 (also those with an action)
        for(int k = 0; k < 4 && !menuNeutral; k++) paddles[k] = liveInput.buttons[ControlInput::PADDLE_L4 + k];
        auto label = [](const std::string& l, const char* fallback) { return l.empty() ? fallback : l.c_str(); };
        // Each half is one remote of a pair: the primary (orange; by default it drives) on the left unless
        // Settings > Mappings says the right side
        const bool rp = prefs.rightPrimary;
        const char* roleL = rp ? "Secondary" : "Primary";
        const char* roleR = rp ? "Primary" : "Secondary";
        const ImU32 colL = rp ? ui::BLUE : ui::ACCENT, colR = rp ? ui::ACCENT : ui::BLUE;
        if(padLayout) {
            const float rx = 1280 - 16 - SIDE_W;
            drawCompactSide(c, 16, 108, label(prefs.stickTitle[0], "Left stick"), roleL, in.leftX, in.leftY, colL, pots[0], 0);
            drawCompactSide(c, rx, 108, label(prefs.stickTitle[1], "Right stick"), roleR, in.rightX, in.rightY, colR, pots[1], 1);
            const float y0 = 108 + SIDE_H + 12, rh = 40, gap = 8, w3 = (SIDE_W - 2 * gap) / 3, w4 = (SIDE_W - 3 * gap) / 4;
            auto row3 = [&](float x, float y, const char* l[3], const bool on[3], const float lv[3]) {
                for(int k = 0; k < 3; k++) if(l[k] != nullptr) drawMiniChip(c, x + k * (w3 + gap), y, w3, rh, l[k], on[k], lv[k]);
            };
            const auto& b = in.buttons;
            const char* l1[3] = {"L1", "L2", "L3"};
            bool o1[3] = {b[ControlInput::L1], in.triggerL > 0.5f, b[ControlInput::LEFT_STICK]};
            float v1[3] = {0, in.triggerL, 0};
            row3(16, y0, l1, o1, v1);
            const char* l2[3] = {"L4", "L5", nullptr};
            bool o2[3] = {paddles[0], paddles[1], false};
            float v0[3] = {0, 0, 0};
            row3(16, y0 + rh + gap, l2, o2, v0);
            const char* r1[3] = {"R1", "R2", "R3"};
            bool p1[3] = {b[ControlInput::R1], in.triggerR > 0.5f, b[ControlInput::RIGHT_STICK]};
            float u1[3] = {0, in.triggerR, 0};
            row3(rx, y0, r1, p1, u1);
            const char* r2[3] = {"R4", "R5", "Start"};
            bool p2[3] = {paddles[2], paddles[3], b[ControlInput::START]};
            row3(rx, y0 + rh + gap, r2, p2, v0);
            // buttons 1-4: the D-pad on the left, A B X Y on the right
            static const char* dpad[4] = {"Dn", "Rt", "Lt", "Up"};
            static const char* face[4] = {"A", "B", "X", "Y"};
            static const int dpadB[4] = {ControlInput::DPAD_DOWN, ControlInput::DPAD_RIGHT, ControlInput::DPAD_LEFT, ControlInput::DPAD_UP};
            static const int faceB[4] = {ControlInput::A, ControlInput::B, ControlInput::X, ControlInput::Y};
            for(int k = 0; k < 4; k++) {
                drawMiniChip(c, 16 + k * (w4 + gap), y0 + 2 * (rh + gap), w4, rh, dpad[k], b[dpadB[k]]);
                drawMiniChip(c, rx + k * (w4 + gap), y0 + 2 * (rh + gap), w4, rh, face[k], b[faceB[k]]);
            }
        } else {
            char v1[32], v2[32], v3[32], v4[32];
            snprintf(v1, sizeof v1, "%.2f", in.leftY); snprintf(v2, sizeof v2, "%.2f", in.leftX);
            snprintf(v3, sizeof v3, "%.2f", in.rightX); snprintf(v4, sizeof v4, "%.2f", in.rightY);
            drawStickCard(c, 16, 108, label(prefs.stickTitle[0], "Left stick"), roleL, in.leftX, in.leftY,
                          label(prefs.stickY[0], "Up/down"), v1, label(prefs.stickX[0], "Left/right"), v2, colL, pots[0], 0, pointer);
            drawStickCard(c, 1280 - 16 - CARD_W, 108, label(prefs.stickTitle[1], "Right stick"), roleR, in.rightX, in.rightY,
                          label(prefs.stickY[1], "Up/down"), v4, label(prefs.stickX[1], "Left/right"), v3, colR, pots[1], 1, pointer);
            // buttons 5-8 of each half under its card -- stick click, shoulder, trigger, paddle (as on the Steam
            // Deck) -- and Start, for the E-stop combo
            const float cy = 108 + CARD_H + 10, ch = 52, g = 8, w4 = (CARD_W - 3 * g) / 4, w5 = (CARD_W - 4 * g) / 5, rx = 1280 - 16 - CARD_W;
            pointer.buttons[ControlInput::L1] = drawChip(c, 16, cy, w4, ch, "L1", in.buttons[ControlInput::L1]);
            pointer.triggerL = drawChip(c, 16 + (w4 + g), cy, w4, ch, "L2", in.triggerL > 0.5f);
            pointer.buttons[ControlInput::LEFT_STICK] = drawChip(c, 16 + 2 * (w4 + g), cy, w4, ch, "L3", in.buttons[ControlInput::LEFT_STICK]);
            pointer.buttons[ControlInput::PADDLE_L4] = drawChip(c, 16 + 3 * (w4 + g), cy, w4, ch, "L4", liveInput.buttons[ControlInput::PADDLE_L4]);
            pointer.buttons[ControlInput::R1] = drawChip(c, rx, cy, w5, ch, "R1", in.buttons[ControlInput::R1]);
            pointer.triggerR = drawChip(c, rx + (w5 + g), cy, w5, ch, "R2", in.triggerR > 0.5f);
            pointer.buttons[ControlInput::RIGHT_STICK] = drawChip(c, rx + 2 * (w5 + g), cy, w5, ch, "R3", in.buttons[ControlInput::RIGHT_STICK]);
            pointer.buttons[ControlInput::PADDLE_R4] = drawChip(c, rx + 3 * (w5 + g), cy, w5, ch, "R4", liveInput.buttons[ControlInput::PADDLE_R4]);
            pointer.buttons[ControlInput::START] = drawChip(c, rx + 4 * (w5 + g), cy, w5, ch, "Start", in.buttons[ControlInput::START]);
        }
        char imuText[48];
        if(orientation.active) snprintf(imuText, sizeof imuText, "IMU %.0f %.0f %.0f", in.roll, in.pitch, in.heading);
        else snprintf(imuText, sizeof imuText, "No IMU");

        // Droid stage: the 3D model follows the commands -- head with the right stick, wheels and body lean
        // with the left stick. (Telemetry from the droid could drive it instead, later.)
        float dt = fminf(0.1f, (millis() - lastFrameMs) / 1000.0f);
        {   // MONACO_FPS=1: frame rate and the slowest frame every 5 s on stdout (e.g. to check a large model on a handheld)
            static const bool fpsLog = getenv("MONACO_FPS") != nullptr;
            static unsigned long windowStart = millis(), worst = 0; static int frames = 0;
            if(fpsLog) {
                frames++; worst = std::max(worst, millis() - lastFrameMs);
                if(millis() - windowStart >= 5000) {
                    printf("fps %.1f, slowest frame %lu ms\n", frames * 1000.0f / (millis() - windowStart), worst);
                    fflush(stdout); windowStart = millis(); frames = 0; worst = 0;
                }
            }
        }
        lastFrameMs = millis();
        auto ease = [dt](float& v, float target) { v += (target - v) * fminf(1.0f, dt * 8); };
        // the preview drives with the primary half's stick (as the default mixes do)
        const float driveX = prefs.rightPrimary ? in.rightX : in.leftX, driveY = prefs.rightPrimary ? in.rightY : in.leftY;
        ease(pose.headPitch, in.haveIMU ? fmaxf(-25, fminf(25, in.pitch)) : 0);
        ease(pose.headHeading, in.haveIMU ? fmaxf(-60, fminf(60, in.heading)) : 0);
        ease(pose.bodyTilt, driveY * 10);
        ease(pose.yaw, driveX * 25);
        pose.wheelAngle += driveY * (1.0f / 0.1155f) * dt; // up to 1 m/s on a 0.1155 m wheel
        // The droid's camera: running while the setup asks for it; its newest frame into the texture
        const DroidSetup* camSetup = prefs.currentSetup();
        const bool camOn = camSetup != nullptr && camSetup->camera && !camSetup->cameraUrl.empty();
        if(camOn) cameraFeed.start(camSetup->cameraUrl);
        else if(cameraFeed.running()) { cameraFeed.stop(); camW = camH = 0; }
        prefs.cameraStatus = camOn ? cameraFeed.status() : "";
        if(camOn && cameraFeed.frameIfNewer(camSeq, camPixels, camW, camH)) {
            float tw = 0, th = 0;
            if(camTex != nullptr) SDL_GetTextureSize(camTex, &tw, &th);
            if(camTex == nullptr || int(tw) != camW || int(th) != camH) {
                if(camTex != nullptr) SDL_DestroyTexture(camTex);
                camTex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, camW, camH);
            }
            if(camTex != nullptr) SDL_UpdateTexture(camTex, nullptr, camPixels.data(), camW * 4);
        }
        // Stage layout with the camera. 3D view large: the camera small at the top right (below the telemetry chips).
        // Camera large: it fills the stage (its aspect, top-aligned; the E-stop stays on top of it), the 3D view small
        // in its top right corner, covering at most a tenth of it
        const bool camLarge = camOn && cameraBig;
        float insetW = stageW * 0.32f, insetH = insetW * 0.75f;
        float insetX = stageX + stageW - insetW - 4, insetY = 172;
        float camX = 0, camY = 0, camBoxW = 0, camBoxH = 0;
        if(camLarge) {
            const float bw = stageW, bh = stageBottom - 108;
            const float aspect = camW > 0 && camH > 0 ? float(camW) / camH : 4.0f / 3.0f;
            camBoxW = fminf(bw, bh * aspect); camBoxH = camBoxW / aspect;
            camX = stageX + (bw - camBoxW) / 2; camY = 108;
            insetW = camBoxW * 0.28f; insetH = insetW * 0.75f;
            const float maxArea = 0.1f * camBoxW * camBoxH;
            if(insetW * insetH > maxArea) { float k = sqrtf(maxArea / (insetW * insetH)); insetW *= k; insetH *= k; }
            insetX = camX + camBoxW - insetW - 8; insetY = camY + 8;
        }
        auto drawCamera = [&](float x, float y, float w, float h, bool small) {
            c.rect(x, y, w, h, ui::PANEL, 12);
            bool haveFrame = camTex != nullptr && camW > 0 && camH > 0 && cameraFeed.live();
            if(haveFrame) {   // letterboxed into the box
                float k = fminf(w / camW, h / camH), dw = camW * k, dh = camH * k;
                float dx = x + (w - dw) / 2, dy = y + (h - dh) / 2;
                c.dl->AddImageRounded((ImTextureID)(intptr_t)camTex, c.P(dx, dy), c.P(dx + dw, dy + dh), ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, 10 * s);
            } else {
                std::string st = cameraFeed.status();
                c.textCentered(x + w / 2, y + h / 2 - (small ? 22 : 30), small ? 18 : 24, ui::TEXT, "Camera");
                c.textCentered(x + w / 2, y + h / 2 + 2, small ? 14 : 18, ui::MUTED, st.c_str());
            }
            c.frame(x, y, w, h, small ? ui::BORDER : ui::TRACK, 12);
        };
        // The 3D view: on the stage as always, or small in the inset while the camera is large
        float modelX = 640, modelY = 310, modelK = 1;
        if(camLarge) {
            drawCamera(camX, camY, camBoxW, camBoxH, false);
            c.rect(insetX, insetY, insetW, insetH, ui::alpha(ui::PANEL, 230), 12);
            c.dl->PushClipRect(c.P(insetX, insetY), c.P(insetX + insetW, insetY + insetH), true);
            modelK = insetH / (stageBottom - 108);
            modelX = insetX + insetW / 2; modelY = insetY + insetH * 0.6f;
        }
        // the floor under the droid: a soft disc and a darker contact shadow, lying on the 3D ground (so they stay
        // under the droid from every camera angle, with the trail)
        auto drawFloor = [&](float focal, float groundY) {
            DroidView::drawGroundDisc(c.dl, c.P(modelX, modelY), focal, cam, groundY, 0.19f, 0.07f, ui::FLOOR);
            DroidView::drawGroundDisc(c.dl, c.P(modelX, modelY), focal, cam, groundY + 0.001f, 0.07f, 0.06f, IM_COL32(6, 8, 11, 170));
        };
        // which URDF model: the droid's, else D-O -- unless a model file was chosen in the settings
        std::string wantUrdf;
        if(isModelName(prefs.path)) {   // a model chosen by name; if it's gone, the droid's own
            wantUrdf = findDroidModel(prefs.path, prefs.modelsDir);
            if(wantUrdf.empty()) wantUrdf = findModelForDroid(st.droid->modelKnown ? st.droid->modelName : "", st.droid->droidType, prefs.modelsDir);
        }
        else if(isUrdfPath(prefs.path)) wantUrdf = prefs.path;
        else if(prefs.path.empty())   // the droid's model, else a generic one for its type (D-O for none)
            wantUrdf = findModelForDroid(st.droid->modelKnown ? st.droid->modelName : "", st.droid->droidType, prefs.modelsDir);
        // remember what the droid announced with its setup: the droid list shows its model while it isn't connected
        if(DroidSetup* cs = prefs.currentSetup(); cs != nullptr && st.paired && st.droid->modelKnown &&
           (cs->droidModel != st.droid->modelName || cs->droidType != st.droid->droidType || cs->droidVariant != st.droid->modelVariant ||
            cs->droidName != st.pairedName)) {
            cs->droidModel = st.droid->modelName; cs->droidType = st.droid->droidType; cs->droidVariant = st.droid->modelVariant;
            cs->droidName = st.pairedName;
            if(!(prefs.drafting && cs == &prefs.draft) && !prefs.setupsDir.empty()) Setups::save(prefs.setupsDir, *cs);   // a draft: once named
        }
        // the droid's colours only for its own model, not for one chosen in the settings
        // (a variant sharing the model, e.g. a Sphero R2-Q5 on R2: colors-R2-Q5.txt in the model's folder; spaces
        // left out of the file name: "Droid Depot" is colors-DroidDepot.txt)
        std::string wantColors;
        if(prefs.path.empty() && !st.droid->modelVariant.empty() && !wantUrdf.empty()) {
            std::string v = st.droid->modelVariant;
            v.erase(std::remove(v.begin(), v.end(), ' '), v.end());
            std::ifstream cf(std::filesystem::path(wantUrdf).parent_path() / ("colors-" + v + ".txt"));
            wantColors.assign(std::istreambuf_iterator<char>(cf), std::istreambuf_iterator<char>());
        }
        if((wantUrdf != urdfPath || wantColors != urdfColors) && wantUrdf != urdfFailed) {
            std::string err;
            if(wantUrdf.empty()) urdfPath.clear();
            else if(urdfView.loadURDF(wantUrdf, err, droidModelColors(wantUrdf, prefs.modelsDir), wantColors)) { urdfPath = wantUrdf; urdfColors = wantColors; animator.setModel(&urdfView.urdf()); printf("Model: %s\n", wantUrdf.c_str()); }
            else { urdfFailed = wantUrdf; fprintf(stderr, "%s\n", err.c_str()); }
        }
        bool useUrdf = !urdfPath.empty() && urdfView.isURDF();
        prefs.modelInUse = useUrdf ? urdfPath : prefs.status;
        if(useUrdf) {
            // Joint values through the model's bindings: extended telemetry where the droid streams it, base
            // telemetry (attitude, speed) otherwise; without any telemetry, a preview from the sticks
            // (both smoothed by the link's jitter buffers: interpolated between frames, a little behind)
            std::map<std::string, float> channels;
            std::vector<float> values;
            bb::rmt::Telemetry bt;
            unsigned long nowMs = millis();
            if(st.droid->channelsLoaded && link.playbackChannels(nowMs, values))
                for(size_t i = 0; i < st.droid->channels.size() && i < values.size(); i++)
                    channels[st.droid->channels[i].group + "." + st.droid->channels[i].name] = values[i];
            ModelAnimator::Base base;
            if(link.playbackBase(nowMs, bt)) {
                base.valid = true;
                base.speed = bt.speed; base.pitch = bt.imuPitch; base.roll = bt.imuRoll; base.heading = bt.imuHeading;
            } else if(channels.empty()) {
                previewHeading = fmodf(previewHeading + driveX * 90 * dt + 360, 360);
                base.valid = true;
                base.speed = driveY; base.pitch = driveY * 8; base.heading = previewHeading;
                if(in.haveIMU) { channels["head.pitch"] = -fmaxf(-25, fminf(25, in.pitch)) * 0.01745f; channels["head.heading"] = -fmaxf(-60, fminf(60, in.heading)) * 0.01745f; }
            }
            for(auto& kv: opt.channels) channels[kv.first] = kv.second;
            animator.update(dt, channels, base);
            {
                const float refH = 0.45f, size = urdfView.urdfFrameSize(), k = size > 0.05f ? refH / size : 1.0f;
                drawFloor(800 * s * k * modelK, -0.126f / k);
            }
            {   // the trail: where the droid went (odometry), a point every 2 cm, the last 4 m; drawn under the model,
                // fading out with age and towards the edges of the stage (or of the small view)
                static std::vector<std::pair<float, float>> trail;
                static float trailLength = 0;
                static std::string trailModel;   // a new model starts its odometry at 0, and a new trail
                const std::pair<float, float> now(animator.positionX(), -animator.positionY());   // as drawGround() has it
                if(urdfPath != trailModel) { trail.clear(); trailLength = 0; trailModel = urdfPath; }
                float step = trail.empty() ? 0 : hypotf(now.first - trail.back().first, now.second - trail.back().second);
                if(step > 1.0f) { trail.clear(); trailLength = 0; step = 0; }   // the odometry was reset
                if(trail.empty() || step >= 0.02f) { trail.push_back(now); trailLength += step; }
                while(trail.size() > 2 && trailLength > 4.0f) {
                    trailLength -= hypotf(trail[1].first - trail[0].first, trail[1].second - trail[0].second);
                    trail.erase(trail.begin());
                }
                const float refH = 0.45f, size = urdfView.urdfFrameSize(), k = size > 0.05f ? refH / size : 1.0f;
                const ImVec2 fadeMin = camLarge ? c.P(insetX, insetY) : c.P(stageX - 12, 108 - 12);
                const ImVec2 fadeMax = camLarge ? c.P(insetX + insetW, insetY + insetH) : c.P(stageX + stageW + 12, stageBottom + 12);
                DroidView::drawTrail(c.dl, c.P(modelX, modelY), 800 * s * k * modelK, cam, -0.126f / k, now.first, now.second, trail,
                                     ui::TRAIL, 3 * s * modelK, fadeMin, fadeMax, 70 * s * modelK);
            }
            std::map<std::string, float> joints = animator.joints();
            joints["base_x"] = joints["base_y"] = 0;   // the model stays on its spot on the stage
            // framed like D-O (0.45 m tall, ground 0.126 m below the stage's centre): taller droids drawn smaller,
            // long and low ones (a mouse droid) by their length
            const float refH = 0.45f, size = urdfView.urdfFrameSize(), k = size > 0.05f ? refH / size : 1.0f;
            urdfView.drawURDF(c.dl, c.P(modelX, modelY), 800 * s * k * modelK, cam, joints, -0.126f / k);
        } else {
            drawFloor(800 * s * modelK, -0.126f);
            droid.draw(c.dl, c.P(modelX, modelY), 800 * s * modelK, cam, pose);
        }
        if(camLarge) {
            c.dl->PopClipRect();
            c.frame(insetX, insetY, insetW, insetH, ui::BORDER, 12);
        } else if(camOn) drawCamera(insetX, insetY, insetW, insetH, true);
        if(!droid.loaded() && !useUrdf && !camLarge) {
            c.textCentered(640, 220, 36, ui::TEXT, "No droid model");
            c.textCentered(640, 274, 24, ui::MUTED, "Choose one in the settings");
            c.textCentered(640, 306, 24, ui::MUTED, "(View button), tab \"Display\"");
        }
        // drag on the stage to orbit the camera, double-click to reset
        ImGui::SetNextWindowPos(c.P(stageX, 108)); ImGui::SetNextWindowSize(ImVec2(stageW * s, (stageBottom - 108) * s));
        ImGui::Begin("##stage", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::SetCursorPos(ImVec2(0, 0));
        // The small view (camera or 3D) is part of the stage: a tap there swaps the two, a drag starting there does
        // nothing. (Not a window of its own: windows with NoBringToFrontOnFocus are created below the existing ones,
        // so the stage would get its taps.)
        ImGui::InvisibleButton("stage", ImVec2(stageW * s, (stageBottom - 108) * s));
        const ImVec2 insetMin = c.P(insetX, insetY), insetMax = c.P(insetX + insetW, insetY + insetH);
        auto inInset = [&](ImVec2 p) { return camOn && p.x >= insetMin.x && p.x < insetMax.x && p.y >= insetMin.y && p.y < insetMax.y; };
        const bool pressInInset = inInset(io.MouseClickedPos[ImGuiMouseButton_Left]);
        const float tapSlop = 12 * s;   // a finger moves a little during a tap
        if(ImGui::IsItemActive() && !pressInInset && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
            cam.azimuth -= io.MouseDelta.x * 0.35f;
            cam.elevation = fmaxf(-5, fminf(80, cam.elevation + io.MouseDelta.y * 0.25f));
        }
        if(ImGui::IsItemDeactivated() && pressInInset && inInset(io.MousePos) &&
           io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] <= tapSlop * tapSlop) cameraBig = !cameraBig;
        if(ImGui::IsItemHovered() && !inInset(io.MousePos) && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) cam = camDefault;
        ImGui::End();
        // link state and IMU: top left of the stage, level with the stick cards, the telemetry chips right of them.
        // While the camera is large: top left on the image, on a plate, the chips below them
        const char* linkState = live ? "Live" : (st.paired ? "Waiting for telemetry" : "Not connected");
        const float infoW = fmaxf(24 + c.textWidth(22, linkState), 4 + c.textWidth(20, imuText)) + 16;
        {
            const float lx = camLarge ? camX + 14 : stageX, ly = camLarge ? camY + 12 : 108;
            if(camLarge) c.rect(lx - 6, ly - 4, infoW, 64, ui::alpha(ui::PANEL, 200), 10);
            c.dl->AddCircleFilled(c.P(lx + 10, ly + 13), 6 * s, live ? ui::OK : ui::MUTED);
            c.text(lx + 24, ly, 22, ui::MUTED, linkState);
            c.text(lx + 4, ly + 32, 20, orientation.active ? ui::MUTED : ui::FAINT, imuText);
        }
        if(st.haveTelemetry) {
            char t1[32], t2[32], t3[32];
            snprintf(t1, sizeof t1, "%.2f m/s", st.telemetry.speed);
            snprintf(t2, sizeof t2, "Pitch %.1f", st.telemetry.imuPitch);
            snprintf(t3, sizeof t3, "Heading %.0f", st.telemetry.imuHeading);
            float ts = 26, total = c.textWidth(ts, t1) + c.textWidth(ts, t2) + c.textWidth(ts, t3) + 3 * 32 + 20;
            if(camLarge) {   // a column under the link state, smaller
                float y = camY + 84;
                for(const char* t: {t1, t2, t3}) {
                    float w = c.textWidth(20, t) + 24;
                    c.rect(camX + 8, y, w, 36, ui::alpha(ui::PANEL, 200), 10);
                    c.text(camX + 20, y + 18 - 12, 20, ui::TEXT, t);
                    y += 42;
                }
            }
            const float room = stageW - infoW;
            if(total > room) { ts *= room / total; total = room; }
            float x = stageX + stageW - total;
            if(!camLarge) for(const char* t: {t1, t2, t3}) {
                float w = c.textWidth(ts, t) + 32;
                c.rect(x, 108, w, 54, ui::PANEL, 14); c.frame(x, 108, w, 54, ui::BORDER, 14);
                c.text(x + 16, 135 - ts * 0.6f, ts, ui::TEXT, t);
                x += w + 10;
            }
        }

        // Without a gamepad: a row with buttons 1-4 of each remote -- D-pad (left), A B X Y (right) -- to click
        // or tap (labels: the settings', else P1-4 / S1-4). With one, the chips beside the stage show them.
        static const char* keys[8] = {"Dn", "Rt", "Lt", "Up", "A", "B", "X", "Y"};
        static const char* pnames[4] = {"P1", "P2", "P3", "P4"}, *snames[4] = {"S1", "S2", "S3", "S4"};
        const char* names[8];   // by the role of the half: P1-4 on the primary, S1-4 on the secondary
        for(int i = 0; i < 4; i++) { names[i] = prefs.rightPrimary ? snames[i] : pnames[i]; names[4 + i] = prefs.rightPrimary ? pnames[i] : snames[i]; }
        static const int buttonOf[8] = {ControlInput::DPAD_DOWN, ControlInput::DPAD_RIGHT, ControlInput::DPAD_LEFT, ControlInput::DPAD_UP,
                                        ControlInput::A, ControlInput::B, ControlInput::X, ControlInput::Y};
        const ImU32 badgeBg[8] = {ui::RAISED, ui::RAISED, ui::RAISED, ui::RAISED, ui::BADGE_BG[0], ui::BADGE_BG[1], ui::BADGE_BG[2], ui::BADGE_BG[3]};
        const ImU32 badgeFg[8] = {ui::LABEL, ui::LABEL, ui::LABEL, ui::LABEL, ui::BADGE_FG[0], ui::BADGE_FG[1], ui::BADGE_FG[2], ui::BADGE_FG[3]};
        if(!padLayout) {
            c.line(0, stageBottom + 6, 1280, stageBottom + 6, ui::BORDER, 1);
            for(int i = 0; i < 8; i++) {
                float x = 16 + i * 156 + (i >= 4 ? 8 : 0);
                pointer.buttons[buttonOf[i]] = drawActionButton(c, x, stageBottom + 14, 148, 60, keys[i], badgeBg[i], badgeFg[i], label(prefs.buttonLabel[i], names[i]), in.buttons[buttonOf[i]]);
            }
        }
        if(st.inputStale || menuNeutral) {
            const char* m = menuNeutral ? "Menu open: sending neutral values" : "No input: sending neutral values";
            if(haveImage || camLarge) { float w = c.textWidth(24, m) + 32; c.rect(640 - w / 2, estopY - 40, w, 36, ui::PANEL, 10); }   // a plate over the image
            c.textCentered(640, estopY - 34, 24, ui::NOTICE, m);
        }

        // E-STOP: always visible at the bottom of the stage. When the droid reports it latched, a banner and
        // the button resets it instead (if the droid allows remote reset).
        {
            const ImU32 ESTOP_TEXT = IM_COL32(233, 237, 243, 255);   // fixed, like the button: not a skin colour
            Canvas e = c;   // and in the system font at its size, whatever the skin's font
            e.font = systemFont; e.k = 1;
            bool latched = st.haveTelemetry && st.telemetryAgeMs < 2000 && st.telemetry.estopLatched;
            if(latched) {
                c.rect(stageX + 20, 250, stageW - 40, 70, IM_COL32(120, 20, 20, 235), 16);
                e.textCentered(640, 266, 34, ESTOP_TEXT, "E-STOP LATCHED");
            }
            // Another transmitter drives the droid: ours is ignored until we take over (any button, 2 s)
            bool inactive = st.haveTelemetry && st.telemetryAgeMs < 2000 && !st.telemetry.activeTransmitter;
            if(inactive && !latched) {
                c.rect(stageX + 20, 250, stageW - 40, 86, IM_COL32(110, 84, 20, 235), 16);
                e.textCentered(640, 258, 30, ESTOP_TEXT, "NOT ACTIVE: another remote drives");
                e.textCentered(640, 296, 22, ESTOP_TEXT, "Hold any button for 2 s to take over");
            }
            const float bw = 260, bh = 56, bx = 640 - bw / 2, by = estopY;
            ImU32 bg = latched ? IM_COL32(60, 66, 78, 255) : st.estopSending ? IM_COL32(255, 70, 60, 255) : IM_COL32(200, 30, 30, 255);
            c.rect(bx, by, bw, bh, bg, 14);
            c.frame(bx, by, bw, bh, IM_COL32(255, 220, 210, 255), 14);
            const char* btext = latched ? "Reset E-stop" : st.estopSending ? "E-STOP sent" : "E-STOP";
            if(latched) e.textCentered(640, by + 14, 30, ESTOP_TEXT, btext);
            else {   // the combo inside the button, where the stage can't cover it (it triggers, it doesn't reset)
                e.textCentered(640, by + 6, 26, ESTOP_TEXT, btext);
                e.textCentered(640, by + 35, 14, ESTOP_TEXT, "or L1 + R1 + Start");
            }
            ImGui::SetNextWindowPos(c.P(bx, by)); ImGui::SetNextWindowSize(ImVec2(bw * s, bh * s));
            ImGui::Begin("##estop", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
            ImGui::SetCursorPos(ImVec2(0, 0));
            if(ImGui::InvisibleButton("estop", ImVec2(bw * s, bh * s))) {
                if(latched) link.requestResetEstop();
                else link.triggerEstop();
            }
            ImGui::End();
        }

        // The action bar: the droid's pinned actions (Settings > Actions) as buttons along the bottom -- large touch
        // targets with a gamepad, smaller for the mouse. Pressing fires a trigger or switches a toggle (lit while
        // on); a hold runs while pressed. The back paddles (L4, L5, R4, R5) do the same for the actions put on
        // them; their badge shows on the button.
        // recessed: darker than the background, with a shadow along its top edge
        const bool lightBg = ui::light(ui::BG);
        c.rect(16, wellY, 1248, wellH, IM_COL32(0, 0, 0, lightBg ? 20 : 110), 16);
        for(int k = 0; k < 4; k++) c.dl->AddLine(c.P(16 + 14, wellY + 1.5f + k), c.P(1264 - 14, wellY + 1.5f + k), IM_COL32(0, 0, 0, lightBg ? 22 - k * 5 : 70 - k * 16), 1.0f * s);
        c.frame(16, wellY, 1248, wellH, ui::BORDER, 16);
        c.text(32, wellY + 5, 16, ui::MUTED, "Actions");
        if(DroidSetup* setup = prefs.currentSetup()) {
            static std::map<std::string, bool> wasDown;   // per bar button / paddle: pressed in the last frame
            auto findAction = [&st](const std::string& key, int& g, int& i) {
                size_t slash = key.find('/');
                if(slash == std::string::npos) return false;
                for(size_t gi = 0; gi < st.droid->actions.size(); gi++) {
                    if(st.droid->actions[gi].name != key.substr(0, slash)) continue;
                    for(size_t ii = 0; ii < st.droid->actions[gi].actions.size(); ii++)
                        if(st.droid->actions[gi].actions[ii].name == key.substr(slash + 1)) { g = int(gi); i = int(ii); return true; }
                }
                return false;
            };
            auto use = [&](const std::string& id, int g, int i, bool down) {
                const bb::rmt::RemoteAction& a = st.droid->actions[g].actions[i];
                bool& was = wasDown[id];
                if(a.type == bb::rmt::ACTION_HOLD && down) link.holdAction(g, i);
                else if(down && !was) link.requestAction(g, i, a.type == bb::rmt::ACTION_TOGGLE ? bb::rmt::ACTION_FLIP : bb::rmt::ACTION_ON);
                was = down;
            };
            static const char* paddleNames[4] = {"L4", "L5", "R4", "R5"};
            for(int k = 0; k < 4; k++) {
                int g, i;
                if(!setup->paddleAction[k].empty() && findAction(setup->paddleAction[k], g, i)) use(std::string("paddle") + paddleNames[k], g, i, paddles[k]);
            }
            std::vector<std::pair<int, int>> shown;
            std::vector<std::string> keysShown;
            for(const std::string& key: setup->pinnedActions) {
                int g, i;
                if(shown.size() < 8 && findAction(key, g, i)) { shown.push_back({g, i}); keysShown.push_back(key); }   // not (yet) read: left out
            }
            const float gap = 12, total = 1248 - 32;
            if(shown.empty()) {
                if(st.droid->actionsLoaded && !st.droid->actions.empty())
                    c.textCentered(640, barY + barH / 2 - 14, 22, ui::FAINT, "Put this droid's actions here: Settings (View button), tab Actions, \"Pin\"");
            }
            const float bw = shown.empty() ? 0 : fminf(320, (total - gap * (shown.size() - 1)) / shown.size());
            float ax = 640 - (bw * shown.size() + gap * (shown.size() - 1)) / 2;
            for(size_t p = 0; p < shown.size(); p++, ax += bw + gap) {
                int g = shown[p].first, i = shown[p].second;
                const bb::rmt::RemoteAction& a = st.droid->actions[g].actions[i];
                bool held = pressArea(c, ("##action" + keysShown[p]).c_str(), ax, barY, bw, barH);
                if(!menuNeutral || prefs.driveInMenu) use("bar" + keysShown[p], g, i, held);
                bool lit = (a.type == bb::rmt::ACTION_TOGGLE && a.state) || held;
                const float rr = fminf(14, barH / 5);
                c.rect(ax, barY, bw, barH, ui::alpha(lit ? ui::LIT : ui::PILL, 235), rr);
                c.frame(ax, barY, bw, barH, lit ? ui::ACCENT : ui::TRACK, rr, lit ? 2.0f : 1.0f);
                const char* kind = a.type == bb::rmt::ACTION_TOGGLE ? (a.state ? "on" : "off") : a.type == bb::rmt::ACTION_HOLD ? "hold" : "";
                float ns = fitSize(c, padLayout ? 32 : 22, bw - 24, a.name.c_str());
                if(kind[0] == 0) c.textCentered(ax + bw / 2, barY + barH / 2 - ns * 0.6f, ns, ui::TEXT, a.name.c_str());   // a trigger: the name only
                else {
                    c.textCentered(ax + bw / 2, barY + barH / 2 - ns * (padLayout ? 0.75f : 0.85f), ns, ui::TEXT, a.name.c_str());
                    c.textCentered(ax + bw / 2, barY + barH / 2 + ns * (padLayout ? 0.35f : 0.2f), padLayout ? 20 : 15, ui::MUTED, kind);
                }
                for(int k = 0; k < 4; k++)   // the paddle that does this one too
                    if(setup->paddleAction[k] == keysShown[p]) {
                        float pw = c.textWidth(16, paddleNames[k]) + 12;
                        c.rect(ax + bw - pw - 8, barY + 8, pw, 22, ui::RAISED, 6);
                        c.text(ax + bw - pw - 2, barY + 10, 16, ui::LABEL, paddleNames[k]);
                    }
            }
        }

        // Settings window (connection, mappings, parameters)
        if(panelOpen) SettingsUI::draw(&panelOpen, link, st, liveInput, font, s, prefs);
        ChannelsUI::draw(link, st, font, s, prefs);   // after the settings: in front of them
        about::draw(&aboutOpen, renderer, font, s);
        if(prefs.openDialog) {
            prefs.openDialog = false;
            static const SDL_DialogFileFilter filters[] = {{"3D models", "obj;stl;OBJ;STL"}};
            SDL_ShowOpenFileDialog([](void*, const char* const* files, int) {
                if(files != nullptr && files[0] != nullptr) { std::lock_guard<std::mutex> l(dialogMutex); dialogResult = files[0]; }
            }, nullptr, window, filters, 1, prefs.modelsDir.c_str(), false);
        }
        {
            std::lock_guard<std::mutex> l(dialogMutex);
            if(!dialogResult.empty()) { prefs.path = dialogResult; dialogResult.clear(); prefs.changed = true; }
        }
        if(prefs.changed) {
            prefs.changed = false;
            storeModelChoice(prefs);   // before the setup switch below shows the new setup's
            if(prefs.linkChanged) {
                prefs.linkChanged = false;
                link.stop();   // saves the pairing: now setups can be copied and deleted
                if(!prefs.copyPairing.first.empty()) Setups::copyPairing(prefs.setupsDir, prefs.copyPairing.first, prefs.copyPairing.second);
                prefs.copyPairing = {};
                for(auto& id: prefs.removeAfterStop) if(!prefs.setupsDir.empty()) Setups::remove(prefs.setupsDir, id);
                prefs.removeAfterStop.clear();
                startLink();
            }
            if(prefs.fullscreen != windowFullscreen) { SDL_SetWindowFullscreen(window, prefs.fullscreen); windowFullscreen = prefs.fullscreen; }
            savePrefs(prefDir + "settings.txt", prefs);
        }
        {   // the model of the setup in use (it may have changed above, or with a new droid being set up)
            loadModelChoice(prefs);
            std::string model = prefs.path + (prefs.zUp ? "|z" : "|y") + std::to_string(prefs.turns);
            if(model != shownModel) { applyModel(droid, prefs); shownModel = model; }
        }

        ImGui::Render();
        SDL_SetRenderScale(renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer, 14, 18, 24, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        // --screenshot: save exactly this window's contents (before presenting, while the frame is in the target)
        if(!screenshotDone && millis() - appStart > opt.screenshotAfter * 1000) {
            if(SDL_Surface* shot = SDL_RenderReadPixels(renderer, nullptr)) {
                if(SDL_SaveBMP(shot, opt.screenshot.c_str())) printf("Screenshot saved to %s\n", opt.screenshot.c_str());
                else fprintf(stderr, "Screenshot failed: %s\n", SDL_GetError());
                SDL_DestroySurface(shot);
            }
            screenshotDone = true;
        }
        SDL_RenderPresent(renderer);
    }

    link.stop();
    plugins::shutdownAll();
    if(pad) SDL_CloseGamepad(pad);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    cameraFeed.stop();
    if(camTex != nullptr) SDL_DestroyTexture(camTex);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
