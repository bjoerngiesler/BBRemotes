#include "Skin.h"
#include "../third_party/stb/stb_image.h"   // JPEG backgrounds (the decoder is built in CameraFeed.cpp)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>

ImU32 ui::mix(ImU32 a, ImU32 b, float t) {
    ImVec4 x = ImColor(a), y = ImColor(b);
    return ImColor(ImVec4(x.x + (y.x - x.x) * t, x.y + (y.y - x.y) * t, x.z + (y.z - x.z) * t, x.w));
}

bool ui::light(ImU32 c) {
    ImVec4 v = ImColor(c);
    return 0.2126f * v.x + 0.7152f * v.y + 0.0722f * v.z > 0.5f;
}

namespace skin {

namespace {
// Every colour role: its key in skin.txt and where it goes. Default's values are the ui:: initial values, kept here
// before any skin changes them.
struct Role { const char* key; ImU32* target; ImU32 deflt; };
std::vector<Role>& roles() {
    static std::vector<Role> r = [] {
        std::vector<Role> v = {
            {"background", &ui::BG}, {"panel", &ui::PANEL}, {"panel2", &ui::PANEL2}, {"raised", &ui::RAISED},
            {"raisedHover", &ui::RAISED_HI}, {"well", &ui::WELL}, {"border", &ui::BORDER}, {"track", &ui::TRACK},
            {"pill", &ui::PILL}, {"stageFloor", &ui::FLOOR}, {"stageTrail", &ui::TRAIL},
            {"text", &ui::TEXT}, {"muted", &ui::MUTED}, {"faint", &ui::FAINT}, {"label", &ui::LABEL},
            {"accent", &ui::ACCENT}, {"accentLit", &ui::LIT}, {"accentSelected", &ui::SEL}, {"buttonHover", &ui::BTN_HOVER},
            {"info", &ui::BLUE}, {"shell", &ui::SHELL},
            {"statusOk", &ui::OK}, {"statusLow", &ui::LOW}, {"statusCritical", &ui::WARN}, {"statusCharging", &ui::CHARGING},
            {"statusNotice", &ui::NOTICE},
            {"badgeA.bg", &ui::BADGE_BG[0]}, {"badgeB.bg", &ui::BADGE_BG[1]}, {"badgeX.bg", &ui::BADGE_BG[2]}, {"badgeY.bg", &ui::BADGE_BG[3]},
            {"badgeA.fg", &ui::BADGE_FG[0]}, {"badgeB.fg", &ui::BADGE_FG[1]}, {"badgeX.fg", &ui::BADGE_FG[2]}, {"badgeY.fg", &ui::BADGE_FG[3]},
        };
        for(Role& x: v) x.deflt = *x.target;
        return v;
    }();
    return r;
}
const char* const WINDOW_KEYS[4] = {"window.background", "window.foreground", "window.contour", "window.highlight"};

std::string userSkins;
std::map<std::string, Skin> cache;
std::map<std::string, ImFont*> fonts;
struct Image { SDL_Texture* tex = nullptr; float w = 0, h = 0; long long time = 0; };
std::map<std::string, Image> images;

long long fileTime(const std::string& path) {
    std::error_code ec;
    auto t = std::filesystem::last_write_time(path, ec);
    return ec ? -1 : (long long)t.time_since_epoch().count();
}

// where skins are looked for, in order: your folder, then the ones that come with the app (packaged next to the
// program or in the app bundle's Resources; in the source tree apps/MonacoDeck/skins)
std::vector<std::string> dirs() {
    std::vector<std::string> d;
    if(!userSkins.empty()) d.push_back(userSkins + "/");
    if(const char* base = SDL_GetBasePath()) d.push_back(std::string(base) + "skins/");
    return d;
}

std::string findDir(const std::string& folder) {
    if(folder.empty() || folder == "default" || folder.find('/') != std::string::npos || folder.find('\\') != std::string::npos || folder[0] == '.') return "";
    std::error_code ec;
    for(const std::string& d: dirs())
        if(std::filesystem::exists(d + folder + "/skin.txt", ec)) return d + folder + "/";
    return "";
}

bool parseColor(const std::string& v, ImU32& out) {
    if(v.size() != 7 && v.size() != 9) return false;
    if(v[0] != '#' || v.find_first_not_of("0123456789abcdefABCDEF", 1) != std::string::npos) return false;
    unsigned r = 0, g = 0, b = 0, a = 255;
    sscanf(v.c_str() + 1, "%2x%2x%2x", &r, &g, &b);
    if(v.size() == 9) sscanf(v.c_str() + 7, "%2x", &a);
    out = IM_COL32(r, g, b, a);
    return true;
}

// a path in the skin's folder: relative, without ".." (a skin folder can be copied as it is)
bool skinPath(const std::string& dir, const std::string& v, std::string& out) {
    if(v.empty() || v[0] == '/' || v[0] == '\\' || v.find(':') != std::string::npos) return false;
    std::filesystem::path p(v);
    for(const auto& part: p) if(part == "..") return false;
    out = dir + v;
    return true;
}

// Reads `folder` into s, over what s already holds from its base; `depth` guards against base loops
void read(const std::string& folder, Skin& s, int depth) {
    std::string dir = findDir(folder);
    if(dir.empty()) { s.warnings.push_back("skin \"" + folder + "\" not found"); return; }
    std::string file = dir + "skin.txt";
    s.files[file] = fileTime(file);
    std::ifstream in(file);
    std::vector<std::pair<std::string, std::string>> kv;
    std::string line, base;
    int n = 0;
    while(std::getline(in, line)) {
        n++;
        if(!line.empty() && line.back() == '\r') line.pop_back();
        size_t c = line.find(" #");   // a comment after a value
        if(c != std::string::npos) line.erase(c);
        while(!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t f = line.find_first_not_of(" \t");
        if(f == std::string::npos || line[f] == '#') continue;
        size_t eq = line.find('=');
        if(eq == std::string::npos) { s.warnings.push_back(folder + ", line " + std::to_string(n) + ": no key=value"); continue; }
        std::string k = line.substr(f, eq - f), v = line.substr(eq + 1);
        while(!k.empty() && k.back() == ' ') k.pop_back();
        v.erase(0, v.find_first_not_of(' '));
        if(k == "base") base = v;
        else kv.push_back({k, v});
    }
    // the base first, then this skin over it
    if(!base.empty() && base != "default") {
        if(depth >= 8 || base == folder) s.warnings.push_back(folder + ": base \"" + base + "\" makes a loop -- ignored");
        else read(base, s, depth + 1);
    }
    const std::string at = folder + ": ";
    for(auto& [k, v]: kv) {
        bool isRole = false;
        for(Role& r: roles()) if(k == r.key) isRole = true;
        bool isWindow = false;
        for(const char* w: WINDOW_KEYS) if(k == w) isWindow = true;
        if(isRole || isWindow) {
            ImU32 c;
            if(!parseColor(v, c)) { s.warnings.push_back(at + k + "=" + v + ": not a colour (#RRGGBB or #RRGGBBAA)"); continue; }
            s.colors[k] = c;
            if(isWindow) s.windowColors = true;
        }
        else if(k == "name") s.name = v;
        else if(k == "author") s.author = v;
        else if(k == "image" || k == "font") {
            std::string p;
            if(v.empty()) { (k == "image" ? s.image : s.font).clear(); continue; }
            if(!skinPath(dir, v, p)) { s.warnings.push_back(at + k + "=" + v + ": must be a file in the skin's folder"); continue; }
            s.files[p] = fileTime(p);
            if(s.files[p] < 0) { s.warnings.push_back(at + k + "=" + v + ": file not found"); continue; }
            (k == "image" ? s.image : s.font) = p;
        }
        else if(k == "image.dim" || k == "font.scale") {
            char* end = nullptr;
            float x = strtof(v.c_str(), &end);
            if(end == v.c_str() || *end != 0) { s.warnings.push_back(at + k + "=" + v + ": not a number"); continue; }
            if(k == "image.dim") s.imageDim = std::clamp(x, 0.0f, 0.9f);
            else {
                s.fontScale = std::clamp(x, 0.85f, 1.25f);
                if(s.fontScale != x) s.warnings.push_back(at + "font.scale=" + v + ": between 0.85 and 1.25, uses " + std::to_string(s.fontScale).substr(0, 4));
            }
        }
        else if(k == "image.fit") {
            if(v == "cover") s.imageFit = 0;
            else if(v == "contain") s.imageFit = 1;
            else if(v == "stretch") s.imageFit = 2;
            else s.warnings.push_back(at + "image.fit=" + v + ": cover, contain or stretch");
        }
        else s.warnings.push_back(at + "unknown key \"" + k + "\"");
    }
    // a skin folder may also get a background or font file later: its folder's time covers that
    s.files[dir] = fileTime(dir);
}
}   // namespace

void setUserDir(const std::string& dir) { userSkins = dir; }
const std::string& userDir() { return userSkins; }

std::vector<Entry> list() {
    std::vector<Entry> out;
    std::set<std::string> seen;
    bool first = true;
    for(const std::string& d: dirs()) {
        std::error_code ec;
        std::vector<std::string> names;
        for(auto& e: std::filesystem::directory_iterator(d, ec))
            if(e.is_directory(ec) && std::filesystem::exists(e.path() / "skin.txt", ec)) names.push_back(e.path().filename().string());
        for(auto& n: names) {
            if(n == "default" || !seen.insert(n).second) continue;
            const Skin& s = get(n);
            Entry e;
            e.folder = n; e.name = s.name.empty() ? n : s.name; e.dir = d + n + "/"; e.bundled = !(first && !userSkins.empty());
            e.swatch[0] = s.colors.at("background"); e.swatch[1] = s.colors.at("panel");
            e.swatch[2] = s.colors.at("text"); e.swatch[3] = s.colors.at("accent");
            out.push_back(e);
        }
        first = false;
    }
    std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.name < b.name; });
    return out;
}

bool exists(const std::string& folder) { return folder == "default" || !findDir(folder).empty(); }

std::string choose(const std::string& setupSkin, const std::string& defaultSkin) {
    if(!setupSkin.empty() && exists(setupSkin)) return setupSkin;
    if(!defaultSkin.empty() && exists(defaultSkin)) return defaultSkin;
    return "default";
}

Skin load(const std::string& folder) {
    Skin s;
    s.folder = folder.empty() ? "default" : folder;
    for(Role& r: roles()) s.colors[r.key] = r.deflt;
    if(s.folder == "default") { s.name = "Default"; return s; }
    s.dir = findDir(s.folder);
    read(s.folder, s, 0);
    if(s.name.empty()) s.name = s.folder;
    return s;
}

const Skin& get(const std::string& folder) {
    std::string f = folder.empty() ? "default" : folder;
    auto it = cache.find(f);
    if(it == cache.end()) it = cache.emplace(f, load(f)).first;
    return it->second;
}

bool changedOnDisk(const Skin& s) {
    for(auto& [path, time]: s.files) if(fileTime(path) != time) return true;
    return false;
}

void forgetAll() { cache.clear(); }

void apply(const Skin& s, ImGuiStyle& st) {
    for(Role& r: roles()) *r.target = s.colors.at(r.key);
    // The windows: the skin's four colours with the rest derived from them, or (none set) the main screen's
    // colours as Default uses them
    ImU32 sel, btnHover, title;
    if(s.windowColors) {
        auto get4 = [&](const char* k, ImU32 follow) { auto it = s.colors.find(k); return it != s.colors.end() ? it->second : follow; };
        ImU32 bg = get4("window.background", ui::PANEL), fg = get4("window.foreground", ui::TEXT);
        ImU32 ct = get4("window.contour", ui::BORDER), hl = get4("window.highlight", ui::ACCENT);
        const bool lightBg = ui::light(bg);
        ui::WIN_BG = bg; ui::WIN_FG = fg; ui::WIN_CONTOUR = ct; ui::WIN_HL = hl;
        ui::WIN_DIM = ui::mix(fg, bg, 0.5f);
        ui::WIN_RAISED = ui::mix(bg, fg, 0.08f);
        ui::WIN_WELL = ui::mix(bg, IM_COL32_BLACK, lightBg ? 0.05f : 0.3f);
        btnHover = ui::mix(bg, fg, 0.14f);
        sel = ui::mix(bg, hl, 0.3f);
        title = ui::mix(bg, IM_COL32_BLACK, lightBg ? 0.05f : 0.25f);
    } else {
        ui::WIN_BG = ui::PANEL; ui::WIN_FG = ui::TEXT; ui::WIN_CONTOUR = ui::BORDER; ui::WIN_HL = ui::ACCENT;
        ui::WIN_DIM = ui::MUTED; ui::WIN_RAISED = ui::RAISED; ui::WIN_WELL = ui::WELL;
        btnHover = ui::BTN_HOVER; sel = ui::SEL; title = ui::PANEL2;
    }
    const ImU32 raisedHi = s.windowColors ? btnHover : ui::RAISED_HI;
    ImGui::StyleColorsDark(&st);
    auto set = [&st](std::initializer_list<ImGuiCol> cols, ImU32 c) { for(ImGuiCol x: cols) st.Colors[x] = ImColor(c); };
    set({ImGuiCol_WindowBg, ImGuiCol_PopupBg}, ui::WIN_BG);
    set({ImGuiCol_Text}, ui::WIN_FG);
    set({ImGuiCol_TextDisabled}, ui::WIN_DIM);
    set({ImGuiCol_Border, ImGuiCol_Separator, ImGuiCol_TableBorderLight}, ui::WIN_CONTOUR);
    set({ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed}, title);
    set({ImGuiCol_Button, ImGuiCol_Tab, ImGuiCol_TabDimmed, ImGuiCol_Header, ImGuiCol_FrameBgActive}, ui::WIN_RAISED);
    set({ImGuiCol_ButtonHovered}, btnHover);
    set({ImGuiCol_TabHovered, ImGuiCol_HeaderHovered, ImGuiCol_FrameBgHovered}, raisedHi);
    set({ImGuiCol_TabSelected, ImGuiCol_TabDimmedSelected, ImGuiCol_HeaderActive}, sel);
    set({ImGuiCol_ButtonActive, ImGuiCol_NavCursor, ImGuiCol_TabSelectedOverline, ImGuiCol_TabDimmedSelectedOverline,
         ImGuiCol_SliderGrab, ImGuiCol_SliderGrabActive, ImGuiCol_CheckMark, ImGuiCol_PlotHistogram, ImGuiCol_TextSelectedBg}, ui::WIN_HL);
    st.Colors[ImGuiCol_TextSelectedBg].w = 0.35f;
    set({ImGuiCol_FrameBg}, ui::WIN_WELL);
    set({ImGuiCol_ChildBg, ImGuiCol_ScrollbarBg}, IM_COL32(0, 0, 0, 0));
    if(s.windowColors) {   // the scroll bars too: ImGui's greys don't suit every window colour
        set({ImGuiCol_ScrollbarGrab}, ui::mix(ui::WIN_BG, ui::WIN_FG, 0.25f));
        set({ImGuiCol_ScrollbarGrabHovered}, ui::mix(ui::WIN_BG, ui::WIN_FG, 0.4f));
        set({ImGuiCol_ScrollbarGrabActive}, ui::WIN_HL);
    }
    st.FontScaleMain = s.fontScale;
}

ImFont* font(const Skin& s, ImGuiIO& io, ImFont* fallback) {
    if(s.font.empty()) return fallback;
    auto it = fonts.find(s.font);
    if(it != fonts.end()) return it->second != nullptr ? it->second : fallback;
    ImFont* f = nullptr;
    std::error_code ec;
    if(std::filesystem::is_regular_file(s.font, ec)) f = io.Fonts->AddFontFromFileTTF(s.font.c_str(), 16.0f);
    if(f == nullptr) fprintf(stderr, "skin %s: can't load the font %s, using the system font\n", s.folder.c_str(), s.font.c_str());
    fonts[s.font] = f;
    return f != nullptr ? f : fallback;
}

bool drawBackground(const Skin& s, SDL_Renderer* renderer, ImDrawList* dl, ImVec2 ds) {
    if(s.image.empty()) return false;
    Image& im = images[s.image];
    long long t = fileTime(s.image);
    if(im.time != t) {   // first use, or the file changed
        if(im.tex != nullptr) { SDL_DestroyTexture(im.tex); im.tex = nullptr; }
        im.time = t;
        SDL_Surface* surf = nullptr;
        std::string ext = std::filesystem::path(s.image).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
        if(ext == ".png") surf = SDL_LoadPNG(s.image.c_str());
        else if(ext == ".jpg" || ext == ".jpeg") {
            std::ifstream f(s.image, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            int w = 0, h = 0, n = 0;
            if(unsigned char* px = stbi_load_from_memory((const unsigned char*)bytes.data(), int(bytes.size()), &w, &h, &n, 4)) {
                if(SDL_Surface* tmp = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, px, w * 4)) { surf = SDL_DuplicateSurface(tmp); SDL_DestroySurface(tmp); }
                stbi_image_free(px);
            }
        }
        if(surf != nullptr) {
            im.tex = SDL_CreateTextureFromSurface(renderer, surf);
            SDL_DestroySurface(surf);
            if(im.tex != nullptr) { SDL_SetTextureScaleMode(im.tex, SDL_SCALEMODE_LINEAR); SDL_GetTextureSize(im.tex, &im.w, &im.h); }
        }
        if(im.tex == nullptr) fprintf(stderr, "skin %s: can't load the image %s (PNG or JPEG)\n", s.folder.c_str(), s.image.c_str());
    }
    if(im.tex == nullptr || im.w <= 0 || im.h <= 0) return false;
    ImVec2 p0(0, 0), p1 = ds;
    if(s.imageFit != 2) {   // cover fills the window (cutting off), contain shows all of it
        float k = s.imageFit == 0 ? fmaxf(ds.x / im.w, ds.y / im.h) : fminf(ds.x / im.w, ds.y / im.h);
        float w = im.w * k, h = im.h * k;
        p0 = ImVec2((ds.x - w) / 2, (ds.y - h) / 2); p1 = ImVec2(p0.x + w, p0.y + h);
    }
    dl->AddImage((ImTextureID)(intptr_t)im.tex, p0, p1);
    if(s.imageDim > 0) dl->AddRectFilled(ImVec2(0, 0), ds, IM_COL32(0, 0, 0, int(s.imageDim * 255)));
    return true;
}

}   // namespace skin
