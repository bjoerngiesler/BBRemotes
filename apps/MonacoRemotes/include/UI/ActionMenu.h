#if !defined(ACTIONMENU_H)
#define ACTIONMENU_H

#include "UI/Menu.h"
#include "Actions.h"

//! One group of the droid's actions (Actions::inst.groups()). OK fires a trigger and switches a toggle when it
//! goes down; a hold runs while OK stays down. The right button's long press (select) fires triggers and
//! toggles too. Feedback ("done", "refused") shows in the entry for a moment: no waiting message, the loop must
//! keep running while driving.
class ActionMenu: public Menu {
public:
    void populate(uint8_t group);
    virtual void takeInputFocus() override;
    virtual Result draw() override;

protected:
    void press(size_t index, bool fromConfirm);
    void confirmDown();
    void confirmUp();
    void showTitle(size_t index, const char* note = nullptr);

    uint8_t group_ = 0;
    std::vector<std::shared_ptr<Button>> entries_;
    std::vector<bool> states_;              // toggles: on
    int heldIndex_ = -1;                    // the hold running from this menu
    int noteIndex_ = -1;                    // entry showing a note, until noteUntilMs_
    unsigned long noteUntilMs_ = 0;
};

#endif // ACTIONMENU_H
