#include "SettingsUI.h"
#include "DroidView.h"
#include "ModelFiles.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <map>
#include <string>

using namespace bb::rmt;

namespace {

const ImVec4 MUTED(0.58f, 0.63f, 0.71f, 1);
const ImVec4 ACCENT(1.0f, 0.54f, 0.24f, 1);
const ImVec4 WARN(0.89f, 0.41f, 0.35f, 1);
const ImU32 ACCENT_U = IM_COL32(255, 138, 61, 255);
const ImU32 BLUE_U = IM_COL32(111, 182, 255, 255);

// Axis numbers on the wire: 0..18 from the primary (left) remote, +SECONDARY_ADD from the secondary (right) one.
std::string axisLabel(int axis) {
    if(axis == AXIS_INVALID || axis < 0) return "None";
    if(axis < SECONDARY_ADD) return std::string("L ") + Link::axisName(axis);
    if(axis < 2 * SECONDARY_ADD) return std::string("R ") + Link::axisName(axis - SECONDARY_ADD);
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
            ImGui::SeparatorText(remote == 0 ? "Left (primary) remote" : "Right (secondary) remote");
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
        if(active) ImGui::PushStyleColor(ImGuiCol_Button, ACCENT);
        if(ImGui::Button(PRESETS[i].name)) { ip = PRESETS[i].ip; changed = true; }
        if(active) ImGui::PopStyleColor();
    }
    // plot: what the five point sliders leave of the width
    const float F = ImGui::GetFontSize(), sw = F * 1.9f, sp = ImGui::GetStyle().ItemSpacing.x;
    float slidersW = 5 * std::max(sw, ImGui::CalcTextSize("100%").x) + 5 * sp;
    ImVec2 size(std::max(F * 6, std::min(F * 14, ImGui::GetContentRegionAvail().x - slidersW)), F * 5);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + size.x, p0.y + size.y), IM_COL32(14, 18, 24, 255), 8 * scale);
    for(int k = 1; k < 4; k++) dl->AddLine(ImVec2(p0.x + size.x * k / 4, p0.y), ImVec2(p0.x + size.x * k / 4, p0.y + size.y), IM_COL32(38, 48, 64, 255));
    dl->AddLine(ImVec2(p0.x, p0.y + size.y / 2), ImVec2(p0.x + size.x, p0.y + size.y / 2), IM_COL32(60, 72, 90, 255));
    auto pt = [&](float x, float y) { return ImVec2(p0.x + x * size.x, p0.y + (1 - (y + 1) / 2) * size.y); };
    int8_t pts[5] = {ip.i0, ip.i25, ip.i50, ip.i75, ip.i100};
    for(int k = 0; k < 4; k++) dl->AddLine(pt(k / 4.0f, pts[k] / 100.0f), pt((k + 1) / 4.0f, pts[k + 1] / 100.0f), ACCENT_U, 2.5f * scale);
    for(int k = 0; k < 5; k++) dl->AddCircleFilled(pt(k / 4.0f, pts[k] / 100.0f), 4.5f * scale, ACCENT_U);
    float y = evalCurve(ip, liveX);
    dl->AddLine(pt(liveX, -1), pt(liveX, 1), IM_COL32(111, 182, 255, 120), 1.5f * scale);
    dl->AddCircleFilled(pt(liveX, y), 6 * scale, BLUE_U);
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
        ImGui::TextColored(MUTED, "%s", labels[k]);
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

// ---- state kept between frames ----
struct State {
    unsigned seenVersion = ~0u;
    std::string seenPaired;
    bool requestedInputs = false, requestedParams = false;
    int selected = 0;
    AxisMix edit;
    bool editValid = false, dirty = false;
    std::map<int, std::string> textEdits; // parameter (group << 8 | index) -> text being edited
};
State S;
std::string pendingTab;

ImGuiTabItemFlags tabFlags(const char* name) {
    if(pendingTab != name) return 0;
    pendingTab.clear();
    return ImGuiTabItemFlags_SetSelected;
}

// How to reach droids: over the network (UDP), through a SatBridge -- a small ESP32 board on USB that brings
// ESP-NOW (or XBee) to the handheld, with the range of the Monaco remotes -- or over Bluetooth LE.
void transportChoice(const LinkStatus& st, AppPrefs& prefs, float scale) {
    static std::vector<std::string> ports;
    static bool scanned = false;
    if(!scanned) { ports = Link::serialPorts(); scanned = true; }

    // Changes only while disconnected: they are saved right away and take effect with Connect. While connected, the
    // choice is locked, so a half-typed channel or a newly picked port doesn't restart the link (and the bridge).
    bool locked = prefs.connected;
    static int uiTransport = -1;     // what the radio buttons show; a SatBridge is applied once a device is known
    if(uiTransport < 0 || locked) uiTransport = prefs.transport;
    std::string device = prefs.satDevice;
    ImGui::BeginDisabled(locked);
    if(ImGui::RadioButton("Network (Wi-Fi)", uiTransport == AppPrefs::NETWORK)) uiTransport = AppPrefs::NETWORK;
    ImGui::SameLine();
    bool bt = uiTransport == AppPrefs::BLUETOOTH || uiTransport == AppPrefs::DROIDDEPOT || uiTransport == AppPrefs::SPHERO;
    if(ImGui::RadioButton("Bluetooth", bt)) { if(!bt) uiTransport = AppPrefs::BLUETOOTH; }
    ImGui::SameLine();
    if(ImGui::RadioButton("SatBridge (USB radio)", uiTransport == AppPrefs::SATBRIDGE)) { uiTransport = AppPrefs::SATBRIDGE; ports = Link::serialPorts(); }
    bool useSat = uiTransport == AppPrefs::SATBRIDGE;
    if(uiTransport == AppPrefs::BLUETOOTH || uiTransport == AppPrefs::DROIDDEPOT || uiTransport == AppPrefs::SPHERO) {
        // which kind of droid: Monaco, or a commercial one (its own protocol, mappings fixed here, no parameters)
        static const int kinds[] = {AppPrefs::BLUETOOTH, AppPrefs::DROIDDEPOT, AppPrefs::SPHERO};
        static const char* kindNames[] = {"Monaco droid", "Droid Depot droid", "Sphero R2-D2"};
        int sel = 0;
        for(int i = 0; i < 3; i++) if(uiTransport == kinds[i]) sel = i;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if(ImGui::Combo("Droid", &sel, kindNames, 3)) uiTransport = kinds[sel];
        if(sel != 0) ImGui::TextColored(MUTED, "Left stick drives, right stick turns the dome, A/B/X/Y: sounds. Linux only so far.");
    }
    if(useSat) {
        if(device.empty() && !ports.empty()) device = ports[0];
        auto label = [](const std::string& p) { size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); };
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 110 * scale);
        if(ImGui::BeginCombo("##port", device.empty() ? "No USB serial device found" : label(device).c_str())) {
            for(auto& p: ports) if(ImGui::Selectable(label(p).c_str(), p == device)) device = p;
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if(ImGui::Button("Refresh")) ports = Link::serialPorts();
        // What the bridge is: a SatBridge board (radio as flashed), or a Monaco remote that we switch into bridge
        // mode with the radio and channel to use
        static const char* radios[] = {"", "espnow", "xbee", "ble", "udp"};
        static const char* radioNames[] = {"SatBridge board", "Monaco remote, ESP-NOW", "Monaco remote, XBee",
                                           "Monaco remote, Bluetooth LE", "Monaco remote, UDP"};
        int sel = 0;
        for(int i = 0; i < 5; i++) if(prefs.satRadio == radios[i]) sel = i;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
        if(ImGui::Combo("Bridge", &sel, radioNames, 5)) {
            prefs.satRadio = radios[sel];
            prefs.changed = true;
        }
        if(sel != 0) {
            ImGui::SameLine();
            int ch = prefs.satChannel;
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6.5f);
            ImGui::InputInt("Channel", &ch);
            if(ch < 0) ch = 0;
            if(ch != prefs.satChannel) prefs.satChannel = ch;
            if(ImGui::IsItemDeactivatedAfterEdit()) prefs.changed = true;
            ImGui::TextColored(MUTED, "0: the radio's default channel");
        }
    }
    if((uiTransport != prefs.transport || (useSat && device != prefs.satDevice)) && (!useSat || !device.empty())) {
        prefs.transport = uiTransport;
        prefs.satDevice = device;
        prefs.changed = true;
    }
    ImGui::EndDisabled();

    bool canConnect = uiTransport == prefs.transport && (!useSat || !prefs.satDevice.empty());
    ImGui::BeginDisabled(!locked && !canConnect);
    if(ImGui::Button(locked ? "Disconnect" : "Connect")) {
        prefs.connected = !locked;
        prefs.linkChanged = prefs.changed = true;
    }
    ImGui::EndDisabled();
    if(!locked) { ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::TextColored(MUTED, "Change the settings above, then connect."); }
}

// The droid's model, its base telemetry, and the extended telemetry stream with all channels
// Drive while tuning: the live input keeps going to the droid while this window is open
void driveInMenuToggle(AppPrefs& prefs) {
    if(ImGui::Checkbox("Keep driving while this window is open", &prefs.driveInMenu)) prefs.changed = true;
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("On: the droid keeps getting the gamepad's input, and the window works by touch or mouse.\nOff: the gamepad navigates the window, and the droid gets neutral values.");
}

void telemetryTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    driveInMenuToggle(prefs);
    if(!st.paired) { ImGui::TextColored(MUTED, "Pair with a droid first (Connection)."); return; }
    if(ImGui::BeginTable("model", 2, ImGuiTableFlags_SizingFixedFit)) {
        auto row = [](const char* k, const std::string& v) {
            ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextColored(MUTED, "%s", k);
            ImGui::TableNextColumn(); ImGui::TextUnformatted(v.c_str());
        };
        row("Droid type", bb::rmt::droidTypeName(st.droidType));
        row("Model", !st.modelKnown ? "(not told)" : st.modelName.empty() ? "(none)" : st.modelName);
        std::filesystem::path shown(prefs.modelInUse);
        row("Shown", prefs.modelInUse.empty() ? "-" : shown.has_parent_path() ? (shown.parent_path().filename() / shown.filename()).string() : prefs.modelInUse);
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
    ImGui::Separator();

    ImGui::Text("Extended telemetry");
    static const int rates[] = {0, 10, 25, 50, 100};
    for(int i = 0; i < 5; i++) {
        if(i) ImGui::SameLine();
        char lab[16];
        snprintf(lab, sizeof lab, rates[i] ? "%d Hz" : "Off", rates[i]);
        if(ImGui::RadioButton(lab, prefs.telemetryRate == rates[i])) { prefs.telemetryRate = rates[i]; prefs.changed = true; link.setTelemetryRate(rates[i]); }
    }
    if(prefs.telemetryRate > 0 && prefs.transport == AppPrefs::SATBRIDGE && prefs.satRadio == "xbee")
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1));
        ImGui::TextWrapped("%s", "Over XBee the stream competes with the control packets: expect a low frame rate, maybe stuttering control.");
        ImGui::PopStyleColor();
    }
    if(!st.channelsLoaded) { ImGui::TextColored(MUTED, "The droid offers no telemetry channels."); return; }
    if(st.channels.empty()) { ImGui::TextColored(MUTED, "The droid has no telemetry channels."); return; }
    if(prefs.telemetryRate > 0) {
        if(!st.streamRunning) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1), "The droid didn't accept the stream request");
        else {
            // on the air: 18 byte packets plus per-packet overhead of the transport -- shown as payload only
            ImGui::PushStyleColor(ImGuiCol_Text, MUTED);
            ImGui::TextWrapped("%zu channels in %d packets per frame: %.1f frames/s, %.0f %% complete, %.0f packets/s (%.1f kB/s payload), last frame %lu ms ago",
                               st.channels.size(), st.streamParts, st.framesPerSec, st.completePercent, st.packetsPerSec,
                               st.packetsPerSec * 18 / 1000.0f, st.frameAgeMs);
            ImGui::PopStyleColor();
        }
    }
    ImGui::BeginChild("channels", ImVec2(0, std::max(ImGui::GetContentRegionAvail().y, ImGui::GetFontSize() * 12)), ImGuiChildFlags_Borders);
    if(ImGui::BeginTable("ch", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
        std::string group;
        for(size_t i = 0; i < st.channels.size(); i++) {
            const auto& c = st.channels[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if(c.group != group) { group = c.group; ImGui::Text("%s.%s", c.group.c_str(), c.name.c_str()); }
            else ImGui::Text("  .%s", c.name.c_str());
            ImGui::TableNextColumn();
            float v = i < st.channelValues.size() ? st.channelValues[i] : 0;
            int dec = c.scale >= 1 ? 0 : c.scale >= 0.1f ? 1 : c.scale >= 0.01f ? 2 : 3;
            ImGui::Text("%.*f", dec, v);
            ImGui::TableNextColumn();
            ImGui::TextColored(MUTED, "%s", bb::rmt::telemetryUnitName(c.unit));
        }
        ImGui::EndTable();
    }
    touchScroll();
    ImGui::EndChild();
}

void connectionTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    transportChoice(st, prefs, scale);
    ImGui::TextColored(MUTED, "%s", st.transport.c_str());
    if(!st.error.empty()) ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.4f, 1), "%s", st.error.c_str());
    if(!prefs.connected) return;     // pairing and search need the link
    ImGui::Separator();
    if(st.paired) {
        ImGui::AlignTextToFramePadding();
        ImGui::Text("Paired with %s", st.pairedName.c_str());
        ImGui::SameLine();
        if(ImGui::Button("Unpair")) link.requestUnpairAll();
    } else {
        ImGui::TextColored(MUTED, "Not paired with a droid yet.");
    }
    ImGui::Separator();
    if(st.busy) { ImGui::Text("%s", st.busyText.c_str()); return; }
    if(ImGui::Button("Search for droids")) link.requestDiscovery();
    for(size_t i = 0; i < st.discovered.size(); i++) {
        ImGui::PushID((int)i);
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%s", st.discovered[i].name.c_str());
        ImGui::SameLine(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Pair").x - 2 * ImGui::GetStyle().FramePadding.x);
        if(ImGui::Button("Pair")) link.requestPairing(st.discovered[i]);
        ImGui::PopID();
    }
}

void mappingsTab(Link& link, const LinkStatus& st, const ControlInput& live, float scale) {
    if(!st.paired) { ImGui::TextColored(MUTED, "Pair with a droid first (Connection)."); return; }
    if(!st.inputsLoaded) {
        if(!S.requestedInputs && !st.busy) { link.requestInputs(); S.requestedInputs = true; }
        ImGui::Text("%s", st.busy ? st.busyText.c_str() : "Reading the droid's inputs...");
        return;
    }
    if(st.inputs.empty()) { ImGui::TextColored(MUTED, "This droid has no inputs."); return; }
    if(S.selected >= (int)st.inputs.size()) S.selected = 0;
    if(!S.editValid) {
        const DroidInput& di = st.inputs[S.selected];
        S.edit = di.hasMix ? di.mix : AxisMix(0, INTERP_LIN_CENTERED);
        S.editValid = true; S.dirty = false;
    }

    // left: inputs
    ImGui::BeginChild("inputs", ImVec2(ImGui::GetContentRegionAvail().x * 0.3f, 0), ImGuiChildFlags_Borders);
    for(size_t i = 0; i < st.inputs.size(); i++) {
        ImGui::PushID((int)i);
        std::string label = st.inputs[i].name + "##sel";
        if(ImGui::Selectable(label.c_str(), S.selected == (int)i, 0, ImVec2(0, ImGui::GetFontSize() * 2.1f))) {
            S.selected = (int)i; S.editValid = false;
        }
        ImVec2 r = ImGui::GetItemRectMin();
        ImGui::GetWindowDrawList()->AddText(nullptr, ImGui::GetFontSize() * 0.8f, ImVec2(r.x + 4 * scale, r.y + ImGui::GetFontSize() * 1.15f), ImGui::GetColorU32(MUTED), mixSummary(st.inputs[i]).c_str());
        ImGui::PopID();
    }
    touchScroll();
    ImGui::EndChild();
    ImGui::SameLine();

    // right: editor
    ImGui::BeginChild("editor", ImVec2(0, 0));
    const DroidInput& di = st.inputs[S.selected];
    ImGui::PushFont(nullptr, ImGui::GetFontSize() * 1.3f);
    ImGui::Text("%s", di.name.c_str());
    ImGui::PopFont();
    ImGui::TextColored(MUTED, "%s", di.hasMix ? ("On the droid: " + mixSummary(di)).c_str() : "Not mapped on the droid");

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

    float out = S.edit.compute(liveValue(S.edit.axis1), 0, 1, liveValue(S.edit.axis2), 0, 1);
    ImGui::Text("Output now: %+.2f", out);
    ImGui::SameLine();
    ImGui::ProgressBar((out + 1) / 2, ImVec2(ImGui::GetFontSize() * 8, 0), "");
    ImGui::PushStyleColor(ImGuiCol_Text, MUTED);
    ImGui::TextWrapped("Move the controls to see the output.");
    ImGui::PopStyleColor();

    ImGui::Separator();
    ImGui::BeginDisabled(st.busy || !S.dirty);
    if(ImGui::Button("Apply to droid")) { link.requestSetMix((uint8_t)S.selected, S.edit); S.dirty = false; }
    ImGui::SameLine();
    if(ImGui::Button("Revert")) S.editValid = false;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if(ImGui::Button("Reload from droid")) { link.requestInputs(); S.editValid = false; }
    touchScroll();
    ImGui::EndChild();
}

void parametersTab(Link& link, const LinkStatus& st, float scale, AppPrefs& prefs) {
    driveInMenuToggle(prefs);
    if(!st.paired) { ImGui::TextColored(MUTED, "Pair with a droid first (Connection)."); return; }
    if(!st.paramsLoaded) {
        if(!S.requestedParams && !st.busy) { link.requestParameters(); S.requestedParams = true; }
        ImGui::Text("%s", st.busy ? st.busyText.c_str() : "Reading the droid's parameters...");
        return;
    }
    ImGui::BeginChild("params", ImVec2(0, -(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.y)));
    if(st.params.empty()) ImGui::TextColored(MUTED, "This droid has no parameters.");
    for(size_t g = 0; g < st.params.size(); g++) {
        const RemoteParameterGroup& grp = st.params[g];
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
                } else if(p.type == Parameter::TYPE_INT) {
                    int v = p.value.i;
                    bool done;
                    if(p.hasMin && p.hasMax) { ImGui::SliderInt("##v", &v, p.min.i, p.max.i); done = ImGui::IsItemDeactivatedAfterEdit(); }
                    else { ImGui::InputInt("##v", &v, p.step.i > 0 ? p.step.i : 1); done = ImGui::IsItemDeactivatedAfterEdit(); }
                    static std::map<int, int> pending;
                    if(ImGui::IsItemActive()) pending[key] = v;
                    if(done) link.requestSetParameter(g, i, pending.count(key) ? pending[key] : v);
                } else if(p.type == Parameter::TYPE_FLOAT) {
                    float v = p.value.f;
                    static std::map<int, float> pending;
                    if(pending.count(key) && ImGui::IsItemActive()) v = pending[key];
                    if(p.hasMin && p.hasMax) ImGui::SliderFloat("##v", &v, p.min.f, p.max.f, "%.4g");
                    else ImGui::DragFloat("##v", &v, p.step.f > 0 ? p.step.f : 0.01f, 0, 0, "%.4g");
                    if(ImGui::IsItemActive()) pending[key] = v;
                    if(ImGui::IsItemDeactivatedAfterEdit()) { link.requestSetParameter(g, i, pending.count(key) ? pending[key] : v); pending.erase(key); }
                } else if(p.type == Parameter::TYPE_STRING) {
                    std::string& buf = S.textEdits[key];
                    char tmp[MAX_STRING_PARAM_LEN + 1];
                    snprintf(tmp, sizeof(tmp), "%s", ImGui::IsItemActive() || !buf.empty() ? buf.c_str() : p.stringValue.c_str());
                    if(!ImGui::IsAnyItemActive() && buf.empty()) snprintf(tmp, sizeof(tmp), "%s", p.stringValue.c_str());
                    ImGuiInputTextFlags flags = ImGuiInputTextFlags_EnterReturnsTrue | (p.secret ? ImGuiInputTextFlags_Password : 0);
                    bool enter = ImGui::InputTextWithHint("##v", p.secret ? "(hidden -- type a new value)" : "", tmp, p.maxLength() + 1, flags);
                    if(ImGui::IsItemActive()) buf = tmp;
                    if(enter || ImGui::IsItemDeactivatedAfterEdit()) { link.requestSetStringParameter(g, i, tmp); buf.clear(); }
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

void displayTab(const LinkStatus& st, AppPrefs& prefs, float scale) {
    if(ImGui::Checkbox("Full screen", &prefs.fullscreen)) prefs.changed = true;
    ImGui::SameLine();
    ImGui::TextColored(MUTED, "(also F11 or Alt+Enter)");

    ImGui::SeparatorText("Labels on the main screen");
    ImGui::PushStyleColor(ImGuiCol_Text, MUTED);
    ImGui::TextWrapped("What the controls do depends on the droid's mappings. Empty: the control's name.");
    ImGui::PopStyleColor();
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
    ImGui::SeparatorText("Droid model");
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
    ImGui::TextColored(MUTED, "Shown now:");
    ImGui::SameLine();
    ImGui::Text("%s", prefs.modelInUse.empty() ? prefs.status.c_str() : prefs.modelInUse.c_str());
    ImGui::Spacing();

    ImGui::BeginChild("models", ImVec2(ImGui::GetContentRegionAvail().x * 0.5f, ImGui::GetFontSize() * 10), ImGuiChildFlags_Borders);
    // automatic (the model the droid names), every URDF model found, then the single files
    std::string droidModel = st.modelKnown && !st.modelName.empty() ? st.modelName : "DO";
    std::string autoLabel = "Automatic: the droid's model (" + droidModel + ")";
    if(ImGui::Selectable(autoLabel.c_str(), prefs.path.empty())) { prefs.path.clear(); prefs.changed = true; }
    for(auto& m: models) {
        bool own = !prefs.modelsDir.empty() && m.second.compare(0, prefs.modelsDir.size(), prefs.modelsDir) == 0;
        std::string label = m.first + (own ? "  (your models folder)" : "  (comes with the app)");
        if(ImGui::Selectable(label.c_str(), prefs.path == m.second)) { prefs.path = m.second; prefs.changed = true; }
    }
    for(const std::string& f: files) {
        std::string name = std::filesystem::path(f).filename().string();
        if(ImGui::Selectable(name.c_str(), prefs.path == f)) { prefs.path = f; prefs.changed = true; }
    }
    bool listed = prefs.path.empty() || std::find(files.begin(), files.end(), prefs.path) != files.end() ||
                  std::any_of(models.begin(), models.end(), [&](auto& m) { return m.second == prefs.path; });
    if(!listed) ImGui::Selectable((std::filesystem::path(prefs.path).filename().string() + " (elsewhere)").c_str(), true);
    if(files.empty()) ImGui::TextColored(MUTED, "No OBJ or STL files in the models folder yet.");
    touchScroll();
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginGroup();
    const float wrapW = ImGui::GetContentRegionAvail().x;
    if(ImGui::Button("Choose a file...")) prefs.openDialog = true;
    if(ImGui::Button("Open the models folder")) SDL_OpenURL(("file://" + prefs.modelsDir).c_str());
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(MUTED, "%s", prefs.modelsDir.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    ImGui::BeginDisabled(prefs.path.empty() || (prefs.path.size() > 5 && prefs.path.compare(prefs.path.size() - 5, 5, ".urdf") == 0));
    ImGui::Text("Orientation");
    int up = prefs.zUp ? 1 : 0;
    if(ImGui::RadioButton("Y up", &up, 0)) { prefs.zUp = false; prefs.changed = true; }
    ImGui::SameLine();
    if(ImGui::RadioButton("Z up", &up, 1)) { prefs.zUp = true; prefs.changed = true; }
    if(ImGui::Button("Turn 90 degrees")) { prefs.turns = (prefs.turns + 1) % 4; prefs.changed = true; }
    ImGui::EndDisabled();
    ImGui::Spacing();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapW);
    ImGui::TextColored(MUTED, "Models are folders with a model.urdf (see apps/models); their joints follow the droid's telemetry. "
                              "Single OBJ or STL files don't move their head or wheels -- they turn as a whole. "
                              "Large CAD models: 400,000 triangles at most.");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
}

} // namespace

void SettingsUI::selectTab(const std::string& name) { pendingTab = name == "model" ? "display" : name; }

void SettingsUI::draw(bool* open, Link& link, const LinkStatus& st, const ControlInput& live, ImFont* font, float scale,
                      AppPrefs& prefs) {
    // A different droid (or none): forget what we loaded for the previous one.
    if(st.pairedName != S.seenPaired) {
        S = State();
        S.seenPaired = st.pairedName;
    }
    if(st.configVersion != S.seenVersion) { S.seenVersion = st.configVersion; S.editValid = false; }

    // Full screen (the drive screen's 1280 x 720 area, a small margin), text at 32 units of it: big enough for a
    // handheld's 7" screen and fingers. Padding, scroll bars, slider grabs and the close button grow with it.
    // `u` below: pixels per unit of a 16-unit font, so sizes in the tabs are written as for a 16 px font.
    ImGuiIO& io = ImGui::GetIO();
    const float u = 2 * scale;
    ImVec2 area(1280 * scale, 720 * scale), origin((io.DisplaySize.x - area.x) / 2, (io.DisplaySize.y - area.y) / 2);
    ImGui::SetNextWindowPos(ImVec2(origin.x + 10 * scale, origin.y + 10 * scale), ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(area.x - 20 * scale, area.y - 20 * scale - (st.message.empty() && !st.busy ? 0 : 64 * scale)), ImGuiCond_Always);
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
    ImGui::Begin("Settings", open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove);
    if(ImGui::BeginTabBar("tabs")) {
        if(ImGui::BeginTabItem("Connection", nullptr, tabFlags("connection"))) { connectionTab(link, st, scale, prefs); ImGui::EndTabItem(); }
        if(ImGui::BeginTabItem("Mappings", nullptr, tabFlags("mappings"))) { mappingsTab(link, st, live, scale); ImGui::EndTabItem(); }
        if(ImGui::BeginTabItem("Parameters", nullptr, tabFlags("parameters"))) { parametersTab(link, st, scale, prefs); ImGui::EndTabItem(); }
        if(ImGui::BeginTabItem("Telemetry", nullptr, tabFlags("telemetry"))) { telemetryTab(link, st, scale, prefs); ImGui::EndTabItem(); }
        if(ImGui::BeginTabItem("Display", nullptr, tabFlags("display"))) { displayTab(st, prefs, scale); ImGui::EndTabItem(); }
        ImGui::EndTabBar();
    }
    touchScroll();
    ImGui::End();
    // status line under the window
    if(!st.message.empty() || st.busy) {
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, origin.y + area.y - 6 * u), ImGuiCond_Always, ImVec2(0.5f, 1));
        ImGui::PushFont(font, 12 * u);
        ImGui::Begin("##settingsStatus", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::TextColored(st.busy ? MUTED : (st.message.find("not") != std::string::npos || st.message.find("fail") != std::string::npos ||
                                              st.message.find("reject") != std::string::npos || st.message.find("Could") != std::string::npos ? WARN : MUTED),
                           "%s", st.busy ? st.busyText.c_str() : st.message.c_str());
        ImGui::End();
        ImGui::PopFont();
    }
    ImGui::PopStyleVar(styleVars);
    ImGui::PopFont();
}
