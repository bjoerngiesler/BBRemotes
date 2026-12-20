#if !defined(STATUSWIDGETS_H)
#define STATUSWIDGETS_H

#include "UI/Widget.h"
#include <BBRTypes.h>

//! One link (R, Droid): a letter and 4 bars, independent of each other.
//! The bars show only the connection. Fed with each received packet's sequence number; works out losses from
//! gaps and "no connection" from the packet age by itself. 4 bars < 5% loss, 3 < 15%, 2 < 35%, else 1; 0 bars
//! when nothing came for NOCOMM_MS.
//! The letter shows only the node's own status (setStatus): white = OK, black on yellow = degraded, black on
//! red = error, grey = not known.
class SignalWidget: public Widget {
public:
    static const unsigned long NOCOMM_MS = 500;

    void setChar(char c) { c_ = c; setNeedsFullRedraw(); }
    //! modulo: the sequence number wraps around at this value (8 for Monaco packets).
    void packetReceived(uint8_t seqnum, int modulo = 8);
    //! For a sender that numbers the packets to all its recipients in one sequence (a droid paired with several
    //! transmitters: each sees only some of the numbers), bars from the timing instead: maxGapMS is the longest
    //! time between two packets lately (Protocol::linkStats).
    void packetReceivedWithGap(unsigned long maxGapMS) { byGap_ = true; maxGapMS_ = maxGapMS; lastMs_ = millis(); }
    //! What the letter shows (STATUS_NA: not known). A reported status counts as not known once the node isn't heard
    //! any more. Nodes that never report one (the right remote) keep a white letter.
    void setStatus(bb::rmt::Telemetry::SubsysStatus status) { status_ = status; reportsStatus_ = true; }
    //! Inactive (e.g. nothing paired): letter grey, no bars.
    void setActive(bool active) { if(active != active_) { active_ = active; setNeedsFullRedraw(); } }
    void setNoComm() { lastMs_ = 0; }

    virtual Result draw();

protected:
    int bars();
    char c_ = '?';
    bool active_ = true;
    bool haveLast_ = false;
    uint8_t lastSeqnum_ = 0;
    unsigned long lastMs_ = 0;
    float loss_ = 0;             // smoothed loss fraction
    bool byGap_ = false;         // bars from maxGapMS_, not from loss_
    unsigned long maxGapMS_ = 0;
    int drawnBars_ = -1;
    bool reportsStatus_ = false;
    bb::rmt::Telemetry::SubsysStatus status_ = bb::rmt::Telemetry::STATUS_OK, drawnStatus_ = bb::rmt::Telemetry::STATUS_OK;
};

//! Battery: a battery symbol filled green / yellow (<= 40%) / red (<= 15%), no text.
//! Redraws only when the shown value (rounded to 5%) changes.
class BatteryWidget: public Widget {
public:
    void setLevel(float level);    // 0..1; NaN or negative shows as 0
    virtual Result draw();

protected:
    int percent_ = -1, drawnPercent_ = -2;
};

//! The current protocol as a small colored label: Monaco variants white on blue (ESP, XB, UDP, BLE), the
//! others in their own colors. Also covers types the remote never sends (SAT, DSSS), to make bugs visible.
class ProtocolIconWidget: public Widget {
public:
    void setType(bb::rmt::ProtocolType type) { if(type != type_) { type_ = type; setNeedsFullRedraw(); } }
    virtual Result draw();
    //! The badge for `type` (colours and label, e.g. "XB" on dark blue) in the given rectangle. Also the menu icons.
    static void drawBadge(bb::rmt::ProtocolType type, int x, int y, int width, int height);

protected:
    bb::rmt::ProtocolType type_ = bb::rmt::INVALID_PROTOCOL;
};

#endif // STATUSWIDGETS_H
