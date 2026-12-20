#if !defined(ICONS_H)
#define ICONS_H

#include "UI/Label.h"
#include <BBRTypes.h>

//! Icons for Labels and menu entries. All drawn with display primitives, see `Icon`.
namespace Icons {
    //! Stylized mix block diagram (two inputs routed into a mix operation, one output). 16x18, double text height.
    extern const Icon MIX;
    //! Three sliders with knobs: settings. 16x18.
    extern const Icon REMOTE_CONFIG;
    //! Three nodes connected in a triangle. 16x18.
    extern const Icon NETWORK;
    //! Stack of three layers: protocol stack. 16x18.
    extern const Icon PROTOCOLS;
    //! "x=" in a box: a node's parameters. 16x18.
    extern const Icon VARIABLES;
    //! Bold arrow pointing left: the "Back" entry of every menu. 16x18.
    extern const Icon BACK;

    //! Button modes, 16x18. Lower part: push button (immediate) or switch (toggle). The _ROT variants add a
    //! rotation arrow at the top, for the button that does incremental rotation.
    extern const Icon BTN_IMMEDIATE, BTN_TOGGLE, BTN_IMMEDIATE_ROT, BTN_TOGGLE_ROT, BTN_IMMEDIATE_POS, BTN_TOGGLE_POS;
    const Icon* buttonIcon(bool toggle, bool incrementalRot, bool incrementalPos = false);

    // Menu icons, 16x18. Coloured parts are drawn in the icon's colour on a dark background, and in the
    // foreground colour on a light one (the selected entry is drawn inverted), so they always contrast.
    extern const Icon DROID;      //!< a droid: dome, body, eye -- the current droid setup
    extern const Icon DROIDS;     //!< two droids: the stored droid setups
    extern const Icon REMOTES;    //!< two remotes with joysticks
    extern const Icon REMOTE_LEFT, REMOTE_RIGHT;   //!< the same, one of them in colour, the other dim
    extern const Icon CHANNEL;    //!< antenna with radio waves
    extern const Icon INFO;       //!< "i" in a circle
    extern const Icon RENAME;     //!< pencil
    extern const Icon PAIR;       //!< two chain links, joined
    extern const Icon UNPAIR;     //!< two chain links, apart, struck through
    extern const Icon NEW;        //!< plus
    extern const Icon COPY;       //!< two overlapping sheets
    extern const Icon DELETE;     //!< bin
    extern const Icon BUTTONS;    //!< four face buttons
    extern const Icon LED;        //!< light bulb
    extern const Icon KEY;        //!< a key: the password
    extern const Icon DEADBAND;   //!< joystick crosshair with the dead zone in the middle
    extern const Icon ACTION;     //!< lightning bolt: the droid's actions, and a trigger action
    extern const Icon TOGGLE_ON, TOGGLE_OFF;   //!< a slide switch, on (green, knob right) or off
    extern const Icon ESTOP;      //!< emergency stop button from above
    extern const Icon HOLD;       //!< an arrow pressing down on a button: an action that runs while held
    //! A droid of this type (bb::rmt::DroidType); DROID if the type is unknown. 16x18.
    const Icon* droidIcon(uint8_t droidType);
    //! Transport badge as in the bottom bar ("XB", "ESP", ...), 20x18.
    const Icon* transportIcon(bb::rmt::ProtocolType type);
};

#endif // ICONS_H
