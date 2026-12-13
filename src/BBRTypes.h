#if !defined(BBRTYPES_H)
#define BBRTYPES_H

#include <sys/types.h>
#include <string>
#include <vector>
#include <Arduino.h>

#include "BBRConfig.h"
#include "BBRUtils.h"

namespace bb {
namespace rmt {

//! Node address struct. Handles 64bit XBee addresses, 48bit ESPnow or Bluetooth addresses, and 32bit IP addresses.
struct BBR_PACKED NodeAddr {
    uint8_t byte[8];

    uint32_t addrHi() const;
    uint32_t addrLo() const;

    bool isZero() const;
    bool operator==(const NodeAddr& other) const;
    bool operator!=(const NodeAddr& other) const;

    void fromXBeeAddress(uint32_t addrHi, uint32_t addrLo);
    void fromMACAddress(const uint8_t addr[6]);

    //! UDP: IPv4 address (bytes in network order, e.g. {192,168,1,5}) and port. Stored as
    //! byte[0..3] = IP, byte[4..5] = port (big endian), byte[6..7] = UDP_MARKER.
    void fromIPAddress(const uint8_t ip[4], uint16_t port);
    bool isIPAddress() const;
    uint16_t port() const;
    static const uint8_t UDP_MARKER0 = 0x55, UDP_MARKER1 = 0xff; // XBee addresses never start with 0xff55

    void fromString(const std::string& str);

    std::string toString() const;
};
bool operator<(const NodeAddr& a1, const NodeAddr& a2);

/**
 * Protocol types. The value is stored on the boards with each protocol, so it never changes once used.
 * The letters are the library's; protocols from outside the library pick a value of their own and register
 * it with `ProtocolFactory::registerProtocol()` (use the digits '0'..'9' and punctuation, which the library
 * leaves free), e.g. `ProtocolType('7')`.
 */
enum ProtocolType {
    MONACO_XBEE       = 'X',
    MONACO_ESPNOW     = 'E',
    MONACO_BLE        = 'B',
    MONACO_UDP        = 'U',
    MONACO_SAT        = 's',
    SPHERO_BLE        = 'S',
    DROIDDEPOT_BLE    = 'D',
    SPEKTRUM_DSSS     = 'd',
    INVALID_PROTOCOL  = '-'
};

//! Human-readable name of a protocol type, e.g. "Monaco over UDP"; for a protocol registered with
//! `ProtocolFactory::registerProtocol()` the name it registered with, "Unknown" for types this build doesn't know.
const char* protocolTypeName(ProtocolType type);

//! Typedef for input IDs. Valid input IDs go from 0 to 254.
typedef uint8_t InputID;
//! Invalid input ID definition.
static const InputID INPUT_INVALID = 255;

//! Typedef for axis IDs. Valid axis IDs go from 0 to 126.
typedef uint8_t AxisID;
//! Invalid axis ID definition.
static const AxisID AXIS_INVALID = 127;

/** \defgroup default_axes Default axis layout
 * @{
 *
 * The axis layout of a Monaco remote (Monaco Remotes, Monaco Deck): the axis IDs a receiver sees, for use as
 * default mixes, e.g. `rx->addInput("speed", speed, AXIS_JOY_V)`. The axes of the secondary remote of a pair
 * follow at `SECONDARY_ADD`, e.g. `AXIS_JOY_V + SECONDARY_ADD`. Which physical remote (or half of a handheld)
 * is primary is the user's choice: by default the left one; the primary drives, the secondary does the dome.
 *
 * **These are advisory.** The protocol doesn't fix which control sits on which axis: a transmitter names its
 * own axes, and other remotes may lay them out differently. With such a remote the default mixes simply don't
 * map to the intended controls; the mixes can always be changed from the remote, and they are stored.
 */
static const AxisID AXIS_JOY_H    = 0;   //!< Stick, horizontal (right positive)
static const AxisID AXIS_JOY_V    = 1;   //!< Stick, vertical (forward positive)
static const AxisID AXIS_ROT_R    = 2;   //!< Remote orientation: roll
static const AxisID AXIS_ROT_P    = 3;   //!< Remote orientation: pitch
static const AxisID AXIS_ROT_H    = 4;   //!< Remote orientation: heading
static const AxisID AXIS_ACC_X    = 5;   //!< Remote acceleration, x
static const AxisID AXIS_ACC_Y    = 6;   //!< Remote acceleration, y
static const AxisID AXIS_ACC_Z    = 7;   //!< Remote acceleration, z
static const AxisID AXIS_POT1     = 8;   //!< Potentiometer 1
static const AxisID AXIS_POT2     = 9;   //!< Potentiometer 2
static const AxisID AXIS_BATT     = 10;  //!< Remote battery level
static const AxisID AXIS_BTN1     = 11;  //!< Button 1
static const AxisID AXIS_BTN2     = 12;  //!< Button 2
static const AxisID AXIS_BTN3     = 13;  //!< Button 3
static const AxisID AXIS_BTN4     = 14;  //!< Button 4
static const AxisID AXIS_BTN_JOY  = 15;  //!< Stick button
static const AxisID AXIS_BTN_L    = 16;  //!< Left top button
static const AxisID AXIS_BTN_R    = 17;  //!< Right top button
static const AxisID AXIS_BTN_CONF = 18;  //!< Confirm button
//! Number of axes in the default layout, per remote.
static const AxisID NUM_DEFAULT_AXES = 19;
//! Offset of the secondary remote's axes, as receivers see them.
static const AxisID SECONDARY_ADD = 19;
//! Short name of an axis in the default layout ("JoyH", "Pot1", ...); IDs from SECONDARY_ADD on get the same names. "" for others.
const char* defaultAxisName(AxisID axis);
//! Value of an axis at rest, in UNIT_UNITY (0..1): 0 for the buttons (released), 0.5 (centered) for all others.
float defaultAxisRestValue(AxisID axis);
/** @} */

//! Struct that defines an axis: Name, bitdepth, (current) value.
struct Axis {
    std::string name;
    uint8_t bitDepth;
    uint32_t value;
};

//! Add or multiply the two axis values (post-interpolator), or ignore axis 2 and just juse axis 1
enum MixType {
    MIX_NONE = 0, // don't mix -- input = a1
    MIX_ADD  = 1, // input = map(interp(a1) + interp(a2))
    MIX_MULT = 2, // input = map(p1*a1*a2)
};

//! Just five ints, and a comparator function.
struct BBR_PACKED Interpolator {
    int8_t i0, i25, i50, i75, i100;
    bool operator==(const Interpolator& i) const { return i0 == i.i0 && i25 == i.i25 && i50 == i.i50 && i75 == i.i75 && i100 == i.i100; }
};

//! Preset: Zero interpolator - set all axis values to zero.
static constexpr Interpolator INTERP_ZERO = {0, 0, 0, 0, 0};
//! Preset: Linear interpolator mapping all input values to the range of [0,1].
static constexpr Interpolator INTERP_LIN_POSITIVE = {0, 25, 50, 75, 100};
//! Preset: Inverse linear interpolator mapping all input values to the range of [1,0].
static constexpr Interpolator INTERP_LIN_POSITIVE_INV = {100, 75, 50, 25, 0};
//! Preset: Centered linear interpolator mapping all input values to the range of [-1,1].
static constexpr Interpolator INTERP_LIN_CENTERED = {-100, -50, 0, 50, 100};
//! Preset: Inverse centered linear interpolator mapping all input values to the range of [1,-1].
static constexpr Interpolator INTERP_LIN_CENTERED_INV = {100, 50, 0, -50, -100};

//! Contains all the information (axis IDs, interpolators, mix type) to mix two axes into one input.
struct BBR_PACKED AxisMix {
public:
    Interpolator interp1 = INTERP_ZERO;  // byte 0..4
    Interpolator interp2 = INTERP_ZERO;  // byte 5..9
    AxisID axis1    : 7;                 // byte 10 bit 0..6
    AxisID axis2    : 7;                 // byte 10 bit 7 to byte 11 bit 0..5
    MixType mixType : 2;                 // byte 11 bit 6..7

    AxisMix();
    AxisMix(AxisID ax1, Interpolator ip1 = INTERP_LIN_CENTERED, 
            AxisID ax2=AXIS_INVALID, Interpolator ip2 = INTERP_ZERO, 
            MixType mix=MIX_NONE);
    bool operator==(const AxisMix& m) const {
        return interp1 == m.interp1 && interp2 == m.interp2 && axis1 == m.axis1 && axis2 == m.axis2 && mixType == m.mixType;
    }
    //! Returns true if the mix uses at least one axis.
    bool isValid() const;
    //! The mix's output with all axes at rest (defaultAxisRestValue()): sticks centered, buttons released.
    float restValue() const;
    float compute(float a1, float min1, float max1, float a2, float min2, float max2) const;
};

struct BBR_PACKED NodeInputMixMapping {
    NodeAddr addr;
    uint8_t input;
    AxisMix mix;
};

//! Maximum length of protocol, input, or axis names on the wire.
static const uint8_t NAME_MAXLEN = 10;

//! Container class to safely handle strings of a certain maximum length, without wasting space for trailing '\0'.
struct BBR_PACKED MaxlenString {
    char buf[NAME_MAXLEN];
    void zero();
    MaxlenString& operator=(const std::string& str);
    MaxlenString& operator=(const String& str);
    MaxlenString& operator=(const char *str);
    operator std::string() const;
    operator String() const;
    bool operator==(const std::string& other) const;
    bool operator==(const String& other) const;
};

//! What kind of node a receiver is (the stationDetail byte of the discovery packet, and the model query): lets
//! a transmitter pick a fitting display and model when the droid names no model of its own.
enum DroidType : uint8_t {
    DROID_TYPE_UNKNOWN          = 0,
    DROID_TYPE_DIFFERENTIAL     = 1,  //!< R2 type: differential drive, statically stable
    DROID_TYPE_BALANCING_1AXIS  = 2,  //!< D-O type: differential drive, balancing about one axis
    DROID_TYPE_BALANCING_2AXIS  = 3,  //!< BB-8 type: balancing about two axes
    DROID_TYPE_LEGGED_2         = 4,
    DROID_TYPE_LEGGED_4         = 5,
    DROID_TYPE_HUMANOID         = 6,
    DROID_TYPE_VIRTUAL          = 7,  //!< a simulator or supervisor: not a physical droid
    DROID_TYPE_STEERED          = 8,  //!< mouse droid type: steered wheels (car-like), statically stable
    DROID_TYPE_COUNT
};
const char* droidTypeName(uint8_t type);

//! True if `name` is 1..maxLen characters from [A-Za-z0-9_] -- the characters PackedName can hold.
bool isValidPackedName(const std::string& name, uint8_t maxLen);

/**
 * A name packed into 6 bits per character: 0 ends the string, then '0'-'9', 'A'-'Z', 'a'-'z', '_' (1..63).
 * N bytes hold N*8/6 characters. Assigning an invalid name (see isValidPackedName()) stores an empty one.
 * For identifiers (input and parameter names); node and storage names use MaxlenString, which allows any characters.
 */
template<uint8_t N> struct BBR_PACKED PackedName {
    uint8_t bytes[N];
    static constexpr uint8_t capacity() { return N * 8 / 6; }

    PackedName& operator=(const std::string& str) {
        memset(bytes, 0, N);
        if(!isValidPackedName(str, capacity())) return *this;
        for(size_t i=0; i<str.size(); i++) {
            char c = str[i];
            uint8_t sym = (c >= '0' && c <= '9') ? 1 + (c - '0') :
                          (c >= 'A' && c <= 'Z') ? 11 + (c - 'A') :
                          (c >= 'a' && c <= 'z') ? 37 + (c - 'a') : 63; // '_'
            for(int b=5; b>=0; b--) {
                if(sym & (1 << b)) {
                    size_t bit = i * 6 + (5 - b);
                    bytes[bit / 8] |= 0x80 >> (bit % 8);
                }
            }
        }
        return *this;
    }

    operator std::string() const {
        std::string s;
        for(uint8_t i=0; i<capacity(); i++) {
            uint8_t sym = 0;
            for(int b=0; b<6; b++) {
                size_t bit = i * 6 + b;
                sym = (sym << 1) | ((bytes[bit / 8] >> (7 - bit % 8)) & 1);
            }
            if(sym == 0) break;
            s += (sym <= 10) ? char('0' + sym - 1) : (sym <= 36) ? char('A' + sym - 11) :
                 (sym <= 62) ? char('a' + sym - 37) : '_';
        }
        return s;
    }
};

//! One channel of a spectrum measurement.
struct ChannelMeasurement {
    uint8_t channel;     //!< in the radio's own numbering (XBee 11..26, Wi-Fi 1..13)
    uint16_t centerMHz;  //!< center frequency, so a UI can show different radios on one frequency axis
    float value;         //!< in SpectrumMeasurement::unit
};

//! Result of Protocol::measureSpectrum().
struct SpectrumMeasurement {
    enum Unit : uint8_t {
        UNIT_DBM     = 0, //!< energy / signal level in dBm (higher = busier)
        UNIT_PERCENT = 1  //!< share of the time the channel was in use
    };
    Unit unit = UNIT_DBM;
    uint8_t currentChannel = 0;
    std::vector<ChannelMeasurement> channels;
};

//! Longest input name: PackedName in the space of a MaxlenString.
static const uint8_t MAX_INPUT_NAME_LEN = NAME_MAXLEN * 8 / 6; // 13

//! Standard CRC-32 (IEEE 802.3), used for stored data.
uint32_t crc32(const uint8_t* data, size_t len);

//! NodeDescription - 20 bytes
struct BBR_PACKED NodeDescription {
    NodeAddr addr;               // byte 0..7
    MaxlenString name;           // byte 8..17
    bool isTransmitter     : 1;  // byte 18 bit 0
    bool isReceiver        : 1;  // byte 18 bit 1
    bool isConfigurator    : 1;  // byte 18 bit 2
    uint16_t protoSpecific : 13; // byte 18 bit 3..7, byte 19
};

// Some standard input names. Of course you can define your own but these help to programmatically decide what to map to what.
// Note that these are truncated to 10 chars in MCP packets, so don't make them too long.
static constexpr const char* INPUT_NAME_SPEED        = "Speed";      // body speed over ground -- v_x, forward positive
static constexpr const char* INPUT_NAME_TURN_RATE    = "TurnRate";   // body turn rate         -- v_alpha, left positive
static constexpr const char* INPUT_NAME_X            = "X";          // movement in X          -- v_x, forward positive
static constexpr const char* INPUT_NAME_Y            = "Y";          // movement in Y          -- v_y, forward positive
static constexpr const char* INPUT_NAME_DOME_RATE    = "DomeRate";   // dome turn rate         -- left positive
static constexpr const char* INPUT_NAME_DOME_ANGLE   = "DomeAngle";  // dome absolute angle    -- left positive
static constexpr const char* INPUT_NAME_TURN_ANGLE   = "TurnAngle";  // body absolute angle    -- alpha, left positive
static constexpr const char* INPUT_NAME_HEAD_ROLL    = "HeadRoll";   // head roll, i.e. rotation around the axis pointing forward
static constexpr const char* INPUT_NAME_HEAD_PITCH   = "HeadPitch";  // head pitch, i.e. rotation around the axis pointing left
static constexpr const char* INPUT_NAME_HEAD_HEADING = "HeadHeadng"; // head heading, i.e. rotation around the axis pointing up. Calling this "heading" because "yaw" is abbrev'd to "y" which is confusing
static constexpr const char* INPUT_NAME_SPEEDY       = "SpeedY";     // for holonomous droids (e.g. B2EMO) - l/r motion, left positive
static constexpr const char* INPUT_NAME_EMOTE_0      = "Emote0";     // sound or other emotion -- specific one from the 0 group if there are several
static constexpr const char* INPUT_NAME_EMOTE_0_RND  = "Emote0Rnd";  // random sound from the 0 group
static constexpr const char* INPUT_NAME_EMOTE_0_INC  = "Emote0Inc";  // next sound from the 0 group
static constexpr const char* INPUT_NAME_EMOTE_1      = "Emote1";     // sound or other emotion
static constexpr const char* INPUT_NAME_EMOTE_1_RND  = "Emote1Rnd";  // random sound from the 1 group
static constexpr const char* INPUT_NAME_EMOTE_1_INC  = "Emote1Inc";  // next sound from the 1 group
static constexpr const char* INPUT_NAME_EMOTE_2      = "Emote2";     // sound or other emotion
static constexpr const char* INPUT_NAME_EMOTE_2_RND  = "Emote2Rnd";  // random sound from the 2 group
static constexpr const char* INPUT_NAME_EMOTE_2_INC  = "Emote2Inc";  // next sound from the 2 group
static constexpr const char* INPUT_NAME_EMOTE_3      = "Emote3";     // sound or other emotion
static constexpr const char* INPUT_NAME_EMOTE_3_RND  = "Emote3Rnd";  // random sound from the 3 group
static constexpr const char* INPUT_NAME_EMOTE_3_INC  = "Emote3Inc";  // next sound from the 3 group
static constexpr const char* INPUT_NAME_EMOTE_4      = "Emote4";     // sound or other emotion
static constexpr const char* INPUT_NAME_EMOTE_4_RND  = "Emote4Rnd";  // random sound from the 4 group
static constexpr const char* INPUT_NAME_EMOTE_4_INC  = "Emote4Inc";  // next sound from the 4 group

//! True for the inputs that move the droid (Speed, TurnRate, X, Y, SpeedY, DomeRate): they require neutral to
//! arm by default, and their mix should give 0 with the controls at rest (see mixMovesAtRest()).
bool isDriveInputName(const std::string& name);
//! True if a drive input with this mix would move with the controls at rest: |restValue()| > tolerance. Such a mix
//! also keeps the droid moving after a link loss, because the failsafe value is the mix's rest value.
bool mixMovesAtRest(const AxisMix& mix, float tolerance = 0.05f);

struct Telemetry {
    enum SubsysStatus {
		STATUS_OK		= 0,
		STATUS_DEGRADED	= 1,
		STATUS_ERROR	= 2,
		STATUS_NA       = 3 // not applicable - doesn't exist
    };
	enum DriveMode {
		DRIVE_OFF        = 0,
		DRIVE_VEL        = 1,
		DRIVE_AUTO_POS   = 2,
		DRIVE_POS        = 3,
		DRIVE_AUTONOMOUS = 4,
        DRIVE_CUSTOM1    = 5,
        DRIVE_CUSTOM2    = 6,
        DRIVE_CUSTOM3    = 7
	};

    // All fields start at 0/OK/false, so a droid that only fills in some of them sends no garbage.
    SubsysStatus batteryStatus = STATUS_OK, driveStatus = STATUS_OK, servoStatus = STATUS_OK, overallStatus = STATUS_OK;
    DriveMode driveMode = DRIVE_OFF;
    float speed = 0;                             // Unit: m/s
    float imuPitch = 0, imuRoll = 0, imuHeading = 0; // Unit: degrees -- leave 0 if not applicable
    float batteryCurrent = 0;                    // Unit: amps
    float batteryVoltage = 0;                    // Unit: volts
    float posX = 0, posY = 0;                    // Unit: meters -- leave 0 if not applicable
    bool estopLatched = false;                   // the droid's E-stop is latched (the library fills this in when sending)
    bool activeTransmitter = false;              // the receiving node is the droid's active transmitter (filled in when sending)
};

/**
 * @defgroup storage Typedefs for storing protocol information to non-volatile memory
 * @{
 *  # Storage -- some thoughts on memory. 
 * 
 * If possible we want to be able to store the maximum capability of the remotes. We need
 * to store axis input mappings, paired nodes, the type of protocol we are using, and
 * maybe some protocol specific things (although we have gotten by without them so far)
 * like Wifi or XBee channel, PAM, blablabla.
 * 
 * The number of paired nodes is not limited in the code, so can theoretically grow out of
 * bounds, but it's hard to imagine a system where one node is paired to more than a handful
 * of others. So storing 8 seems like a good practical maximum.
 * 
 * The protocol type is just one byte, it's negligible.
 * 
 * The protocol specific block is set to 100 bytes for now, anything we can immediately
 * think of should fit well into that block (e.g. max length of Wifi SSID is 32 characters,
 * max length of WPA-2 PSK is 63 characters, leaving 5 bytes for channel and other stuff).
 * 
 * The number of axis input mappings is limited by the number of inputs (we chose an uint8 
 * as input id for protocol bandwidth reasons, giving 254 max inputs) because there can only
 * be one mapping per input. If we want to be able to store all 254, this adds up to a CHUNK 
 * of memory. How many we actually need is up to the application, but a typical Monaco remote
 * receiver will get up to 38 axes. With one-to-one mixes only, that's the number of input
 * mappings you need. 
 *   
 * Let's look at what is available on typical microcontrollers.
 *  - The SAMD21, used on the MKR Wifi 1010, has up to 16kb of non-volatile flash. Check. 
 *    We only allow two stored protocols here, but the full set of mappings. ATM these are
 *    used in-droid, which means we typically only store one protocol anyway, if at all.
 *  - The ESP32 can go much higher, typically megabytes in size. Check.
 *    These are also used in the remotes, where we want to store several different configurations,
 *    so we allow for 16 of those, netting roughly 57kb of Flash.
 *  - Other boards (mbed Nanos, ...) get a small default: 4 nodes, 48 mappings, one protocol.
 *    AVR boards (Uno, Mega, LilyPad) are not supported: their compiler has no C++ standard
 *    library (std::string, std::vector, std::function), and they lack the RAM anyway.
 *
 * The actual limits per board live in BBRConfig.h and can be overridden with build flags.
 */

/**
 * Storage block to store information for one protocol.
 *
 * Each block is read and written separately (see `ProtocolFactory::setMemoryReadFunction()`), so only one
 * block at a time needs to be in RAM. The block carries its own CRC: a corrupted block only loses that
 * one protocol. Which slot holds which protocol is recorded in the `StorageDirectory`.
 */
struct BBR_PACKED StorageBlock {
    // Limits are configured per board in BBRConfig.h.
    static const uint8_t MAX_NUM_NODES = BBR_MAX_NUM_NODES;
    static const uint8_t MAX_NUM_MAPPINGS = BBR_MAX_NUM_MAPPINGS;

    MaxlenString storageName;
    MaxlenString nodeName;
    ProtocolType type;
    uint8_t numPairedNodes;
    NodeDescription pairedNodes[MAX_NUM_NODES]; // 20 bytes each = 160 bytes
    uint8_t pairedKeys[MAX_NUM_NODES][16];      // Monaco: each paired node's link key (all zero: none)
    uint8_t numMappings;
    NodeInputMixMapping mapping[MAX_NUM_MAPPINGS];  // 21 bytes each = 5334 bytes
    uint8_t protocolSpecific[100];              // 100 bytes
    uint32_t inputsHash;                        // receivers: CRC32 of the input names, see Receiver::inputsHash()
    uint16_t version;                           // StorageDirectory::STORAGE_VERSION, set by seal()
    uint32_t crc;                               // CRC32 over everything before this field

    //! Compute and store the CRC. Call before writing to NVM.
    void seal();
    //! Returns true if the CRC matches. If `reason` is given, it is set to a human-readable explanation on failure.
    bool isValid(const char** reason = nullptr) const;
    //! Compute the CRC over everything before the crc field.
    uint32_t computeCRC() const;
}; 

/**
 * Storage directory: which storage slot holds which protocol, plus the last used protocol.
 *
 * Stored separately from the blocks, at `ProtocolFactory::STORAGE_DIRECTORY_INDEX`. It is small (about
 * 200 bytes), so it's the only storage structure kept in RAM permanently. The header (magic, version,
 * block size, slot count) makes data written by a different library version, with different storage
 * limits, or corrupted in flash get detected on load instead of interpreted as garbage.
 *
 * **Bump `STORAGE_VERSION` whenever the layout of `StorageDirectory`, `StorageBlock`, or any struct
 * they contain changes.** The size fields catch most such changes, but not all (e.g. reordering
 * fields of equal size).
 */
struct BBR_PACKED StorageDirectory {
    static const uint32_t STORAGE_MAGIC = 0x53524242;   // "BBRS" in memory (little endian)
    static const uint16_t STORAGE_VERSION = 4;          // 2: per-block storage, 3: receiver mixes + version in blocks, 4: link keys
    static const uint8_t MAX_NUM_PROTOCOLS = BBR_MAX_NUM_PROTOCOLS;

    uint32_t magic;
    uint16_t version;
    uint16_t blockSize;                          // sizeof(StorageBlock) at the time of writing
    uint8_t numSlots;                            // MAX_NUM_PROTOCOLS at the time of writing
    MaxlenString last;                           // last used protocol
    MaxlenString slotName[MAX_NUM_PROTOCOLS];    // storage name per slot; empty = free slot
    uint8_t slotType[MAX_NUM_PROTOCOLS];         // ProtocolType per slot
    uint32_t crc;                                // CRC32 over everything before this field

    //! Reset to an empty directory with a valid header.
    void initialize();
    //! Fill in the header fields and CRC. Call before writing to NVM.
    void seal();
    //! Returns true if header and CRC match. If `reason` is given, it is set to a human-readable explanation on failure.
    bool isValid(const char** reason = nullptr) const;
    //! Compute the CRC over everything before the crc field.
    uint32_t computeCRC() const;

    //! Slot holding the given storage name, or -1.
    int findSlot(const std::string& name) const;
    //! First free slot, or -1.
    int freeSlot() const;
    //! Number of used slots.
    unsigned int numUsed() const;
};

/**
 * @}
 */

}; // rmt
}; // bb


#endif // BBRTYPES_H