#if !defined(BBRMPACKET_H)
#define BBRMPACKET_H

#include "../BBRTypes.h"
#include "../BBRUtils.h"
#include "../BBRParameters.h"
#include "../BBRActions.h"
#include <stddef.h>

//
// REALTIME PROTOCOL
//
// Byte-level documentation: doc/Protocol.md. Keep it in step with this file.
//

namespace bb {
namespace rmt {

// SECONDARY_ADD (axis offset of the secondary remote) is in BBRTypes.h.

/*
	Pairing packets
	- Discovery broadcasts are sent by a node that searches for others (a remote)
	- Discovery replies are sent by nodes in pairing mode in answer to a discovery broadcast
	- Pairing requests are sent from configurators to discovered nodes
	- The node answers with a challenge (its key ID and a random number), the requester with a proof that it
	  knows the node's pairing key (BBRCrypto.h), and the node with a pairing reply that proves the same back.
	  Neither the key nor the password goes over the air. Transports where an encrypted peer drops unencrypted
	  frames (ESP-NOW) send these four as broadcasts; `target` (3 bytes of the hash of the receiver's address) says
	  whom they are for.
	- Pairing introductions are reserved (not used in 1.0)
	- Come-alive packets are broadcast after boot and after a channel change
	- Unpair infos are sent to a paired node before unpairing from it, without a reply (see Protocol::unpairFrom())
*/

/**
 * Version of the Monaco wire format. Carried in discovery, pairing requests and pairing replies; nodes with
 * different versions don't pair (PAIRING_REPLY_INCOMPATIBLE_VERSION). 0: firmware from before 1.0, which
 * zeroes these bits. 1: BBRemotes 1.0 (E-stop and heartbeat in the control packet, E-stop state in telemetry).
 */
static const uint8_t MONACO_PROTOCOL_VERSION = 1;

struct BBR_PACKED MPairingPacket {
	enum PairingType {
		PAIRING_DISCOVERY_BROADCAST = 0,
		PAIRING_DISCOVERY_REPLY     = 1,
		PAIRING_REQUEST             = 2,
		PAIRING_REPLY               = 3,
		PAIRING_INTRODUCTION        = 4,
		PAIRING_COMEALIVE           = 5,
		PAIRING_UNPAIR_INFO			= 6,
		PAIRING_CHALLENGE           = 7,
		PAIRING_PROOF               = 8
	};

	enum PairingReplyResult {
		PAIRING_REPLY_OK               = 0,
		PAIRING_REPLY_INVALID_KEY      = 1,  // the proof was wrong: another password
		PAIRING_REPLY_INVALID_ARGUMENT = 2,
		PAIRING_REPLY_UNKNOWN_NODE     = 3,
		PAIRING_REPLY_ALREADY_PAIRED   = 4,
		PAIRING_REPLY_OTHER_ERROR      = 5,
		PAIRING_REPLY_INCOMPATIBLE_VERSION = 6, // the reply's protocolVersion says which version the node speaks
		PAIRING_REPLY_NO_KEY           = 7,  // the node has no pairing key (no password set)
		PAIRING_REPLY_TOO_MANY         = 8   // the node can't take another encrypted peer
	};

	PairingType      type : 8;          // byte 0

	struct BBR_PACKED PairingDiscovery {
		uint8_t      builderId;     // byte 1
		uint8_t      stationId;     // byte 2
		uint8_t      stationDetail; // byte 3
		bool		 isTransmitter  : 1; // byte 4
		bool		 isReceiver     : 1; // byte 4
		bool         isConfigurator : 1; // byte 4
		uint8_t      protocolVersion : 5; // byte 4 bit 3..7: MONACO_PROTOCOL_VERSION (0 before 1.0)
		MaxlenString name;           // byte 5..14
	};

	struct BBR_PACKED PairingRequest {
		uint8_t target[3];           // byte 1..3: the receiver's address, hashed (MProtocol::addressSuffix())
		uint8_t reserved;            // byte 4
		bool pairAsConfigurator : 1; // byte 5 bit 0
		bool pairAsTransmitter  : 1; // byte 5 bit 1
		bool pairAsReceiver     : 1; // byte 5 bit 2
		uint8_t protocolVersion : 5; // byte 5 bit 3..7: MONACO_PROTOCOL_VERSION (0 before 1.0)
		MaxlenString name;           // byte 6..15
	};

	static const uint8_t NONCE_SIZE = 8, PROOF_NONCE_SIZE = 4, MAC_SIZE = 8;

	struct BBR_PACKED PairingChallenge {
		uint8_t target[3];           // byte 1..3
		uint32_t keyID;              // byte 4..7: PairingKey::keyID() of the node's key
		uint8_t nonce[NONCE_SIZE];   // byte 8..15: the node's random number
	};

	struct BBR_PACKED PairingProof {
		uint8_t target[3];               // byte 1..3
		uint8_t nonce[PROOF_NONCE_SIZE]; // byte 4..7: the requester's random number
		uint8_t mac[MAC_SIZE];           // byte 8..15: HMAC(key, "BBRp" | node nonce | this nonce | request byte 5 | name)
	};

	struct BBR_PACKED PairingReply {
		PairingReplyResult res: 8;
		uint8_t protocolVersion;     // byte 2: MONACO_PROTOCOL_VERSION of the replying node (0 before 1.0)
		uint8_t target[3];           // byte 3..5
		uint8_t mac[MAC_SIZE];       // byte 6..13: OK / ALREADY_PAIRED: HMAC(key, "BBRr" | node nonce | requester nonce | res)
	};

	struct BBR_PACKED UnpairInfo {
		bool asConfigurator : 1; // byte 1 bit 0 -- the sender's roles to lift, as in PairingRequest
		bool asTransmitter  : 1; // byte 1 bit 1
		bool asReceiver     : 1; // byte 1 bit 2
	};

	union {
		PairingDiscovery discovery;
		PairingRequest   request;
		PairingReply     reply;
		UnpairInfo       unpairInfo;
		PairingChallenge challenge;
		PairingProof     proof;
	} pairingPayload;
};

/*
	Control packets
	- 19 axes (5x 10 bit, 5x 8 bit, 8x 1 bit, 1x 5 bit usually reserved for battery status)
*/

struct BBR_PACKED MControlPacket {
	static const uint8_t BITDEPTH1 = 10;
	static const uint8_t BITDEPTH2 = 8;
	static const uint8_t BITDEPTH3 = 5;
	static const uint8_t BITDEPTH4 = 1;

	// all of the below are filled by Transmitter::transmit()
	uint16_t axis0 : BITDEPTH1; // bit 0..9
	uint16_t axis1 : BITDEPTH1; // bit 10..19
	uint16_t axis2 : BITDEPTH1; // bit 20..29
	uint16_t axis3 : BITDEPTH1; // bit 30..39
	uint16_t axis4 : BITDEPTH1; // bit 40..49
	uint8_t axis5  : BITDEPTH2; // bit 50..57
	uint8_t axis6  : BITDEPTH2; // bit 58..65
	uint8_t axis7  : BITDEPTH2; // bit 66..73
	uint8_t axis8  : BITDEPTH2; // bit 74..81
	uint8_t axis9  : BITDEPTH2; // bit 82..89
	uint8_t axis10 : BITDEPTH3; // bit 90..94
	uint8_t axis11 : BITDEPTH4; // bit 95
	uint8_t axis12 : BITDEPTH4; // bit 96
	uint8_t axis13 : BITDEPTH4; // bit 97
	uint8_t axis14 : BITDEPTH4; // bit 98
	uint8_t axis15 : BITDEPTH4; // bit 99
	uint8_t axis16 : BITDEPTH4; // bit 100
	uint8_t axis17 : BITDEPTH4; // bit 101
	uint8_t axis18 : BITDEPTH4; // bit 102
	bool primary    : 1; // bit 103
	// Since protocol version 1:
	bool estop           : 1; // bit 104: emergency stop. Latches on the receiver, independent of any mix.
	bool heartbeatActive : 1; // bit 105: the transmitter's control loop calls Transmitter::heartbeat()
	uint8_t heartbeat    : 4; // bit 106..109: steps once per packet if the loop ran since the last one

	void setAxis(uint8_t num, float value, Unit unit=UNIT_UNITY_CENTERED) {
		uint16_t multiplier = 0;
		if(num < 5) multiplier = (1<<BITDEPTH1)-1;
		else if(num<10) multiplier = (1<<BITDEPTH2)-1;
		else if(num==10) multiplier = (1<<BITDEPTH3)-1;
		else if(num<=18) multiplier = (1<<BITDEPTH4)-1;

		switch(unit) {
		case UNIT_DEGREES:
			value = constrain(value, 0, 360.0);
			value = (value / 360.0) * multiplier;
			break;
		case UNIT_DEGREES_CENTERED:
			value = constrain(value, -180.0, 180.0);
			value = ((value + 180.0)/360.0) * multiplier;
			break;
		case UNIT_UNITY:
			value = constrain(value, 0.0, 1.0);
			value *= multiplier;
			break;
		case UNIT_UNITY_CENTERED:
			value = constrain(value, -1.0, 1.0);
			value = ((value + 1.0)/2.0) * multiplier;
			break;
		case UNIT_RAW:
		default:
			value = constrain(value, 0, multiplier);
			break;
		}

		switch(num) {
		case 0: axis0 = value; break;
		case 1: axis1 = value; break;
		case 2: axis2 = value; break;
		case 3: axis3 = value; break;
		case 4: axis4 = value; break;
		case 5: axis5 = value; break;
		case 6: axis6 = value; break;
		case 7: axis7 = value; break;
		case 8: axis8 = value; break;
		case 9: axis9 = value; break;
		case 10: axis10 = value; break;
		case 11: axis11 = value; break;
		case 12: axis12 = value; break;
		case 13: axis13 = value; break;
		case 14: axis14 = value; break;
		case 15: axis15 = value; break;
		case 16: axis16 = value; break;
		case 17: axis17 = value; break;
		case 18:
		default:
			axis18 = value; break;
		}
	}

	//! True if any of the buttons (the 1-bit axes 11..18) is pressed.
	bool anyButtonPressed() const { return (axis11 | axis12 | axis13 | axis14 | axis15 | axis16 | axis17 | axis18) != 0; }

	float getAxis(uint8_t num, Unit unit = UNIT_UNITY_CENTERED) const {
		float multiplier = 0;
		if(num < 5) multiplier = (1<<BITDEPTH1)-1;
		else if(num<10) multiplier = (1<<BITDEPTH2)-1;
		else if(num==10) multiplier = (1<<BITDEPTH3)-1;
		else if(num<=18) multiplier = (1<<BITDEPTH4)-1;

		float value;
		switch(num) {
		case 0: value = axis0; break;
		case 1: value = axis1; break;
		case 2: value = axis2; break;
		case 3: value = axis3; break;
		case 4: value = axis4; break;
		case 5: value = axis5; break;
		case 6: value = axis6; break;
		case 7: value = axis7; break;
		case 8: value = axis8; break;
		case 9: value = axis9; break;
		case 10: value = axis10; break;
		case 11: value = axis11; break;
		case 12: value = axis12; break;
		case 13: value = axis13; break;
		case 14: value = axis14; break;
		case 15: value = axis15; break;
		case 16: value = axis16; break;
		case 17: value = axis17; break;
		case 18: 
		default:
			value = axis18; break;
		}

		switch(unit) {
		case UNIT_DEGREES:
			value = (value / multiplier) * 360.0;
			break;
		case UNIT_DEGREES_CENTERED:
			value = ((value / multiplier) * 360.0) - 180.0;
			break;
		case UNIT_UNITY:
			value = value / multiplier;
			break;
		case UNIT_UNITY_CENTERED:
			value = ((value / multiplier) * 2.0) - 1.0;
			break;
		case UNIT_RAW:
		default:
			break;
		}

		return value;
	}

	void print() const { for(int i=0; i<19; i++) printf("%d:%.1f ", i, getAxis(i, UNIT_RAW)); printf("\n"); }
};     // 14 bytes long

struct BBR_PACKED MStatePacket {
	Telemetry::SubsysStatus battStatus 	: 2; // bit 0..1
	Telemetry::SubsysStatus driveStatus : 2; // bit 2..3
	Telemetry::SubsysStatus servoStatus : 2; // bit 4..5
	Telemetry::SubsysStatus droidStatus : 2; // bit 6..7

	// byte 2
	Telemetry::DriveMode driveMode     : 3; // bit 8..10
	bool estopLatched       : 1; // bit 11: the droid's E-stop is latched (since protocol version 1)
	bool activeTransmitter  : 1; // bit 12: the node this packet goes to is the droid's active transmitter (version 1)
	uint8_t reserved1       : 3; // bit 13..15

	// byte 3
	int16_t speed           : 12; // bit 16..27, unit mm/s, range -2048..2047 (about +/-7.4 km/h)
	
	uint16_t pitch          : 10; // bit 28..37, in 360/1024 deg steps
	uint16_t roll           : 10; // bit 38..47, in 360/1024 deg steps
	uint16_t heading        : 10; // bit 48..57, in 360/1024 deg steps
	uint8_t battCurrent     : 6;  // bit 58..63 - in 100mA steps starting at 0, so this goes up to 6.3A 
	uint8_t battVoltage     : 8;  // bit 64..71 - in 0.1V steps starting at a base voltage of 3V, so this goes up to 28.5V
	// 37 bits still free -- could add another battStatus, battCurrent, and battVoltage, one more status, and still have 19 bits.
};

struct BBR_PACKED MConfigPacket {
	static const uint64_t MAGIC = 0xbadeaffebabeface;

	enum ConfigType {
		CONFIG_GET_NUM_INPUTS           = 4, // CountPacket sender --> receiver
		CONFIG_GET_INPUT_NAME           = 5, // NamePacket  sender --> receiver
		CONFIG_GET_MIX                  = 6, // MixPacket   sender --> receiver
		CONFIG_SET_MIX                  = 7, // MixPacket   sender --> receiver
		// Parameters (see BBRParameters.h). Every request asks for one item and is answered in one packet.
		CONFIG_GET_NUM_PARAMS           = 8,  // ParamCountPacket     group -> count of parameters in it
		CONFIG_GET_PARAM_NAME           = 9,  // ParamNamePacket      group, index -> name
		CONFIG_GET_PARAM_VALUE          = 10, // ParamValuePacket     group, index -> type, value (ERROR for secret parameters)
		                                      // ParamStringPacket    strings: group, index, offset -> one chunk
		CONFIG_SET_PARAM_VALUE          = 11, // ParamValuePacket     group, index, type, value -> OK/ERROR (configurators only)
		                                      // ParamStringPacket    strings: one chunk per request, applied after the last
		CONFIG_GET_NUM_PARAM_GROUPS     = 12, // CountPacket          -> number of groups
		CONFIG_GET_PARAM_GROUP_NAME     = 13, // ParamGroupNamePacket group -> name
		CONFIG_GET_PARAM_INFO           = 14, // ParamInfoPacket      group, index -> type, flags, min, max, step
		CONFIG_SAVE_PARAMS              = 15, // (no payload)         -> OK/ERROR (configurators only)
		// Channel change, two-phase (see Protocol::changeChannel()). Configurators only.
		CONFIG_SET_CHANNEL              = 16, // ChannelPacket        channel, timeout -> OK, then switch and send COMEALIVE
		CONFIG_CONFIRM_CHANNEL          = 17, // ChannelPacket        channel -> OK: keep and store it (else fall back on timeout)
		// Extended telemetry (see BBRTelemetry.h) and the model. Paired nodes may read and subscribe.
		CONFIG_GET_NUM_TELEM_GROUPS     = 18, // CountPacket          -> number of telemetry groups
		CONFIG_GET_TELEM_GROUP_NAME     = 19, // ParamGroupNamePacket group -> name
		CONFIG_GET_NUM_TELEM_CHANNELS   = 20, // ParamCountPacket     group -> count of channels in it
		CONFIG_GET_TELEM_CHANNEL_NAME   = 21, // ParamNamePacket      group, index -> name
		CONFIG_GET_TELEM_CHANNEL_INFO   = 22, // TelemInfoPacket      group, index -> unit, scale, position in the frames
		CONFIG_TELEM_STREAM             = 23, // TelemStreamPacket    rate (0 = stop) -> channels, packets per frame. The
		                                      //   stream goes to the requester and stops after 5 s unless renewed.
		CONFIG_GET_MODEL                = 24, // ModelPacket          -> droid type, model name (e.g. of a URDF model)
		CONFIG_RESET_ESTOP              = 25, // (no payload)         -> OK if the droid allows remote reset and it was
		                                      //   reset (paired transmitters and configurators), else ERROR
		CONFIG_GET_VERSION              = 26, // VersionPacket        -> library version, protocol version, firmware
		                                      //   version string (paired nodes)
		// Actions (see BBRActions.h). Paired nodes may list them; only the active transmitter may perform them (link
		// up, no E-stop).
		CONFIG_GET_NUM_ACTION_GROUPS    = 27, // CountPacket          -> number of action groups
		CONFIG_GET_ACTION_GROUP_NAME    = 28, // ParamGroupNamePacket group -> name
		CONFIG_GET_NUM_ACTIONS          = 29, // ParamCountPacket     group -> number of actions in it
		CONFIG_GET_ACTION_INFO          = 30, // ActionInfoPacket     group, index -> type, state, name
		CONFIG_DO_ACTION                = 31, // ActionPacket         group, index, value (ActionValue) -> state after it
		CONFIG_FACTORY_RESET            = 63  // L->R - parameter: MAGIC
	};

	enum ConfigReplyType {
		CONFIG_TRANSMIT_NOREPLY       = 0, // No reply requested
		CONFIG_TRANSMIT_REPLY         = 1, // Reply requested
		CONFIG_REPLY_OK               = 2, // Reply OK
		CONFIG_REPLY_ERROR            = 3  // Something went wrong
	};

	struct BBR_PACKED CountPacket {
		uint8_t count;
	};

	struct BBR_PACKED NamePacket {
		uint8_t index;
		PackedName<NAME_MAXLEN> name;           // input names: up to MAX_INPUT_NAME_LEN (13) chars of [A-Za-z0-9_]
	};

	struct BBR_PACKED MixPacket {
		uint8_t input;
		int8_t i1_0, i1_25, i1_50, i1_75, i1_100;
		int8_t i2_0, i2_25, i2_50, i2_75, i2_100;
		AxisID a1 : 7;
		AxisID a2 : 7;
		MixType m : 2;
	};

	struct BBR_PACKED ParamCountPacket {
		uint8_t group;
		uint8_t count;
	};

	struct BBR_PACKED ParamGroupNamePacket {
		uint8_t group;
		PackedName<GROUP_NAME_BYTES> name;      // 18 chars, 6 bits each; fills the packet
	};

	struct BBR_PACKED ParamNamePacket {
		uint8_t group;
		uint8_t index;
		PackedName<PARAM_NAME_BYTES> name;      // 17 chars, 6 bits each; fills the packet
	};

	struct BBR_PACKED ParamInfoPacket {
		uint8_t group;
		uint8_t index;
		uint8_t type     : 3;                   // Parameter::Type
		bool hasMin      : 1;
		bool hasMax      : 1;
		bool readOnly    : 1;
		bool secret      : 1;                   // can be set, never read
		uint8_t reserved : 1;                   // for another flag later
		uint32_t min, max, step;                // ParameterValue::raw, in the parameter's type; strings: max = max length
	};

	// String values travel in chunks. Every chunk carries the total length and a checksum of the whole value:
	// readers detect a value that changed between chunks, writers' chunks are collected and the value is applied
	// only after the last one, if the checksum matches -- a parameter never holds half a string.
	static const uint8_t STRING_CHUNK_LEN = 9;
	struct BBR_PACKED ParamStringPacket {
		uint8_t group;
		uint8_t index;
		uint8_t type;                           // Parameter::TYPE_STRING
		uint8_t offset;                         // of this chunk in the value
		uint8_t totalLength;                    // of the whole value
		uint8_t checksum;                       // of the whole value (low byte of its CRC32)
		char data[STRING_CHUNK_LEN];            // up to 9 chars from offset, zero-padded
	};

	struct BBR_PACKED ParamValuePacket {
		uint8_t group;
		uint8_t index;
		uint8_t type;                           // Parameter::Type; a SET with the wrong type is rejected
		uint32_t value;                         // ParameterValue::raw
	};

	struct BBR_PACKED TelemInfoPacket {
		uint8_t group;
		uint8_t index;
		uint8_t unit;                           // TelemetryUnit
		float scale;                            // value per integer step
		uint8_t streamIndex;                    // position of the channel in the frames
	};

	struct BBR_PACKED TelemStreamPacket {
		uint8_t rateHz;                         // request: frames per second, 0 = stop
		uint8_t channels;                       // reply: channels per frame
		uint8_t parts;                          // reply: packets per frame
	};

	struct BBR_PACKED ModelPacket {
		uint8_t droidType;                      // DroidType
		PackedName<PARAM_NAME_BYTES> name;      // model name, 17 chars of [A-Za-z0-9_]; empty: none
	};

	struct BBR_PACKED VersionPacket {
		uint8_t libMajor, libMinor, libPatch;   // BBRemotes library version (BBR_VERSION_*)
		uint8_t protocolVersion;                // MONACO_PROTOCOL_VERSION
		MaxlenString firmware;                  // the node's own firmware version, set with setFirmwareVersion(); may be empty
	};

	struct BBR_PACKED ActionInfoPacket {
		uint8_t group;
		uint8_t index;
		uint8_t type     : 2;                   // ActionType
		bool    state    : 1;                   // toggle on / hold active
		uint8_t reserved : 5;
		uint8_t reserved2;                      // 0 (room for an optional feature, e.g. a button binding)
		PackedName<ACTION_NAME_BYTES> name;     // 14 chars, 6 bits each; fills the packet
	};

	struct BBR_PACKED ActionPacket {
		uint8_t group;
		uint8_t index;
		uint8_t value;                          // ActionValue
		bool    state    : 1;                   // reply: toggle on / hold active, after the request
		uint8_t reserved : 7;
	};

	struct BBR_PACKED ChannelPacket {
		uint8_t channel;
		uint8_t timeoutTenths;                  // SET_CHANNEL: fall back to the old channel after this many 0.1 s
	};

	ConfigType      type  : 6;
	ConfigReplyType reply : 2;
	union {
		CountPacket count;
		NamePacket name;
		MixPacket mix;
		ParamCountPacket paramCount;
		ParamGroupNamePacket paramGroupName;
		ParamNamePacket paramName;
		ParamInfoPacket paramInfo;
		ParamValuePacket paramValue;
		ParamStringPacket paramString;
		ChannelPacket channel;
		TelemInfoPacket telemInfo;
		TelemStreamPacket telemStream;
		ModelPacket model;
		VersionPacket version;
		ActionInfoPacket actionInfo;
		ActionPacket action;
	} cfgPayload;
};

inline void axisMixToMixPacket(InputID input, const AxisMix& mix, MConfigPacket::MixPacket& mp) {
	mp.input = input;
	mp.i1_0 = mix.interp1.i0;
	mp.i1_25 = mix.interp1.i25;
	mp.i1_50 = mix.interp1.i50;
	mp.i1_75 = mix.interp1.i75;
	mp.i1_100 = mix.interp1.i100;
	mp.i2_0 = mix.interp2.i0;
	mp.i2_25 = mix.interp2.i25;
	mp.i2_50 = mix.interp2.i50;
	mp.i2_75 = mix.interp2.i75;
	mp.i2_100 = mix.interp2.i100;
	mp.a1 = mix.axis1;
	mp.a2 = mix.axis2;
	mp.m = mix.mixType;
}

inline void mixPacketToAxisMix(const MConfigPacket::MixPacket& mp, InputID& input, AxisMix& mix) {
	input = mp.input;
	mix.interp1 = {mp.i1_0, mp.i1_25, mp.i1_50, mp.i1_75, mp.i1_100};
	mix.interp2 = {mp.i2_0, mp.i2_25, mp.i2_50, mp.i2_75, mp.i2_100};
	mix.axis1 = mp.a1;
	mix.axis2 = mp.a2;
	mix.mixType = mp.m;
}

/*
	Telemetry frame packets (extended telemetry, see BBRTelemetry.h): MPacket type STATE with the `extended` bit.
	A frame holds all channels of the sender's telemetry registry, six 16 bit values per packet, in stream order;
	`parts` packets make a frame (up to 16, i.e. 96 channels).
*/
struct BBR_PACKED MTelemetryPacket {
	uint16_t timestamp;                         // sender's clock, ms (wraps every 65.5 s)
	uint8_t frame;                              // frame counter (wraps)
	uint8_t part  : 4;                          // packet number in the frame
	uint8_t parts : 4;                          // packets per frame, minus 1 (0..15 -> 1..16)
	int16_t values[6];                          // channels part*6 .. part*6+5 (unused: 0)
};

struct BBR_PACKED MPacket {
	enum PacketType {
		PACKET_TYPE_CONTROL  = 0,
		PACKET_TYPE_STATE    = 1,
		PACKET_TYPE_CONFIG   = 2,
		PACKET_TYPE_PAIRING  = 3
	};

	enum PacketSource {
		PACKET_SOURCE_LEFT_REMOTE    = 0,
		PACKET_SOURCE_RIGHT_REMOTE   = 1,
		PACKET_SOURCE_DROID          = 2,
		PACKET_SOURCE_TEST_ONLY      = 3
	};

	// All of these 
	PacketType type             : 2; // set by transmitter / receiver / whoever creates the packet
	PacketSource source         : 2; // set by MProtocol::sendPacket() or subclass
	mutable uint8_t seqnum      : 3; // set by MProtocol::sendPacket() or subclass
	uint8_t extended            : 1; // with type STATE: an extended telemetry packet (MTelemetryPacket)

	union {
		MControlPacket control;
		MStatePacket state;
		MConfigPacket config;
		MPairingPacket pairing;
		MTelemetryPacket telemetry;
	} payload;

	mutable uint8_t crc : 8;

	MPacket(PacketType t, PacketSource s, unsigned long seq) {
		memset((void*)this, 0, sizeof(MPacket));
		type = t;
		source = s;
		seqnum = seq%8;
		extended = 0;
	}
	// Zero everything so reserved bits and unused payload bytes never carry stack garbage onto the wire.
	MPacket() { memset((void*)this, 0, sizeof(MPacket)); }
	uint8_t calculateCRC() const;
};

// The packet size is part of the wire format of every transport (ESP-NOW, XBee, UDP, Sat). Payloads must fit
// into the existing union; parameter packets are sized to fill a config payload exactly.
// The sizes below are part of the wire format too. If they fail on Windows, the compiler uses Microsoft's bit
// field layout: compile with -mno-ms-bitfields (see BBR_PACKED in BBRConfig.h). Bit positions within the
// structs can't be checked here; wireFormatOK() checks them when a protocol starts, test/host in CI.
#define BBR_LAYOUT_MSG "Monaco wire format: wrong struct layout (on Windows: compile with -mno-ms-bitfields)"
static_assert(sizeof(MConfigPacket) <= 16, "MConfigPacket must fit into the MPacket payload");
static_assert(sizeof(MPacket) == 18, BBR_LAYOUT_MSG);
static_assert(sizeof(MTelemetryPacket) == 16, BBR_LAYOUT_MSG);
static_assert(sizeof(MControlPacket) == 14, BBR_LAYOUT_MSG);
static_assert(sizeof(MStatePacket) == 9, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket) == 16, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket::PairingDiscovery) == 14, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket::PairingRequest) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket::PairingChallenge) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket::PairingProof) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MPairingPacket::PairingReply) == 13, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::MixPacket) == 13, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::ParamInfoPacket) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::ParamStringPacket) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::ParamValuePacket) == 7, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::TelemInfoPacket) == 8, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::VersionPacket) == 14, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::ActionInfoPacket) == 15, BBR_LAYOUT_MSG);
static_assert(sizeof(MConfigPacket::ActionPacket) == 4, BBR_LAYOUT_MSG);
static_assert(sizeof(NodeAddr) == 8, BBR_LAYOUT_MSG);
static_assert(offsetof(MPacket, payload) == 1, BBR_LAYOUT_MSG);
static_assert(offsetof(MConfigPacket, cfgPayload) == 1, BBR_LAYOUT_MSG);
static_assert(offsetof(MPairingPacket, pairingPayload) == 1, BBR_LAYOUT_MSG);

/**
 * Checks once that packets with known field values come out as the bytes doc/Protocol.md says, i.e. that the
 * compiler laid out the bit fields as expected. Prints what is wrong. Every Monaco protocol's init() calls it
 * and fails if it fails: a node with a wrong layout would send packets that others misread.
 */
bool wireFormatOK();

static const uint8_t MAX_SEQUENCE_NUMBER = 8;

std::string serializePacket(const MPacket& packet);
bool deserializePacket(MPacket &packet, const std::string& str);

/**
 * Satellite line format, used between MSatProtocol and a SatBridge over a serial line:
 *
 *     [<address, 16 hex digits>/<packet, 36 hex digits>]
 *
 * Towards the satellite side the address is the sender's (e.g. a remote's ESP-NOW MAC); towards the radio
 * side it is the destination, or SAT_BROADCAST_ADDR for a broadcast. 55 characters per packet.
 */
static const NodeAddr SAT_BROADCAST_ADDR = {{0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff}};
static const size_t SAT_LINE_LENGTH = 1 + 2*sizeof(NodeAddr) + 1 + 2*sizeof(MPacket) + 1;
std::string serializeSatLine(const NodeAddr& addr, const MPacket& packet);
//! Parses one complete line (with brackets). Checks length, hex digits and the packet CRC.
bool deserializeSatLine(const std::string& line, NodeAddr& addr, MPacket& packet);

/**
 * A SatBridge's spectrum measurement, the answer to "~spectrum" (see Protocol::measureSpectrum()):
 *
 *     ~spectrum <dbm|pct> <current channel> <channel>:<center MHz>:<value in tenths> ...
 *
 * e.g. "~spectrum pct 6 1:2412:0 2:2417:35 ... 13:2472:1000" -- tenths, so neither end depends on how floats
 * are printed. "~spectrum failed" if the radio can't measure. Without the line end; at most about 230 characters.
 */
std::string serializeSpectrumLine(const SpectrumMeasurement& m);
//! Parses such a line (without its line end). False for "~spectrum failed" and for anything malformed.
bool parseSpectrumLine(const std::string& line, SpectrumMeasurement& m);

//! Collects Sat lines from a byte stream. '[' always starts a new line (it can't occur inside one), bytes
//! outside a line are ignored, and a line never grows beyond SAT_LINE_LENGTH -- so it resyncs after garbage.
class SatLineReader {
public:
    //! Feed one byte. Returns true when a complete line (from '[' to ']') is available in line().
    bool feed(char c);
    //! True if the last byte fed was outside a line (e.g. log text from the other end).
    bool lastWasOutside() const { return outside_; }
    const std::string& line() const { return line_; }
protected:
    std::string line_;
    bool complete_ = false;
    bool outside_ = false;
};

}; // namespace rmt
}; // namespace bb

#endif // BBRMPACKET_H