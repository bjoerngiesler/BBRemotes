#include "ChannelsUI.h"
#include "imgui_internal.h"   // BringWindowToDisplayFront: stay in front of the full-screen settings window

#include <cmath>
#include <cstdio>
#include <string>

using namespace bb::rmt;

namespace {

const ImVec4 MUTED(0.58f, 0.63f, 0.71f, 1);
const ImU32 ACCENT_U = IM_COL32(255, 138, 61, 255);
const ImU32 BLUE_U = IM_COL32(111, 182, 255, 255);
const ImU32 TRACK_U = IM_COL32(40, 48, 60, 255);
const ImU32 TEXT_U = IM_COL32(230, 235, 242, 255);
const ImU32 MUTED_U = IM_COL32(148, 160, 181, 255);

struct State {
    bool open = false;
    uint8_t selected = 0;           // the channel clicked; 0: none, i.e. the current one (also after a switch)
    unsigned seenChanges = 0;       // LinkStatus::channelChanges already written into the setup
};
State S;

// Bar height 0..1, as on the remotes (SpectrumWidget::level()): XBee energy detect is about -100 dBm on a quiet
// channel and -40 dBm on a very busy one; ESP-NOW airtime is the share of the time the channel was in use.
float level(const SpectrumMeasurement& m, float value) {
    float l = m.unit == SpectrumMeasurement::UNIT_DBM ? (value + 100.0f) / 60.0f : value / 100.0f;
    return l < 0 ? 0 : l > 1 ? 1 : l;
}

std::string valueText(const SpectrumMeasurement& m, float value) {
    char b[24];
    snprintf(b, sizeof b, m.unit == SpectrumMeasurement::UNIT_DBM ? "%.0f dBm" : "%.0f %%", value);
    return b;
}

// The bars: one per channel, of the measurement, else of the channels the radio has (empty bars), with a frame
// around `sel`. Returns the channel clicked, 0 if none.
uint8_t bars(const LinkStatus& st, uint8_t sel, float u) {
    struct Bar { uint8_t ch; uint16_t mhz; bool measured; float value; };
    std::vector<Bar> list;
    if(st.haveSpectrum) for(auto& c: st.spectrum.channels) list.push_back({c.channel, c.centerMHz, true, c.value});
    else for(uint8_t c: st.availableChannels) list.push_back({c, 0, false, 0});
    if(list.empty() && st.channel != 0) list.push_back({st.channel, 0, false, 0});
    if(list.empty()) return 0;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float h = avail.y - ImGui::GetFrameHeightWithSpacing() * 2.6f;   // room for the buttons and the note below
    if(h < 60 * u) h = 60 * u;
    ImVec2 o = ImGui::GetCursorScreenPos();
    const float small = ImGui::GetFontSize() * 0.8f, labelH = ImGui::GetFontSize() * 1.2f, valueH = small * 1.3f;
    const float slot = avail.x / list.size(), barW = slot * 0.7f, top = o.y + valueH, bottom = o.y + h - labelH;
    uint8_t clicked = 0;
    for(size_t i = 0; i < list.size(); i++) {
        const Bar& b = list[i];
        float x = o.x + i * slot, cx = x + slot / 2;
        bool current = b.ch == st.channel, selected = b.ch == sel && !current;
        ImGui::SetCursorScreenPos(ImVec2(x, o.y));
        ImGui::PushID(b.ch);
        if(ImGui::InvisibleButton("bar", ImVec2(slot, h)) && st.canChangeChannel) clicked = b.ch;
        if(ImGui::IsItemHovered()) {
            std::string tip = "Channel " + std::to_string(b.ch);
            if(b.mhz) tip += ", " + std::to_string(b.mhz) + " MHz";
            if(b.measured) tip += ": " + valueText(st.spectrum, b.value) + (st.spectrum.unit == SpectrumMeasurement::UNIT_DBM ? "" : " in use");
            if(current) tip += "\nThe link is on this channel.";
            ImGui::SetTooltip("%s", tip.c_str());
        }
        ImGui::PopID();
        // track, bar, and a frame around the selected one
        dl->AddRectFilled(ImVec2(cx - barW / 2, top), ImVec2(cx + barW / 2, bottom), TRACK_U, 3 * u);
        if(b.measured) {
            float l = level(st.spectrum, b.value), y = bottom - std::max(2 * u, l * (bottom - top));
            dl->AddRectFilled(ImVec2(cx - barW / 2, y), ImVec2(cx + barW / 2, bottom), current ? ACCENT_U : BLUE_U, 3 * u);
            std::string v = valueText(st.spectrum, b.value);
            v = v.substr(0, v.find(' '));   // the number only; the unit is in the note below
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(small, FLT_MAX, 0, v.c_str());
            dl->AddText(ImGui::GetFont(), small, ImVec2(cx - ts.x / 2, y - ts.y - 1 * u), MUTED_U, v.c_str());
        }
        if(selected) dl->AddRect(ImVec2(x + 1 * u, o.y), ImVec2(x + slot - 1 * u, o.y + h), TEXT_U, 4 * u, 0, 1.5f * u);
        std::string label = std::to_string(b.ch);
        ImVec2 ls = ImGui::CalcTextSize(label.c_str());
        dl->AddText(ImVec2(cx - ls.x / 2, bottom + (labelH - ls.y) / 2), current ? ACCENT_U : TEXT_U, label.c_str());
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, o.y + h));
    ImGui::Dummy(ImVec2(avail.x, 0));
    return clicked;
}

void content(Link& link, const LinkStatus& st, float u) {
    if(!st.ready) { ImGui::TextColored(MUTED, "Not connected."); return; }
    ImGui::TextColored(MUTED, "%s%s", st.transport.c_str(), st.channel ? (", channel " + std::to_string(st.channel)).c_str() : "");
    if(!st.canMeasure) {
        ImGui::PushStyleColor(ImGuiCol_Text, MUTED);
        ImGui::TextWrapped("%s", st.noMeasureReason.c_str());
        ImGui::PopStyleColor();
        return;
    }
    // the selection: the current channel until one is clicked, and again if the radio doesn't have it
    bool known = false;
    for(uint8_t c: st.availableChannels) if(c == S.selected) known = true;
    if(!known) S.selected = 0;
    uint8_t clicked = bars(st, S.selected ? S.selected : st.channel, u);
    if(clicked != 0) S.selected = clicked == st.channel ? 0 : clicked;
    uint8_t sel = S.selected ? S.selected : st.channel;

    ImGui::BeginDisabled(st.measuring);
    if(ImGui::Button("Measure")) link.requestSpectrum();
    ImGui::SameLine();
    bool canSwitch = st.canChangeChannel && sel != 0 && sel != st.channel;
    ImGui::BeginDisabled(!canSwitch);
    std::string label = canSwitch ? "Switch to channel " + std::to_string(sel) : std::string("Switch channel");
    if(ImGui::Button(label.c_str())) link.requestChannel(sel);
    ImGui::EndDisabled();
    if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        if(!canSwitch) ImGui::SetTooltip("Click a bar to choose the channel (now %d).", st.channel);
        else if(st.paired) ImGui::SetTooltip("Moves %s with the link. If it doesn't arrive,\nboth stay on channel %d.", st.pairedName.c_str(), st.channel);
        else ImGui::SetTooltip("The setup keeps the channel.");
    }
    ImGui::EndDisabled();
    if(st.measuring) {
        ImGui::SameLine();
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(MUTED, "%s", st.busyText.c_str());
    }

    ImGui::PushStyleColor(ImGuiCol_Text, MUTED);
    if(!st.haveSpectrum) ImGui::TextWrapped("Measure pauses the link for about a second.");
    else if(st.spectrum.unit == SpectrumMeasurement::UNIT_DBM)
        ImGui::TextWrapped("Energy on each channel in dBm: about -100 is quiet, -40 very busy. Measuring pauses the link for about a second.");
    else ImGui::TextWrapped("Share of the time each channel was in use, in %%. Measuring pauses the link for about a second.");
    ImGui::PopStyleColor();
}

} // namespace

void ChannelsUI::open() { S.open = true; }

void ChannelsUI::draw(Link& link, const LinkStatus& st, ImFont* font, float scale, AppPrefs& prefs) {
    // A channel change went through: a Monaco remote as the bridge starts on the setup's channel, so keep it there
    // (a SatBridge board is set to the stored channel when it reports in)
    if(st.channelChanges > S.seenChanges) {
        S.selected = 0;   // there now: the selection follows
        DroidSetup* cur = prefs.currentSetup();
        if(cur != nullptr && cur->transport == DroidSetup::SATELLITE && !cur->satRadio.empty() && st.channel != 0) {
            cur->satChannel = st.channel;
            if(!(prefs.drafting && cur == &prefs.draft)) Setups::save(prefs.setupsDir, *cur);
        }
    }
    S.seenChanges = st.channelChanges;   // also back to 0 when the link restarts
    if(!S.open) return;

    // As the settings window, with text a bit smaller: a window beside the stage, not over it
    ImGuiIO& io = ImGui::GetIO();
    const float u = 2 * scale;
    ImVec2 area(1280 * scale, 720 * scale), origin((io.DisplaySize.x - area.x) / 2, (io.DisplaySize.y - area.y) / 2);
    ImVec2 size(330 * u, 230 * u);
    ImGui::SetNextWindowPos(ImVec2(origin.x + area.x - size.x - 20 * scale, origin.y + 70 * scale), ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(size, ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(200 * u, 150 * u), ImVec2(io.DisplaySize.x, io.DisplaySize.y));
    ImGui::PushFont(font, 14 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10 * u, 8 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * u, 5 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8 * u, 6 * u));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6 * u);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10 * u);
    if(ImGui::Begin("Channels", &S.open, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
        // in front of the settings window, which covers the screen -- but not of a popup (a combo, the About box)
        if(!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        content(link, st, u);
    }
    ImGui::End();
    ImGui::PopStyleVar(5);
    ImGui::PopFont();
}
