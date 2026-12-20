#include "UI/StatusWidgets.h"
#include "UI/Display.h"
#include <math.h>

void SignalWidget::packetReceived(uint8_t seqnum, int modulo) {
    int missed = 0;
    if(haveLast_ && modulo > 0) {
        int diff = (int(seqnum) - int(lastSeqnum_) + modulo) % modulo;
        if(diff > 1) missed = diff - 1;
    }
    // exponential smoothing over roughly the last 20 packets
    float lossNow = float(missed) / float(missed + 1);
    loss_ = 0.95f * loss_ + 0.05f * lossNow;
    lastSeqnum_ = seqnum;
    haveLast_ = true;
    lastMs_ = millis();
}

int SignalWidget::bars() {
    if(!active_ || lastMs_ == 0 || millis() - lastMs_ > NOCOMM_MS) return 0;
    if(byGap_) {   // telemetry comes every 40 ms (25 Hz); Wi-Fi delays a packet by 100 ms now and then
        if(maxGapMS_ < 150) return 4;
        if(maxGapMS_ < 250) return 3;
        if(maxGapMS_ < 400) return 2;
        return 1;
    }
    if(loss_ < 0.05f) return 4;
    if(loss_ < 0.15f) return 3;
    if(loss_ < 0.35f) return 2;
    return 1;
}

Result SignalWidget::draw() {
    int b = bars();
    using bb::rmt::Telemetry;
    Telemetry::SubsysStatus status = (reportsStatus_ && b == 0) ? Telemetry::STATUS_NA : status_;   // too old to be true
    bool letterChanged = needsFullRedraw_ || status != drawnStatus_;
    if(!letterChanged && b == drawnBars_) return RES_OK;

    if(needsFullRedraw_) {
        Display::display.rect(x_, y_, x_ + width_ - 1, y_ + height_ - 1, Display::BLACK, true);
        needsFullRedraw_ = false;
        drawnBars_ = -1;
    }

    if(letterChanged) {
        uint8_t fg = Display::GREY, bg = Display::BLACK;
        if(active_) switch(status) {
        case Telemetry::STATUS_OK:       fg = Display::WHITE; break;
        case Telemetry::STATUS_DEGRADED: fg = Display::BLACK; bg = Display::YELLOW; break;
        case Telemetry::STATUS_ERROR:    fg = Display::BLACK; bg = Display::RED; break;
        default: break;
        }
        Display::display.rect(x_, y_ + 1, x_ + Display::CHAR_WIDTH - 1, y_ + height_ - 2, bg, true);
        Display::display.text(x_, y_ + 1, fg, String(c_));
        drawnStatus_ = status;
    }
    if(b == drawnBars_) return RES_OK;

    uint8_t col = b >= 3 ? Display::GREEN : (b == 2 ? Display::YELLOW : Display::RED);
    int bottom = y_ + height_ - 2;
    for(int i=0; i<4; i++) {
        int bh = 2 + i*2, bx = x_ + Display::CHAR_WIDTH + 2 + i*4;
        Display::display.rect(bx, bottom - bh, bx + 2, bottom, i < b ? col : Display::GREY, true);
    }
    drawnBars_ = b;
    return RES_OK;
}

void BatteryWidget::setLevel(float level) {
    if(!(level > 0)) level = 0;          // also catches NaN
    if(level > 1) level = 1;
    // 5% steps with hysteresis: ADC noise around a step boundary made it redraw (several ms over the UART) all the time
    if(percent_ >= 0 && fabsf(level * 100 - percent_) < 4) return;
    percent_ = int(roundf(level * 20)) * 5;
}

Result BatteryWidget::draw() {
    if(!needsFullRedraw_ && percent_ == drawnPercent_) return RES_OK;
    if(needsFullRedraw_) {
        // our part of the top bar's separator line (the title label draws the rest)
        Display::display.hline(x_, y_ + height_, width_, frameCol_);
        needsFullRedraw_ = false;
    }

    // layout from the right: nub (2px), body 7 high over the rest of the width, 1px gap to the title
    int bx2 = x_ + width_ - 4, bx1 = x_ + 1;
    int by1 = y_ + (height_ - 7)/2, by2 = by1 + 6;
    Display::display.rect(x_, y_, x_ + width_ - 1, y_ + height_ - 1, Display::BLACK, true);

    Display::display.rect(bx1, by1, bx2, by2, Display::WHITE, false);
    Display::display.rect(bx2 + 1, by1 + 2, bx2 + 2, by2 - 2, Display::WHITE, true);
    uint8_t col = percent_ > 40 ? Display::GREEN : (percent_ > 15 ? Display::YELLOW : Display::RED);
    int fillW = (bx2 - bx1 - 3) * (percent_ < 0 ? 0 : percent_) / 100;
    if(fillW > 0) Display::display.rect(bx1 + 2, by1 + 2, bx1 + 2 + fillW, by2 - 2, col, true);

    drawnPercent_ = percent_;
    return RES_OK;
}

Result ProtocolIconWidget::draw() {
    if(!needsFullRedraw_) return RES_OK;
    needsFullRedraw_ = needsContentsRedraw_ = false;
    drawBadge(type_, x_, y_, width_, height_);
    return RES_OK;
}

void ProtocolIconWidget::drawBadge(bb::rmt::ProtocolType type, int x, int y, int width, int height) {
    using namespace bb::rmt;
    const char* label = "--";
    uint8_t bg = Display::BLACK, fg = Display::GREY, frame = Display::GREY;
    const uint8_t MONACO_BG = Display::DARKBLUE;
    switch(type) {
    case MONACO_ESPNOW:  label = "ESP"; bg = MONACO_BG; fg = Display::WHITE; frame = Display::LIGHTBLUE2; break;
    case MONACO_XBEE:    label = "XB";  bg = MONACO_BG; fg = Display::WHITE; frame = Display::LIGHTBLUE2; break;
    case MONACO_UDP:     label = "UDP"; bg = MONACO_BG; fg = Display::WHITE; frame = Display::LIGHTBLUE2; break;
    case MONACO_BLE:     label = "BLE"; bg = MONACO_BG; fg = Display::WHITE; frame = Display::LIGHTBLUE2; break;
    case SPHERO_BLE:     label = "SPH"; bg = Display::GREY; fg = Display::WHITE; frame = Display::LIGHTGREY; break;
    case DROIDDEPOT_BLE: label = "DD";  bg = Display::DARKRED; fg = Display::WHITE; frame = Display::LIGHTRED1; break;
    case MONACO_SAT:     label = "SAT"; bg = Display::DARKYELLOW; fg = Display::BLACK; frame = Display::YELLOW; break;
    case SPEKTRUM_DSSS:  label = "DSM"; bg = Display::DARKYELLOW; fg = Display::BLACK; frame = Display::YELLOW; break;
    default: break;
    }

    int x2 = x + width - 1, y2 = y + height - 1;
    Display::display.rect(x, y, x2, y2, bg, true);
    Display::display.rect(x, y, x2, y2, frame, false);
    int tx = x + (width - int(strlen(label)) * Display::CHAR_WIDTH) / 2;
    Display::display.text(tx, y + (height - Display::CHAR_HEIGHT + 1) / 2, fg, label);
}
