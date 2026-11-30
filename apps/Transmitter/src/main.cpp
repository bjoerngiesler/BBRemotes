/*
  BBRemotes Transmitter -- drive Monaco droids from a PC or handheld (ROG Ally, Steam Deck) with a gamepad.

  One executable: the gamepad is read with SDL3, the UI is Dear ImGui, and BBRemotes runs in its own thread
  (Link) that sends at 25 Hz. Transports: UDP (droid or SimBridge on Wi-Fi) or a SatBridge on a serial port
  (ESP-NOW droids).

    bbr_transmitter [--sat <serial device> | --ble] [--if <ip> | --loopback] [--name <node name>] [--fullscreen | --windowed]
    bbr_transmitter --headless [--pair <droid name>] [--seconds <n>] [transport options]   (tests, no window)
    Window mode also takes --pair <droid> (pair at start), --demo (test signal instead of the gamepad),
    --screenshot <file.bmp> (save the window after --screenshot-after seconds, default 5), --seconds <n> and
    --model <file.obj|file.stl> and --settings connection|mappings|parameters|model (open the settings window on that tab).

  Controls: left stick drives, right stick moves the head, A/B/X/Y, L1/R1, left stick click, Start and the
  triggers go to the Monaco button and pot axes. View/Back (or C, or clicking the droid name) opens the connect
  panel; while it is open, the gamepad steers the menu and the droid gets neutral values. Without a gamepad:
  WASD = left stick, arrow keys = right stick, 1-4 = A/B/X/Y.
*/
#include "Link.h"
#include "DroidView.h"
#include "SettingsUI.h"

#include <SDL3/SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl3.h"
#include "imgui_impl_sdlrenderer3.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <cstring>
#include <string>

// ------------------------------------------------------------------------------------------------
// Options
// ------------------------------------------------------------------------------------------------

struct AppOptions {
    LinkOptions link;
    int fullscreen = -1;      // -1: as saved (default: full screen, except on macOS)
    bool headless = false;
    std::string pairWith;
    float seconds = 0;
    bool demo = false;
    bool configTest = false;  // headless: change a mapping and parameters on the paired droid, check, restore
    std::string screenshot;
    float screenshotAfter = 5;
    std::string model;        // model file to show (overrides the saved choice)
    std::string settingsTab;  // open the settings window on this tab at start
};

static ControlInput demoInput(float t);

static bool parseArgs(int argc, char** argv, AppOptions& o) {
    for(int i = 1; i < argc; i++) {
        std::string a = argv[i];
        auto next = [&](std::string& v) { if(i + 1 >= argc) return false; v = argv[++i]; return true; };
        std::string v;
        if(a == "--sat" && next(v)) o.link.satDevice = v;
        else if(a == "--ble") o.link.ble = true;
        else if(a == "--if" && next(v)) o.link.udpInterface = v;
        else if(a == "--loopback") o.link.udpInterface = "127.0.0.1";
        else if(a == "--name" && next(v)) o.link.name = v;
        else if(a == "--fullscreen") o.fullscreen = 1;
        else if(a == "--windowed") o.fullscreen = 0;
        else if(a == "--headless") o.headless = true;
        else if(a == "--pair" && next(v)) o.pairWith = v;
        else if(a == "--seconds" && next(v)) o.seconds = atof(v.c_str());
        else if(a == "--demo") o.demo = true;
        else if(a == "--screenshot" && next(v)) o.screenshot = v;
        else if(a == "--screenshot-after" && next(v)) o.screenshotAfter = atof(v.c_str());
        else if(a == "--model" && next(v)) o.model = v;
        else if(a == "--config-test") o.configTest = true;
        else if(a == "--settings" && next(v)) o.settingsTab = v;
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
    auto wait = [&] { delay(50); while(link.status().busy) delay(10); return link.status(); };
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) { printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str()); if(!ok) failures++; };

    link.requestInputs();
    LinkStatus st = wait();
    check(st.inputsLoaded && !st.inputs.empty(), "read " + std::to_string(st.inputs.size()) + " inputs");
    if(st.inputs.empty()) return failures + 1;
    bb::rmt::AxisMix original = st.inputs[0].mix, changed(4, bb::rmt::INTERP_LIN_CENTERED_INV, 1, bb::rmt::INTERP_LIN_CENTERED, bb::rmt::MIX_ADD);
    link.requestSetMix(0, changed);
    st = wait();
    check(st.inputs[0].hasMix && same(st.inputs[0].mix, changed), "set mix of " + st.inputs[0].name + ": " + st.message);
    link.requestSetMix(0, original);
    st = wait();
    check(same(st.inputs[0].mix, original), "restored mix of " + st.inputs[0].name);

    link.requestParameters();
    st = wait();
    check(st.paramsLoaded, "read " + std::to_string(st.params.size()) + " parameter groups");
    auto find = [&](const LinkStatus& s, const std::string& g, const std::string& n, int& gi, int& pi) {
        for(gi = 0; gi < (int)s.params.size(); gi++) if(s.params[gi].name == g)
            for(pi = 0; pi < (int)s.params[gi].parameters.size(); pi++) if(s.params[gi].parameters[pi].name == n) return true;
        return false;
    };
    int g, i;
    if(find(st, "drive", "maxSpeed", g, i)) {
        float old = st.params[g].parameters[i].value.f;
        link.requestSetParameter(g, i, 0.8);
        st = wait();
        check(fabsf(st.params[g].parameters[i].value.f - 0.8f) < 1e-4, "set drive.maxSpeed to 0.8: " + st.message);
        link.requestSetParameter(g, i, 5.0);  // out of range: the droid must refuse
        st = wait();
        check(fabsf(st.params[g].parameters[i].value.f - 0.8f) < 1e-4, "out-of-range value refused: " + st.message);
        link.requestSetParameter(g, i, old);
        wait();
    }
    if(find(st, "wifi", "ssid", g, i)) {
        std::string old = st.params[g].parameters[i].stringValue;
        link.requestSetStringParameter(g, i, "TestNet");
        st = wait();
        check(st.params[g].parameters[i].stringValue == "TestNet", "set wifi.ssid: " + st.message);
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

static void loadPrefs(const std::string& file, AppPrefs& m) {
    std::ifstream f(file);
    std::string line;
    while(std::getline(f, line)) {
        size_t eq = line.find('=');
        if(eq == std::string::npos) continue;
        std::string k = line.substr(0, eq), v = line.substr(eq + 1);
        if(k == "model") m.path = v;
        else if(k == "modelZUp") m.zUp = v == "1";
        else if(k == "modelTurns") m.turns = atoi(v.c_str()) & 3;
        else if(k == "fullscreen") m.fullscreen = v == "1";
        else if(k == "transport") m.transport = v == "sat" ? AppPrefs::SATBRIDGE : v == "ble" ? AppPrefs::BLUETOOTH : AppPrefs::NETWORK;
        else if(k == "satDevice") m.satDevice = v;
    }
}

static void savePrefs(const std::string& file, const AppPrefs& m) {
    std::ofstream f(file);
    f << "model=" << m.path << "\nmodelZUp=" << (m.zUp ? 1 : 0) << "\nmodelTurns=" << m.turns << "\nfullscreen=" << (m.fullscreen ? 1 : 0)
      << "\ntransport=" << (m.transport == AppPrefs::SATBRIDGE ? "sat" : m.transport == AppPrefs::BLUETOOTH ? "ble" : "udp") << "\nsatDevice=" << m.satDevice << "\n";
}

static void applyModel(DroidView& droid, AppPrefs& m) {
    std::string error;
    if(m.path.empty()) {
        m.status = droid.loadDO() ? "D-O (built in)" : "none";
    } else if(droid.loadFile(m.path, m.zUp, m.turns, error)) {
        char n[32]; snprintf(n, sizeof n, "%zu", droid.triangles());
        m.status = std::filesystem::path(m.path).filename().string() + " (" + n + " triangles)";
    } else {
        m.status = error + (droid.loaded() ? " -- still showing the previous model" : "");
        fprintf(stderr, "%s\n", error.c_str());
    }
}

static int runHeadless(const AppOptions& o) {
    Link link;
    link.start(o.link);
    unsigned long start = millis();
    while(!link.status().ready && link.status().error.empty() && millis() - start < 3000) delay(10);
    if(!link.status().ready) { fprintf(stderr, "Link failed: %s\n", link.status().error.c_str()); link.stop(); return 1; }
    printf("Transmitter ready on %s\n", link.status().transport.c_str());

    if(!o.pairWith.empty()) {
        bool paired = false;
        for(int attempt = 0; attempt < 3 && !paired; attempt++) {
            link.requestDiscovery();
            delay(50);
            while(link.status().busy) delay(20);
            for(auto& n: link.status().discovered) {
                if(n.name == o.pairWith) {
                    link.requestPairing(n);
                    delay(50);
                    while(link.status().busy) delay(20);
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

    unsigned long sendStart = millis(), lastPrint = 0;
    while(o.seconds <= 0 || millis() - sendStart < o.seconds * 1000) {
        float t = (millis() - sendStart) / 1000.0f;
        ControlInput in = demoInput(t);
        in.rightX = in.rightY = in.triggerL = 0;
        link.setInput(in);
        if(millis() - lastPrint > 1000) {
            lastPrint = millis();
            LinkStatus s = link.status();
            if(s.haveTelemetry) printf("telemetry: speed %.2f heading %.0f\n", s.telemetry.speed, s.telemetry.imuHeading);
        }
        delay(10);
    }
    link.stop();
    return 0;
}

// ------------------------------------------------------------------------------------------------
// Drawing: the screen is designed at 1280x720 and scaled to the window (1.5x on a 1920x1080 handheld).
// ------------------------------------------------------------------------------------------------

namespace ui {
    const ImU32 BG       = IM_COL32(14, 18, 24, 255);
    const ImU32 PANEL    = IM_COL32(20, 26, 34, 255);
    const ImU32 PANEL2   = IM_COL32(15, 20, 27, 255);
    const ImU32 BORDER   = IM_COL32(29, 36, 48, 255);
    const ImU32 TRACK    = IM_COL32(38, 48, 64, 255);
    const ImU32 TEXT     = IM_COL32(233, 237, 243, 255);
    const ImU32 MUTED    = IM_COL32(147, 160, 180, 255);
    const ImU32 ACCENT   = IM_COL32(255, 138, 61, 255);
    const ImU32 BLUE     = IM_COL32(111, 182, 255, 255);
    const ImU32 OK       = IM_COL32(79, 209, 161, 255);
    const ImU32 WARN     = IM_COL32(226, 104, 90, 255);
    const ImU32 SHELL    = IM_COL32(215, 219, 225, 255);
    const ImU32 SHELL_HI = IM_COL32(245, 247, 249, 255);
    const ImU32 DARK     = IM_COL32(38, 44, 53, 255);
}

struct Canvas {
    ImDrawList* dl;
    ImVec2 origin;
    float s;
    ImFont* font;
    ImVec2 P(float x, float y) const { return ImVec2(origin.x + x * s, origin.y + y * s); }
    void rect(float x, float y, float w, float h, ImU32 c, float r = 0) { dl->AddRectFilled(P(x, y), P(x + w, y + h), c, r * s); }
    void frame(float x, float y, float w, float h, ImU32 c, float r = 0, float t = 1) { dl->AddRect(P(x, y), P(x + w, y + h), c, r * s, 0, t * s); }
    void circle(float x, float y, float r, ImU32 c) { dl->AddCircleFilled(P(x, y), r * s, c, 48); }
    void ring(float x, float y, float r, ImU32 c, float t) { dl->AddCircle(P(x, y), r * s, c, 64, t * s); }
    void line(float x1, float y1, float x2, float y2, ImU32 c, float t) { dl->AddLine(P(x1, y1), P(x2, y2), c, t * s); }
    void text(float x, float y, float size, ImU32 c, const char* t) { dl->AddText(font, size * s, P(x, y), c, t); }
    float textWidth(float size, const char* t) { return font->CalcTextSizeA(size * s, FLT_MAX, 0, t).x / s; }
    void textCentered(float cx, float y, float size, ImU32 c, const char* t) { text(cx - textWidth(size, t) / 2, y, size, c, t); }
};

static void drawStickCard(Canvas& c, float x, float y, const char* title, const char* sub, float sx, float sy,
                          const char* l1, const char* v1, const char* l2, const char* v2, ImU32 color) {
    c.rect(x, y, 252, 352, ui::PANEL, 20);
    c.frame(x, y, 252, 352, ui::BORDER, 20);
    c.text(x + 18, y + 16, 17, ui::TEXT, title);
    c.text(x + 252 - 18 - c.textWidth(13, sub), y + 19, 13, ui::MUTED, sub);
    float cx = x + 126, cy = y + 150, r = 88;
    c.circle(cx, cy, r, ui::BG);
    c.ring(cx, cy, r, ui::TRACK, 2);
    for(int i = 0; i < 24; i++) { // dashed inner ring
        float a0 = i * 2 * 3.14159f / 24, a1 = a0 + 0.13f;
        c.line(cx + 44 * cosf(a0), cy + 44 * sinf(a0), cx + 44 * cosf(a1), cy + 44 * sinf(a1), ui::BORDER, 1.5f);
    }
    c.line(cx - r, cy, cx + r, cy, ui::BORDER, 1.5f);
    c.line(cx, cy - r, cx, cy + r, ui::BORDER, 1.5f);
    float kx = cx + sx * (r - 22), ky = cy - sy * (r - 22);
    c.line(cx, cy, kx, ky, (color & 0x00ffffff) | 0x8c000000, 3);
    c.circle(kx, ky, 20, color);
    c.circle(kx, ky, 8, IM_COL32(255, 255, 255, 90));
    c.rect(x + 18, y + 262, 104, 70, ui::PANEL2, 12);
    c.rect(x + 130, y + 262, 104, 70, ui::PANEL2, 12);
    c.text(x + 30, y + 272, 13, ui::MUTED, l1);
    c.text(x + 30, y + 292, 22, ui::TEXT, v1);
    c.text(x + 142, y + 272, 13, ui::MUTED, l2);
    c.text(x + 142, y + 292, 22, ui::TEXT, v2);
}

static void drawChip(Canvas& c, float x, float y, float w, const char* key, const char* label, bool on) {
    c.rect(x, y, w, 44, on ? IM_COL32(42, 29, 18, 255) : ui::PANEL, 14);
    c.frame(x, y, w, 44, on ? ui::ACCENT : ui::BORDER, 14);
    c.rect(x + 10, y + 11, c.textWidth(12, key) + 14, 22, IM_COL32(34, 42, 54, 255), 6);
    c.text(x + 17, y + 14, 12, IM_COL32(201, 210, 222, 255), key);
    c.text(x + 20 + c.textWidth(12, key) + 14, y + 13, 14, ui::TEXT, label);
}

static void drawActionButton(Canvas& c, float x, float y, float w, const char* key, ImU32 badgeBg, ImU32 badgeFg, const char* label, bool on) {
    c.rect(x, y, w, 64, on ? IM_COL32(42, 29, 18, 255) : IM_COL32(22, 28, 37, 255), 18);
    c.frame(x, y, w, 64, on ? ui::ACCENT : ui::TRACK, 18, on ? 2.0f : 1.0f);
    c.circle(x + 28, y + 32, 16, badgeBg);
    c.textCentered(x + 28, y + 22, 16, badgeFg, key);
    c.text(x + 54, y + 22, 16, ui::TEXT, label);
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
    return in;
}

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

static ImFont* loadFont(ImGuiIO& io) {
    static const char* candidates[] = {
        "/System/Library/Fonts/Supplemental/Arial.ttf",                 // macOS
        "/System/Library/Fonts/Helvetica.ttc",
        "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",             // Fedora / Bazzite
        "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
        "/usr/share/fonts/noto/NotoSans-Regular.ttf",                    // Arch / SteamOS
        "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",           // Debian / Ubuntu
        "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    };
    for(const char* path: candidates) {
        if(FILE* f = fopen(path, "rb")) {
            fclose(f);
            if(ImFont* font = io.Fonts->AddFontFromFileTTF(path, 16.0f)) return font;
        }
    }
    return io.Fonts->AddFontDefault();
}

// ------------------------------------------------------------------------------------------------
// Main
// ------------------------------------------------------------------------------------------------

int main(int argc, char** argv) {
    AppOptions opt;
    if(!parseArgs(argc, argv, opt)) return 1;
    if(opt.headless) return runHeadless(opt);

    if(!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
    if(scale <= 0) scale = 1;
    // Saved settings: display mode and droid model (--fullscreen/--windowed and --model override them)
    std::string prefDir;
    if(char* pp = SDL_GetPrefPath("Bavarian Builders", "BBRTransmitter")) { prefDir = pp; SDL_free(pp); }
    AppPrefs prefs;
    prefs.modelsDir = prefDir + "models";
    std::error_code ec;
    std::filesystem::create_directories(prefs.modelsDir, ec);
#ifdef __APPLE__
    prefs.fullscreen = false;  // the default; a saved choice overrides it
#endif
    loadPrefs(prefDir + "settings.txt", prefs);
    if(!opt.model.empty()) prefs.path = opt.model;
    if(opt.fullscreen >= 0) prefs.fullscreen = opt.fullscreen == 1;
    // Borderless full screen at the desktop resolution: covers panels, docks and the title bar
    SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | (prefs.fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
    SDL_Window* window = SDL_CreateWindow("BBRemotes Transmitter", 1280, 720, flags);
    if(window == nullptr) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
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
    style.Colors[ImGuiCol_WindowBg] = ImColor(ui::PANEL);
    style.Colors[ImGuiCol_Border] = ImColor(ui::BORDER);
    style.Colors[ImGuiCol_Button] = ImColor(IM_COL32(34, 42, 54, 255));
    style.Colors[ImGuiCol_ButtonHovered] = ImColor(IM_COL32(60, 46, 34, 255));
    style.Colors[ImGuiCol_ButtonActive] = ImColor(ui::ACCENT);
    style.Colors[ImGuiCol_NavCursor] = ImColor(ui::ACCENT);
    // Settings window: the app's palette instead of ImGui's blue
    const ImU32 raised = IM_COL32(34, 42, 54, 255), raisedHi = IM_COL32(48, 58, 74, 255), well = IM_COL32(11, 15, 20, 255);
    for(ImGuiCol c: {ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed}) style.Colors[c] = ImColor(ui::PANEL2);
    for(ImGuiCol c: {ImGuiCol_Tab, ImGuiCol_TabDimmed, ImGuiCol_Header}) style.Colors[c] = ImColor(raised);
    for(ImGuiCol c: {ImGuiCol_TabHovered, ImGuiCol_HeaderHovered, ImGuiCol_FrameBgHovered}) style.Colors[c] = ImColor(raisedHi);
    for(ImGuiCol c: {ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected, ImGuiCol_HeaderActive}) style.Colors[c] = ImColor(IM_COL32(74, 50, 32, 255));
    for(ImGuiCol c: {ImGuiCol_TabSelectedOverline, ImGuiCol_TabDimmedSelectedOverline, ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive,
                     ImGuiCol_CheckMark, ImGuiCol_PlotHistogram, ImGuiCol_TextSelectedBg}) style.Colors[c] = ImColor(ui::ACCENT);
    style.Colors[ImGuiCol_TextSelectedBg].w = 0.35f;
    style.Colors[ImGuiCol_Separator] = style.Colors[ImGuiCol_TableBorderLight] = ImColor(ui::BORDER);
    style.Colors[ImGuiCol_FrameBg] = ImColor(well);
    style.Colors[ImGuiCol_FrameBgActive] = ImColor(raised);
    style.Colors[ImGuiCol_ChildBg] = ImColor(IM_COL32(0, 0, 0, 0));
    style.Colors[ImGuiCol_PopupBg] = ImColor(ui::PANEL);
    style.Colors[ImGuiCol_ScrollbarBg] = ImColor(IM_COL32(0, 0, 0, 0));
    style.FrameBorderSize = 1;
    style.Colors[ImGuiCol_Border] = ImColor(ui::BORDER);
    style.TabRounding = 10; style.ChildRounding = 12; style.PopupRounding = 10;
    ImFont* font = loadFont(io);
    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    // Transport: as saved in the settings, unless --sat was given. Each transport keeps its own pairing file
    // (through a SatBridge, droids see the bridge's radio address, not ours).
    if(!opt.link.satDevice.empty()) { prefs.transport = AppPrefs::SATBRIDGE; prefs.satDevice = opt.link.satDevice; }
    if(opt.link.ble) prefs.transport = AppPrefs::BLUETOOTH;
    auto linkOptions = [&opt, &prefs, &prefDir]() {
        LinkOptions lo = opt.link;
        bool sat = prefs.transport == AppPrefs::SATBRIDGE, ble = prefs.transport == AppPrefs::BLUETOOTH;
        lo.satDevice = sat ? prefs.satDevice : "";
        lo.ble = ble;
        if(!prefDir.empty()) lo.bleIdFile = prefDir + "ble-id.bin";
        bool loopback = !sat && !ble && lo.udpInterface == "127.0.0.1";  // test setups get their own file
        if(!prefDir.empty()) lo.stateFile = prefDir + (sat ? "pairing-sat.bin" : ble ? "pairing-ble.bin" : loopback ? "pairing-loopback.bin" : "pairing-udp.bin");
        return lo;
    };
    Link link;
    link.start(linkOptions());

    DroidView droid;
    applyModel(droid, prefs);
    DroidView::Camera cam, camDefault;
    DroidView::Pose pose;
    unsigned long lastFrameMs = millis();

    SDL_Gamepad* pad = nullptr;
    bool panelOpen = !opt.settingsTab.empty(), done = false;
    if(panelOpen) SettingsUI::selectTab(opt.settingsTab);
    unsigned long appStart = millis();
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
        if(panelOpen) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
        else io.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad;
        // `liveInput` is what the controls do right now; the settings window previews mappings with it.
        ControlInput liveInput = opt.demo ? demoInput((millis() - appStart) / 1000.0f) : readInput(pad);
        ControlInput in = panelOpen ? ControlInput() : liveInput;
        link.setInput(in);
        LinkStatus st = link.status();

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        // Full-window background layer with the drive screen
        ImVec2 ds = io.DisplaySize;
        float s = fminf(ds.x / 1280.0f, ds.y / 720.0f);
        Canvas c{ImGui::GetBackgroundDrawList(), ImVec2((ds.x - 1280 * s) / 2, (ds.y - 720 * s) / 2), s, font};
        c.dl->AddRectFilled(ImVec2(0, 0), ds, ui::BG);

        // Top bar
        c.line(0, 72, 1280, 72, ui::BORDER, 1);
        c.ring(38, 36, 12, ui::ACCENT, 2.5f); c.circle(38, 36, 4.5f, ui::ACCENT);
        c.text(58, 25, 19, ui::TEXT, "BBRemotes");
        std::string droidLabel = st.paired ? st.pairedName : "No droid";
        std::string droidSub = st.paired ? "paired" : (st.ready ? "press View to connect" : "starting...");
        float pillW = fmaxf(c.textWidth(15, droidLabel.c_str()), c.textWidth(12, droidSub.c_str())) + 80;
        c.rect(178, 12, pillW, 48, IM_COL32(22, 28, 37, 255), 24);
        c.frame(178, 12, pillW, 48, ui::TRACK, 24);
        c.circle(208, 36, 18, IM_COL32(34, 42, 54, 255));
        c.circle(208, 40, 7, ui::SHELL); c.circle(208, 40, 2.5f, ui::ACCENT);
        c.text(234, 17, 15, ui::TEXT, droidLabel.c_str());
        c.text(234, 37, 12, ui::MUTED, droidSub.c_str());
        // the pill opens the connect panel when clicked or tapped
        ImGui::SetNextWindowPos(c.P(178, 12)); ImGui::SetNextWindowSize(ImVec2(pillW * s, 48 * s));
        ImGui::Begin("##pill", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
        ImGui::SetCursorPos(ImVec2(0, 0));
        if(ImGui::InvisibleButton("droid", ImVec2(pillW * s, 48 * s))) panelOpen = !panelOpen;
        ImGui::End();

        std::string linkText = st.error.empty() ? st.transport : st.error;
        bool live = st.haveTelemetry && st.telemetryAgeMs < 1000;
        c.circle(1280 - 24 - c.textWidth(13, linkText.c_str()) - 16, 36, 5, !st.error.empty() ? ui::WARN : live ? ui::OK : ui::MUTED);
        c.text(1280 - 24 - c.textWidth(13, linkText.c_str()), 28, 13, ui::MUTED, linkText.c_str());
        const char* inputText = opt.demo ? "Demo signal" : pad ? SDL_GetGamepadName(pad) : "Keyboard (no gamepad)";
        c.text(1280 - 24 - c.textWidth(12, inputText), 46, 12, IM_COL32(110, 122, 140, 255), inputText);

        // Stick cards
        char v1[32], v2[32], v3[32], v4[32];
        snprintf(v1, sizeof v1, "%.2f", in.leftY); snprintf(v2, sizeof v2, "%.2f", in.leftX);
        snprintf(v3, sizeof v3, "%.2f", in.rightX); snprintf(v4, sizeof v4, "%.2f", in.rightY);
        drawStickCard(c, 24, 96, "Drive", "Left stick", in.leftX, in.leftY, "Speed", v1, "Turn", v2, ui::ACCENT);
        drawStickCard(c, 1280 - 24 - 252, 96, "Head", "Right stick", in.rightX, in.rightY, "Heading", v3, "Pitch", v4, ui::BLUE);
        drawChip(c, 24, 462, 122, "L1", "Shoulder", in.buttons[ControlInput::L1]);
        drawChip(c, 154, 462, 122, "LS", "Stick click", in.buttons[ControlInput::LEFT_STICK]);
        drawChip(c, 1280 - 24 - 252, 462, 122, "R1", "Shoulder", in.buttons[ControlInput::R1]);
        drawChip(c, 1280 - 24 - 122, 462, 122, "Start", "Config", in.buttons[ControlInput::START]);

        // Droid stage: the 3D model follows the commands -- head with the right stick, wheels and body lean
        // with the left stick. (Telemetry from the droid could drive it instead, later.)
        float dt = fminf(0.1f, (millis() - lastFrameMs) / 1000.0f);
        lastFrameMs = millis();
        auto ease = [dt](float& v, float target) { v += (target - v) * fminf(1.0f, dt * 8); };
        ease(pose.headPitch, in.rightY * 25);
        ease(pose.headHeading, in.rightX * 60);
        ease(pose.bodyTilt, in.leftY * 10);
        ease(pose.yaw, in.leftX * 25);
        pose.wheelAngle += in.leftY * (1.0f / 0.114f) * dt; // up to 1 m/s on a 0.114 m wheel
        c.dl->AddEllipseFilled(c.P(640, 553), ImVec2(170 * s, 34 * s), IM_COL32(24, 31, 42, 255));
        c.dl->AddEllipseFilled(c.P(640, 553), ImVec2(105 * s, 16 * s), IM_COL32(6, 8, 11, 170));
        droid.draw(c.dl, c.P(640, 340), 1000 * s, cam, pose);
        if(!droid.loaded()) {
            const char* t1 = "No droid model";
            const char* t2 = "Choose one in the settings (View button), tab \"Droid model\"";
            c.text(640 - c.textWidth(20, t1) / 2, 300, 20, ui::TEXT, t1);
            c.text(640 - c.textWidth(14, t2) / 2, 332, 14, ui::MUTED, t2);
        }
        // drag on the stage to orbit the camera, double-click to reset
        ImGui::SetNextWindowPos(c.P(300, 80)); ImGui::SetNextWindowSize(ImVec2(680 * s, 500 * s));
        ImGui::Begin("##stage", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::SetCursorPos(ImVec2(0, 0));
        ImGui::InvisibleButton("stage", ImVec2(680 * s, 500 * s));
        if(ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0)) {
            cam.azimuth -= io.MouseDelta.x * 0.35f;
            cam.elevation = fmaxf(-5, fminf(80, cam.elevation + io.MouseDelta.y * 0.25f));
        }
        if(ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) cam = camDefault;
        ImGui::End();
        c.dl->AddCircleFilled(c.P(316, 100), 4 * s, live ? ui::OK : ui::MUTED);
        c.text(326, 92, 12, ui::MUTED, live ? "Live" : (st.paired ? "Waiting for telemetry" : "Not connected"));
        if(st.haveTelemetry) {
            char t1[32], t2[32], t3[32];
            snprintf(t1, sizeof t1, "%.2f m/s", st.telemetry.speed);
            snprintf(t2, sizeof t2, "Pitch %.1f", st.telemetry.imuPitch);
            snprintf(t3, sizeof t3, "Heading %.0f", st.telemetry.imuHeading);
            float x = 640 - (c.textWidth(15, t1) + c.textWidth(15, t2) + c.textWidth(15, t3) + 3 * 28 + 20) / 2;
            for(const char* t: {t1, t2, t3}) {
                float w = c.textWidth(15, t) + 28;
                c.rect(x, 88, w, 38, ui::PANEL, 12); c.frame(x, 88, w, 38, ui::BORDER, 12);
                c.text(x + 14, 98, 15, ui::TEXT, t);
                x += w + 10;
            }
        }

        // Action buttons (labels: D-O's default mixes; configurable later)
        c.line(0, 592, 1280, 592, ui::BORDER, 1);
        drawActionButton(c, 24, 624, 150, "A", IM_COL32(31, 58, 46, 255), IM_COL32(111, 224, 168, 255), "Greet", in.buttons[ControlInput::A]);
        drawActionButton(c, 184, 624, 150, "B", IM_COL32(71, 38, 26, 255), IM_COL32(255, 154, 138, 255), "Happy", in.buttons[ControlInput::B]);
        drawActionButton(c, 344, 624, 190, "X", IM_COL32(27, 44, 71, 255), IM_COL32(140, 188, 255, 255), "Re-center head", in.buttons[ControlInput::X]);
        drawActionButton(c, 544, 624, 150, "Y", IM_COL32(58, 52, 24, 255), IM_COL32(242, 211, 107, 255), "Sad", in.buttons[ControlInput::Y]);
        char trig[64]; snprintf(trig, sizeof trig, "LT %.0f%%   RT %.0f%%", in.triggerL * 100, in.triggerR * 100);
        c.text(1280 - 24 - c.textWidth(14, trig), 648, 14, ui::MUTED, trig);
        if(st.inputStale || panelOpen) c.text(724, 648, 14, ui::WARN, panelOpen ? "Menu open: sending neutral values" : "No input: sending neutral values");

        // Settings window (connection, mappings, parameters)
        if(panelOpen) SettingsUI::draw(&panelOpen, link, st, liveInput, font, s, prefs);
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
            bool linkOnly = prefs.linkChanged;
            if(prefs.linkChanged) { prefs.linkChanged = false; link.stop(); link.start(linkOptions()); }
            if(prefs.fullscreen != windowFullscreen) { SDL_SetWindowFullscreen(window, prefs.fullscreen); windowFullscreen = prefs.fullscreen; }
            else if(!linkOnly) applyModel(droid, prefs);
            savePrefs(prefDir + "settings.txt", prefs);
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
    if(pad) SDL_CloseGamepad(pad);
    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
