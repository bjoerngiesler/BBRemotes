#include "UI/Icons.h"
#include "UI/Display.h"
#include "UI/StatusWidgets.h"

// acc() picks an accent colour that contrasts with the background: the colour itself on a dark background, the
// foreground colour on a light one (the selected menu entry is drawn inverted).
static bool isLight(uint8_t c) {
    int r = (c >> 4) & 3, g = (c >> 2) & 3, b = c & 3;
    return 2 * r + 4 * g + b >= 9;
}
static uint8_t acc(uint8_t colour, uint8_t fg, uint8_t bg) { return isLight(bg) ? fg : colour; }

const Icon Icons::MIX = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    // two input blocks
    Display::display.rect(x, y, x+5, y+4, fg, false);
    Display::display.rect(x+10, y, x+15, y+4, fg, false);
    // routing into the mix operation
    Display::display.line(x+2, y+5, x+2, y+8, fg);
    Display::display.line(x+13, y+5, x+13, y+8, fg);
    Display::display.line(x+2, y+8, x+13, y+8, fg);
    Display::display.line(x+7, y+8, x+7, y+9, fg);
    // mix operation and output
    Display::display.circle(x+7, y+12, 2, acc(Display::LIGHTGREEN1, fg, bg), true);
    Display::display.line(x+7, y+15, x+7, y+17, fg);
}};

const Icon Icons::REMOTE_CONFIG = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    // three slider tracks, knobs at different positions
    Display::display.line(x, y+2, x+15, y+2, fg);
    Display::display.line(x, y+8, x+15, y+8, fg);
    Display::display.line(x, y+14, x+15, y+14, fg);
    Display::display.rect(x+3, y, x+6, y+4, fg, true);
    Display::display.rect(x+10, y+6, x+13, y+10, fg, true);
    Display::display.rect(x+6, y+12, x+9, y+16, fg, true);
}};

const Icon Icons::NETWORK = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    // links first, then the nodes on top
    Display::display.line(x+8, y+3, x+3, y+14, fg);
    Display::display.line(x+8, y+3, x+12, y+14, fg);
    Display::display.line(x+3, y+14, x+12, y+14, fg);
    Display::display.circle(x+8, y+3, 3, fg, true);
    Display::display.circle(x+3, y+14, 3, fg, true);
    Display::display.circle(x+12, y+14, 3, fg, true);
}};

const Icon Icons::PROTOCOLS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    // three stacked layers, top one filled
    Display::display.rect(x, y, x+15, y+4, fg, true);
    Display::display.rect(x, y+6, x+15, y+10, fg, false);
    Display::display.rect(x, y+12, x+15, y+16, fg, false);
}};

const Icon Icons::VARIABLES = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    Display::display.rect(x, y, x+15, y+17, fg, false);
    Display::display.text(x+2, y+4, acc(Display::YELLOW, fg, bg), "x=");
}};

// Lower 11 rows (y+7..y+17): the mode glyph.
static void drawPushButton(int x, int y, uint8_t fg) {
    Display::display.rect(x+4, y+9, x+11, y+12, fg, true);      // cap
    Display::display.rect(x+1, y+13, x+14, y+17, fg, false);    // housing
}

static void drawSwitch(int x, int y, uint8_t fg) {
    Display::display.rect(x, y+10, x+15, y+16, fg, false);      // track
    Display::display.circle(x+12, y+13, 2, fg, true);           // knob, on
}

// Upper 7 rows (y..y+6): double-headed arrow -- moving.
static void drawTranslation(int x, int y, uint8_t fg) {
    Display::display.line(x+1, y+3, x+14, y+3, fg);
    Display::display.line(x+1, y+3, x+4, y+0, fg);
    Display::display.line(x+1, y+3, x+4, y+6, fg);
    Display::display.line(x+14, y+3, x+11, y+0, fg);
    Display::display.line(x+14, y+3, x+11, y+6, fg);
}

// Upper 7 rows (y..y+6): clockwise rotation arrow.
static void drawRotation(int x, int y, uint8_t fg) {
    Display::display.circle(x+7, y+3, 3, fg, false);
    Display::display.line(x+10, y+3, x+8, y+1, fg);             // arrowhead on the right side, pointing down
    Display::display.line(x+10, y+3, x+12, y+1, fg);
}

const Icon Icons::BTN_IMMEDIATE = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawPushButton(x, y, fg); }};
const Icon Icons::BTN_TOGGLE = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawSwitch(x, y, fg); }};
const Icon Icons::BTN_IMMEDIATE_ROT = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawRotation(x, y, fg); drawPushButton(x, y, fg); }};
const Icon Icons::BTN_TOGGLE_ROT = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawRotation(x, y, fg); drawSwitch(x, y, fg); }};
const Icon Icons::BTN_IMMEDIATE_POS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawTranslation(x, y, fg); drawPushButton(x, y, fg); }};
const Icon Icons::BTN_TOGGLE_POS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawTranslation(x, y, fg); drawSwitch(x, y, fg); }};

const Icon* Icons::buttonIcon(bool toggle, bool incrementalRot, bool incrementalPos) {
    if(toggle) return incrementalRot ? &BTN_TOGGLE_ROT : (incrementalPos ? &BTN_TOGGLE_POS : &BTN_TOGGLE);
    return incrementalRot ? &BTN_IMMEDIATE_ROT : (incrementalPos ? &BTN_IMMEDIATE_POS : &BTN_IMMEDIATE);
}

const Icon Icons::BACK = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    // 2px thick shaft and arrowhead, tip at the left, vertically centered
    Display::display.line(x+2, y+8, x+15, y+8, fg);
    Display::display.line(x+2, y+9, x+15, y+9, fg);
    Display::display.line(x+2, y+8, x+8, y+2, fg);
    Display::display.line(x+3, y+8, x+9, y+2, fg);
    Display::display.line(x+2, y+9, x+8, y+15, fg);
    Display::display.line(x+3, y+9, x+9, y+15, fg);
}};

// ---- Menu icons
#define D Display::display

// A droid 9 wide, 13 high at (x, y): dome, body with a panel, eye.
static void drawMiniDroid(int x, int y, uint8_t fg, uint8_t bg, uint8_t eye) {
    D.circle(x+4, y+4, 4, fg, false);
    D.rect(x, y+4, x+8, y+12, bg, true);    // the dome's lower half goes away
    D.rect(x, y+4, x+8, y+12, fg, false);
    D.plot(x+6, y+2, eye);
}

const Icon Icons::DROID = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.circle(x+7, y+7, 6, fg, false);
    D.rect(x+1, y+7, x+13, y+15, bg, true);
    D.rect(x+1, y+7, x+13, y+15, fg, false);
    D.circle(x+9, y+4, 1, acc(Display::LIGHTBLUE1, fg, bg), true);   // eye
    D.rect(x+4, y+10, x+10, y+12, acc(Display::BLUE, fg, bg), true); // panel
    D.rect(x, y+16, x+3, y+17, fg, true);                            // feet
    D.rect(x+11, y+16, x+14, y+17, fg, true);
}};

const Icon Icons::DROIDS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    drawMiniDroid(x+6, y, fg, bg, acc(Display::LIGHTBLUE1, fg, bg));
    drawMiniDroid(x, y+5, fg, bg, acc(Display::LIGHTGREEN1, fg, bg));
}};

// Two remotes; `which`: 0 = both in colour, 1 = the left one, 2 = the right one (the other one dim).
static void drawRemotes(int x, int y, uint8_t fg, uint8_t bg, int which) {
    for(int i = 0; i < 2; i++) {
        int dx = i * 9;
        bool on = which == 0 || which == i + 1;
        uint8_t c = on ? fg : Display::GREY;
        D.rect(x+dx, y+1, x+dx+6, y+16, c, false);
        D.circle(x+dx+3, y+5, 2, on ? acc(Display::LIGHTBLUE1, fg, bg) : c, true);   // joystick
        D.rect(x+dx+2, y+10, x+dx+4, y+12, on ? acc(Display::YELLOW, fg, bg) : c, true);   // button
    }
}
const Icon Icons::REMOTES = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawRemotes(x, y, fg, bg, 0); }};
const Icon Icons::REMOTE_LEFT = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawRemotes(x, y, fg, bg, 1); }};
const Icon Icons::REMOTE_RIGHT = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) { drawRemotes(x, y, fg, bg, 2); }};

const Icon Icons::CHANNEL = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t w = acc(Display::YELLOW, fg, bg);
    D.line(x+7, y+5, x+7, y+16, fg);         // mast
    D.line(x+3, y+17, x+11, y+17, fg);       // base
    D.circle(x+7, y+5, 1, w, true);
    D.line(x+4, y+2, x+3, y+5, w); D.line(x+3, y+5, x+4, y+8, w);       // inner waves
    D.line(x+10, y+2, x+11, y+5, w); D.line(x+11, y+5, x+10, y+8, w);
    D.line(x+2, y+0, x+0, y+5, w); D.line(x+0, y+5, x+2, y+10, w);      // outer waves
    D.line(x+12, y+0, x+14, y+5, w); D.line(x+14, y+5, x+12, y+10, w);
}};

const Icon Icons::INFO = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.circle(x+7, y+8, 7, acc(Display::LIGHTBLUE1, fg, bg), false);
    D.text(x+5, y+4, fg, "i");
}};

const Icon Icons::RENAME = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t body = acc(Display::YELLOW, fg, bg);
    D.line(x+2, y+14, x+11, y+5, body);      // pencil, 3 px thick
    D.line(x+3, y+15, x+12, y+6, body);
    D.line(x+4, y+16, x+13, y+7, body);
    D.line(x+12, y+4, x+15, y+7, acc(Display::LIGHTRED1, fg, bg));    // eraser end
    D.line(x+1, y+17, x+2, y+14, fg);        // tip
    D.line(x+1, y+17, x+4, y+16, fg);
}};

const Icon Icons::KEY = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t gold = acc(Display::YELLOW, fg, bg);
    D.circle(x+4, y+8, 4, gold, false);      // bow
    D.line(x+8, y+8, x+15, y+8, gold);       // shaft
    D.line(x+8, y+9, x+15, y+9, gold);
    D.line(x+12, y+10, x+12, y+12, gold);    // bit
    D.line(x+15, y+10, x+15, y+13, gold);
}};

const Icon Icons::PAIR = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.rect(x, y+5, x+9, y+12, fg, false);
    D.rect(x+6, y+5, x+15, y+12, acc(Display::LIGHTGREEN1, fg, bg), false);
    D.line(x+6, y+8, x+9, y+8, fg);
    D.line(x+6, y+9, x+9, y+9, fg);
}};

const Icon Icons::UNPAIR = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.rect(x, y+5, x+5, y+12, fg, false);
    D.rect(x+10, y+5, x+15, y+12, fg, false);
    uint8_t red = acc(Display::LIGHTRED1, fg, bg);
    D.line(x+5, y+16, x+10, y+1, red);
    D.line(x+6, y+16, x+11, y+1, red);
}};

const Icon Icons::NEW = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t g = acc(Display::LIGHTGREEN1, fg, bg);
    D.rect(x+6, y+2, x+9, y+15, g, true);
    D.rect(x+1, y+7, x+14, y+10, g, true);
}};

const Icon Icons::COPY = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.rect(x, y+1, x+9, y+12, fg, false);
    D.rect(x+5, y+6, x+15, y+17, bg, true);
    D.rect(x+5, y+6, x+15, y+17, acc(Display::LIGHTBLUE2, fg, bg), false);
}};

const Icon Icons::DELETE = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t red = acc(Display::LIGHTRED1, fg, bg);
    D.rect(x+5, y, x+10, y+2, red, false);   // handle
    D.line(x+1, y+3, x+14, y+3, red);        // lid
    D.rect(x+3, y+5, x+12, y+17, red, false);
    D.line(x+6, y+8, x+6, y+14, red);
    D.line(x+9, y+8, x+9, y+14, red);
}};


const Icon Icons::BUTTONS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.circle(x+7, y+3, 2, acc(Display::YELLOW, fg, bg), true);
    D.circle(x+2, y+8, 2, acc(Display::LIGHTBLUE1, fg, bg), true);
    D.circle(x+12, y+8, 2, acc(Display::LIGHTRED1, fg, bg), true);
    D.circle(x+7, y+13, 2, acc(Display::LIGHTGREEN1, fg, bg), true);
}};

const Icon Icons::LED = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.circle(x+7, y+6, 5, acc(Display::YELLOW, fg, bg), true);
    D.rect(x+5, y+12, x+9, y+16, fg, false);
    D.line(x+5, y+14, x+9, y+14, fg);
}};

const Icon Icons::DEADBAND = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.circle(x+7, y+8, 7, fg, false);
    D.line(x+7, y+2, x+7, y+14, fg);
    D.line(x+1, y+8, x+13, y+8, fg);
    D.circle(x+7, y+8, 2, acc(Display::LIGHTRED1, fg, bg), true);
}};

const Icon Icons::ACTION = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t c = acc(Display::YELLOW, fg, bg);
    for(int d = 0; d < 2; d++) {             // 2 px thick
        D.line(x+10+d, y+1, x+4+d, y+9, c);
        D.line(x+4, y+9+d, x+11, y+9+d, c);
        D.line(x+11-d, y+9, x+5-d, y+17, c);
    }
}};

const Icon Icons::TOGGLE_ON = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t c = acc(Display::LIGHTGREEN1, fg, bg);
    D.rect(x+1, y+5, x+15, y+12, c, false);
    D.circle(x+11, y+8, 2, c, true);
}};

const Icon Icons::TOGGLE_OFF = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.rect(x+1, y+5, x+15, y+12, fg, false);
    D.circle(x+5, y+8, 2, fg, false);
}};

const Icon Icons::ESTOP = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    uint8_t ring = acc(Display::YELLOW, fg, bg);
    D.circle(x+7, y+8, 7, ring, true);
    D.circle(x+7, y+8, 5, bg, true);
    D.circle(x+7, y+8, 4, acc(Display::LIGHTRED1, fg, bg), true);
}};

const Icon Icons::HOLD = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {
    D.line(x+7, y+1, x+7, y+10, fg);         // arrow
    D.line(x+8, y+1, x+8, y+10, fg);
    D.line(x+4, y+7, x+7, y+10, fg);
    D.line(x+11, y+7, x+8, y+10, fg);
    D.rect(x+2, y+13, x+13, y+16, acc(Display::LIGHTBLUE1, fg, bg), true);   // the button
}};

// Droid types (DroidType), for droidIcon(). An unknown type gets DROID.
static const uint8_t ORANGE = TWOBITRGB_TO_COLOR(3, 1, 0);

static const Icon ICON_DIFFERENTIAL = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // R2
    D.circle(x+7, y+4, 4, fg, false);                                // dome
    D.rect(x+3, y+5, x+11, y+14, bg, true);
    D.rect(x+3, y+5, x+11, y+14, fg, false);                         // body
    D.rect(x+6, y+2, x+8, y+4, acc(Display::LIGHTBLUE1, fg, bg), true); // eye
    D.plot(x+7, y+3, bg);
    D.rect(x+6, y+8, x+8, y+11, acc(Display::LIGHTBLUE1, fg, bg), true);
    D.rect(x, y+6, x+1, y+15, fg, true);                             // legs
    D.rect(x+13, y+6, x+14, y+15, fg, true);
    D.rect(x, y+16, x+3, y+17, fg, true);                            // feet
    D.rect(x+11, y+16, x+14, y+17, fg, true);
}};

static const Icon ICON_BALANCING_1AXIS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // D-O
    D.circle(x+6, y+12, 5, fg, true);                                // wheel
    D.circle(x+6, y+12, 3, bg, true);
    D.circle(x+6, y+12, 1, acc(Display::LIGHTGREEN1, fg, bg), true); // hub
    D.line(x+3, y, x+3, y+6, fg);                                    // head: a cone, the narrow end in front
    D.line(x+3, y, x+14, y+2, fg);
    D.line(x+3, y+6, x+14, y+4, fg);
    D.line(x+14, y+2, x+14, y+4, fg);
    D.rect(x+10, y+2, x+11, y+4, acc(Display::LIGHTGREEN1, fg, bg), true);
    D.line(x+12, y+3, x+13, y+3, acc(Display::LIGHTGREEN1, fg, bg));
}};

static const Icon ICON_BALANCING_2AXIS = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // BB-8
    D.circle(x+7, y+4, 4, fg, false);                                // head
    D.rect(x+3, y+5, x+11, y+8, bg, true);
    D.circle(x+7, y+11, 6, fg, false);                               // ball
    D.circle(x+7, y+11, 3, acc(ORANGE, fg, bg), false);
    D.rect(x+8, y+2, x+9, y+3, acc(Display::LIGHTBLUE1, fg, bg), true);
}};

static const Icon ICON_LEGGED_2 = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // 2-legged
    D.rect(x+1, y+3, x+13, y+10, fg, false);                         // cabin
    D.rect(x+9, y+5, x+11, y+6, acc(Display::YELLOW, fg, bg), true);
    for(int i = 0; i < 2; i++) {                                     // legs, knees to the back
        int dx = i * 7;
        D.line(x+dx+3, y+11, x+dx+1, y+13, fg);
        D.line(x+dx+1, y+13, x+dx+3, y+16, fg);
        D.line(x+dx+2, y+17, x+dx+6, y+17, fg);
    }
}};

static const Icon ICON_LEGGED_4 = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // 4-legged
    D.rect(x, y+5, x+10, y+10, fg, false);                           // body
    D.rect(x+10, y+2, x+14, y+6, fg, true);                          // head
    D.rect(x+12, y+3, x+13, y+4, isLight(bg) ? bg : Display::RED, true);
    for(int i = 0; i < 4; i++) D.rect(x+i*3, y+11, x+i*3+1, y+(i%2 ? 15 : 17), fg, true);
}};

static const Icon ICON_HUMANOID = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // humanoid
    D.circle(x+7, y+2, 2, acc(Display::YELLOW, fg, bg), true);       // head
    D.rect(x+4, y+6, x+10, y+11, fg, true);                          // torso
    D.line(x+2, y+6, x+2, y+12, fg);                                 // arms
    D.line(x+12, y+6, x+12, y+12, fg);
    D.line(x+3, y+6, x+11, y+6, fg);
    D.rect(x+4, y+12, x+5, y+17, fg, true);                          // legs
    D.rect(x+9, y+12, x+10, y+17, fg, true);
}};

static const Icon ICON_VIRTUAL = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // simulator: a droid on a screen
    uint8_t c = acc(Display::LIGHTGREEN1, fg, bg);
    D.rect(x, y, x+14, y+13, fg, false);                             // screen
    D.line(x+7, y+14, x+7, y+16, fg);
    D.line(x+3, y+17, x+11, y+17, fg);
    D.circle(x+7, y+5, 3, c, false);                                 // a droid on it
    D.rect(x+4, y+5, x+10, y+11, bg, true);
    D.rect(x+4, y+5, x+10, y+11, c, false);
}};

static const Icon ICON_STEERED = { 16, 18, [](int x, int y, uint8_t fg, uint8_t bg) {   // mouse droid
    D.line(x+1, y+3, x+1, y+7, fg);                                  // top, sloping down to the front
    D.line(x+1, y+3, x+10, y+3, fg);
    D.line(x+10, y+3, x+14, y+7, fg);
    D.rect(x, y+7, x+14, y+13, fg, false);                           // body
    D.rect(x+11, y+9, x+12, y+10, acc(Display::YELLOW, fg, bg), true); // headlight
    D.circle(x+3, y+15, 2, fg, true);                                // wheels
    D.circle(x+11, y+15, 2, fg, true);
}};

const Icon* Icons::droidIcon(uint8_t droidType) {
    switch(droidType) {
    case bb::rmt::DROID_TYPE_DIFFERENTIAL: return &ICON_DIFFERENTIAL;
    case bb::rmt::DROID_TYPE_BALANCING_1AXIS: return &ICON_BALANCING_1AXIS;
    case bb::rmt::DROID_TYPE_BALANCING_2AXIS: return &ICON_BALANCING_2AXIS;
    case bb::rmt::DROID_TYPE_LEGGED_2: return &ICON_LEGGED_2;
    case bb::rmt::DROID_TYPE_LEGGED_4: return &ICON_LEGGED_4;
    case bb::rmt::DROID_TYPE_HUMANOID: return &ICON_HUMANOID;
    case bb::rmt::DROID_TYPE_VIRTUAL: return &ICON_VIRTUAL;
    case bb::rmt::DROID_TYPE_STEERED: return &ICON_STEERED;
    default: return &DROID;
    }
}

// Transport badges for the menus: 20 wide (three letters), 14 high, in an 18 high icon.
#define TRANSPORT_ICON(name, type) \
    static const Icon name = { 20, 18, [](int x, int y, uint8_t, uint8_t) { ProtocolIconWidget::drawBadge(type, x, y+2, 20, 14); }};
TRANSPORT_ICON(ICON_XBEE, bb::rmt::MONACO_XBEE)
TRANSPORT_ICON(ICON_ESPNOW, bb::rmt::MONACO_ESPNOW)
TRANSPORT_ICON(ICON_UDP, bb::rmt::MONACO_UDP)
TRANSPORT_ICON(ICON_BLE, bb::rmt::MONACO_BLE)
TRANSPORT_ICON(ICON_SPHERO, bb::rmt::SPHERO_BLE)
TRANSPORT_ICON(ICON_DROIDDEPOT, bb::rmt::DROIDDEPOT_BLE)
TRANSPORT_ICON(ICON_OTHER, bb::rmt::INVALID_PROTOCOL)

const Icon* Icons::transportIcon(bb::rmt::ProtocolType type) {
    switch(type) {
    case bb::rmt::MONACO_XBEE: return &ICON_XBEE;
    case bb::rmt::MONACO_ESPNOW: return &ICON_ESPNOW;
    case bb::rmt::MONACO_UDP: return &ICON_UDP;
    case bb::rmt::MONACO_BLE: return &ICON_BLE;
    case bb::rmt::SPHERO_BLE: return &ICON_SPHERO;
    case bb::rmt::DROIDDEPOT_BLE: return &ICON_DROIDDEPOT;
    default: return &ICON_OTHER;
    }
}
#undef D
