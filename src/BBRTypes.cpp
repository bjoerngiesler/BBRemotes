#include "BBRTypes.h"
#include <inttypes.h>

using namespace bb;
using namespace bb::rmt;

void MaxlenString::zero() {
    for(unsigned int i=0; i<NAME_MAXLEN; i++) buf[i]=0;
}

MaxlenString& MaxlenString::operator=(const std::string& str) {
    unsigned int l = str.size();
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        if(i<l) buf[i]=str[i];
        else buf[i]=0;
    }
    return *this;
}

MaxlenString& MaxlenString::operator=(const String& str) {
    unsigned int l = str.length();
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        if(i<l) buf[i]=str[i];
        else buf[i]=0;
    }
    return *this;
}

MaxlenString& MaxlenString::operator=(const char *str) {
    unsigned int l = strlen(str);
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        if(i<l) buf[i]=str[i];
        else buf[i]=0;
    }
    return *this;
}

MaxlenString::operator std::string() const {
    char retbuf[NAME_MAXLEN+1];
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        retbuf[i]=buf[i];
    }
    retbuf[NAME_MAXLEN] = 0;

    return std::string(retbuf);
}

MaxlenString::operator String() const {
    char retbuf[NAME_MAXLEN+1];
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        retbuf[i]=buf[i];
    }
    retbuf[NAME_MAXLEN] = 0;

    return String(retbuf);
}

bool MaxlenString::operator==(const std::string& other) const {
    unsigned int l = other.size();
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        if(i<l && buf[i]!=other[i]) return false;
        else if(i>=l && buf[i]!=0) return false;
    }
    return true;
}
    
bool MaxlenString::operator==(const String& other) const {
    unsigned int l = other.length();
    for(unsigned int i=0; i<NAME_MAXLEN; i++) {
        if(i<l && buf[i]!=other[i]) return false;
        else if(i>=l && buf[i]!=0) return false; 
    }
    return true;
}

uint32_t NodeAddr::addrHi() const { 
    return byte[4] | (byte[5]<<8) | (byte[6]<<16) | (byte[7])<<24; 
}

uint32_t NodeAddr::addrLo() const { 
    return byte[0] | (byte[1]<<8) | (byte[2]<<16) | (byte[3])<<24; 
}

bool NodeAddr::isZero() const { 
    for(int i=0; i<8; i++) if(byte[i] != 0) return false;
    return true;
}
bool NodeAddr::operator==(const NodeAddr& other) const { 
    for(int i=0; i<8; i++) if(byte[i] != other.byte[i]) return false;
    return true;
}
bool NodeAddr::operator!=(const NodeAddr& other) const { 
    for(int i=0; i<8; i++) if(byte[i] != other.byte[i]) return true;
    return false;
}

void NodeAddr::fromXBeeAddress(uint32_t addrHi, uint32_t addrLo) {
    byte[0] = addrLo & 0xff;
    byte[1] = (addrLo>>8) & 0xff;
    byte[2] = (addrLo>>16) & 0xff;
    byte[3] = (addrLo>>24) & 0xff;
    byte[4] = addrHi & 0xff;
    byte[5] = (addrHi>>8) & 0xff;
    byte[6] = (addrHi>>16) & 0xff;
    byte[7] = (addrHi>>24) & 0xff;
    //for(int i=0; i<8; i++) printf("%x:", byte[i]);
    //printf("\n");
}

void NodeAddr::fromMACAddress(const uint8_t addr[6]) {
    for(int i=0; i<6; i++) byte[i] = addr[i];
    byte[6] = byte[7] = 0;
}

void NodeAddr::fromIPAddress(const uint8_t ip[4], uint16_t p) {
    for(int i=0; i<4; i++) byte[i] = ip[i];
    byte[4] = p >> 8;
    byte[5] = p & 0xff;
    byte[6] = UDP_MARKER0;
    byte[7] = UDP_MARKER1;
}

bool NodeAddr::isIPAddress() const {
    return byte[6] == UDP_MARKER0 && byte[7] == UDP_MARKER1;
}

uint16_t NodeAddr::port() const {
    return isIPAddress() ? (uint16_t(byte[4]) << 8) | byte[5] : 0;
}

void NodeAddr::fromString(const std::string& str) {
    unsigned int ip[4], p;
    char rest;
    if(sscanf(str.c_str(), "%u.%u.%u.%u:%u%c", &ip[0], &ip[1], &ip[2], &ip[3], &p, &rest) == 5 &&
       ip[0] < 256 && ip[1] < 256 && ip[2] < 256 && ip[3] < 256 && p < 65536) { // UDP address, as written by toString()
        uint8_t b[4] = {uint8_t(ip[0]), uint8_t(ip[1]), uint8_t(ip[2]), uint8_t(ip[3])};
        fromIPAddress(b, uint16_t(p));
    } else if(str.length() == 17 && 
        str[2] == ':' && str[5] == ':' && str[8] == ':' && str[11] == ':' && str[14] == ':') { // MAC address
        // Scan into full-size unsigned ints -- %x writes an unsigned int, not a byte.
        unsigned int v[6];
        if(sscanf(str.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6) {
            uint8_t m[6];
            for(int i=0; i<6; i++) m[i] = uint8_t(v[i]);
            fromMACAddress(m);
        } else {
            for(int i=0; i<8; i++) byte[i] = 0;
        }
    } else if(str.length() == 17 && str[8] == ':' && str[2] != ':') { // XBee address, as written by toString()
        uint32_t hi, lo;
        if(sscanf(str.c_str(), "%" SCNx32 ":%" SCNx32, &hi, &lo) == 2) {
            fromXBeeAddress(hi, lo);
        } else {
            for(int i=0; i<8; i++) byte[i] = 0;
        }
    } else {
        for(int i=0; i<8; i++) byte[i] = 0;
    }
}

std::string NodeAddr::toString() const {
    char buf[24] = "";
    if(isIPAddress()) {
        sprintf(buf, "%u.%u.%u.%u:%u", byte[0], byte[1], byte[2], byte[3], (unsigned int)port());
    } else if(byte[6] == 0 && byte[7] == 0) {
        sprintf(buf, "%02x:%02x:%02x:%02x:%02x:%02x", byte[0], byte[1], byte[2], byte[3], byte[4], byte[5]);
    } else {
        // Zero-padded, so the result always has 17 characters and fromString() can read it back.
        sprintf(buf, "%08" PRIx32 ":%08" PRIx32, addrHi(), addrLo());
    }
    return buf;
}

// Lexicographic ordering -- must be a strict weak ordering since NodeAddr is used as std::map key.
bool bb::rmt::operator<(const NodeAddr& a1, const NodeAddr& a2) {
    for(uint8_t i = 0; i<8; i++) {
        if(a1.byte[i] != a2.byte[i]) return a1.byte[i] < a2.byte[i];
    }
    return false;
}

// Standard CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320). Bitwise to save flash; only used on load/store.
const char* bb::rmt::droidTypeName(uint8_t type) {
    static const char* names[] = {"unknown", "differential (R2 type)", "balancing, 1 axis (D-O type)", "balancing, 2 axes (BB-8 type)",
                                  "2-legged", "4-legged", "humanoid", "virtual (simulator)",
                                  "steered (mouse droid type)"};
    static_assert(sizeof(names) / sizeof(names[0]) == DROID_TYPE_COUNT, "droidTypeName: one name per DroidType");
    return type < DROID_TYPE_COUNT ? names[type] : "unknown";
}

bool bb::rmt::isValidPackedName(const std::string& name, uint8_t maxLen) {
    if(name.empty() || name.size() > maxLen) return false;
    for(char c: name) {
        if(!((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_')) return false;
    }
    return true;
}

uint32_t bb::rmt::crc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xffffffff;
    while(len--) {
        crc ^= *data++;
        for(uint8_t k=0; k<8; k++) crc = (crc >> 1) ^ (0xedb88320 & (0 - (crc & 1)));
    }
    return ~crc;
}

uint32_t StorageBlock::computeCRC() const {
    return crc32((const uint8_t*)this, sizeof(StorageBlock) - sizeof(crc));
}

void StorageBlock::seal() {
    version = StorageDirectory::STORAGE_VERSION;
    crc = computeCRC();
}

bool StorageBlock::isValid(const char** reason) const {
    const char* r = nullptr;
    if(crc != computeCRC()) r = "CRC mismatch (corrupted data)";
    else if(version != StorageDirectory::STORAGE_VERSION) r = "storage format version mismatch";
    else if(numPairedNodes > MAX_NUM_NODES) r = "paired node count out of range";
    else if(numMappings > MAX_NUM_MAPPINGS) r = "mapping count out of range";

    if(reason != nullptr) *reason = r;
    return r == nullptr;
}

uint32_t StorageDirectory::computeCRC() const {
    return crc32((const uint8_t*)this, sizeof(StorageDirectory) - sizeof(crc));
}

void StorageDirectory::initialize() {
    memset((void*)this, 0, sizeof(StorageDirectory));
    seal();
}

void StorageDirectory::seal() {
    magic = STORAGE_MAGIC;
    version = STORAGE_VERSION;
    blockSize = sizeof(StorageBlock);
    numSlots = MAX_NUM_PROTOCOLS;
    crc = computeCRC();
}

bool StorageDirectory::isValid(const char** reason) const {
    const char* r = nullptr;
    if(magic != STORAGE_MAGIC) r = "no BBRemotes storage signature (empty, or written by an older library version)";
    else if(version != STORAGE_VERSION) r = "storage format version mismatch";
    else if(blockSize != sizeof(StorageBlock)) r = "storage block size mismatch (storage limits changed)";
    else if(numSlots != MAX_NUM_PROTOCOLS) r = "storage slot count mismatch (storage limits changed)";
    else if(crc != computeCRC()) r = "CRC mismatch (corrupted data)";

    if(reason != nullptr) *reason = r;
    return r == nullptr;
}

int StorageDirectory::findSlot(const std::string& name) const {
    if(name.empty()) return -1;
    for(int i=0; i<MAX_NUM_PROTOCOLS; i++) if(slotName[i] == name) return i;
    return -1;
}

int StorageDirectory::freeSlot() const {
    for(int i=0; i<MAX_NUM_PROTOCOLS; i++) if(slotName[i] == std::string()) return i;
    return -1;
}

unsigned int StorageDirectory::numUsed() const {
    unsigned int n = 0;
    for(int i=0; i<MAX_NUM_PROTOCOLS; i++) if(!(slotName[i] == std::string())) n++;
    return n;
}

static const char* const DEFAULT_AXIS_NAMES[NUM_DEFAULT_AXES] = {
    "JoyH", "JoyV", "RotR", "RotP", "RotH", "AccX", "AccY", "AccZ", "Pot1", "Pot2",
    "Batt", "Btn1", "Btn2", "Btn3", "Btn4", "BtnJoy", "BtnL", "BtnR", "BtnConf"
};

const char* bb::rmt::defaultAxisName(AxisID axis) {
    if(axis == AXIS_INVALID) return "";
    if(axis >= SECONDARY_ADD) axis -= SECONDARY_ADD;
    return axis < NUM_DEFAULT_AXES ? DEFAULT_AXIS_NAMES[axis] : "";
}

float bb::rmt::defaultAxisRestValue(AxisID axis) {
    if(axis == AXIS_INVALID) return 0;
    if(axis >= SECONDARY_ADD) axis -= SECONDARY_ADD;
    return (axis >= AXIS_BTN1 && axis <= AXIS_BTN_CONF) ? 0.0f : 0.5f;
}

bool bb::rmt::isDriveInputName(const std::string& name) {
    for(const char* drive: {INPUT_NAME_SPEED, INPUT_NAME_TURN_RATE, INPUT_NAME_X, INPUT_NAME_Y, INPUT_NAME_SPEEDY, INPUT_NAME_DOME_RATE}) {
        if(name == drive) return true;
    }
    return false;
}

bool bb::rmt::mixMovesAtRest(const AxisMix& mix, float tolerance) {
    if(!mix.isValid()) return false;
    float v = mix.restValue();
    return v > tolerance || v < -tolerance;
}

float AxisMix::restValue() const {
    return compute(defaultAxisRestValue(axis1), 0, 1, defaultAxisRestValue(axis2), 0, 1);
}

AxisMix::AxisMix() { 
    interp1 = INTERP_ZERO;
    interp2 = INTERP_ZERO;
    axis1 = AXIS_INVALID; 
    axis2 = AXIS_INVALID;
    mixType = MIX_NONE;
}

AxisMix::AxisMix(AxisID ax1, Interpolator ip1, AxisID ax2, Interpolator ip2, MixType mix) { 
    axis1 = ax1; interp1 = ip1;
    axis2 = ax2; interp2 = ip2;
    mixType = mix;
}

bool AxisMix::isValid() const { 
    // A single-axis mix (axis2 invalid, MIX_NONE) is perfectly valid -- that's the common case.
    return axis1 != AXIS_INVALID || axis2 != AXIS_INVALID; 
}

// Clamp to [0, 1]; NaN (e.g. min == max) becomes 0. Without this, out-of-range input matched none of the
// interpolation segments and reused the previous axis's interpolation values.
static float clampFrac(float frac) {
    if(!(frac >= 0)) return 0;
    if(frac > 1) return 1;
    return frac;
}

float AxisMix::compute(float a1, float min1, float max1, float a2, float min2, float max2) const {
    float i0=0, i1=0, frac=0, b1=0, b2=0;
    
    if(axis1 == AXIS_INVALID && axis2 == AXIS_INVALID) return 0;

    frac = (a1-min1)/(max1-min1);
    frac = clampFrac(frac);
    if(frac >= 0 && frac <= 0.25f) {
        i0 = float(interp1.i0)/100.0f;
        i1 = float(interp1.i25)/100.0f;
        frac = frac * 4;
    } else if(frac > 0.25f && frac <= 0.5f) {
        i0 = float(interp1.i25)/100.0f;
        i1 = float(interp1.i50)/100.0f;
        frac = (frac-0.25f)*4;
    } else if(frac > 0.5f && frac <= 0.75f) {
        i0 = float(interp1.i50)/100.0f;
        i1 = float(interp1.i75)/100.0f;
        frac = (frac-0.5f)*4;
    } else if(frac > 0.75f && frac <= 1) {
        i0 = float(interp1.i75)/100.0f;
        i1 = float(interp1.i100)/100.0f;
        frac = (frac-0.75f)*4;
    }
    b1 = i0 + (i1-i0)*frac;

    frac = (a2-min2)/(max2-min2);
    frac = clampFrac(frac);
    if(frac >= 0 && frac <= 0.25f) {
        i0 = float(interp2.i0)/100.0f;
        i1 = float(interp2.i25)/100.0f;
        frac = frac * 4;
    } else if(frac > 0.25f && frac <= 0.5f) {
        i0 = float(interp2.i25)/100.0f;
        i1 = float(interp2.i50)/100.0f;
        frac = (frac-0.25f)*4;
    } else if(frac > 0.5f && frac <= 0.75f) {
        i0 = float(interp2.i50)/100.0f;
        i1 = float(interp2.i75)/100.0f;
        frac = (frac-0.5f)*4;
    } else if(frac > 0.75f && frac <= 1) {
        i0 = float(interp2.i75)/100.0f;
        i1 = float(interp2.i100)/100.0f;
        frac = (frac-0.75f)*4;
    }
    b2 = i0 + (i1-i0)*frac;

    // we capture the case of both invalid at the beginning of the function
    if(axis1 == AXIS_INVALID) return b2;
    if(axis2 == AXIS_INVALID) return b1;

    switch(mixType) {
    case MIX_ADD:
        return b1+b2;
        break;
    case MIX_MULT:
        return b1*b2;
        break;
    case MIX_NONE:
    default:
        return b1;
        break;
    }
}

