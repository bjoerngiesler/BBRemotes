#include "BBRActions.h"
#include "BBRUtils.h"

using namespace bb;
using namespace bb::rmt;

void Action::set(bool on) {
    if(type_ == ACTION_TRIGGER || state_ == on) return;
    state_ = on;
    if(set_ != nullptr) set_(on);
}

void Action::fire() {
    if(type_ == ACTION_TRIGGER && trigger_ != nullptr) trigger_();
}

// ---------------------------------------------------------------------------------------------------------

Action& ActionGroup::add(const std::string& name, ActionType type) {
    static Action dummy; // for invalid names: the caller's chained calls still work, nothing is registered
    if(!isValidPackedName(name, MAX_ACTION_NAME_LEN) || action(name) != nullptr || actions_.size() >= 255) {
        bb::rmt::printf("Error: action \"%s\" in \"%s\": name must be 1..%d characters of [A-Za-z0-9_] and unique -- not added\n",
                        name.c_str(), name_.c_str(), MAX_ACTION_NAME_LEN);
        dummy = Action();
        return dummy;
    }
    actions_.emplace_back(new Action);
    Action& a = *actions_.back();
    a.name_ = name;
    a.type_ = type;
    return a;
}

Action& ActionGroup::addTrigger(const std::string& name, std::function<void()> fire) {
    Action& a = add(name, ACTION_TRIGGER);
    a.trigger_ = fire;
    return a;
}

Action& ActionGroup::addToggle(const std::string& name, std::function<void(bool)> set, bool initial) {
    Action& a = add(name, ACTION_TOGGLE);
    a.set_ = set;
    a.state_ = initial;
    return a;
}

Action& ActionGroup::addHold(const std::string& name, std::function<void(bool)> set) {
    Action& a = add(name, ACTION_HOLD);
    a.set_ = set;
    return a;
}

Action* ActionGroup::action(const std::string& name) {
    for(auto& a: actions_) if(a->name_ == name) return a.get();
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------

ActionRegistry& ActionRegistry::global() {
    static ActionRegistry reg;
    return reg;
}

ActionGroup& ActionRegistry::group(const std::string& name) {
    for(auto& g: groups_) if(g->name_ == name) return *g;
    if(!isValidPackedName(name, MAX_ACTION_GROUP_NAME_LEN) || groups_.size() >= 255) {
        bb::rmt::printf("Error: action group \"%s\": name must be 1..%d characters of [A-Za-z0-9_] -- actions in it aren't registered\n",
                        name.c_str(), MAX_ACTION_GROUP_NAME_LEN);
        static ActionGroup dummy;
        dummy = ActionGroup();
        return dummy;
    }
    groups_.emplace_back(new ActionGroup);
    groups_.back()->name_ = name;
    return *groups_.back();
}

Action* ActionRegistry::actionAt(unsigned group, unsigned index) {
    ActionGroup* g = groupAt(group);
    return g == nullptr ? nullptr : g->actionAt(index);
}

bool ActionRegistry::perform(unsigned group, unsigned index, uint8_t value) {
    Action* a = actionAt(group, index);
    if(a == nullptr) return false;
    switch(a->type_) {
    case ACTION_TRIGGER:
        if(value != ACTION_ON && value != ACTION_FLIP) return false;
        a->fire();
        return true;
    case ACTION_TOGGLE:
        if(value == ACTION_FLIP) a->set(!a->state_);
        else if(value == ACTION_ON || value == ACTION_OFF) a->set(value == ACTION_ON);
        else return false;
        return true;
    case ACTION_HOLD:
        if(value == ACTION_ON) { a->renewedMS_ = millis(); a->set(true); }
        else if(value == ACTION_OFF) a->set(false);
        else return false;
        return true;
    }
    return false;
}

void ActionRegistry::stopAll() {
    for(auto& g: groups_) for(auto& a: g->actions_) if(a->type_ == ACTION_HOLD) a->set(false);
}

void ActionRegistry::step() {
    unsigned long now = millis();
    for(auto& g: groups_) {
        for(auto& a: g->actions_) {
            if(a->type_ == ACTION_HOLD && a->state_ && (unsigned long)(now - a->renewedMS_) > HOLD_RENEW_MS) {
                bb::rmt::printf("Action \"%s\": hold not renewed, stopping\n", a->name_.c_str());
                a->set(false);
            }
        }
    }
}
