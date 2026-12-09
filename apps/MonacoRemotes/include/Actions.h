#if !defined(ACTIONS_H)
#define ACTIONS_H

// The droid's actions (bb::rmt::ActionRegistry on the droid: doors, arms, routines) on the left remote: fired
// from the Actions menu, or from function buttons of either remote that have an action assigned. The left
// remote fires them for both: the right remote's packets pass through it, and only the transmitter that drives
// (the left remote) may fire actions.
//
//  - Trigger: fires when pressed. Toggle: switches when pressed. Hold: runs while the button stays pressed --
//    renewed every 100 ms without waiting for the droid (the droid stops it 300 ms after the last renewal, so
//    a lost link or a reset remote can't leave it running).
//  - A button with an action sends "not pressed" to the droid: it does the action, not what the droid maps the
//    button to. An action the droid doesn't have leaves the button as it was.
//  - Assignments are stored by name ("Group/Name") in the parameter group "actions" (left1..left4, leftjoy,
//    right1..right4, rightjoy), so they work with every droid that has an action of that name.

#include <LibBB.h>
#include <vector>
#include <string>
#include "Input.h"

using namespace bb;
using namespace bb::rmt;

class Actions {
public:
    static Actions inst;

    //! Left remote: the parameter group "actions" (before the parameters are loaded)
    void registerParameters();

    //! The current setup's droid (the first, if there are several) and its protocol; false if none, or not Monaco
    bool currentDroid(Protocol*& proto, NodeDescription& node);
    //! The droid's actions, read once per droid (`force`: again). Blocks for the requests (some 10 ms each).
    bool load(bool force = false);
    const std::vector<RemoteActionGroup>& groups() const { return groups_; }
    bool loaded() const { return loaded_; }
    //! "Group/Name"
    static std::string key(const RemoteActionGroup& g, const RemoteAction& a) { return g.name + "/" + a.name; }
    bool find(const std::string& key, uint8_t& group, uint8_t& index, ActionType& type);

    //! What a button (0..4 = Button 1..4, Joy) of the left or right remote is assigned; "" for nothing.
    //! Stored per physical remote; which of them is primary is RemoteSubsys::rightIsPrimary().
    const std::string& assignment(bool right, int button) const { return (right ? right_ : left_)[button]; }
    //! Assign (or with "", clear) and save. The button's incremental function, if any, is taken off it.
    bool assign(bool right, int button, const std::string& key);

    //! Owners of a hold: who keeps it alive
    enum Owner { OWNER_MENU = 0, OWNER_LEFT = 1, OWNER_RIGHT = 6 };   // + button 0..4
    //! Fire / switch / start: what pressing does. A hold then runs while its owner holds it (see step()).
    //! Waits for the droid's answer if `wait` (the menu, to show it), else not (buttons: the loop keeps going).
    //! `state`: a toggle's state afterwards, if waited for.
    bool press(int owner, uint8_t group, uint8_t index, ActionType type, bool wait, bool* state = nullptr);
    void release(int owner);
    bool holding(int owner) const;

    //! Each loop cycle (left remote): the left remote's buttons, hold renewals and ends
    void step();
    //! A control packet from the right remote, before it is forwarded: its buttons with an action fire it, and
    //! are cleared in the packet
    void processRightPacket(MControlPacket& packet);
    //! The primary role moved to the other remote: the assignments go with it (left and right exchanged), so an
    //! action stays on the same primary or secondary button. Running button holds end.
    void swapSides();
    //! Left remote: Button 0..4 with an action, which the transmitter must send as not pressed
    bool suppressed(int button) const { return leftActive_[button]; }

protected:
    void handleButton(int owner, bool pressed, bool& wasPressed, bool& active, const std::string& assigned);

    struct Hold { int owner; uint8_t group, index; unsigned long renewMs, aliveMs; };
    std::vector<Hold> holds_;
    std::vector<RemoteActionGroup> groups_;
    NodeAddr loadedFor_;
    bool loaded_ = false;
    unsigned long lastLoadAttemptMs_ = 0;
    std::string left_[5], right_[5];
    bool leftWas_[5] = {}, rightWas_[5] = {};
    bool leftActive_[5] = {}, rightActive_[5] = {};   // the button has an action of this droid
};

#endif // ACTIONS_H
