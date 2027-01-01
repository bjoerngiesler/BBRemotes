#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_COMMERCIAL_BLE

#include "BBRDroidDepotTransmitter.h"
#include "BBRDroidDepotProtocol.h"
#include <string>
#include <vector>

using namespace bb;
using namespace bb::rmt;

DroidDepotTransmitter::DroidDepotTransmitter(DroidDepotProtocol *proto): TransmitterBase<DroidDepotProtocol>(proto) {
    // If we're already paired (e.g. loaded from storage), make sure there are mixes -- but don't overwrite
    // stored ones. If we're not paired yet, DroidDepotProtocol::pairWith() sets the defaults.
    if(proto->pairedNodes().size() == 1) {
        MixManager& mgr = proto->mixManager();
        if(mgr.numMixes() == 0) setDefaultMixes(mgr);
    }
}

void DroidDepotTransmitter::setDefaultMixes(MixManager& mgr) {
    mgr.setMix(DroidDepotProtocol::INPUT_TURN,     AxisMix(AXIS_JOY_H, INTERP_LIN_CENTERED_INV));
    mgr.setMix(DroidDepotProtocol::INPUT_SPEED,      AxisMix(AXIS_JOY_V, INTERP_LIN_CENTERED));
    mgr.setMix(DroidDepotProtocol::INPUT_DOME,      AxisMix(AXIS_ROT_R, INTERP_LIN_CENTERED));
    mgr.setMix(DroidDepotProtocol::INPUT_SOUND1,    AxisMix(AXIS_BTN1, INTERP_LIN_POSITIVE));
    mgr.setMix(DroidDepotProtocol::INPUT_SOUND2,    AxisMix(AXIS_BTN2, INTERP_LIN_POSITIVE));
    mgr.setMix(DroidDepotProtocol::INPUT_SOUND3,    AxisMix(AXIS_BTN3, INTERP_LIN_POSITIVE));
    mgr.setMix(DroidDepotProtocol::INPUT_ACCESSORY, AxisMix(AXIS_BTN4, INTERP_LIN_POSITIVE));
}

bool DroidDepotTransmitter::transmit() {
    const MixManager& mgr = protocol_->mixManager();
    //mgr.printDescription();
    for(int i=0; i<DroidDepotProtocol::NUM_INPUTS; i++) {
        if(!mgr.hasMixForInput(i)) {
            inputVals_[i] = 0;
            continue;
        }

        inputVals_[i] = computeMix(mgr.mixForInput(i));
    }

    // Speed and turn are each in [-1, 1], so their sum and difference are in [-2, 2]. Clamp, or the
    // power bytes below overflow at full speed plus full turn.
    // Turn at TURN_SCALE: the full differential was uncontrollable (tested on the Deck).
    float turn = inputVals_[DroidDepotProtocol::INPUT_TURN] * TURN_SCALE;
    float mot0 = constrain(inputVals_[DroidDepotProtocol::INPUT_SPEED]-turn, -1.0f, 1.0f);
    float mot1 = constrain(inputVals_[DroidDepotProtocol::INPUT_SPEED]+turn, -1.0f, 1.0f);
    float dome = inputVals_[DroidDepotProtocol::INPUT_DOME];

    uint8_t mot0DirByte = (mot0 < 0 ? 0x80 : 0x00) | 0;
    uint8_t mot1DirByte = (mot1 < 0 ? 0x80 : 0x00) | 1;
    uint8_t mot2DirByte = (dome > 0 ? 0x80 : 0x00) | 2;   // reversed: positive (stick right) turns the dome right (tested on the Deck)
    uint8_t mot0PowerByte = fabs(mot0)*255;
    uint8_t mot1PowerByte = fabs(mot1)*255;
    uint8_t mot2PowerByte = fabs(dome) > 0.1f ? DOME_POWER : 0x0;   // the dome motor only on or off
    //bb::rmt::printf("mot0: %f mot1: %f dome: %f 0x%x 0x%x\n", mot0, mot1, dome, mot2DirByte, mot2PowerByte);

    uint8_t motCmd[] = {0x29, 0x42, 0x05, 0x46, mot0DirByte, mot0PowerByte, 0x01, 0x2C, 0x00, 0x00,
                          0x29, 0x42, 0x05, 0x46, mot1DirByte, mot1PowerByte, 0x01, 0x2C, 0x00, 0x00,
                          0x29, 0x42, 0x05, 0x46, mot2DirByte, mot2PowerByte, 0x01, 0x2C, 0x00, 0x00};

    // One write per motor command: 10 bytes fit a write without response at the minimum MTU (23 -> 20 bytes
    // payload). All three in one 30-byte write became a long write with response there -- ~100 ms blocking per
    // packet, and the droid didn't act on it.
    for(int i=0; i<3; i++) protocol_->transmitCommand(motCmd + 10*i, 10);

    for(uint8_t i=0; i<3; i++) {
        if(soundPressed_[i] == false && inputVals_[DroidDepotProtocol::INPUT_SOUND1+i] > 0.5f) {
            bb::rmt::printf("Playing sound %d\n", i);
            soundPressed_[i] = true;
            uint8_t sndCmd[] = {0x27, 0x42, 0x0F, 0x44, 0x44, 0x00, 0x1F, 0x00, 0x27, 0x42, 0x0F, 0x44, 0x44, 0x00, 0x18, i};
            protocol_->transmitCommand(sndCmd, 8);       // two commands, one write each (see above)
            protocol_->transmitCommand(sndCmd + 8, 8);
        } else if(inputVals_[DroidDepotProtocol::INPUT_SOUND1+i] <= 0.5f) soundPressed_[i] = false; // released
    }

    return true;
}


#endif // BBR_HAS_COMMERCIAL_BLE