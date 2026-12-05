/*
  SimBridgeCore.h -- shared by SimBridge (ESP-NOW, USB serial) and monaco_simbridge (UDP / SatBridge / BLE, WebSocket)

  Defines the bridge's inputs and default mixes (those of the D-O firmware, NewDODroid) and the text
  lines both bridges send to the PC:

    BBR <input>=<value> ...   after every control packet: all inputs, as computed by the mixes.
                              Values in [-1, 1] (buttons [0, 1]). The simulations read these.
    AX <L|R> <axis>=<value> ... before that: the raw axes of the packet as received, labelled with
                              Monaco Remotes' axis names, in [-1, 1] (UNIT_UNITY_CENTERED; buttons -1/1).
                              L = primary (left) remote, R = secondary (right). For working on mappings.
    BBR timeout               no data for 0.5 s.

  and parses the telemetry lines the PC sends back ("TEL speed=... pitch=... roll=... heading=...
  mode=... [batt=...]").
*/
#if !defined(SIMBRIDGECORE_H)
#define SIMBRIDGECORE_H

#include <LibBBRemotes.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

namespace simbridge {

using namespace bb::rmt;

struct InputDef {
    const char* name;
    AxisID axis;               // AXIS_INVALID: no default mix
    Interpolator interp;
};

// Same inputs as NewDODroid (DODroid.cpp), same order, with the default axis layout (BBRTypes.h); the secondary
// (right) remote's axes are + SECONDARY_ADD.
static const InputDef INPUTS[] = {
    {"turn",       AXIS_JOY_H,                   INTERP_LIN_CENTERED},
    {"vel",        AXIS_JOY_V,                   INTERP_LIN_CENTERED},
    {"headP",      AXIS_ROT_R,                   INTERP_LIN_CENTERED},
    {"headR",      AXIS_ROT_P,                   INTERP_LIN_CENTERED},     // as NewDODroid (was inverted, which turned the
    {"headH",      AXIS_ROT_H,                   INTERP_LIN_CENTERED},     // simulated head the other way than the droid's)
    {"nod",        AXIS_JOY_V + SECONDARY_ADD,   INTERP_LIN_CENTERED},
    {"vol",        AXIS_POT1,                    INTERP_LIN_POSITIVE},
    {"drvVel",     AXIS_BTN_JOY,                 INTERP_LIN_POSITIVE},
    {"drvPos",     AXIS_BTN_JOY + SECONDARY_ADD, INTERP_LIN_POSITIVE},
    {"headAnneal", AXIS_BTN3,                    INTERP_LIN_POSITIVE},
    {"playGreet",  AXIS_BTN1,                    INTERP_LIN_POSITIVE},
    {"playHappy",  AXIS_BTN2,                    INTERP_LIN_POSITIVE},
    {"playSad",    AXIS_BTN4,                    INTERP_LIN_POSITIVE},
    {"twitch1",    AXIS_BTN_L + SECONDARY_ADD,   INTERP_LIN_POSITIVE},
    {"twitch2",    AXIS_INVALID,                 INTERP_LIN_POSITIVE},
    {"twitch3",    AXIS_INVALID,                 INTERP_LIN_POSITIVE},
};
static const int NUM_INPUTS = sizeof(INPUTS) / sizeof(INPUTS[0]);
static float inputValues[NUM_INPUTS];

//! Adds all inputs with their default mixes to the receiver.
inline void setupInputs(Receiver* rx) {
    for(int i=0; i<NUM_INPUTS; i++) {
        if(INPUTS[i].axis == AXIS_INVALID) rx->addInput(INPUTS[i].name, inputValues[i]);
        else rx->addInput(INPUTS[i].name, inputValues[i], {INPUTS[i].axis, INPUTS[i].interp});
    }
    // Drive inputs only follow the remote once its stick was centered (after boot, a timeout or pairing).
    // The standard input names (INPUT_NAME_SPEED, ...) get this automatically; ours are custom.
    rx->setRequiresNeutralToArm(rx->inputWithName("vel"), true);
    rx->setRequiresNeutralToArm(rx->inputWithName("turn"), true);
}

//! Value of an input by name (0 if unknown).
inline float inputValue(const char* name) {
    for(int i=0; i<NUM_INPUTS; i++) if(!strcmp(INPUTS[i].name, name)) return inputValues[i];
    return 0;
}

//! "BBR turn=0.000 vel=0.123 ..." with all inputs. Returns the length.
inline int formatInputs(char* buf, size_t len) {
    int n = snprintf(buf, len, "BBR");
    for(int i=0; i<NUM_INPUTS && n < (int)len; i++) n += snprintf(buf + n, len - n, " %s=%.3f", INPUTS[i].name, inputValues[i]);
    return n;
}

//! "AX L JoyH=0.000 JoyV=0.512 ..." with the raw axes of a control packet. Returns the length.
inline int formatAxes(const MControlPacket& p, char* buf, size_t len) {
    int n = snprintf(buf, len, "AX %c", p.primary ? 'L' : 'R');
    for(int i=0; i<SECONDARY_ADD && n < (int)len; i++) n += snprintf(buf + n, len - n, " %s=%.3f", defaultAxisName(i), p.getAxis(i, UNIT_UNITY_CENTERED));
    return n;
}

//! Parses "TEL key=value ..." (modifies line). Returns false if it isn't a telemetry line.
inline bool parseTelemetry(char* line, Telemetry& t) {
    if(strncmp(line, "TEL ", 4) != 0) return false;
    t = Telemetry{};
    t.batteryStatus = Telemetry::STATUS_NA;
    t.driveStatus = t.servoStatus = t.overallStatus = Telemetry::STATUS_OK;
    t.driveMode = Telemetry::DRIVE_VEL;
    for(char* tok = strtok(line + 4, " "); tok != nullptr; tok = strtok(nullptr, " ")) {
        char* eq = strchr(tok, '=');
        if(eq == nullptr) continue;
        *eq = 0;
        float v = atof(eq + 1);
        if(!strcmp(tok, "speed")) t.speed = v;
        else if(!strcmp(tok, "pitch")) t.imuPitch = v;
        else if(!strcmp(tok, "roll")) t.imuRoll = v;
        else if(!strcmp(tok, "heading")) t.imuHeading = v;
        else if(!strcmp(tok, "mode")) t.driveMode = (Telemetry::DriveMode)constrain(int(v), 0, 7);
        else if(!strcmp(tok, "batt")) { t.batteryVoltage = v; t.batteryStatus = Telemetry::STATUS_OK; }
    }
    return true;
}

} // namespace simbridge

#endif // SIMBRIDGECORE_H
