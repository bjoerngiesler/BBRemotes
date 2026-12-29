#include "SettingsUI.h"
#include "Plugins.h"
#include "ChannelsUI.h"
#include "DroidView.h"
#include "ModelFiles.h"
#include "Skin.h"
#include "imgui_internal.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <filesystem>
#include <map>
#include <string>

using namespace bb::rmt;

namespace {

// The window colours of the skin in use (Skin.h)
ImVec4 dimmed() { return ui::vec(ui::WIN_DIM); }      // hints, labels
ImVec4 highlight() { return ui::vec(ui::WIN_HL); }    // the droid in use, an active choice
ImVec4 critical() { return ui::vec(ui::WARN); }       // errors

// Which half is primary, for the axis menus (AppPrefs::rightPrimary; set by the Mappings tab)
bool sRightPrimary = false;

// Axis numbers on the wire: 0..18 from the primary remote, +SECONDARY_ADD from the secondary one.
std::string axisLabel(int axis) {
    if(axis == AXIS_INVALID || axis < 0) return "None";
    if(axis < SECONDARY_ADD) return std::string("P ") + Link::axisName(axis);
    if(axis < 2 * SECONDARY_ADD) return std::string("S ") + Link::axisName(axis - SECONDARY_ADD);
    return "Axis " + std::to_string(axis);
}

std::string mixSummary(const DroidInput& in) {
    if(!in.hasMix) return "not mapped";
    std::string s = "<- " + axisLabel(in.mix.axis1);
    if(in.mix.axis2 != AXIS_INVALID && in.mix.mixType != MIX_NONE) s += (in.mix.mixType == MIX_ADD ? " + " : " x ") + axisLabel(in.mix.axis2);
    return s;
}

struct Preset { const char* name; Interpolator ip; };
const Preset PRESETS[] = {
    {"Linear", INTERP_LIN_CENTERED}, {"Inverted", INTERP_LIN_CENTERED_INV},
    {"0 to 1", INTERP_LIN_POSITIVE}, {"1 to 0", INTERP_LIN_POSITIVE_INV}, {"Off", INTERP_ZERO},
};

// Evaluate a 5-point curve at x in 0..1 -> -1..1 (as AxisMix::compute does per axis)
float evalCurve(const Interpolator& ip, float x) {
    int8_t p[5] = {ip.i0, ip.i25, ip.i50, ip.i75, ip.i100};
    x = fmaxf(0, fminf(1, x));
    int seg = x >= 1 ? 3 : (int)(x * 4);
    float f = x * 4 - seg;
    return (p[seg] + (p[seg + 1] - p[seg]) * f) / 100.0f;
}

bool axisCombo(const char* label, uint8_t& axis, bool allowNone) {
    bool changed = false;
    if(ImGui::BeginCombo(label, axisLabel(axis).c_str())) {
        if(allowNone && ImGui::Selectable("None", axis == AXIS_INVALID)) { axis = AXIS_INVALID; changed = true; }
        for(int remote = 0; remote < 2; remote++) {
            ImGui::SeparatorText(remote == 0 ? (sRightPrimary ? "Primary remote (right half)" : "Primary remote (left half)")
                                             : (sRightPrimary ? "Secondary remote (left half)" : "Secondary remote (right half)"));
            for(int a = 0; a < Link::NUM_AXES; a++) {
                int id = a + remote * SECONDARY_ADD;
                if(ImGui::Selectable(axisLabel(id).c_str(), axis == id)) { axis = id; changed = true; }
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// Curve editor: presets, five vertical sliders and a plot with the live input marker. Returns true on change.
bool curveEditor(const char* id, Interpolator& ip, float liveX, float scale) {
    bool changed = false;
    ImGui::PushID(id);
    for(size_t i = 0; i < sizeof(PRESETS) / sizeof(PRESETS[0]); i++) {
        if(i) ImGui::SameLine();
        bool active = ip == PRESETS[i].ip;
        if(active) ImGui::PushStyleColor(ImGuiCol_Button, highlight());
        if(ImGui::Button(PRESETS[i].name)) { ip = PRESETS[i].ip; changed = true; }
        if(active) ImGui::PopStyleColor();
    }
    // plot: what the five point sliders leave of the width
    const float F = ImGui::GetFontSize(), sw = F * 1.9f, sp = ImGui::GetStyle().ItemSpacing.x;
    float slidersW = 5 * std::max(sw, ImGui::CalcTextSize("100%").x) + 5 * sp;
    ImVec2 size(std::max(F * 6, std::min(F * 14, ImGui::GetContentRegionAvail().x - slidersW)), F * 5);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), ui::WIN_WELL, 8 * scale);
    for(int k = 1; k < 4; k++) dl->AddLine(ImVec2(p0.x + size.x * k / 4, p0.y), ImVec2(p0.x + size.x * k / 4, p0.y + size.y), ui::WIN_CONTOUR);
    dl->AddLine(ImVec2(p0.x, p0.y + size.y / 2), ImVec2(p0.x + size.x, p0.y + size.y / 2), ui::mix(ui::WIN_CONTOUR, ui::WIN_FG, 0.15f));
    auto pt = [&](float x, float y) { return ImVec2(p0.x + x * size.x, p0.y + (1 - (y + 1) / 2) * size.y); };
    int8_t pts[5] = {ip.i0, ip.i25, ip.i50, ip.i75, ip.i100};
    for(int k = 0; k < 4; k++) dl->AddLine(pt(k / 4.0f, pts[k] / 100.0f), pt((k + 1) / 4.0f, pts[k + 1] / 100.0f), ui::WIN_HL, 2.5f * scale);
    for(int k = 0; k < 5; k++) dl->AddCircleFilled(pt(k / 4.0f, pts[k] / 100.0f), 4.5f * scale, ui::WIN_HL);
    float y = evalCurve(ip, liveX);
    dl->AddLine(pt(liveX, -1), pt(liveX, 1), ui::alpha(ui::BLUE, 120), 1.5f * scale);
    dl->AddCircleFilled(pt(liveX, y), 6 * scale, ui::BLUE);
    ImGui::Dummy(size);
    ImGui::SameLine();
    // the five points
    static const char* labels[5] = {"0%", "25%", "50%", "75%", "100%"};
    int8_t* fields[5] = {&ip.i0, &ip.i25, &ip.i50, &ip.i75, &ip.i100};
    for(int k = 0; k < 5; k++) {
        if(k) ImGui::SameLine();
        ImGui::BeginGroup();
        int v = *fields[k];
        ImGui::PushID(k);
        if(ImGui::VSliderInt("##p", ImVec2(std::max(sw, ImGui::CalcTextSize("100%").x), F * 3.8f), &v, -100, 100)) { *fields[k] = (int8_t)v; changed = true; }
        ImGui::PopID();
        ImGui::TextColored(dimmed(), "%s", labels[k]);
        ImGui::EndGroup();
    }
    ImGui::PopID();
    return changed;
}

// Touch screens: a finger dragged over a list (not on a control) scrolls it. Call before End()/EndChild().
void touchScroll() {
    if(ImGui::IsWindowHovered() && !ImGui::IsAnyItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6))
        ImGui::SetScrollY(ImGui::GetScrollY() - ImGui::GetIO().MouseDelta.y);
}

// A dimmed explanation after the last item, on its line: the shorter form when the long one doesn't fit,
// left out when neither does (it's only an explanation)
void sideHint(const char* text, const char* shorter = nullptr) {
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const float room = right - (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x);
    const char* t = ImGui::CalcTextSize(text).x <= room ? text : shorter != nullptr && ImGui::CalcTextSize(shorter).x <= room ? shorter : nullptr;
    if(t == nullptr) return;
    ImGui::SameLine();
    ImGui::TextColored(dimmed(), "%s", t);
}

// A folder or file name in the width left on the line: "[...]" in place of its middle when it's too long
void pathText(const std::string& path, ImVec4 color = dimmed()) {
    const float room = ImGui::GetContentRegionAvail().x;
    std::string t = path;
    if(ImGui::CalcTextSize(t.c_str()).x > room) {
        size_t head = path.size() / 2, tail = path.size() - head;
        while((head > 0 || tail > 0) &&
              ImGui::CalcTextSize((path.substr(0, head) + "[...]" + path.substr(path.size() - tail)).c_str()).x > room) {
            if(head >= tail && head > 0) head--; else tail--;
        }
        t = path.substr(0, head) + "[...]" + path.substr(path.size() - tail);
    }
    ImGui::TextColored(color, "%s", t.c_str());
}

// ---- state kept between frames ----
struct State {
    unsigned seenVersion = ~0u;
    std::string seenPaired;
    bool requestedInputs = false, requestedParams = false;
    int selected = 0;
    AxisMix edit;
    bool editValid = false, dirty = false;
    std::map<int, std::string> textEdits; // parameter (group << 8 | index) -> text being edited
    std::map<int, double> numEdits;       // parameter -> number being edited (slider or field in use)
    struct Sent { double value, previous, time; };
    std::map<int, Sent> numSent;          // parameter -> number sent, shown until the droid's copy changes (or 2 s)
};
State S;
std::string pendingTab;

ImGuiTabItemFlags tabFlags(const char* name) {
    if(pendingTab != name) return 0;
    pendingTab.clear();
    return ImGuiTabItemFlags_SetSelected;
}

// The droid's model, its base telemetry, and the extended telemetry stream with all channels
// Drive while tuning: the live input keeps going to the droid while this window is open
void driveInMenuToggle(AppPrefs& prefs) {
    if(ImGui::Checkbox("Keep driving while this window is open", &prefs.driveInMenu)) prefs.changed = true;
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("On: the droid keeps getting the gamepad's input, and the window works by touch or mouse.\nOff: the gamepad navigates the window, and the droid gets neutral values.");
}

void telemetryTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    driveInMenuToggle(prefs);
    if(!st.paired) { ImGui::TextColored(dimmed(), "Pair with a droid first (Droids)."); return; }
    if(ImGui::BeginTable("model", 2, ImGuiTableFlags_SizingFixedFit)) {
        auto row = [](const char* k, const std::string& v) {
            ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextColored(dimmed(), "%s", k);
            ImGui::TableNextColumn(); ImGui::TextUnformatted(v.c_str());
        };
        row("Droid type", bb::rmt::droidTypeName(st.droid->droidType));
        row("Model", !st.droid->modelKnown ? "(not told)" : st.droid->modelName.empty() ? "(none)" : st.droid->modelName);
        row("Version", st.droid->droidVersion.empty() ? "(not told)" : st.droid->droidVersion);
        std::filesystem::path shown(prefs.modelInUse);
        row("Shown", (prefs.modelInUse.empty() ? "-" : shown.has_parent_path() ? (shown.parent_path().filename() / shown.filename()).string() : prefs.modelInUse) +
                     (prefs.path.empty() ? "" : "  (chosen for this droid)"));
        char b[160];
        if(st.haveTelemetry) {
            snprintf(b, sizeof b, "%.2f m/s, pitch %.1f, roll %.1f, heading %.0f", st.telemetry.speed,
                     st.telemetry.imuPitch, st.telemetry.imuRoll, st.telemetry.imuHeading);
            row("Base telemetry", b);
            snprintf(b, sizeof b, "%.1f V, %lu ms ago", st.telemetry.batteryVoltage, st.telemetryAgeMs);
            row("", b);
        } else row("Base telemetry", "none yet");
        ImGui::EndTable();
    }
    if(ImGui::Button("Read again")) link.requestModelInfo();
    ImGui::SameLine();
    if(ImGui::Button("Choose model...")) SettingsUI::selectTab("display");   // a model of the builder's own, for this droid
    ImGui::Separator();

    ImGui::Text("Extended telemetry");
    static const int rates[] = {0, 10, 25, 50, 100};
    for(int i = 0; i < 5; i++) {
        if(i) ImGui::SameLine();
        char lab[16];
        snprintf(lab, sizeof lab, rates[i] ? "%d Hz" : "Off", rates[i]);
        if(ImGui::RadioButton(lab, prefs.telemetryRate == rates[i])) { prefs.telemetryRate = rates[i]; prefs.changed = true; link.setTelemetryRate(rates[i]); }
    }
    if(prefs.telemetryRate > 0 && prefs.currentSetup() && prefs.currentSetup()->transport == DroidSetup::SATELLITE && prefs.currentSetup()->satRadio == "xbee")
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::vec(ui::LOW));
        ImGui::TextWrapped("%s", "XBee: low frame rate, control may stutter");
        ImGui::PopStyleColor();
    }
    if(!st.droid->channelsLoaded) { ImGui::TextColored(dimmed(), "The droid offers no telemetry channels."); return; }
    if(st.droid->channels.empty()) { ImGui::TextColored(dimmed(), "The droid has no telemetry channels."); return; }
    if(prefs.telemetryRate > 0) {
        if(!st.streamRunning) ImGui::TextColored(critical(), "The droid didn't accept the stream request");
        else {
            // on the air: 18 byte packets plus per-packet overhead of the transport -- shown as payload only
            ImGui::PushStyleColor(ImGuiCol_Text, dimmed());
            ImGui::TextWrapped("%zu channels in %d packets per frame: %.1f frames/s, %.0f %% complete, %.0f packets/s (%.1f kB/s payload), last frame %lu ms ago",
                               st.droid->channels.size(), st.streamParts, st.framesPerSec, st.completePercent, st.packetsPerSec,
                               st.packetsPerSec * 18 / 1000.0f, st.frameAgeMs);
            ImGui::PopStyleColor();
        }
    }
    ImGui::BeginChild("channels", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * 12)), ImGuiChildFlags_Borders);
    if(ImGui::BeginTable("ch", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        std::string group;
        for(size_t i = 0; i < st.droid->channels.size(); i++) {
            const auto& c = st.droid->channels[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if(c.group != group) { group = c.group; ImGui::Text("%s.%s", c.group.c_str(), c.name.c_str()); }
            else ImGui::Text("  .%s", c.name.c_str());
            ImGui::TableNextColumn();
            float v = i < st.channelValues.size() ? st.channelValues[i] : 0;
            int dec = c.scale >= 1 ? 0 : c.scale >= 0.1f ? 1 : c.scale >= 0.01f ? 2 : 3;
            ImGui::Text("%.*f", dec, v);
            ImGui::TableNextColumn();
            ImGui::TextColored(dimmed(), "%s", bb::rmt::telemetryUnitName(c.unit));
        }
        ImGui::EndTable();
    }
    touchScroll();
    ImGui::EndChild();
}

// ---- Droids tab: the droid setups (Setups.h), as in the Monaco Remotes' menu (doc/menu-structure.md) ----

// LIST is the tab's normal view: the setup in use, then all setups. The other steps are "New droid" (transport,
// satellite options or a plugin transport's settings, search and pair, name), naming a copy, renaming, and
// confirming a delete.
enum DroidStep { LIST, NEW_TRANSPORT, NEW_SATELLITE, NEW_PLUGIN, NEW_SEARCH, NAME, CONFIRM_DELETE, SETUP_SETTINGS };
struct DroidsUI {
    DroidStep step = LIST;
    enum NameFor { NAME_NEW, NAME_COPY, NAME_RENAME } nameFor = NAME_NEW;
    char name[64] = "";
    bool focusName = false;
    DroidSetup sat;              // satellite options being chosen for a new droid
    DroidSetup plug;             // a plugin transport's settings being chosen for a new droid
    bool searched = false, pairRequested = false;
    char password[64] = "";      // a droid's own password, asked for after "wrong password"
    char defaultPassword[64] = "";
    bool customKey = false;      // the pairing requested used the password asked for
    std::string deleteId;
    std::string selectedId;      // the droid shown large on the right (not necessarily the one in use)
    std::string renameId;        // the setup being renamed
    std::vector<std::string> ports;
    bool portsScanned = false;
};
DroidsUI D;

std::string portLabel(const std::string& p) {
    size_t s = p.rfind('/');
    return s == std::string::npos ? p : p.substr(s + 1);
}

// The link runs the given setup from the next frame on (main restarts it); "" stops it
void useSetup(AppPrefs& prefs, const std::string& id) {
    prefs.current = id;
    prefs.connected = !id.empty();
    prefs.linkChanged = prefs.changed = true;
}

// Drop the setup being made (not stored yet) and go back to the one in use before
void dropDraft(AppPrefs& prefs) {
    if(!prefs.drafting) return;
    prefs.removeAfterStop.push_back(prefs.draft.id);   // its pairing file, once the link has let go of it
    prefs.drafting = false;
    useSetup(prefs, prefs.draftPrevious);
}

// "New droid" with this transport: the link switches to a fresh setup and searches
void startDraft(AppPrefs& prefs, const DroidSetup& s) {
    if(!prefs.drafting) prefs.draftPrevious = prefs.current;
    prefs.draft = s;
    prefs.draft.id = Setups::newId(prefs.setupsDir);
    prefs.draft.name.clear();
    prefs.drafting = true;
    useSetup(prefs, prefs.draft.id);
    D.searched = D.pairRequested = false;
    D.step = NEW_SEARCH;
}

void askName(DroidsUI::NameFor what, const std::string& initial) {
    D.nameFor = what;
    snprintf(D.name, sizeof D.name, "%s", initial.c_str());
    D.focusName = true;
    D.step = NAME;
}

void sortSetups(AppPrefs& prefs) {
    std::sort(prefs.setups.begin(), prefs.setups.end(), [](const DroidSetup& a, const DroidSetup& b) { return a.name < b.name; });
}

void finishName(AppPrefs& prefs) {
    std::string wanted = D.name;
    DroidSetup* cur = prefs.currentSetup();
    if(D.nameFor == DroidsUI::NAME_NEW && prefs.drafting) {
        // the link already runs this setup and has stored its pairing: only the description is new
        prefs.draft.name = Setups::uniqueName(prefs.setups, wanted);
        Setups::save(prefs.setupsDir, prefs.draft);
        prefs.setups.push_back(prefs.draft);
        prefs.drafting = false;
        prefs.changed = true;
    } else if(D.nameFor == DroidsUI::NAME_COPY && cur != nullptr) {
        // the copy becomes the setup in use; its pairing is copied once the link has stopped and saved (main)
        DroidSetup copy = *cur;
        copy.id = Setups::newId(prefs.setupsDir);
        copy.name = Setups::uniqueName(prefs.setups, wanted);
        Setups::save(prefs.setupsDir, copy);
        prefs.copyPairing = {cur->id, copy.id};
        prefs.setups.push_back(copy);
        useSetup(prefs, copy.id);
    } else if(D.nameFor == DroidsUI::NAME_RENAME) {
        for(auto& r: prefs.setups) if(r.id == D.renameId) {
            r.name = Setups::uniqueName(prefs.setups, wanted, r.id);
            Setups::save(prefs.setupsDir, r);
        }
    }
    sortSetups(prefs);
    D.step = LIST;
}

// The droids found by the last search, each with a Pair button
void searchList(Link& link, const LinkStatus& st, const char* searchLabel) {
    if(st.busy) { ImGui::TextColored(dimmed(), "%s", st.busyText.c_str()); return; }
    ImGui::BeginDisabled(!st.ready);
    if(ImGui::Button(searchLabel)) { link.requestDiscovery(); D.searched = true; }
    ImGui::EndDisabled();
    for(size_t i = 0; i < st.discovered.size(); i++) {
        ImGui::PushID((int)i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s", st.discovered[i].name.c_str());
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Pair").x - 2 * ImGui::GetStyle().FramePadding.x);
        if(ImGui::Button("Pair")) { link.requestPairing(st.discovered[i]); D.pairRequested = true; D.customKey = false; }
        // the droid has another password than ours: ask for its own (kept with this droid's setup)
        if(st.passwordFor == st.discovered[i].name) {
            ImGui::TextColored(dimmed(), "%s has another password. Its password:", st.discovered[i].name.c_str());
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
            bool enter = ImGui::InputText("##pw", D.password, sizeof D.password, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            ImGui::BeginDisabled(D.password[0] == 0);
            if((ImGui::Button("Pair with it") || enter) && D.password[0] != 0) {
                link.requestPairing(st.discovered[i], bb::rmt::PairingKey::fromPassword(D.password));
                memset(D.password, 0, sizeof D.password);
                D.pairRequested = D.customKey = true;
            }
            ImGui::EndDisabled();
        }
        ImGui::PopID();
    }
    if(D.searched && st.discovered.empty()) ImGui::TextColored(dimmed(), "No droids found.");
}

void linkStateLines(const LinkStatus& st) {
    if(!st.transport.empty()) ImGui::TextColored(dimmed(), "%s", st.transport.c_str());
    if(!st.error.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, critical());
        ImGui::TextWrapped("%s", st.error.c_str());
        ImGui::PopStyleColor();
    }
}

// USB port of a satellite transceiver: a combo with the serial devices, and Refresh. True if *device changed.
bool portChoice(std::string& device, float scale) {
    if(!D.portsScanned) { D.ports = Link::serialPorts(); D.portsScanned = true; }
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 160 * scale);
    std::string shown = device.empty() ? (D.ports.empty() ? "No USB serial device found" : "Choose the USB port") : portLabel(device);
    if(ImGui::BeginCombo("##port", shown.c_str())) {
        for(auto& p: D.ports) if(ImGui::Selectable(portLabel(p).c_str(), p == device)) { device = p; changed = true; }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if(ImGui::Button("Refresh")) D.ports = Link::serialPorts();
    return changed;
}

// Channel of a Monaco remote as the bridge (0: the radio's default). True when an edit is finished.
bool channelInput(int& channel) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.5f);
    ImGui::InputInt("Channel", &channel);
    if(channel < 0) channel = 0;
    bool done = ImGui::IsItemDeactivatedAfterEdit();
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(dimmed(), "0: the radio's default");
    return done;
}

// One setting of a plugin transport (DeckSettingField), its label above. True when an edit is finished: text and
// numbers when the field is left, the others at once.
bool pluginField(const DeckSettingField& f, std::string& value, float scale) {
    ImGui::PushID(f.key.c_str());
    bool done = false;
    const char* help = f.help.empty() ? nullptr : f.help.c_str();
    if(f.kind == DeckSettingField::CHECKBOX) {
        bool on = value == "1";
        if(ImGui::Checkbox(f.label.c_str(), &on)) { value = on ? "1" : "0"; done = true; }
        if(help) sideHint(help);
        ImGui::PopID();
        return done;
    }
    ImGui::TextColored(dimmed(), "%s", f.label.empty() ? f.key.c_str() : f.label.c_str());
    switch(f.kind) {
    case DeckSettingField::SERIAL_PORT:
        done = portChoice(value, scale);
        break;
    case DeckSettingField::CHOICE: {
        std::string shown = value;
        for(auto& c: f.choices) if(c.first == value) shown = c.second;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        if(ImGui::BeginCombo("##choice", shown.c_str())) {
            for(auto& c: f.choices) if(ImGui::Selectable(c.second.c_str(), c.first == value)) { value = c.first; done = true; }
            ImGui::EndCombo();
        }
        break;
    }
    case DeckSettingField::INTEGER: {
        int v = atoi(value.c_str());
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.5f);
        if(ImGui::InputInt("##int", &v)) {
            if(f.max > f.min) v = v < f.min ? f.min : v > f.max ? f.max : v;
            value = std::to_string(v);
        }
        done = ImGui::IsItemDeactivatedAfterEdit();
        break;
    }
    default: {   // TEXT
        char buf[256];
        snprintf(buf, sizeof buf, "%s", value.c_str());
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        if(ImGui::InputText("##text", buf, sizeof buf)) value = buf;
        done = ImGui::IsItemDeactivatedAfterEdit();
        break;
    }
    }
    if(help) sideHint(help);
    ImGui::PopID();
    return done;
}

// A plugin setup's settings, each with its field's default until set
void pluginDefaults(DroidSetup& s, const plugins::Transport& t) {
    for(auto& f: t.t.fields) if(s.pluginSettings.find(f.key) == s.pluginSettings.end()) s.pluginSettings[f.key] = f.defaultValue;
}

void defaultPassword(Link& link, AppPrefs& prefs);

// Channels...: the channel meter (ChannelsUI), for links whose radio can measure; for the others greyed out, with why
void channelsButton(const LinkStatus& st, const AppPrefs& prefs) {
    bool usable = prefs.connected && st.ready && st.canMeasure;
    ImGui::BeginDisabled(!usable);
    if(ImGui::Button("Channels...")) ChannelsUI::open();
    ImGui::EndDisabled();
    if(usable && ImGui::IsItemHovered()) ImGui::SetTooltip("How busy each radio channel is, and switching to another one.");
    ImGui::SameLine();
    std::string note = !prefs.connected || !st.ready ? std::string("Not connected")
                     : !st.canMeasure ? st.noMeasureReason
                     : st.channel != 0 ? "Channel " + std::to_string(st.channel) : std::string();
    ImGui::PushStyleColor(ImGuiCol_Text, dimmed());
    ImGui::AlignTextToFramePadding();
    ImGui::TextWrapped("%s", note.c_str());
    ImGui::PopStyleColor();
}

// ---- the droid list: tiles on the left, the selected droid large on the right ----

// The model a setup shows: its own choice, else what its droid announced (the live droid for the one in use), else
// the generic model for its type. A URDF path, or a single OBJ/STL file (`file`).
std::string setupModel(const DroidSetup& s, const LinkStatus& st, const AppPrefs& prefs, bool& file) {
    file = false;
    if(isModelName(s.model)) { std::string p = findDroidModel(s.model, prefs.modelsDir); if(!p.empty()) return p; }
    else if(!s.model.empty()) { file = s.model.size() < 5 || s.model.compare(s.model.size() - 5, 5, ".urdf") != 0; return s.model; }
    if(s.id == prefs.current && st.paired && st.droid->modelKnown) return findModelForDroid(st.droid->modelName, st.droid->droidType, prefs.modelsDir);
    int type = s.droidType >= 0 ? s.droidType : s.transport == DroidSetup::SPHERO ? DROID_TYPE_DIFFERENTIAL : -1;
    return findModelForDroid(s.droidModel, type < 0 ? 0 : (uint8_t)type, prefs.modelsDir);
}

// The colours of a droid's variant (a Sphero R2-Q5 on the R2 model), as the stage has them
std::string variantColors(const DroidSetup& s, const std::string& urdf) {
    if(!s.model.empty() || s.droidVariant.empty() || urdf.empty()) return "";
    std::string v = s.droidVariant;
    v.erase(std::remove(v.begin(), v.end(), ' '), v.end());
    FILE* f = fopen((std::filesystem::path(urdf).parent_path() / ("colors-" + v + ".txt")).string().c_str(), "rb");
    if(f == nullptr) return "";
    std::string out; char buf[512]; size_t n;
    while((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    return out;
}

bool loadModel(DroidView& v, const std::string& path, bool file, const DroidSetup& s, const AppPrefs& prefs) {
    std::string err;
    if(path.empty()) return false;
    if(file) return v.loadFile(path, s.modelZUp, s.modelTurns, err);
    return v.loadURDF(path, err, droidModelColors(path, prefs.modelsDir), variantColors(s, path));
}

// Draws a model into `dl`, framed like the stage frames it (by its height, or the length of a long, low droid),
// standing in the lower part of the rectangle
void drawModel(DroidView& v, ImDrawList* dl, ImVec2 min, ImVec2 size, float azimuth) {
    DroidView::Camera cam;
    cam.azimuth = azimuth;
    const float refH = 0.45f, frame = v.isURDF() ? v.urdfFrameSize() : refH, k = frame > 0.05f ? refH / frame : 1.0f;
    const float focal = size.y * 1.45f * k;
    const ImVec2 c(min.x + size.x / 2, min.y + size.y * 0.58f);
    DroidView::drawGroundDisc(dl, c, focal, cam, -0.126f / k, 0.19f, 0.07f, ui::alpha(IM_COL32(0, 0, 0, 255), 40));
    if(v.isURDF()) v.drawURDF(dl, c, focal, cam, {}, -0.126f / k);
    else v.draw(dl, c, focal, cam, DroidView::Pose());
}

// The tiles show still pictures: each model is drawn once into a draw list of its own and its triangles are kept,
// so a frame only copies them (a few ten thousand triangles per droid would cost too much 60 times a second).
struct Still { std::string key; std::vector<ImDrawVert> vtx; std::vector<ImDrawIdx> idx; };
std::map<std::string, Still> sStills;   // by setup id

const Still& stillFor(const DroidSetup& s, const LinkStatus& st, const AppPrefs& prefs, ImVec2 size) {
    bool file;
    std::string path = setupModel(s, st, prefs, file);
    char k[64]; snprintf(k, sizeof k, "|%.0fx%.0f|%d|%d", size.x, size.y, s.modelZUp ? 1 : 0, s.modelTurns);
    std::string key = path + "|" + s.droidVariant + k;
    Still& still = sStills[s.id];
    if(still.key == key) return still;
    still = Still();
    still.key = key;
    DroidView v;
    if(!loadModel(v, path, file, s, prefs)) return still;
    ImDrawList tmp(ImGui::GetDrawListSharedData());
    tmp._ResetForNewFrame();
    tmp.PushTexture(ImGui::GetIO().Fonts->TexRef);
    tmp.PushClipRectFullScreen();
    drawModel(v, &tmp, ImVec2(0, 0), size, 40);
    still.vtx.assign(tmp.VtxBuffer.Data, tmp.VtxBuffer.Data + tmp.VtxBuffer.Size);
    still.idx.assign(tmp.IdxBuffer.Data, tmp.IdxBuffer.Data + tmp.IdxBuffer.Size);
    return still;
}

void drawStill(ImDrawList* dl, const Still& still, ImVec2 at) {
    if(still.idx.empty()) return;
    const ImVec2 white = ImGui::GetDrawListSharedData()->TexUvWhitePixel;   // the atlas may have moved it
    dl->PrimReserve((int)still.idx.size(), (int)still.vtx.size());
    const ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    for(size_t i = 0; i < still.vtx.size(); i++) {
        ImDrawVert v = still.vtx[i];
        v.pos.x += at.x; v.pos.y += at.y; v.uv = white;
        dl->_VtxWritePtr[i] = v;
    }
    for(size_t i = 0; i < still.idx.size(); i++) dl->_IdxWritePtr[i] = base + still.idx[i];
    dl->_VtxWritePtr += still.vtx.size();
    dl->_IdxWritePtr += still.idx.size();
    dl->_VtxCurrentIdx += (unsigned)still.vtx.size();
}

// The large view turns the model slowly, or by dragging
struct LiveModel { std::string key; DroidView view; bool ok = false; float azimuth = 40; double dragUntil = 0; };
LiveModel sLive;

// A setup's link in a few words, and the colour of its dot
std::string linkWords(const DroidSetup& s, const LinkStatus& st, const AppPrefs& prefs, ImU32& dot) {
    dot = ui::FAINT;
    if(s.id != prefs.current) return Setups::pluginMissing(s) ? "Plugin missing" : "Not loaded";
    if(!prefs.connected) { dot = ui::WARN; return "Disconnected"; }
    if(!st.error.empty()) { dot = ui::WARN; return "Error"; }
    if(!st.ready) { dot = ui::LOW; return "Starting"; }
    if(!st.paired) { dot = ui::LOW; return "Not paired"; }
    if(st.link.valid && st.link.ageMS < 1000) {
        dot = ui::OK;
        return "Connected, " + std::to_string(st.link.packetsPerSecond) + "/s";
    }
    dot = ui::LOW;
    return "Paired, no answer";
}

// The console under the droid list: the last messages of the link, with the time. Two lines show; it replaces the
// status pill on this tab.
struct LogLine { std::string time, text; bool error; };
std::vector<LogLine> sLog;
bool sConsoleShown = false;   // the console was drawn in the last frame (no status pill then)

void logLine(const std::string& text, bool error) {
    if(text.empty() || (!sLog.empty() && sLog.back().text == text)) return;
    time_t t = time(nullptr);
    char buf[16];
    strftime(buf, sizeof buf, "%H:%M:%S", localtime(&t));
    sLog.push_back({buf, text, error});
    if(sLog.size() > 100) sLog.erase(sLog.begin());
}

// Called every frame the settings are open: notes what changed in the link's state
void logLink(const LinkStatus& st, const AppPrefs& prefs) {
    static std::string lastMessage, lastBusy, lastError, lastState;
    auto bad = [](const std::string& m) { return m.find("not") != std::string::npos || m.find("fail") != std::string::npos ||
                                                 m.find("reject") != std::string::npos || m.find("Could") != std::string::npos; };
    if(st.message != lastMessage) { lastMessage = st.message; logLine(st.message, bad(st.message)); }
    if(st.busy && st.busyText != lastBusy) { lastBusy = st.busyText; logLine(st.busyText, false); }
    if(!st.busy) lastBusy.clear();
    if(st.error != lastError) { lastError = st.error; logLine(st.error, true); }
    const DroidSetup* cur = const_cast<AppPrefs&>(prefs).currentSetup();
    std::string state = cur == nullptr ? "" : cur->name + ": " + (!prefs.connected ? "disconnected" : !st.error.empty() ? "link error" : !st.ready ? "connecting" :
                        st.paired ? "paired with " + st.pairedName : "connected, not paired");
    if(state != lastState) { lastState = state; logLine(state, false); }
}

// One rounded tile; true when pressed
bool tileButton(const char* id, ImVec2 size, bool selected, bool inUse, ImVec2& min, float u) {
    min = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(id, size);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 max(min.x + size.x, min.y + size.y);
    ImU32 bg = ImGui::IsItemHovered() ? ui::mix(ui::WIN_RAISED, ui::WIN_HL, 0.08f) : ui::WIN_RAISED;
    dl->AddRectFilled(min, max, bg, 8 * u);
    if(selected) dl->AddRect(min, max, ui::WIN_HL, 8 * u, 0, 2.5f * u);
    else if(inUse) dl->AddRect(min, max, ui::alpha(ui::WIN_HL, 110), 8 * u, 0, 1.5f * u);
    else dl->AddRect(min, max, ui::WIN_CONTOUR, 8 * u, 0, 1 * u);
    return pressed;
}

void textClipped(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, float maxX, ImU32 col, const std::string& t) {
    ImGui::PushFont(font, size);
    ImGui::RenderTextEllipsis(dl, pos, ImVec2(maxX, pos.y + size * 1.3f), maxX, t.c_str(), nullptr, nullptr);
    ImGui::PopFont();
    (void)col;
}

void droidsList(Link& link, const LinkStatus& st, float u, AppPrefs& prefs) {
    // the droid shown large: the one touched last, else the one in use, else the first. Touching a tile only shows
    // it; Load switches to it (a large library of droids, not all of them around)
    auto find = [&](const std::string& id) -> DroidSetup* { for(auto& x: prefs.setups) if(x.id == id) return &x; return nullptr; };
    DroidSetup* sel = find(D.selectedId);
    if(sel == nullptr) sel = find(prefs.current);
    if(sel == nullptr && !prefs.setups.empty()) sel = &prefs.setups[0];
    D.selectedId = sel != nullptr ? sel->id : "";

    ImGuiStyle& style = ImGui::GetStyle();
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();                 // 32 px at 1x: the window's text
    const float gap = 8 * u;
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float consoleLine = fs * 0.45f, consoleH = 2 * consoleLine * 1.3f + 8 * u;
    const float panelH = avail.y - consoleH - gap;
    const float big = std::min(panelH, (avail.x - 4 * gap - style.ScrollbarSize) / 2);
    const float tile = (big - gap) / 2;
    const float listW = 2 * tile + 2 * gap + style.ScrollbarSize;   // the scroll bar a gap away, as between the tiles
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail.x - listW - 2 * gap - big) / 2));

    // left: the tiles, two side by side, and "+" at the end
    ImGui::BeginChild("##tiles", ImVec2(listW, panelH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    const float nameSize = fs * 0.62f, lineSize = fs * 0.42f, textH = nameSize * 1.3f + 8 * u;
    const ImVec2 pic(tile, tile - textH);
    int n = 0;
    for(auto& s: prefs.setups) {
        if(n++ % 2) ImGui::SameLine(0, gap);
        ImGui::PushID(s.id.c_str());
        ImVec2 min;
        const bool isCur = s.id == prefs.current;
        if(tileButton("##tile", ImVec2(tile, tile), &s == sel, isCur, min, u)) D.selectedId = s.id;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->PushClipRect(min, ImVec2(min.x + tile, min.y + tile), true);
        drawStill(dl, stillFor(s, st, prefs, pic), min);
        // the name, and how the Deck reaches the droid, small (the droid in use has the frame; its link state is in the panel)
        const float tx = min.x + 10 * u, ty = min.y + pic.y, right = min.x + tile - 10 * u;
        const std::string badge = isCur ? std::string("In use") : Setups::transportBadge(s);   // the name comes first
        ImGui::PushFont(font, lineSize);
        const float bx = right - ImGui::CalcTextSize(badge.c_str()).x;
        dl->AddText(ImVec2(bx, ty + (nameSize - lineSize) * 0.55f), Setups::pluginMissing(s) ? ui::WARN : isCur ? ui::WIN_HL : ui::WIN_DIM, badge.c_str());
        ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, ui::WIN_FG);
        textClipped(dl, font, nameSize, ImVec2(tx, ty), bx - 8 * u, ui::WIN_FG, s.name);
        ImGui::PopStyleColor();
        dl->PopClipRect();
        ImGui::PopID();
    }
    {   // a new droid
        if(n++ % 2) ImGui::SameLine(0, gap);
        ImVec2 min = ImGui::GetCursorScreenPos();
        bool pressed = ImGui::InvisibleButton("##new", ImVec2(tile, tile));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImU32 col = ImGui::IsItemHovered() ? ui::WIN_HL : ui::WIN_DIM;
        // dashed frame
        const float r = 8 * u, w = 1.5f * u;
        const ImVec2 max(min.x + tile, min.y + tile);
        for(float x = min.x + r; x < max.x - r; x += 12 * u) {
            dl->AddLine(ImVec2(x, min.y), ImVec2(std::min(x + 6 * u, max.x - r), min.y), col, w);
            dl->AddLine(ImVec2(x, max.y), ImVec2(std::min(x + 6 * u, max.x - r), max.y), col, w);
        }
        for(float y = min.y + r; y < max.y - r; y += 12 * u) {
            dl->AddLine(ImVec2(min.x, y), ImVec2(min.x, std::min(y + 6 * u, max.y - r)), col, w);
            dl->AddLine(ImVec2(max.x, y), ImVec2(max.x, std::min(y + 6 * u, max.y - r)), col, w);
        }
        const ImVec2 c(min.x + tile / 2, min.y + tile * 0.42f);
        dl->AddCircle(c, tile * 0.16f, col, 0, 2 * u);
        dl->AddLine(ImVec2(c.x - tile * 0.08f, c.y), ImVec2(c.x + tile * 0.08f, c.y), col, 3 * u);
        dl->AddLine(ImVec2(c.x, c.y - tile * 0.08f), ImVec2(c.x, c.y + tile * 0.08f), col, 3 * u);
        ImGui::PushFont(font, nameSize);
        ImVec2 ts = ImGui::CalcTextSize("New droid");
        dl->AddText(ImVec2(c.x - ts.x / 2, min.y + tile * 0.66f), col, "New droid");
        ImGui::PopFont();
        if(pressed) D.step = NEW_TRANSPORT;
    }
    touchScroll();
    ImGui::EndChild();

    // right: the selected droid
    ImGui::SameLine(0, 2 * gap);
    ImGui::BeginChild("##selected", ImVec2(big, panelH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 p0 = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(p0, ImVec2(p0.x + big, p0.y + panelH), ui::WIN_RAISED, 10 * u);
        dl->AddRect(p0, ImVec2(p0.x + big, p0.y + panelH), ui::WIN_CONTOUR, 10 * u, 0, 1 * u);
        if(sel == nullptr) {
            ImGui::SetCursorPos(ImVec2(16 * u, 16 * u));
            ImGui::TextColored(dimmed(), "No droid set up yet.");
            ImGui::SetCursorPosX(16 * u);
            ImGui::TextColored(dimmed(), "Add one with \"New droid\".");
        } else {
            // the model, live: turns slowly; drag to turn it yourself
            // the model gets all the height the name, the facts and the buttons don't need (measured last frame)
            static float textH = panelH * 0.5f;
            const float stageH = std::max(panelH * 0.3f, panelH - textH);
            bool file;
            std::string path = setupModel(*sel, st, prefs, file);
            std::string key = sel->id + "|" + path + "|" + sel->droidVariant;
            if(sLive.key != key) { sLive.key = key; sLive.ok = loadModel(sLive.view, path, file, *sel, prefs); }
            ImGui::SetCursorScreenPos(p0);
            ImGui::InvisibleButton("##stage", ImVec2(big, stageH));
            const double now = ImGui::GetTime();
            if(ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2)) {
                sLive.azimuth -= ImGui::GetIO().MouseDelta.x * 0.4f;
                sLive.dragUntil = now + 3;
            } else if(now > sLive.dragUntil) sLive.azimuth += ImGui::GetIO().DeltaTime * 12;
            dl->PushClipRect(p0, ImVec2(p0.x + big, p0.y + panelH), true);   // the whole panel: the shadow may reach under the name
            if(sLive.ok) drawModel(sLive.view, dl, p0, ImVec2(big, stageH), sLive.azimuth);
            else dl->AddText(ImVec2(p0.x + 16 * u, p0.y + 16 * u), ui::WIN_DIM, "No model");
            dl->PopClipRect();

            // name and facts
            const bool isCur = sel->id == prefs.current;
            const float pad = 14 * u;
            ImGui::SetCursorPos(ImVec2(pad, stageH + 8 * u));
            ImGui::PushFont(font, fs * 0.85f);
            ImGui::TextUnformatted(sel->name.c_str());
            ImGui::PopFont();
            const std::string announced = isCur && st.paired ? st.pairedName : sel->droidName;
            if(!announced.empty() && announced != sel->name) {   // "D-O (DODroid)": what the droid calls itself
                ImGui::SameLine();
                ImGui::PushFont(font, fs * 0.6f);
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + fs * 0.12f);
                ImGui::TextColored(dimmed(), "(%s)", announced.c_str());
                ImGui::PopFont();
            }
            ImU32 dot;
            std::string words = linkWords(*sel, st, prefs, dot);
            if(isCur && prefs.connected && !st.error.empty()) words += ": " + st.error;
            std::string model = sel->model.empty() ? "Automatic" : isModelName(sel->model) ? sel->model : std::filesystem::path(sel->model).filename().string();
            if(sel->model.empty() && !path.empty()) model += " (" + std::filesystem::path(path).parent_path().filename().string() + ")";
            ImGui::PushFont(font, fs * 0.5f);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(style.ItemSpacing.x, 3 * u));
            struct Row { const char* k; std::string v; };
            Row rows[] = {
                {"Link", words},
                {"Radio", Setups::transportName(*sel) + (isCur && !st.transport.empty() ? ", " + st.transport : "")},
                {"Model", model},
            };
            const float keyW = ImGui::CalcTextSize("Model").x + 24 * u;
            for(auto& r: rows) {
                ImGui::SetCursorPosX(pad);
                ImGui::TextColored(dimmed(), "%s", r.k);
                ImGui::SameLine(pad + keyW);
                ImGui::PushTextWrapPos(big - pad);
                ImGui::TextUnformatted(r.v.c_str());
                ImGui::PopTextWrapPos();
            }
            ImGui::PopStyleVar();
            ImGui::PopFont();

            // Connect / Disconnect (the selection stays: reconnect when something went wrong), Settings..., Delete
            const float bw = (big - 2 * pad - 2 * 6 * u) / 3, bh = ImGui::GetFrameHeight();
            ImGui::SetCursorPos(ImVec2(pad, ImGui::GetCursorPosY() + 10 * u));
            ImGui::PushFont(font, fs * 0.55f);
            // the droid in use: Disconnect / Connect; another one: Load (switches to it and connects)
            const bool accent = !isCur || !prefs.connected;
            if(accent) {
                ImGui::PushStyleColor(ImGuiCol_Button, ui::WIN_HL);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ui::mix(ui::WIN_HL, IM_COL32(255, 255, 255, 255), 0.15f));
                ImGui::PushStyleColor(ImGuiCol_Text, ui::light(ui::WIN_HL) ? IM_COL32(23, 25, 29, 255) : IM_COL32(255, 255, 255, 255));
            }
            bool load = false;
            if(ImGui::Button(!isCur ? "Load" : prefs.connected ? "Disconnect" : "Connect", ImVec2(bw, bh))) {
                if(!isCur) load = true;
                else { prefs.connected = !prefs.connected; prefs.linkChanged = prefs.changed = true; }
            }
            if(accent) ImGui::PopStyleColor(3);
            if(ImGui::IsItemHovered()) ImGui::SetTooltip("Disconnected, the Deck lets go of the radio (e.g. the USB port).");
            ImGui::SameLine(0, 6 * u);
            if(ImGui::Button("Settings...", ImVec2(bw, bh))) { D.selectedId = sel->id; D.step = SETUP_SETTINGS; }
            ImGui::SameLine(0, 6 * u);
            ImGui::PushStyleColor(ImGuiCol_Text, critical());
            if(ImGui::Button("Delete", ImVec2(bw, bh))) { D.deleteId = sel->id; D.step = CONFIRM_DELETE; }
            ImGui::PopStyleColor();
            ImGui::PopFont();
            textH = ImGui::GetItemRectMax().y - ImGui::GetWindowPos().y - stageH + pad;
            if(load) { std::string id = sel->id; ImGui::EndChild(); useSetup(prefs, id); return; }
        }
    }
    ImGui::EndChild();

    // under both: the console (what the link did last)
    {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + gap - style.ItemSpacing.y);
        const ImVec2 c0 = ImGui::GetCursorScreenPos(), c1(c0.x + avail.x, c0.y + consoleH);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(c0, c1, ui::WIN_WELL, 6 * u);
        ImGui::PushFont(font, consoleLine);
        const size_t first = sLog.size() > 2 ? sLog.size() - 2 : 0;
        for(size_t i = first; i < sLog.size(); i++) {
            const float y = c0.y + 4 * u + (i - first) * consoleLine * 1.3f;
            dl->AddText(ImVec2(c0.x + 10 * u, y), ui::WIN_DIM, sLog[i].time.c_str());
            dl->AddText(ImVec2(c0.x + 10 * u + ImGui::CalcTextSize("00:00:00 ").x, y), sLog[i].error ? ui::WARN : ui::WIN_FG, sLog[i].text.c_str());
        }
        if(sLog.empty()) dl->AddText(ImVec2(c0.x + 10 * u, c0.y + 4 * u), ui::WIN_DIM, "Messages from the link show here.");
        ImGui::PopFont();
        ImGui::Dummy(ImVec2(avail.x, consoleH));
        sConsoleShown = true;
    }
}

// Settings... of one droid: how the Deck reaches it. Port, channel and pairing belong to the link, so they show for
// the droid in use; another droid is loaded first.
void setupSettings(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    DroidSetup* cur = prefs.currentSetup();
    DroidSetup* sel = nullptr;
    for(auto& x: prefs.setups) if(x.id == D.selectedId) sel = &x;
    if(sel == nullptr) { D.step = LIST; return; }
    ImGui::PushStyleColor(ImGuiCol_Text, highlight());
    ImGui::Text("%s", sel->name.c_str());
    ImGui::PopStyleColor();
    ImGui::SameLine();
    ImGui::TextColored(dimmed(), "%s", Setups::transportName(*sel).c_str());
    ImGui::SameLine();
    if(ImGui::SmallButton("Rename...")) { D.renameId = sel->id; askName(DroidsUI::NAME_RENAME, sel->name); }
    if(cur != sel) {
        ImGui::TextColored(dimmed(), "Load this droid to change how the Deck reaches it, and its pairing.");
        if(ImGui::Button("Load")) useSetup(prefs, sel->id);
        ImGui::SameLine();
        if(ImGui::Button("Back")) D.step = LIST;
        return;
    }
    linkStateLines(st);
    if(cur->transport == DroidSetup::SATELLITE) {
        ImGui::SeparatorText("Satellite transceiver");
        // the port may come up under another name, the remote's channel may change: both apply with a reconnect
        if(portChoice(cur->satDevice, scale)) { Setups::save(prefs.setupsDir, *cur); useSetup(prefs, cur->id); }
        if(!cur->satRadio.empty() && channelInput(cur->satChannel)) { Setups::save(prefs.setupsDir, *cur); useSetup(prefs, cur->id); }
    }
    if(cur->transport == DroidSetup::PLUGIN) {
        if(const plugins::Transport* t = plugins::findTransport(cur->plugin)) {
            pluginDefaults(*cur, *t);
            for(auto& f: t->t.fields)
                if(pluginField(f, cur->pluginSettings[f.key], scale)) { Setups::save(prefs.setupsDir, *cur); useSetup(prefs, cur->id); }
        } else ImGui::TextColored(dimmed(), "Its pairing is kept until the plugin is back.");
    }
    ImGui::SeparatorText("Radio channel");
    channelsButton(st, prefs);
    ImGui::SeparatorText("Pairing");
    if(prefs.connected) {
        if(st.paired) {
            ImGui::AlignTextToFramePadding();
            ImGui::Text("Paired with %s", st.pairedName.c_str());
            ImGui::SameLine();
            if(ImGui::Button("Unpair")) link.requestUnpairAll();
        } else {
            ImGui::TextColored(dimmed(), "Not paired.");
            searchList(link, st, "Search for droids");
        }
    } else ImGui::TextColored(dimmed(), "Disconnected.");
    ImGui::Spacing();
    if(ImGui::Button("Back")) D.step = LIST;
}

Link* sLink = nullptr;   // for the password in the new-droid step (set by droidsTab)

void newTransport(AppPrefs& prefs, float scale) {
    ImGui::Text("New droid: how does the Deck reach it?");
    struct Choice { int transport; const char* label; const char* note; };
    static const Choice CHOICES[] = {
        {DroidSetup::NETWORK, "Wi-Fi", "Monaco droid, same network"},
        {DroidSetup::BLUETOOTH, "Bluetooth", "Monaco droid, Bluetooth LE"},
        {DroidSetup::SATELLITE, "Satellite transceiver...", "USB radio: ESP-NOW, XBee, ..."},
        {DroidSetup::DROIDDEPOT, "Droid Depot", "Bluetooth LE (Linux only so far)"},
        {DroidSetup::SPHERO, "Sphero", "Bluetooth LE (Linux only so far)"},
    };
    const float w = ImGui::GetContentRegionAvail().x * 0.4f;
    for(auto& c: CHOICES) {
        if(ImGui::Button(c.label, ImVec2(w, 0))) {
            if(c.transport == DroidSetup::SATELLITE) {
                D.sat = DroidSetup();
                D.sat.transport = DroidSetup::SATELLITE;
                D.ports = Link::serialPorts();
                D.portsScanned = true;
                if(!D.ports.empty()) D.sat.satDevice = D.ports[0];
                D.step = NEW_SATELLITE;
            } else {
                DroidSetup s;
                s.transport = c.transport;
                startDraft(prefs, s);
            }
        }
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(dimmed(), "%s", c.note);
    }
    // the plugins' transports (Settings > Display, Plugins)
    for(auto& t: plugins::transports()) {
        ImGui::PushID(t.t.id.c_str());
        if(ImGui::Button(t.t.name.c_str(), ImVec2(w, 0))) {
            D.plug = DroidSetup();
            D.plug.transport = DroidSetup::PLUGIN;
            D.plug.plugin = t.t.id;
            pluginDefaults(D.plug, t);
            bool needsPort = false;
            for(auto& f: t.t.fields) if(f.kind == DeckSettingField::SERIAL_PORT && D.plug.pluginSettings[f.key].empty()) needsPort = true;
            if(needsPort) {   // a port to start with, as for a satellite
                D.ports = Link::serialPorts();
                D.portsScanned = true;
                for(auto& f: t.t.fields)
                    if(f.kind == DeckSettingField::SERIAL_PORT && D.plug.pluginSettings[f.key].empty() && !D.ports.empty()) D.plug.pluginSettings[f.key] = D.ports[0];
            }
            if(t.t.fields.empty()) startDraft(prefs, D.plug);
            else D.step = NEW_PLUGIN;
        }
        std::string note = "Plugin";
        for(auto& p: plugins::list()) if(p.id == t.plugin && !p.name.empty()) note = p.name + " plugin";
        if(t.t.experimental) note += ", experimental";
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(dimmed(), "%s", note.c_str());
        ImGui::PopID();
    }
    if(ImGui::Button("Cancel")) D.step = LIST;
    defaultPassword(*sLink, prefs);
}

// A plugin transport's settings for a new droid, then search
void newPlugin(AppPrefs& prefs, float scale) {
    const plugins::Transport* t = plugins::findTransport(D.plug.plugin);
    if(t == nullptr) { D.step = NEW_TRANSPORT; return; }
    ImGui::Text("New droid: %s", t->t.name.c_str());
    bool ready = true;
    for(auto& f: t->t.fields) {
        pluginField(f, D.plug.pluginSettings[f.key], scale);
        if(f.kind == DeckSettingField::SERIAL_PORT && D.plug.pluginSettings[f.key].empty()) ready = false;
    }
    if(ImGui::Button("Back")) D.step = NEW_TRANSPORT;
    ImGui::SameLine();
    ImGui::BeginDisabled(!ready);
    if(ImGui::Button("Search for droids")) startDraft(prefs, D.plug);
    ImGui::EndDisabled();
}

void newSatellite(AppPrefs& prefs, float scale) {
    ImGui::Text("New droid through a satellite transceiver");
    ImGui::TextColored(dimmed(), "USB port");
    portChoice(D.sat.satDevice, scale);
    ImGui::TextColored(dimmed(), "Protocol");
    int sel = 0;
    for(int i = 0; i < 5; i++) if(D.sat.satRadio == Setups::SAT_RADIOS[i]) sel = i;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 160 * scale);
    if(ImGui::Combo("##protocol", &sel, Setups::SAT_RADIO_NAMES, 5)) D.sat.satRadio = Setups::SAT_RADIOS[sel];
    if(!D.sat.satRadio.empty()) channelInput(D.sat.satChannel);
    else ImGui::TextColored(dimmed(), "(SatBridge: its own radio)");
    if(ImGui::Button("Back")) D.step = NEW_TRANSPORT;
    ImGui::SameLine();
    ImGui::BeginDisabled(D.sat.satDevice.empty());
    if(ImGui::Button("Search for droids")) startDraft(prefs, D.sat);
    ImGui::EndDisabled();
}

void newSearch(Link& link, const LinkStatus& st, AppPrefs& prefs) {
    if(!prefs.drafting) { D.step = LIST; return; }
    // paired: name the new setup (default: the droid's name; for a Sphero droid with the model, "R2-D2 (D2-A1A4)")
    if(D.pairRequested && st.paired && !st.pairedName.empty()) {
        askName(DroidsUI::NAME_NEW, Setups::uniqueName(prefs.setups, st.suggestedName.empty() ? st.pairedName : st.suggestedName));
        return;
    }
    ImGui::Text("New droid: %s", Setups::transportName(prefs.draft).c_str());
    linkStateLines(st);
    if(st.ready && !st.busy && !D.searched) { link.requestDiscovery(); D.searched = true; }
    searchList(link, st, "Search again");
    if(ImGui::Button("Back")) {
        dropDraft(prefs);
        const plugins::Transport* t = prefs.draft.transport == DroidSetup::PLUGIN ? plugins::findTransport(prefs.draft.plugin) : nullptr;
        D.step = prefs.draft.transport == DroidSetup::SATELLITE ? NEW_SATELLITE : t != nullptr && !t->t.fields.empty() ? NEW_PLUGIN : NEW_TRANSPORT;
    }
}

void nameStep(AppPrefs& prefs) {
    static const char* titles[] = {"Name for the new droid", "Name for the copy", "New name"};
    ImGui::Text("%s", titles[D.nameFor]);
    if(D.focusName) { ImGui::SetKeyboardFocusHere(); D.focusName = false; }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
    bool enter = ImGui::InputText("##name", D.name, sizeof D.name, ImGuiInputTextFlags_EnterReturnsTrue);
    bool ok = D.name[0] != 0;
    ImGui::BeginDisabled(!ok);
    if(ImGui::Button("OK") || (enter && ok)) finishName(prefs);
    ImGui::EndDisabled();
    if(D.nameFor != DroidsUI::NAME_NEW) {   // a new droid is paired already: it gets a name in any case
        ImGui::SameLine();
        if(ImGui::Button("Cancel")) D.step = LIST;
    }
}

void confirmDelete(AppPrefs& prefs) {
    auto it = std::find_if(prefs.setups.begin(), prefs.setups.end(), [](const DroidSetup& s) { return s.id == D.deleteId; });
    if(it == prefs.setups.end()) { D.step = LIST; return; }
    ImGui::Text("Delete \"%s\"?", it->name.c_str());
    ImGui::TextColored(dimmed(), "Its pairing and the mappings kept on the Deck are lost.");
    if(ImGui::Button("Delete")) {
        std::string id = it->id;
        bool wasCurrent = id == prefs.current;
        prefs.setups.erase(it);
        if(wasCurrent) {
            // switch to another setup (or none); the files go once the link has let go of them
            prefs.removeAfterStop.push_back(id);
            useSetup(prefs, prefs.setups.empty() ? "" : prefs.setups[0].id);
        } else Setups::remove(prefs.setupsDir, id);
        prefs.changed = true;
        D.step = LIST;
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) D.step = LIST;
}

// The default password: droids built with it pair without asking. Only its key is kept.
void defaultPassword(Link& link, AppPrefs& prefs) {
    ImGui::SeparatorText("Password");
    if(prefs.defaultKey.empty()) ImGui::TextColored(critical(), "No default password: pairing asks for each droid's password.");
    else ImGui::TextColored(dimmed(), "Default password set (key ID %08x).", (unsigned)bb::rmt::PairingKey::fromHex(prefs.defaultKey).keyID());
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    bool enter = ImGui::InputTextWithHint("##defpw", prefs.defaultKey.empty() ? "password" : "new password", D.defaultPassword,
                                          sizeof D.defaultPassword, ImGuiInputTextFlags_Password | ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    ImGui::BeginDisabled(D.defaultPassword[0] == 0);
    if((ImGui::Button("Set") || enter) && D.defaultPassword[0] != 0) {
        bb::rmt::PairingKey key = bb::rmt::PairingKey::fromPassword(D.defaultPassword);
        memset(D.defaultPassword, 0, sizeof D.defaultPassword);
        prefs.defaultKey = key.toHex();
        prefs.changed = true;
        const DroidSetup* cur = prefs.currentSetup();
        if(cur != nullptr && cur->pairingKey.empty()) link.setPairingKey(key);
    }
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The password your droids were built with. Droids with another one\nask for theirs when you pair. Pairings made before keep working.");
}

void droidsTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    sLink = &link;
    // a draft only lives in the search and name steps
    if(prefs.drafting && D.step != NEW_SEARCH && D.step != NAME) dropDraft(prefs);
    // paired with a droid's own password: its setup keeps the key for pairing again
    if(D.pairRequested && D.customKey && st.paired && !st.pairedKey.empty()) {
        if(DroidSetup* cur = prefs.currentSetup()) {
            if(cur->pairingKey != st.pairedKey) {
                cur->pairingKey = st.pairedKey;
                if(!prefs.drafting) Setups::save(prefs.setupsDir, *cur);   // a draft is saved once it's named
            }
        }
        D.customKey = false;
    }
    switch(D.step) {
    case LIST: droidsList(link, st, scale, prefs); break;
    case NEW_TRANSPORT: newTransport(prefs, scale); break;
    case NEW_SATELLITE: newSatellite(prefs, scale); break;
    case NEW_PLUGIN: newPlugin(prefs, scale); break;
    case NEW_SEARCH: newSearch(link, st, prefs); break;
    case NAME: nameStep(prefs); break;
    case CONFIRM_DELETE: confirmDelete(prefs); break;
    case SETUP_SETTINGS: setupSettings(link, st, scale, prefs); break;
    }
}
void mappingsTab(Link& link, const LinkStatus& st, const ControlInput& live, float scale, AppPrefs& prefs) {
    // Primary / secondary: the primary remote drives by default (speed and turn), the secondary does the dome.
    // Which half of the handheld is which; the droid's mappings refer to the roles, so they swap along.
    if(ImGui::Checkbox("Right side is primary", &prefs.rightPrimary)) prefs.changed = true;
    ImGui::SameLine();
    ImGui::TextColored(dimmed(), "(primary drives, secondary does the dome)");
    sRightPrimary = prefs.rightPrimary;
    if(!st.paired) { ImGui::TextColored(dimmed(), "Pair with a droid first (Droids)."); return; }
    if(!st.droid->inputsLoaded) {
        if(!S.requestedInputs && !st.busy) { link.requestInputs(); S.requestedInputs = true; }
        ImGui::Text("%s", st.busy ? st.busyText.c_str() : "Reading the droid's inputs...");
        return;
    }
    if(st.droid->inputs.empty()) { ImGui::TextColored(dimmed(), "This droid has no inputs."); return; }
    if(S.selected >= (int)st.droid->inputs.size()) S.selected = 0;
    if(!S.editValid) {
        const DroidInput& di = st.droid->inputs[S.selected];
        S.edit = di.hasMix ? di.mix : AxisMix(0, INTERP_LIN_CENTERED);
        S.editValid = true; S.dirty = false;
    }

    // left: inputs
    ImGui::BeginChild("inputs", ImVec2(ImGui::GetContentRegionAvail().x * 0.3f, 0), ImGuiChildFlags_Borders);
    for(size_t i = 0; i < st.droid->inputs.size(); i++) {
        ImGui::PushID((int)i);
        std::string label = st.droid->inputs[i].name + "##sel";
        if(ImGui::Selectable(label.c_str(), S.selected == (int)i, 0, ImVec2(0, ImGui::GetFontSize() * 2.1f))) {
            S.selected = (int)i; S.editValid = false;
        }
        ImVec2 r = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText(nullptr, ImGui::GetFontSize() * 0.8f, ImVec2(r.x + 4 * scale, r.y + ImGui::GetFontSize() * 1.15f), ImGui::GetColorU32(dimmed()), mixSummary(st.droid->inputs[i]).c_str());
        ImGui::PopID();
    }
    touchScroll();
    ImGui::EndChild();
    ImGui::SameLine();

    // right: editor
    ImGui::BeginChild("editor", ImVec2(0, 0));
    const DroidInput& di = st.droid->inputs[S.selected];
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.3f);
    ImGui::Text("%s", di.name.c_str());
    ImGui::PopFont();
    ImGui::TextColored(dimmed(), "%s", di.hasMix ? ("On the droid: " + mixSummary(di)).c_str() : "Not mapped on the droid");

    float axisVals[2 * Link::NUM_AXES];
    Link::axisValues(live, axisVals);
    auto liveValue = [&](uint8_t axis) { return axis < 2 * Link::NUM_AXES ? axisVals[axis] : 0.5f; };

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    uint8_t ax1 = S.edit.axis1, ax2 = S.edit.axis2;
    if(axisCombo("Axis", ax1, false)) { S.edit.axis1 = ax1; S.dirty = true; }
    if(curveEditor("c1", S.edit.interp1, liveValue(S.edit.axis1), scale)) S.dirty = true;

    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 9);
    if(axisCombo("Second axis", ax2, true)) {
        S.edit.axis2 = ax2;
        S.dirty = true;
        if(S.edit.axis2 == AXIS_INVALID) S.edit.mixType = MIX_NONE;
        else if(S.edit.mixType == MIX_NONE) { S.edit.mixType = MIX_ADD; if(S.edit.interp2 == INTERP_ZERO) S.edit.interp2 = INTERP_LIN_CENTERED; }
    }
    if(S.edit.axis2 != AXIS_INVALID) {
        ImGui::SameLine();
        int mt = S.edit.mixType == MIX_MULT ? 1 : 0;
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
        if(ImGui::Combo("Combine", &mt, "Add\0Multiply\0")) { S.edit.mixType = mt ? MIX_MULT : MIX_ADD; S.dirty = true; }
        if(curveEditor("c2", S.edit.interp2, liveValue(S.edit.axis2), scale)) S.dirty = true;
    }

    // A drive input should give 0 with the controls at rest: else the droid moves with the sticks centered, and
    // keeps moving on link loss (the droid's failsafe value is the mix's rest value)
    bool movesAtRest = isDriveInputName(di.name) && mixMovesAtRest(S.edit);
    if(movesAtRest) {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::LOW);
        ImGui::TextWrapped("%+.2f at rest: moves with sticks centered and on link loss", S.edit.restValue());
        ImGui::PopStyleColor();
    }

    float out = S.edit.compute(liveValue(S.edit.axis1), 0, 1, liveValue(S.edit.axis2), 0, 1);
    ImGui::Text("Output now: %+.2f", out);
    ImGui::SameLine();
    ImGui::ProgressBar((out + 1) / 2, ImVec2(ImGui::GetFontSize() * 8, 0), "");

    ImGui::Separator();
    ImGui::BeginDisabled(st.busy || !S.dirty);
    if(ImGui::Button("Apply to droid")) {
        if(movesAtRest) ImGui::OpenPopup("Moves at rest");
        else { link.requestSetMix((uint8_t)S.selected, S.edit); S.dirty = false; }
    }
    ImGui::SameLine();
    if(ImGui::Button("Revert")) S.editValid = false;
    ImGui::EndDisabled();
    if(ImGui::BeginPopupModal("Moves at rest", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("\"%s\" gives %+.2f with the controls at rest.", di.name.c_str(), S.edit.restValue());
        ImGui::Text("The droid would move with the sticks centered, and keep moving when the link drops.");
        ImGui::Text("Usually the curve should pass through 0 in the middle (e.g. centered instead of positive).");
        ImGui::Separator();
        if(ImGui::Button("Apply anyway")) { link.requestSetMix((uint8_t)S.selected, S.edit); S.dirty = false; ImGui::CloseCurrentPopup(); }
        ImGui::SameLine();
        if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if(ImGui::Button("Reload from droid")) { link.requestInputs(); S.editValid = false; }
    touchScroll();
    ImGui::EndChild();
}

// A number parameter: a slider if it has a range, a field to type into (applied with Enter or on leaving it), and
// - / + (one step, applied at once: 0.01 for floats, the parameter's step for integers). While the slider or the
// field is in use, the value is kept here, so the droid's copy -- read back after every change -- can't overwrite it;
// once sent, the new value shows until the droid's copy changes.
static void numberParameter(Link& link, size_t g, size_t i, const RemoteParameter& p, int key, float scale) {
    const bool isFloat = p.type == Parameter::TYPE_FLOAT;
    const double cur = p.asDouble(), now = ImGui::GetTime();
    auto sent = S.numSent.find(key);
    if(sent != S.numSent.end() && (cur != sent->second.previous || now - sent->second.time > 2)) { S.numSent.erase(sent); sent = S.numSent.end(); }
    auto ed = S.numEdits.find(key);
    double v = ed != S.numEdits.end() ? ed->second : sent != S.numSent.end() ? sent->second.value : cur;
    const double step = isFloat ? 0.01 : (p.step.i > 0 ? p.step.i : 1);
    auto clamp = [&](double x) {
        if(p.hasMin) x = std::max(x, Parameter::toDouble(p.type, p.min));
        if(p.hasMax) x = std::min(x, Parameter::toDouble(p.type, p.max));
        return isFloat ? x : double(llround(x));
    };
    const float bw = ImGui::GetFrameHeight(), sp = ImGui::GetStyle().ItemInnerSpacing.x, avail = ImGui::GetContentRegionAvail().x;
    const bool range = p.hasMin && p.hasMax;
    const float fieldW = range ? std::min(120 * scale, avail * 0.4f) : avail - 2 * (bw + sp);
    bool active = false, commit = false;
    auto track = [&] { active |= ImGui::IsItemActive(); commit |= ImGui::IsItemDeactivatedAfterEdit(); };
    if(range) {
        ImGui::SetNextItemWidth(avail - fieldW - 2 * (bw + sp) - sp);
        if(isFloat) { float f = float(v); if(ImGui::SliderFloat("##s", &f, p.min.f, p.max.f, "%.4g", ImGuiSliderFlags_NoInput)) v = f; }
        else { int n = int(llround(v)); if(ImGui::SliderInt("##s", &n, p.min.i, p.max.i, "%d", ImGuiSliderFlags_NoInput)) v = n; }
        track();
        ImGui::SameLine(0, sp);
    }
    ImGui::SetNextItemWidth(fieldW);
    if(isFloat) ImGui::InputDouble("##t", &v, 0, 0, "%.6g");
    else { int n = int(llround(v)); if(ImGui::InputInt("##t", &n, 0, 0)) v = n; }
    track();
    ImGui::SameLine(0, sp);
    bool stepped = false;
    if(ImGui::Button("-", ImVec2(bw, bw))) { v -= step; stepped = true; }
    ImGui::SameLine(0, sp);
    if(ImGui::Button("+", ImVec2(bw, bw))) { v += step; stepped = true; }
    if(isFloat) v = std::round(v * 1e6) / 1e6;   // no 0.30000000004 from adding steps
    if(active) S.numEdits[key] = v;
    else {
        S.numEdits.erase(key);
        if(commit || stepped) {
            v = clamp(v);
            link.requestSetParameter(uint8_t(g), uint8_t(i), v);
            S.numSent[key] = {v, cur, now};
        }
    }
}

void parametersTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    driveInMenuToggle(prefs);
    if(!st.paired) { ImGui::TextColored(dimmed(), "Pair with a droid first (Droids)."); return; }
    if(!st.droid->paramsLoaded) {
        if(!S.requestedParams && !st.busy) { link.requestParameters(); S.requestedParams = true; }
        ImGui::Text("%s", st.busy ? st.busyText.c_str() : "Reading the droid's parameters...");
        return;
    }
    ImGui::BeginChild("params", ImVec2(0, -(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y)));
    if(st.droid->params.empty()) ImGui::TextColored(dimmed(), "This droid has no parameters.");
    for(size_t g = 0; g < st.droid->params.size(); g++) {
        const RemoteParameterGroup& grp = st.droid->params[g];
        if(!ImGui::CollapsingHeader(grp.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if(ImGui::BeginTable(grp.name.c_str(), 2, ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x * 0.36f);
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
            for(size_t i = 0; i < grp.parameters.size(); i++) {
                const RemoteParameter& p = grp.parameters[i];
                int key = int(g) << 8 | int(i);
                ImGui::PushID(key);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                ImGui::Text("%s", p.name.c_str());
                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::BeginDisabled(p.readOnly || st.busy);
                if(p.type == Parameter::TYPE_BOOL) {
                    bool v = p.value.i != 0;
                    if(ImGui::Checkbox("##v", &v)) link.requestSetParameter(g, i, v ? 1 : 0);
                } else if(p.type == Parameter::TYPE_INT || p.type == Parameter::TYPE_FLOAT) {
                    numberParameter(link, g, i, p, key, scale);
                } else if(p.type == Parameter::TYPE_STRING) {
                    // the text being typed is kept while the field is in use (the droid's copy can't overwrite it)
                    auto ed = S.textEdits.find(key);
                    char tmp[MAX_STRING_PARAM_LEN + 1];
                    snprintf(tmp, sizeof(tmp), "%s", ed != S.textEdits.end() ? ed->second.c_str() : p.stringValue.c_str());
                    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | (p.secret ? ImGuiInputTextFlags_Password : 0);
                    bool enter = ImGui::InputTextWithHint("##v", p.secret ? "(hidden -- type a new value)" : "", tmp, p.maxLength() + 1, flags);
                    if(enter || ImGui::IsItemDeactivatedAfterEdit()) link.requestSetStringParameter(g, i, tmp);
                    if(ImGui::IsItemActive() && !enter) S.textEdits[key] = tmp;
                    else S.textEdits.erase(key);
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    touchScroll();
    ImGui::EndChild();
    ImGui::BeginDisabled(st.busy);
    if(ImGui::Button("Save on droid")) link.requestSaveParameters();
    ImGui::SameLine();
    if(ImGui::Button("Refresh")) link.requestParameters();
    ImGui::EndDisabled();
}

// The droid's actions: fire, switch or hold them, pin them to the main screen, bind them to a gamepad button
void actionsTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    driveInMenuToggle(prefs);
    if(!st.paired) { ImGui::TextColored(dimmed(), "Pair with a droid first (Droids)."); return; }
    if(!st.droid->actionsLoaded) {
        ImGui::TextColored(dimmed(), "%s", st.busy ? st.busyText.c_str() : "No actions read from this droid (older firmware?).");
        if(ImGui::Button("Read actions")) link.requestActions();
        return;
    }
    DroidSetup* setup = prefs.currentSetup();
    ImGui::BeginChild("actions", ImVec2(0, -(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y)));
    if(st.droid->actions.empty()) ImGui::TextColored(dimmed(), "This droid has no actions.");
    for(size_t g = 0; g < st.droid->actions.size(); g++) {
        const RemoteActionGroup& grp = st.droid->actions[g];
        if(!ImGui::CollapsingHeader(grp.name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) continue;
        if(!ImGui::BeginTable(grp.name.c_str(), 4, ImGuiTableFlags_SizingStretchProp)) continue;
        ImGui::TableSetupColumn("name", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("do", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("pin", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("paddle", ImGuiTableColumnFlags_WidthFixed);
        for(size_t i = 0; i < grp.actions.size(); i++) {
            const RemoteAction& a = grp.actions[i];
            ImGui::PushID(int(g) << 8 | int(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::Text("%s", a.name.c_str());
            ImGui::TableNextColumn();
            if(a.type == ACTION_TRIGGER) {
                if(ImGui::Button("Fire", ImVec2(-FLT_MIN, 0))) link.requestAction(g, i, ACTION_ON);
            } else if(a.type == ACTION_TOGGLE) {
                if(ImGui::Button(a.state ? "On -- switch off" : "Off -- switch on", ImVec2(-FLT_MIN, 0))) link.requestAction(g, i, ACTION_FLIP);
            } else {
                ImGui::Button("Hold", ImVec2(-FLT_MIN, 0));
                if(ImGui::IsItemActive()) link.holdAction(g, i);
            }
            ImGui::TableNextColumn();
            std::string key = grp.name + "/" + a.name;
            bool pinned = setup != nullptr && std::find(setup->pinnedActions.begin(), setup->pinnedActions.end(), key) != setup->pinnedActions.end();
            ImGui::BeginDisabled(setup == nullptr);
            if(ImGui::Checkbox("Pin", &pinned) && setup != nullptr) {
                if(pinned) setup->pinnedActions.push_back(key);
                else setup->pinnedActions.erase(std::remove(setup->pinnedActions.begin(), setup->pinnedActions.end(), key), setup->pinnedActions.end());
                if(!prefs.setupsDir.empty()) Setups::save(prefs.setupsDir, *setup);
            }
            // A back button (Steam Deck: L4, L5, R4, R5) for this action; one action per button
            ImGui::TableNextColumn();
            static const char* paddleNames[5] = {"No paddle", "L4", "L5", "R4", "R5"};
            int cur = 0;
            if(setup != nullptr) for(int k = 0; k < 4; k++) if(setup->paddleAction[k] == key) cur = k + 1;
            ImGui::SetNextItemWidth(ImGui::CalcTextSize("No paddle").x + ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2);
            if(ImGui::BeginCombo("##paddle", paddleNames[cur])) {
                for(int k = 0; k < 5 && setup != nullptr; k++) {
                    if(ImGui::Selectable(paddleNames[k], k == cur) && k != cur) {
                        for(auto& pa: setup->paddleAction) if(pa == key) pa.clear();
                        if(k > 0) setup->paddleAction[k - 1] = key;
                        if(!prefs.setupsDir.empty()) Setups::save(prefs.setupsDir, *setup);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::EndDisabled();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    touchScroll();
    ImGui::EndChild();
    if(ImGui::Button("Refresh")) link.requestActions();
    ImGui::SameLine();
    sideHint("(pinned ones show on the main screen)");
}

// A list of skins to choose from: `first` (empty value: the next layer) and every skin found, each with its colours
bool skinCombo(const char* id, const std::string& first, std::string& value, const std::vector<skin::Entry>& skins) {
    std::string shown = first;
    if(!value.empty()) {
        shown = value + " (not found)";
        for(auto& e: skins) if(e.folder == value) shown = e.name;
    }
    bool changed = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16);
    if(ImGui::BeginCombo(id, shown.c_str())) {
        if(ImGui::Selectable(first.c_str(), value.empty())) { value.clear(); changed = true; }
        for(auto& e: skins) {
            std::string label = e.name + (e.bundled ? "" : "  (yours)") + "##" + e.folder;
            if(ImGui::Selectable(label.c_str(), value == e.folder)) { value = e.folder; changed = true; }
            // its colours at the end of the line: background, panel, text, accent
            ImVec2 mn = ImGui::GetItemRectMin(), mx = ImGui::GetItemRectMax();
            const float h = mx.y - mn.y, sw = h * 0.6f;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for(int k = 0; k < 4; k++) {
                ImVec2 a(mx.x - (4 - k) * (sw + 3) - 4, mn.y + (h - sw) / 2);
                dl->AddRectFilled(a, ImVec2(a.x + sw, a.y + sw), e.swatch[k], 3);
                dl->AddRect(a, ImVec2(a.x + sw, a.y + sw), ui::WIN_CONTOUR, 3);
            }
        }
        ImGui::EndCombo();
    }
    return changed;
}

// The skin: the droid setup's, your default skin, Deck's own (Skin.h)
void skinSection(AppPrefs& prefs) {
    ImGui::SeparatorText("Skin");
    static std::vector<skin::Entry> skins;
    static unsigned long lastScan = 0;
    if(lastScan == 0 || millis() - lastScan > 3000) { lastScan = millis(); skins = skin::list(); }
    std::string defaultName = "Default";
    for(auto& e: skins) if(e.folder == prefs.skin) defaultName = e.name;
    if(!prefs.skinOverride.empty()) ImGui::TextColored(highlight(), "--skin %s: used for every droid until Deck is started again.", prefs.skinOverride.c_str());
    DroidSetup* cur = prefs.currentSetup();
    if(cur != nullptr) {
        std::string title = "Skin for " + cur->name;
        if(skinCombo(("##setupSkin"), "Your default skin (" + defaultName + ")", cur->skin, skins) && !prefs.setupsDir.empty() && !(prefs.drafting && cur == &prefs.draft))
            Setups::save(prefs.setupsDir, *cur);
        ImGui::SameLine();
        ImGui::Text("%s", title.c_str());
    }
    if(skinCombo("##defaultSkin", "Deck's own (Default)", prefs.skin, skins)) prefs.changed = true;
    ImGui::SameLine();
    ImGui::Text("Your default skin");
    sideHint("(droids without their own)");
    ImGui::TextColored(dimmed(), "In use:");
    ImGui::SameLine();
    ImGui::Text("%s", prefs.skinName.c_str());
    if(cur != nullptr && !cur->skin.empty() && !skin::exists(cur->skin)) {
        ImGui::SameLine();
        ImGui::TextColored(ui::vec(ui::LOW), "(%s isn't in the skins folders)", cur->skin.c_str());
    }
    if(!prefs.skin.empty() && !skin::exists(prefs.skin)) {
        ImGui::SameLine();
        ImGui::TextColored(ui::vec(ui::LOW), "(your default skin %s isn't in the skins folders)", prefs.skin.c_str());
    }
    for(auto& w: prefs.skinWarnings) ImGui::TextColored(ui::vec(ui::LOW), "%s", w.c_str());
    if(ImGui::Button("Reload")) { prefs.reloadSkins = true; lastScan = 0; }
    ImGui::SameLine();
    if(ImGui::Button("Open the skins folder")) {
        std::error_code ec;
        std::filesystem::create_directories(skin::userDir(), ec);
        SDL_OpenURL(("file://" + skin::userDir()).c_str());
    }
    ImGui::SameLine();
    pathText(skin::userDir());
    ImGui::TextColored(dimmed(), "Your own skins: drop into the skins folder, see");
    ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
    ImGui::TextLinkOpenURL("doc/skins.md", "https://github.com/bjoerngiesler/BBRemotes/blob/main/apps/MonacoDeck/doc/skins.md");
}

void displayTab(const LinkStatus& st, AppPrefs& prefs, float scale) {
    if(ImGui::Checkbox("Full screen", &prefs.fullscreen)) prefs.changed = true;
    sideHint("(also F11 or Alt+Enter)");
    {
        static const char* layouts[3] = {"By the input", "Gamepad", "Mouse or touch"};
        ImGui::SetNextItemWidth(ImGui::CalcTextSize("Mouse or touch").x + ImGui::GetFrameHeight() * 2);
        if(ImGui::Combo("Main screen", &prefs.layout, layouts, 3)) prefs.changed = true;
        sideHint("(Gamepad: large action buttons)");
    }
    skinSection(prefs);

    // the droid's model first: "Choose model..." in the Telemetry tab leads here
    {   // the choice belongs to the droid in use (its setup)
        const DroidSetup* cur = prefs.currentSetup();
        std::string title = cur != nullptr ? "Droid model for " + cur->name : "Droid model (no droid set up)";
        ImGui::SeparatorText(title.c_str());
        ImGui::TextColored(dimmed(), cur != nullptr ? "(kept with this droid's setup)" : "(used until a droid is set up)");
    }
    // The models folder, rescanned every few seconds (files may be copied in while the app runs)
    static std::vector<std::string> files;
    static std::vector<std::pair<std::string, std::string>> models;   // URDF models: name, model.urdf
    static unsigned long lastScan = 0;
    if(lastScan == 0 || millis() - lastScan > 3000) {
        lastScan = millis();
        models = listDroidModels(prefs.modelsDir);
        files.clear();
        std::error_code ec;
        for(auto& e: std::filesystem::directory_iterator(prefs.modelsDir, ec)) {
            std::string ext = e.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
            if(ext == ".obj" || ext == ".stl") files.push_back(e.path().string());
        }
        std::sort(files.begin(), files.end());
    }
    ImGui::TextColored(dimmed(), "Shown now:");
    ImGui::SameLine();
    pathText(prefs.modelInUse.empty() ? prefs.status : prefs.modelInUse, ImGui::GetStyleColorVec4(ImGuiCol_Text));
    ImGui::Spacing();

    ImGui::BeginChild("models", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, ImGui::GetFontSize() * 10), ImGuiChildFlags_Borders);
    // automatic (the model the droid names), every URDF model found, then the single files
    std::string droidModel = st.droid->modelKnown && !st.droid->modelName.empty() ? st.droid->modelName : genericDroidModel(st.droid->droidType);
    std::string autoLabel = "Automatic: the droid's model (" + droidModel + ")";
    if(ImGui::Selectable(autoLabel.c_str(), prefs.path.empty())) { prefs.path.clear(); prefs.changed = true; }
    for(auto& m: models) {
        bool own = !prefs.modelsDir.empty() && m.second.compare(0, prefs.modelsDir.size(), prefs.modelsDir) == 0;
        std::string label = m.first + (own ? "  (your models folder)" : "  (comes with the app)");
        // kept by name: found again after the app moves or is updated (and a builder's own model of that name wins)
        bool selected = prefs.path == m.first || sameModelFile(prefs.path, m.second);
        if(ImGui::Selectable(label.c_str(), selected)) { prefs.path = m.first; prefs.changed = true; }
    }
    for(const std::string& f: files) {
        std::string name = std::filesystem::path(f).filename().string();
        if(ImGui::Selectable(name.c_str(), prefs.path == f)) { prefs.path = f; prefs.changed = true; }
    }
    bool listed = prefs.path.empty() || std::find(files.begin(), files.end(), prefs.path) != files.end() ||
                  std::any_of(models.begin(), models.end(), [&](auto& m) { return m.first == prefs.path || sameModelFile(prefs.path, m.second); });
    if(!listed) ImGui::Selectable((isModelName(prefs.path) ? prefs.path + " (not found)" : std::filesystem::path(prefs.path).filename().string() + " (elsewhere)").c_str(), true);
    if(files.empty()) ImGui::TextColored(dimmed(), "No OBJ or STL files yet");
    touchScroll();
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginGroup();
    const float wrapW = ImGui::GetContentRegionAvail().x;
    if(ImGui::Button("Choose a file...")) prefs.openDialog = true;
    if(ImGui::Button("Open the models folder")) SDL_OpenURL(("file://" + prefs.modelsDir).c_str());
    pathText(prefs.modelsDir);
    ImGui::Spacing();
    ImGui::BeginDisabled(prefs.path.empty() || isModelName(prefs.path) || (prefs.path.size() > 5 && prefs.path.compare(prefs.path.size() - 5, 5, ".urdf") == 0));
    ImGui::Text("Orientation");
    int up = prefs.zUp ? 1 : 0;
    if(ImGui::RadioButton("Y up", &up, 0)) { prefs.zUp = false; prefs.changed = true; }
    ImGui::SameLine();
    if(ImGui::RadioButton("Z up", &up, 1)) { prefs.zUp = true; prefs.changed = true; }
    if(ImGui::Button("Turn 90 degrees")) { prefs.turns = (prefs.turns + 1) % 4; prefs.changed = true; }
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(dimmed(), "Keep <40,000 triangles to avoid performance problems");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    {   // A camera on the droid: kept with the droid's setup, like its model
        DroidSetup* cur = prefs.currentSetup();
        std::string title = cur != nullptr ? "Camera on " + cur->name : "Camera on the droid (no droid set up)";
        ImGui::SeparatorText(title.c_str());
        ImGui::BeginDisabled(cur == nullptr);
        static DroidSetup dummy;
        DroidSetup& s = cur != nullptr ? *cur : dummy;
        bool changed = ImGui::Checkbox("Show the droid's camera", &s.camera);
        sideHint("(tap it to swap with the 3D view)");
        // The URL is typed into a copy and taken over with "Connect" or Enter: the feed restarts for every URL it gets,
        // and a half-typed one would make it try to reach a camera after every letter.
        static std::string editUrl, editSetupId, editBase;
        if(editSetupId != s.id || editBase != s.cameraUrl) { editUrl = s.cameraUrl; editSetupId = s.id; editBase = s.cameraUrl; }
        char buf[256];
        snprintf(buf, sizeof buf, "%s", editUrl.c_str());
        const char* connectLabel = "Connect";
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.6f);
        bool enter = ImGui::InputTextWithHint("##cameraUrl", "http://192.168.4.1:81/stream", buf, sizeof buf, ImGuiInputTextFlags_EnterReturnsTrue);
        editUrl = buf;
        const bool edited = editUrl != s.cameraUrl;
        ImGui::SameLine();
        ImGui::BeginDisabled(!edited);
        if(ImGui::Button(connectLabel) || (enter && edited)) { s.cameraUrl = editBase = editUrl; changed = true; }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Text("Camera URL");
        if(edited) {
            ImGui::TextColored(dimmed(), "Not in use until Connect or Enter");
            ImGui::SameLine();
            if(ImGui::SmallButton("Undo")) editUrl = s.cameraUrl;
        }
        if(changed && cur != nullptr && !prefs.setupsDir.empty()) Setups::save(prefs.setupsDir, s);
        ImGui::TextColored(dimmed(), "JPEG or MJPEG stream, format: http://user:password@...");
        if(s.camera && !prefs.cameraStatus.empty()) { ImGui::TextColored(dimmed(), "Camera:"); ImGui::SameLine(); ImGui::Text("%s", prefs.cameraStatus.c_str()); }
        ImGui::EndDisabled();
    }

    ImGui::SeparatorText("Labels on the main screen");
    ImGui::TextColored(dimmed(), "(empty: the control's name)");
    const float fieldW = (ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Right stick").x - 4 * ImGui::GetStyle().CellPadding.x * 2) / 3 - 2;
    auto field = [&prefs, fieldW](const char* id, const char* hint, std::string& value) {
        char buf[48];
        snprintf(buf, sizeof(buf), "%s", value.c_str());
        ImGui::SetNextItemWidth(fieldW);
        if(ImGui::InputTextWithHint(id, hint, buf, sizeof(buf))) value = buf;
        if(ImGui::IsItemDeactivatedAfterEdit()) prefs.changed = true;
    };
    static const char* sides[2] = {"Left stick", "Right stick"};
    static const char* buttons[8] = {"D-pad down", "D-pad right", "D-pad left", "D-pad up", "A", "B", "X", "Y"};
    if(ImGui::BeginTable("labels", 4, ImGuiTableFlags_SizingFixedFit)) {
        for(int side = 0; side < 2; side++) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::Text("%s", sides[side]);
            ImGui::PushID(side);
            ImGui::TableNextColumn(); field("##title", "title", prefs.stickTitle[side]);
            ImGui::TableNextColumn(); field("##y", "up/down", prefs.stickY[side]);
            ImGui::TableNextColumn(); field("##x", "left/right", prefs.stickX[side]);
            ImGui::PopID();
        }
        for(int row = 0; row < 2; row++) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::Text("%s", row == 0 ? "D-pad" : "A B X Y");
            for(int i = 0; i < 4; i++) {
                if(i == 3) { ImGui::TableNextRow(); ImGui::TableNextColumn(); }
                ImGui::TableNextColumn();
                ImGui::PushID(row * 4 + i);
                field("##b", buttons[row * 4 + i], prefs.buttonLabel[row * 4 + i]);
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // Plugins (doc/plugins.md): what was found at start, loaded or refused
    ImGui::SeparatorText("Plugins");
    const auto& found = plugins::list();
    if(found.empty()) ImGui::TextColored(dimmed(), "None found");
    for(auto& p: found) {
        ImGui::PushID(p.file.c_str());
        ImGui::Text("%s", p.name.empty() ? p.id.c_str() : p.name.c_str());
        ImGui::SameLine();
        if(p.loaded) ImGui::TextColored(dimmed(), "loaded");
        else ImGui::TextColored(ui::vec(ui::LOW), "refused");
        if(!p.transports.empty()) {
            std::string ts;
            for(auto& t: p.transports) ts += (ts.empty() ? "" : ", ") + t;
            sideHint(("(" + ts + ")").c_str());
        }
        if(!p.loaded) {
            ImGui::PushStyleColor(ImGuiCol_Text, ui::vec(ui::LOW));
            ImGui::TextWrapped("%s", p.error.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopID();
    }
    if(!plugins::userFolder().empty()) {
        if(ImGui::Button("Open the plugins folder")) {
            std::error_code ec;
            std::filesystem::create_directories(plugins::userFolder(), ec);
            SDL_OpenURL(("file://" + plugins::userFolder()).c_str());
        }
        ImGui::SameLine();
        pathText(plugins::userFolder());
    }
    ImGui::TextColored(dimmed(), "Native code, read at start: only install plugins you trust");
}

} // namespace

void SettingsUI::selectTab(const std::string& name) { pendingTab = name == "model" ? "display" : name == "connection" ? "droids" : name; }

void SettingsUI::draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale,
                      AppPrefs& prefs) {
    // A different droid (or none): forget what we loaded for the previous one.
    if(st.pairedName != S.seenPaired) {
        S = State();
        S.seenPaired = st.pairedName;
    }
    if(st.droid->configVersion != S.seenVersion) { S.seenVersion = st.droid->configVersion; S.editValid = false; }
    logLink(st, prefs);
    const bool console = sConsoleShown;   // the Droids tab showed its console last frame: no status pill
    sConsoleShown = false;
    const bool pill = !console && (!st.message.empty() || st.busy);

    // Full screen (the drive screen's 1280 x 720 area, a small margin), text at 32 units of it: big enough for a
    // handheld's 7" screen and fingers. Padding, scroll bars, slider grabs and the close button grow with it.
    // `u` below: pixels per unit of a 16-unit font, so sizes in the tabs are written as for a 16 px font.
    ImGuiIO& io = ImGui::GetIO();
    const float u = 2 * scale;
    ImVec2 area(1280 * scale, 720 * scale), origin((io.DisplaySize.x - area.x) / 2, (io.DisplaySize.y - area.y) / 2);
    // A full screen of tabs, no title bar: "Done" at the end of the tab row (or View/Back) goes back to driving
    ImGui::SetNextWindowPos(origin, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(area.x, area.y - (pill ? 64 * scale : 0)), ImGuiCond_Always);
    ImGui::PushFont(font, 16 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * u, 10 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * u, 6 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 7 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(6 * u, 4 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 20 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabMinSize, 22 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_GrabRounding, 6 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_TabRounding, 6 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 12 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4 * u, 3 * u));
    const int styleVars = 13;
    scale = u;
    // The window itself doesn't scroll: the tab bar stays put and each tab scrolls in its own area under it
    ImGui::Begin("Settings", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    auto tab = [](const char* label, const char* id, auto&& body) {
        if(!ImGui::BeginTabItem(label, nullptr, tabFlags(id))) return;
        ImGui::BeginChild("##tabBody", ImVec2(0, 0));
        body();
        touchScroll();
        ImGui::EndChild();
        ImGui::EndTabItem();
    };
    if(ImGui::BeginTabBar("tabs")) {
        tab("Droids", "droids", [&] { droidsTab(link, st, scale, prefs); });
        tab("Mappings", "mappings", [&] { mappingsTab(link, st, live, scale, prefs); });
        tab("Parameters", "parameters", [&] { parametersTab(link, st, scale, prefs); });
        tab("Actions", "actions", [&] { actionsTab(link, st, scale, prefs); });
        tab("Telemetry", "telemetry", [&] { telemetryTab(link, st, scale, prefs); });
        tab("Display", "display", [&] { displayTab(st, prefs, scale); });
        tab("Global", "global", [&] {   // for all droids
            ImGui::SeparatorText("Gamepad");
            driveInMenuToggle(prefs);
            defaultPassword(link, prefs);
        });
        if(ImGui::TabItemButton("Done", ImGuiTabItemFlags_Trailing)) *open = false;
        ImGui::EndTabBar();
    }
    ImGui::End();
    // status line under the window
    if(pill) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, origin.y + area.y - 6 * u), ImGuiCond_Always, ImVec2(0.5f, 1));
        ImGui::PushFont(font, 12 * u);
        ImGui::Begin("##settingsStatus", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextColored(st.busy ? dimmed() : (st.message.find("not") != std::string::npos || st.message.find("fail") != std::string::npos ||
                                              st.message.find("reject") != std::string::npos || st.message.find("Could") != std::string::npos ? critical() : dimmed()),
                           "%s", st.busy ? st.busyText.c_str() : st.message.c_str());
        ImGui::End();
        ImGui::PopFont();
    }
    ImGui::PopStyleVar(styleVars);
    ImGui::PopFont();
}
