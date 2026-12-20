#if !defined(UI_H)
#define UI_H

#include <LibBBRemotes.h>

#include "Menu.h"

#include "UI/DroidVisWidget.h"
#include "UI/Widget.h"
#include "UI/Menu.h"
#include "UI/MessageWidget.h"
#include "UI/GraphsWidget.h"
#include "UI/CrosshairWidget.h"
#include "UI/Label.h"
#include "UI/IMUWidget.h"
#include "UI/RemoteVisWidget.h"
#include "UI/RotaWidget.h"
#include "UI/StatusWidgets.h"
#include "UI/Theme.h"
#include "UI/Dialog.h"
#include "UI/Button.h"
#include "UI/MixCurveDialog.h"
#include "UI/MixDiagramWidget.h"
#include "UI/ConfirmDialog.h"
#include "UI/ButtonModeDialog.h"
#include "UI/ParamEditDialog.h"
#include "UI/ChannelDialog.h"

using namespace bb;
using namespace bb::rmt;
using namespace std;

class UI {
public:
    static UI ui;

    void start();

    void setMainWidget(Widget* widget);

    void populateMainMenu(Menu* menu);
    void populateDroidMenu(Menu* menu);
    void clearEstop(const bb::rmt::NodeDescription& droid);
    void populateDroidsMenu(Menu* menu);
    void populateDeleteMenu(Menu* menu);
    void populateNewDroidMenu(Menu* menu);
    void populateDiscoveredDroids(Menu* menu, bb::rmt::ProtocolType type);
    //! Pair with a discovered droid; if it uses another password (or there is no default one), ask for its
    //! password once and try again with it.
    void pairDroid(Menu* menu, Protocol* p, Protocol* inter, const NodeDescription& n, std::shared_ptr<bool> paired, bool mayAsk);
    void populateRemotesMenu(Menu* menu);
    void showSetupInfo();
    //! The droid's actions: one menu per group, and "On buttons..." to put actions on the remotes' buttons
    void populateActionsMenu(Menu* menu);
    void populateActionButtonList(Menu* menu, bool right);
    void showNameDialog(const String& title, const String& value, std::function<void(const std::string&)> onOK);
    //! A password (all printable characters, up to 32, scrolling): onOK gets it trimmed, unless it's empty.
    void showPasswordDialog(const String& title, std::function<void(const std::string&)> onOK);
    void showDefaultPasswordDialog();
    void populateButtonModeMenu(Menu* menu);
    void populateButtonList(Menu* menu, bool right);
    void populateNodeVariablesMenu(Menu* menu, Protocol* proto, const NodeDescription& n);
    void populateVariableGroupMenu(Menu* menu, Protocol* proto, const NodeDescription& n, uint8_t group);
    void editRemoteVariable(Menu* groupMenu, Protocol* proto, const NodeDescription& n, uint8_t group, uint8_t index);
    void populatePairRemoteMenu(Menu* menu);
    void populateMappingMenu(Menu* menu, const NodeDescription& n);

    void showMenu(const shared_ptr<Menu>& menu);
    void showMain();

    void setNeedsMenuRebuild(bool yesno = true) { needsMenuRebuild_ = yesno; }
    void populateMenus();
    void drawGUI(int part = -1);   //!< part 0..3: a quarter of the screen, -1: all
    void drawScreensaver();

    void setTopTitle(const String& title);

    void showMessage(const String& str, unsigned int delayms=0, uint8_t color=Display::WHITE);
    //! A message that stays on the main screen, in place of the main visualization and the bars, until
    //! clearBanner(). Menus and dialogs are shown as usual meanwhile. For states that last, like the droid's E-stop being latched.
    //! With barText, the message makes room for the live main screen after BANNER_BOX_MS; barText then stays in the
    //! top bar, in place of the title (9 characters at most).
    void setBanner(const String& str, uint8_t color, const String& barText = "");
    void clearBanner();
    void showDialog(Widget* dialog);
    //! Flag everything on screen (bars, seqnum boxes, dialog, main widget) for a full redraw. Use after drawing
    //! something that may cover more than the main area, like a long message.
    void setNeedsFullRedrawAll();
    //! Show the mix curve dialog for inter. onOK is called with the edited curve; Cancel does nothing.
    void showMixCurveDialog(const Interpolator& inter, std::function<void(const Interpolator&)> onOK);
    //! Ask a yes/no question; cb gets the answer after the dialog has closed.
    void showChannelDialog(bb::rmt::Protocol* proto, const String& linkName);
    void showConfirmDialog(const String& question, const String& yes, const String& no, std::function<void(bool)> cb);
    void hideDialog();
    
    void editSharedParameter(const char* group, const char* name, const String& title);
    void showLEDBrightnessDialog();
    void showJoyDeadbandDialog();
    void showCalibration(bb::PacketSource source);
    void hideCalibration(bb::PacketSource source);

    void setSeqnumState(bb::PacketSource source, bool active);
    void setNoComm(bb::PacketSource source, bool nocomm);

    shared_ptr<RemoteVisWidget> leftRemoteVis() { return remoteVisL_; }
    shared_ptr<RemoteVisWidget> rightRemoteVis() { return remoteVisR_; }

    void updateLeftSeqnum(uint8_t seqnum);
    void updateRightSeqnum(uint8_t seqnum);
    //! Packets received from / missed on the right remote link since the last reset of the counters.
    struct LinkStats { unsigned long received = 0, missed = 0, sinceMs = 0; };
    LinkStats rightLinkStats(bool reset);
    void visualizeFromTelemetry(Protocol* proto, const NodeAddr& addr, uint8_t seqnum, const Telemetry& telem);

    void toggleLockFaceButtons();

protected:
    UI();
    //! One entry per stored setup (icon: transport; the current one green), calling action with its name.
    void addSetupEntries(Menu* menu, std::function<void(const std::string&)> action);

    shared_ptr<Menu> main_;
    //MenuItem config_;

    shared_ptr<Button> testBtn_;
    shared_ptr<Menu> mainMenu_, pairDroidMenu_, pairRemoteMenu_;
    shared_ptr<MessageWidget> message_;
    shared_ptr<MessageWidget> banner_;
    String bannerText_;     // empty: no banner
    uint8_t bannerColor_ = 0;
    static constexpr unsigned long BANNER_BOX_MS = 3000;
    shared_ptr<Label> bannerLabel_;   // barText of setBanner()
    String bannerBarText_;            // empty: the message stays
    unsigned long bannerSinceMs_ = 0;
    bool bannerBox_ = false;          // the message itself is showing (not just the bar)
    shared_ptr<Dialog> valueDialog_;
    shared_ptr<MixCurveDialog> mixCurveDialog_;
    shared_ptr<MixDiagramWidget> mixDiagram_;
    shared_ptr<ConfirmDialog> confirmDialog_;
    shared_ptr<ButtonModeDialog> buttonModeDialog_;
    shared_ptr<ParamEditDialog> paramEditDialog_;
    shared_ptr<ChannelDialog> channelDialog_;
    
    bool dialogActive_;
    Widget *dialog_;

    shared_ptr<Label> topLabel_, bottomLabel_, lockedLabel_;
    shared_ptr<ProtocolIconWidget> protocolIcon_;   // bottom bar, first slot
    shared_ptr<SignalWidget> rightSignal_, droidSignal_;
    shared_ptr<BatteryWidget> battery_;
    LinkStats rightStats_;
    shared_ptr<RotaWidget> mainVis_;
    shared_ptr<RemoteVisWidget> remoteVisL_, remoteVisR_;
    shared_ptr<DroidVisWidget> droidVis_;
    static constexpr unsigned long DROID_LOST_MS = 2000;
    unsigned long lastDroidMs_ = 0;   // last telemetry; 0: none, or already shown as lost
    shared_ptr<Widget> titleWidget;

    Widget* mainWidget_;
    shared_ptr<Label> ledBrightnessLabel_, deadbandPercentLabel_, sendRepeatsLabel_;

    bool needsMenuRebuild_, needsScreensaverRedraw_;

    uint8_t lastRightSeqnum_, lastDroidSeqnum_;
    NodeAddr lastDroidAddr_;                        // telemetry seqnums only compare within one sender
    unsigned long missedRight_ = 0, lastMissedReportMs_ = 0;
    void reportMissed();                            // summary of missed right-remote packets, at most every 10 s
};

#endif // UI_H