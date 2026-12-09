#include "Actions.h"
#include "RemoteSubsys.h"

Actions Actions::inst;

static const unsigned long RENEW_MS = 100;        // hold renewal; the droid stops a hold after HOLD_RENEW_MS (300)
static const unsigned long RIGHT_ALIVE_MS = 250;  // a right-remote hold ends when its packets stop this long
static const char* const BUTTON_NAMES[5] = {"1", "2", "3", "4", "joy"};

void Actions::registerParameters() {
    ParameterGroup& g = ParameterRegistry::global().group("actions");
    for(int b = 0; b < 5; b++) {
        g.add(std::string("p") + BUTTON_NAMES[b], primary_[b], 40).help("Primary remote: action on this button (Group/Name)");
        g.add(std::string("s") + BUTTON_NAMES[b], secondary_[b], 40).help("Secondary remote: action on this button (Group/Name)");
    }
}

bool Actions::currentDroid(Protocol*& proto, NodeDescription& node) {
    proto = RemoteSubsys::inst.currentProtocol();
    if(proto == nullptr) return false;
    ProtocolType t = proto->protocolType();
    if(t != MONACO_XBEE && t != MONACO_ESPNOW && t != MONACO_UDP && t != MONACO_BLE) return false;
    for(auto& n: proto->pairedNodes()) if(n.isReceiver) { node = n; return true; }
    return false;
}

bool Actions::load(bool force) {
    Protocol* proto;
    NodeDescription node;
    if(!currentDroid(proto, node)) { loaded_ = false; groups_.clear(); return false; }
    if(loaded_ && loadedFor_ == node.addr && !force) return true;
    lastLoadAttemptMs_ = millis();
    bb::Runloop::runloop.excuseOverrun();
    std::vector<RemoteActionGroup> groups;
    loaded_ = proto->retrieveActions(node, groups);
    groups_ = loaded_ ? groups : std::vector<RemoteActionGroup>();
    loadedFor_ = node.addr;
    return loaded_;
}

bool Actions::find(const std::string& key, uint8_t& group, uint8_t& index, ActionType& type) {
    if(key.empty()) return false;
    for(size_t g = 0; g < groups_.size(); g++)
        for(size_t i = 0; i < groups_[g].actions.size(); i++)
            if(Actions::key(groups_[g], groups_[g].actions[i]) == key) {
                group = g; index = i; type = groups_[g].actions[i].type;
                return true;
            }
    return false;
}

const std::string& Actions::physical(bool right, int button) const {
    bool secondary = right != RemoteSubsys::inst.rightIsPrimary();
    return assignment(secondary, button);
}

bool Actions::assign(bool secondary, int button, const std::string& key) {
    if(button < 0 || button > 4) return false;
    (secondary ? secondary_ : primary_)[button] = key;
    bool right = secondary != RemoteSubsys::inst.rightIsPrimary();   // the remote with that role now
    if(!key.empty()) {
        // The button now does the action: no incremental rotation or translation on it, and immediate mode
        // (a toggle-mode button would report "pressed" until pressed again)
        Input::Button btn = Input::Button(button);
        if(right) RemoteSubsys::inst.setRightButtonFunction(btn, Input::BUTTON_MODE_IMMEDIATE, RemoteSubsys::FUNCTION_NONE);
        else RemoteSubsys::inst.setButtonFunction(btn, Input::BUTTON_MODE_IMMEDIATE, RemoteSubsys::FUNCTION_NONE);
    }
    return ParameterRegistry::global().save();
}

bool Actions::press(int owner, uint8_t group, uint8_t index, ActionType type, bool wait, bool* state) {
    Protocol* proto;
    NodeDescription node;
    if(!currentDroid(proto, node)) return false;
    ActionValue v = type == ACTION_TOGGLE ? ACTION_FLIP : ACTION_ON;
    if(wait) bb::Runloop::runloop.excuseOverrun();
    bool ok = wait ? proto->performAction(node, group, index, v, state) : proto->sendAction(node, group, index, v);
    if(type == ACTION_HOLD && ok) {
        release(owner);   // one hold per owner
        unsigned long now = millis();
        holds_.push_back({owner, group, index, now, now});
    }
    return ok;
}

void Actions::release(int owner) {
    for(auto it = holds_.begin(); it != holds_.end(); ++it) {
        if(it->owner != owner) continue;
        Protocol* proto;
        NodeDescription node;
        // Without waiting: if this gets lost, the droid stops the hold by itself 300 ms after the last renewal
        if(currentDroid(proto, node)) proto->sendAction(node, it->group, it->index, ACTION_OFF);
        holds_.erase(it);
        return;
    }
}

bool Actions::holding(int owner) const {
    for(auto& h: holds_) if(h.owner == owner) return true;
    return false;
}

void Actions::handleButton(int owner, bool pressed, bool& wasPressed, bool& active, const std::string& assigned) {
    uint8_t g = 0, i = 0;
    ActionType type = ACTION_TRIGGER;
    active = find(assigned, g, i, type);
    if(pressed && !wasPressed && active) press(owner, g, i, type, false);
    if(!pressed && wasPressed) release(owner);
    wasPressed = pressed;
}

void Actions::step() {
    unsigned long now = millis();
    bool anyAssigned = false;
    for(int b = 0; b < 5; b++) {
        handleButton(OWNER_LEFT + b, Input::inst.buttons[Input::Button(b)], leftWas_[b], leftActive_[b], physical(false, b));
        anyAssigned = anyAssigned || !primary_[b].empty() || !secondary_[b].empty();
    }

    // Holds: renewed while their owner holds them -- the menu's Confirm button, a left remote's button, or a
    // right remote's button as its packets say
    for(size_t k = 0; k < holds_.size();) {
        Hold& h = holds_[k];
        bool alive = h.owner == OWNER_MENU ? Input::inst.buttons[Input::BUTTON_CONFIRM] :
                     h.owner < OWNER_RIGHT ? Input::inst.buttons[Input::Button(h.owner - OWNER_LEFT)] :
                     now - h.aliveMs < RIGHT_ALIVE_MS;
        if(!alive) { release(h.owner); continue; }   // erases it
        if(now - h.renewMs >= RENEW_MS) {
            Protocol* proto;
            NodeDescription node;
            if(currentDroid(proto, node)) proto->sendAction(node, h.group, h.index, ACTION_ON);
            h.renewMs = now;
        }
        k++;
    }

    // Buttons with actions need the droid's list: read it once the droid answers (not while it is away -- the
    // requests would block the loop for their timeouts), and again for another droid
    if(anyAssigned && now - lastLoadAttemptMs_ > 5000) {
        Protocol* proto;
        NodeDescription node;
        if(currentDroid(proto, node) && (!loaded_ || !(loadedFor_ == node.addr))) {
            LinkStats ls = proto->linkStats(node.addr);
            if(ls.valid && ls.ageMS < 500) load(true);
            else lastLoadAttemptMs_ = now;
        }
    }
}

void Actions::releaseButtonHolds() {
    for(int b = 0; b < 5; b++) {
        release(OWNER_LEFT + b);
        release(OWNER_RIGHT + b);
    }
}

void Actions::processRightPacket(MControlPacket& packet) {
    unsigned long now = millis();
    for(int b = 0; b < 5; b++) {
        uint8_t axis = AXIS_BTN1 + b;
        bool pressed = packet.getAxis(axis, bb::rmt::UNIT_RAW) > 0.5f;
        int owner = OWNER_RIGHT + b;
        handleButton(owner, pressed, rightWas_[b], rightActive_[b], physical(true, b));
        if(pressed) for(auto& h: holds_) if(h.owner == owner) h.aliveMs = now;
        if(rightActive_[b]) packet.setAxis(axis, 0, bb::rmt::UNIT_RAW);
    }
}
