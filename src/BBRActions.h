#if !defined(BBRACTIONS_H)
#define BBRACTIONS_H

#include "BBRTypes.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bb {
namespace rmt {

/**
 * @file BBRActions.h
 * Actions: the droid's named functions that aren't driving -- open a door, extend an arm, play a routine. A droid
 * registers them in groups; remotes list them and fire them, from a menu (Monaco Remotes) or from buttons on the
 * screen (Monaco Deck).
 *
 *     ActionRegistry& a = receiver->actions();
 *     a.group("Doors").addToggle("Utility", [](bool open) { ... });   // on/off, the droid keeps the state
 *     a.group("Arms").addTrigger("Wave", []() { ... });               // one shot
 *     a.group("Arms").addHold("Extend", [](bool active) { ... });     // runs while held on the remote
 *
 * Safety: only the droid's active transmitter can fire actions (see Protocol::activeTransmitter()), and only
 * while its link is up and the E-stop isn't latched. A hold runs only while the remote renews it (at least every
 * HOLD_RENEW_MS), and stops on link loss, on an E-stop and when another transmitter takes over. Toggles keep their
 * state through all of that -- what a toggle means on link loss is up to the droid's code (the watchdog callback
 * can switch it off with Action::set()).
 */

static const uint8_t ACTION_NAME_BYTES = 11;                              //!< packet space for an action name
static const uint8_t MAX_ACTION_NAME_LEN = ACTION_NAME_BYTES * 8 / 6;     //!< 14 characters of [A-Za-z0-9_]
static const uint8_t MAX_ACTION_GROUP_NAME_LEN = 18;                      //!< as parameter groups
static const unsigned long HOLD_RENEW_MS = 300;                           //!< a hold stops without renewal

enum ActionType : uint8_t {
    ACTION_TRIGGER = 0,   //!< one shot
    ACTION_TOGGLE  = 1,   //!< on/off; the droid keeps the state
    ACTION_HOLD    = 2    //!< active while held on the remote
};

//! The value of a perform request (CONFIG_DO_ACTION)
enum ActionValue : uint8_t {
    ACTION_OFF  = 0,      //!< toggle: off; hold: stop
    ACTION_ON   = 1,      //!< toggle: on; hold: start, or renew; trigger: fire
    ACTION_FLIP = 2       //!< toggle: the other state; trigger: fire
};

class Action {
public:
    const std::string& name() const { return name_; }
    ActionType type() const { return type_; }
    //! Toggle: on; hold: active; trigger: always false.
    bool state() const { return state_; }
    //! Set a toggle or hold from the droid's own code (e.g. close the doors on link loss). Calls the callback if
    //! the state changes. Not for triggers.
    void set(bool on);
    //! Fire a trigger from the droid's own code.
    void fire();

private:
    friend class ActionGroup;
    friend class ActionRegistry;
    std::string name_;
    ActionType type_ = ACTION_TRIGGER;
    std::function<void()> trigger_;
    std::function<void(bool)> set_;
    bool state_ = false;
    unsigned long renewedMS_ = 0;    // hold: when the remote last renewed it
};

class ActionGroup {
public:
    const std::string& name() const { return name_; }
    //! Names: 1..MAX_ACTION_NAME_LEN characters of [A-Za-z0-9_], unique in the group. An invalid or duplicate name
    //! gives a dummy action that isn't registered (and a message).
    Action& addTrigger(const std::string& name, std::function<void()> fire);
    Action& addToggle(const std::string& name, std::function<void(bool)> set, bool initial = false);
    Action& addHold(const std::string& name, std::function<void(bool)> set);
    unsigned numActions() const { return actions_.size(); }
    Action* actionAt(unsigned i) { return i < actions_.size() ? actions_[i].get() : nullptr; }
    Action* action(const std::string& name);

private:
    friend class ActionRegistry;
    Action& add(const std::string& name, ActionType type);
    std::string name_;
    std::vector<std::unique_ptr<Action>> actions_;
};

//! A receiver's actions, see Receiver::actions().
class ActionRegistry {
public:
    //! The group with this name, created if needed (1..MAX_ACTION_GROUP_NAME_LEN characters of [A-Za-z0-9_]).
    ActionGroup& group(const std::string& name);
    unsigned numGroups() const { return groups_.size(); }
    ActionGroup* groupAt(unsigned i) { return i < groups_.size() ? groups_[i].get() : nullptr; }
    Action* actionAt(unsigned group, unsigned index);

    // --- For the protocol (the checks who may do this are the protocol's)
    //! A perform request (see ActionValue). False for an unknown action or a value that makes no sense for it.
    bool perform(unsigned group, unsigned index, uint8_t value);
    //! Stops what must not go on without the transmitter: all holds (link loss, E-stop, takeover).
    void stopAll();
    //! Called from Protocol::step(): stops holds that weren't renewed.
    void step();

private:
    std::vector<std::unique_ptr<ActionGroup>> groups_;
};

//! What a remote learns about a droid's actions (Protocol::retrieveActions()).
struct RemoteAction {
    std::string name;
    ActionType type = ACTION_TRIGGER;
    bool state = false;
};
struct RemoteActionGroup {
    std::string name;
    std::vector<RemoteAction> actions;
};

}; // rmt
}; // bb

#endif // BBRACTIONS_H
