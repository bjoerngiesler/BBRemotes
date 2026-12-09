#include "UI/ActionMenu.h"
#include "UI/Icons.h"
#include "UI/UI.h"

static const Icon* iconFor(const RemoteAction& a, bool on) {
    if(a.type == ACTION_TOGGLE) return on ? &Icons::TOGGLE_ON : &Icons::TOGGLE_OFF;
    if(a.type == ACTION_HOLD) return &Icons::HOLD;
    return &Icons::ACTION;
}

void ActionMenu::populate(uint8_t group) {
    clear();
    entries_.clear();
    states_.clear();
    heldIndex_ = noteIndex_ = -1;
    group_ = group;
    const auto& groups = Actions::inst.groups();
    if(group >= groups.size()) return;
    setName(String(groups[group].name.c_str()));
    for(size_t i = 0; i < groups[group].actions.size(); i++) {
        const RemoteAction& a = groups[group].actions[i];
        states_.push_back(a.state);
        entries_.push_back(addEntry(String(a.name.c_str()), [this, i](Widget*) { press(i, false); }, false, iconFor(a, a.state)));
    }
}

void ActionMenu::takeInputFocus() {
    Menu::takeInputFocus();
    // OK acts on an action when it goes down (and a hold ends when it comes up). The back entry still goes back
    // on release, as everywhere: on press, the release would reach the parent menu and select there.
    Input::inst.setConfirmShortPressCallback([this] { if(cursor_ >= 0 && size_t(cursor_) >= entries_.size()) back(); });
    Input::inst.setConfirmPressCallback([this] { confirmDown(); });
    Input::inst.setConfirmReleaseCallback([this] { confirmUp(); });
}

void ActionMenu::confirmDown() {
    if(cursor_ >= 0 && size_t(cursor_) < entries_.size()) press(cursor_, true);
}

void ActionMenu::confirmUp() {
    if(heldIndex_ < 0) return;
    Actions::inst.release(Actions::OWNER_MENU);
    int i = heldIndex_;
    heldIndex_ = -1;
    showTitle(i);
}

void ActionMenu::press(size_t index, bool fromConfirm) {
    const auto& groups = Actions::inst.groups();
    if(group_ >= groups.size() || index >= groups[group_].actions.size()) return;
    const RemoteAction& a = groups[group_].actions[index];
    if(a.type == ACTION_HOLD && !fromConfirm) { showTitle(index, "hold OK"); return; }
    bool state = false;
    bool ok = Actions::inst.press(Actions::OWNER_MENU, group_, index, a.type, true, &state);
    if(!ok) {
        // Refused: another remote drives (hold any button 2 s to take over), no link, or the E-stop is latched
        showTitle(index, "refused");
        return;
    }
    if(a.type == ACTION_TOGGLE) {
        states_[index] = state;
        entries_[index]->setIcon(iconFor(a, state));
        showTitle(index, state ? "on" : "off");
    } else if(a.type == ACTION_HOLD) {
        heldIndex_ = index;
        showTitle(index, "running");
        noteUntilMs_ = 0;   // until released
    } else {
        showTitle(index, "done");
    }
}

void ActionMenu::showTitle(size_t index, const char* note) {
    if(index >= entries_.size()) return;
    const auto& groups = Actions::inst.groups();
    if(group_ >= groups.size() || index >= groups[group_].actions.size()) return;
    String t = groups[group_].actions[index].name.c_str();
    if(note != nullptr) {
        t += String(": ") + note;
        noteIndex_ = index;
        noteUntilMs_ = millis() + 1500;
    } else if(int(index) == noteIndex_) {
        noteIndex_ = -1;
    }
    entries_[index]->setTitle(t);
    entries_[index]->setNeedsFullRedraw();
}

Result ActionMenu::draw() {
    // a note goes away after a while (a running hold keeps its note until released)
    if(noteIndex_ >= 0 && noteIndex_ != heldIndex_ && noteUntilMs_ != 0 && millis() > noteUntilMs_) showTitle(noteIndex_);
    return Menu::draw();
}
