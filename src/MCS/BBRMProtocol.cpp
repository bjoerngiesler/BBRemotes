#include "BBRMProtocol.h"
#include "BBRMReceiver.h"
#include "BBRMTransmitter.h"

#include <limits.h> // for ULONG_MAX
#include <math.h>

using namespace bb;
using namespace bb::rmt;

#if !defined(WRAPPEDDIFF)
#define WRAPPEDDIFF(a, b, max) ((a>=b) ? a-b : (max-b)+a)
#endif // WRAPPEDDIFF

#if !defined(MAX)
#define MAX(x, y) ((x<y)?y:x)
#endif // MAX


MProtocol::MProtocol(): packetReceivedCB_(nullptr) {
	sentComealive_ = false;
    seqnum_ = 0;
	ownKey_ = defaultKey();
}

PairingKey& MProtocol::defaultKey() {
	static PairingKey key = [] {
#if defined(BBR_PAIRING_KEY)
		PairingKey k = PairingKey::fromHex(BBR_PAIRING_KEY);
		if(!k.valid) printf("BBR_PAIRING_KEY is not 32 hex digits -- no pairing key\n");
		return k;
#else
		return PairingKey();
#endif
	}();
	return key;
}

void MProtocol::setPairingKey(const PairingKey& key) {
	ownKey_ = key;
	linkKeysChanged(); // XBee: the radio's key may be this one
}

void MProtocol::pairedNodeRemoved(const NodeAddr& addr) {
	if(linkKeys_.erase(addr) > 0) linkKeysChanged();
	challenges_.erase(addr);
}

void MProtocol::addressSuffix(const NodeAddr& addr, uint8_t out[3]) {
	// 3 bytes of the address's hash: the address's own bytes may be the same for many nodes (every XBee's
	// high word is Digi's 0013A200)
	uint8_t h[SHA256::DIGEST_SIZE];
	SHA256::hash(addr.byte, sizeof addr.byte, h);
	out[0] = h[0]; out[1] = h[1]; out[2] = h[2];
}

bool MProtocol::sendPairingPacket(const NodeAddr& addr, MPacket& packet) {
	return pairingByBroadcast() ? sendBroadcastPacket(packet) : sendPacket(addr, packet);
}

// The MACs of the handshake (see MPairingPacket): HMAC(key, tag | node nonce | requester nonce | extra)
static void pairingMAC(const PairingKey& key, const char* tag, const uint8_t* nodeNonce, const uint8_t* reqNonce,
                       const void* extra, size_t extraLen, uint8_t out[SHA256::DIGEST_SIZE]) {
	uint8_t nonces[MPairingPacket::NONCE_SIZE + MPairingPacket::PROOF_NONCE_SIZE];
	memcpy(nonces, nodeNonce, MPairingPacket::NONCE_SIZE);
	memcpy(nonces + MPairingPacket::NONCE_SIZE, reqNonce, MPairingPacket::PROOF_NONCE_SIZE);
	hmacSHA256(key.bytes, PairingKey::SIZE, tag, 4, nonces, sizeof nonces, extra, extraLen, out);
}

static PairingKey linkKeyFor(const PairingKey& key, bool derive, const uint8_t* nodeNonce, const uint8_t* reqNonce) {
	if(!derive) return key;
	uint8_t mac[SHA256::DIGEST_SIZE];
	pairingMAC(key, "BBRl", nodeNonce, reqNonce, nullptr, 0, mac);
	PairingKey k;
	memcpy(k.bytes, mac, PairingKey::SIZE);
	k.valid = true;
	return k;
}

static_assert(sizeof(MProtocol::StoredSettings) <= sizeof(StorageBlock::protocolSpecific), "protocolSpecific too small");

bool MProtocol::serialize(StorageBlock& block) {
	StoredSettings s = {};
	s.source = source_;
	s.primary = primary_ ? 1 : 0;
	s.channel = storedChannel_;
	memcpy(block.protocolSpecific, &s, sizeof(s));
	bool res = Protocol::serialize(block);
	for(int i = 0; i < block.numPairedNodes; i++) {
		auto it = linkKeys_.find(block.pairedNodes[i].addr);
		if(it != linkKeys_.end()) memcpy(block.pairedKeys[i], it->second.bytes, PairingKey::SIZE);
		else memset(block.pairedKeys[i], 0, PairingKey::SIZE);
	}
	return res;
}
    
bool MProtocol::deserialize(StorageBlock& block) {
	StoredSettings s;
	memcpy(&s, block.protocolSpecific, sizeof(s));
	source_ = (MPacket::PacketSource)s.source;
	primary_ = (s.primary != 0);
	storedChannel_ = s.channel;
	if(storedChannel_ != 0 && supportsChannelChange() && currentChannel() != storedChannel_) {
		if(!setChannel(storedChannel_)) printf("Could not switch to stored channel %d\n", storedChannel_);
	}
	bool res = Protocol::deserialize(block);
	linkKeys_.clear();
	static const uint8_t zero[PairingKey::SIZE] = {0};
	for(int i = 0; i < block.numPairedNodes && i < StorageBlock::MAX_NUM_NODES; i++) {
		if(memcmp(block.pairedKeys[i], zero, PairingKey::SIZE) == 0) continue;
		PairingKey k;
		memcpy(k.bytes, block.pairedKeys[i], PairingKey::SIZE);
		k.valid = true;
		linkKeys_[block.pairedNodes[i].addr] = k;
	}
	linkKeysChanged();
	return res;
}

static const char* packetSourceName(uint8_t source) {
	switch(source) {
	case MPacket::PACKET_SOURCE_LEFT_REMOTE:  return "left remote";
	case MPacket::PACKET_SOURCE_RIGHT_REMOTE: return "right remote";
	case MPacket::PACKET_SOURCE_DROID:        return "droid";
	case MPacket::PACKET_SOURCE_TEST_ONLY:    return "test only";
	default:                                  return "invalid";
	}
}

static void describeSettings(uint8_t source, bool primary, uint8_t channel, std::vector<std::pair<std::string,std::string>>& details) {
	details.push_back({"Packet source", packetSourceName(source)});
	details.push_back({"Primary", primary ? "yes" : "no"});
	details.push_back({"Channel", channel == 0 ? std::string("default") : std::to_string(channel)});
}

void MProtocol::describeStored(const uint8_t* protocolSpecific, std::vector<std::pair<std::string,std::string>>& details) {
	StoredSettings s;
	memcpy(&s, protocolSpecific, sizeof(s));
	describeSettings(s.source, s.primary != 0, s.channel, details);
}

void MProtocol::describe(ProtocolDescription& desc) {
	Protocol::describe(desc);
	describeSettings(source_, primary_, storedChannel_, desc.details);
	if(supportsChannelChange()) desc.details.push_back({"Current channel", std::to_string(currentChannel())});
}


Transmitter* MProtocol::createTransmitter(uint8_t transmitterType) {
#if BBR_HAS_TRANSMITTER
    if(transmitter_ == nullptr) {
        transmitter_ = new MTransmitter(this);
    }
	transmitter_->setPrimary(primary_);
    return transmitter_;
#else
    return nullptr; // receiver-only build (BBRConfig.h)
#endif
}

Receiver* MProtocol::createReceiver() {
	if(receiver_ == nullptr) {
		receiver_ = new MReceiver;
	}
    return receiver_;
}

// No control packets (ours or forwarded) while searching or pairing on a radio with channels: if their receiver is
// switched off or on another channel, the radio's retries hold up everything else, and searches find next to nothing.
MProtocol::ControlPause::ControlPause(MProtocol* p): p_(p), before_(p->controlPaused_) {
	p_->controlPaused_ = true;
	// What is already queued goes out first, which can take 2 s: the radio answers this only afterwards
	if(!before_) for(int i=0; i<3; i++) if(p_->setChannel(p_->currentChannel())) break;
}

bool MProtocol::sendPacket(const NodeAddr& addr, MPacket& packet, bool bumpS) {
	// See ControlPause. An E-stop still goes out.
	if(controlPaused_ && packet.type == MPacket::PACKET_TYPE_CONTROL && !packet.payload.control.estop) return true;
	stampPacket(packet);
	if(!transmitRaw(addr, packet)) return false;
	if(bumpS) bumpSeqnum();
	return true;
}

bool MProtocol::sendBroadcastPacket(MPacket& packet, bool bumpS) {
	stampPacket(packet);
	if(!transmitRawBroadcast(packet)) {
		printf("Failed to send broadcast packet\n");
		return false;
	}
	if(bumpS) bumpSeqnum();
	return true;
}

bool MProtocol::incomingPacket(const NodeAddr& addr, const MPacket& packet) {
	if(forwardCB_ != nullptr) { // bridge: hand it on, don't act on it
		forwardCB_(addr, packet);
		return true;
	}

	bool res;
	MConfigPacket::ConfigReplyType reply = packet.payload.config.reply;
	MPacket packet2 = packet;

	if(packetReceivedCB_ != nullptr) packetReceivedCB_(addr, packet);
	if(isPaired(addr)) noteIncoming(addr); // link quality (see linkStats())

	// A paired node with another protocol version (one side got new firmware): its packets may mean something
	// else, so only pairing packets count until the versions match again (see versionError()).
	if(packet.type != MPacket::PACKET_TYPE_PAIRING && versionError(addr) != PAIRING_ERROR_NONE) {
		static unsigned long lastWarning = 0;
		if(lastWarning == 0 || WRAPPEDDIFF(millis(), lastWarning, ULONG_MAX) > 5000) {
			lastWarning = millis() | 1;
			printf("Ignoring %s: it speaks Monaco protocol version %d, we speak %d -- update the %s\n", addr.toString().c_str(),
			       announcedVersions_[addr], MONACO_PROTOCOL_VERSION,
			       versionError(addr) == PAIRING_ERROR_PEER_TOO_OLD ? "other node's firmware" : "firmware here");
		}
		return false;
	}

	switch(packet.type) {
	case MPacket::PACKET_TYPE_CONTROL:
		if(receiver_ == nullptr) {
			static unsigned long lastWarning = 0;   // e.g. another node's transmitter, 25 times a second
			if(lastWarning == 0 || millis() - lastWarning > 5000) {
				lastWarning = millis() | 1;
				printf("Got control packets from %s but we are not a receiver.\n", addr.toString().c_str());
			}
			return false;
		}
		// Only paired transmitters drive us. (Anyone else on the same network or radio channel could otherwise.)
		if(!isPaired(addr)) {
			static bool warned = false;
			static unsigned long lastWarning = 0;
			if(!warned || millis() - lastWarning > 5000) {
				warned = true;
				lastWarning = millis();
				printf("Ignoring control packets from %s: not paired\n", addr.toString().c_str());
			}
			return false;
		}
		{
			const MControlPacket& c = packet.payload.control;
			bool primary = c.primary;
			// Transmitter heartbeat: a radio that keeps sending while the transmitter's control loop is stuck
			// counts as a lost link. The packets aren't used then, and the timeout fires as usual.
			bool stalled = heartbeatStalled(primary ? heartbeats_ : secondaryHeartbeats_, addr, c);

			// One transmitter drives at a time: the first one heard, until another takes over by holding a button.
			if(!hasActiveTx_) {
				activeTx_ = addr;
				hasActiveTx_ = true;
				printf("Active transmitter: %s\n", addr.toString().c_str());
			}
			if(addr != activeTx_) {
				if(c.estop) receiver_->triggerEstop(); // anyone's E-stop counts
				if(!stalled && takeoverHeld(addr, c)) {
					printf("Transmitter %s takes over from %s\n", addr.toString().c_str(), activeTx_.toString().c_str());
					activeTx_ = addr;
					receiver_->applyFailsafe();
					releasePendingPrimary_ = releasePendingSecondary_ = true;
				}
				return true; // not for the inputs
			}

			if(stalled) {
				static unsigned long lastWarning = 0;
				unsigned long now = millis();
				if(lastWarning == 0 || WRAPPEDDIFF(now, lastWarning, ULONG_MAX) > 5000) {
					lastWarning = now | 1;
					printf("Transmitter %s still sends, but its control loop has stopped: ignoring its %s packets\n",
					       addr.toString().c_str(), primary ? "primary" : "secondary");
				}
				// Lost since the counter stopped, not a timeout from now: step() acts on it right away
				if(primary) lastCommHappenedMS_ = heartbeats_[addr].changedMS;
				else lastSecondaryMS_ = secondaryHeartbeats_[addr].changedMS;
				if(primary) {
					if(c.estop) receiver_->triggerEstop(); // an E-stop still counts
					return true;
				}
			} else if(primary) {
				commHappened();
			} else {
				secondaryCommHappened();
			}
			// Secondary packets (the right remote of a pair) feed the inputs only while the primary link is up:
			// otherwise a drive input on the right remote would re-arm and drive with no timeout watching it. The
			// E-stop bit and the raw data callback (a left remote forwarding its right half) still work.
			bool deliverInputs = primary || (!stalled && controlLinkUp());
			// After a takeover the button that was held to take over mustn't fire whatever it is mapped to
			bool& releasePending = primary ? releasePendingPrimary_ : releasePendingSecondary_;
			if(releasePending) {
				if(c.anyButtonPressed()) deliverInputs = false;
				else releasePending = false;
			}
			return ((MReceiver*)receiver_)->incomingControlPacket(addr, packet.source, packet.seqnum, c, deliverInputs);
		}
		break;

	case MPacket::PACKET_TYPE_STATE:
		//printf("Incoming state packet from %s\n", addr.toString().c_str());
		//return ((MReceiver*)receiver_)->incomingStatePacket(addr, packet.source, packet.seqnum, packet.payload.state);
		if(packet.extended) return incomingTelemetryPacket(addr, packet.payload.telemetry);
		return incomingStatePacket(addr, packet.source, packet.seqnum, packet.payload.state);
		break;

	case MPacket::PACKET_TYPE_CONFIG:
		// A reply nobody waits for (it came too late, or to sendAction()): dropped without a word
		if(reply == MConfigPacket::CONFIG_REPLY_ERROR || reply == MConfigPacket::CONFIG_REPLY_OK) return false;
		{
			// Actions come up to 10 times a second while a remote holds one: not worth a line each
			bool quiet = packet.payload.config.type == MConfigPacket::CONFIG_DO_ACTION;
			if(!quiet) printf("Config packet from %s\n", addr.toString().c_str());
			res = incomingConfigPacket(addr, packet.source, packet.seqnum, packet2.payload.config);
			if(!quiet) printf("Sending reply with %s flag set\n", res ? "OK" : "ERROR");
		}
		// sendAction() wants no answer: a held action's renewals, 10 per second, would double their load on the link
		if(reply == MConfigPacket::CONFIG_TRANSMIT_NOREPLY && packet.payload.config.type == MConfigPacket::CONFIG_DO_ACTION) return res;
		packet2.payload.config.reply = res ? MConfigPacket::CONFIG_REPLY_OK : MConfigPacket::CONFIG_REPLY_ERROR;

		return sendPacket(addr, packet2);
		break;

	case MPacket::PACKET_TYPE_PAIRING:
		incomingPairingPacket(addr, packet.source, packet.seqnum, packet.payload.pairing);
		break;

	default:
		printf("Error: Unknown packet type %d\n", packet.type);
		return false;
	}

    return true;
}

bool MProtocol::takeoverHeld(const NodeAddr& addr, const MControlPacket& c) {
	std::map<NodeAddr, unsigned long>& holds = c.primary ? holdStartPrimary_ : holdStartSecondary_;
	if(c.estop || !c.anyButtonPressed()) { holds.erase(addr); return false; } // an E-stop combo isn't a takeover
	unsigned long now = millis();
	auto it = holds.find(addr);
	if(it == holds.end()) { holds[addr] = now; return false; }
	if(WRAPPEDDIFF(now, it->second, ULONG_MAX) < takeoverHoldMS_) return false;
	holdStartPrimary_.erase(addr);
	holdStartSecondary_.erase(addr);
	return true;
}

bool MProtocol::heartbeatStalled(std::map<NodeAddr, HeartbeatState>& states, const NodeAddr& addr, const MControlPacket& c) {
	if(!c.heartbeatActive) return false;
	HeartbeatState& hb = states[addr];
	unsigned long now = millis();
	if(!hb.valid || c.heartbeat != hb.value) { hb.value = c.heartbeat; hb.changedMS = now; hb.valid = true; return false; }
	return commTimeoutSeconds_ > 0 && WRAPPEDDIFF(now, hb.changedMS, ULONG_MAX) > (unsigned long)(commTimeoutSeconds_ * 1000);
}

bool MProtocol::incomingConfigPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, MConfigPacket& packet) {
	if(packet.type == MConfigPacket::CONFIG_SET_CHANNEL || packet.type == MConfigPacket::CONFIG_CONFIRM_CHANNEL) {
		return handleChannelRequest(addr, packet);
	}

	// Version: anyone paired
	if(packet.type == MConfigPacket::CONFIG_GET_VERSION) {
		if(!isPaired(addr)) return false;
		MConfigPacket::VersionPacket& v = packet.cfgPayload.version;
		v.libMajor = BBR_VERSION_MAJOR; v.libMinor = BBR_VERSION_MINOR; v.libPatch = BBR_VERSION_PATCH;
		v.protocolVersion = MONACO_PROTOCOL_VERSION;
		v.firmware = firmwareVersion_;
		return true;
	}

	// Actions: listing for anyone paired, performing for the active transmitter
	if(packet.type >= MConfigPacket::CONFIG_GET_NUM_ACTION_GROUPS && packet.type <= MConfigPacket::CONFIG_DO_ACTION) {
		return handleActionRequest(addr, packet);
	}

	// Extended telemetry and model: anyone paired (checked in the handler).
	if(packet.type >= MConfigPacket::CONFIG_GET_NUM_TELEM_GROUPS && packet.type <= MConfigPacket::CONFIG_GET_MODEL) {
		return handleTelemetryRequest(addr, packet);
	}

	// Parameters: anyone paired may read, only configurators may set or save (checked in the handler).
	if(packet.type >= MConfigPacket::CONFIG_GET_NUM_PARAMS && packet.type <= MConfigPacket::CONFIG_SAVE_PARAMS) {
		return handleParameterRequest(addr, packet);
	}

	// E-stop reset: paired transmitters and configurators, if the droid allows it
	if(packet.type == MConfigPacket::CONFIG_RESET_ESTOP) {
		if(receiver_ == nullptr || !receiver_->remoteEstopReset()) {
			printf("Rejecting E-stop reset from %s: not allowed on this droid\n", addr.toString().c_str());
			return false;
		}
		if(!isPairedAsConfigurator(addr) && !isPairedAsTransmitter(addr)) {
			printf("Rejecting E-stop reset from %s: not paired\n", addr.toString().c_str());
			return false;
		}
		receiver_->resetEstop();
		return true;
	}

	// Inputs and mixes: only for paired configurators
	if(!isPairedAsConfigurator(addr)) {
		printf("Rejecting config request from %s: not a paired configurator\n", addr.toString().c_str());
		return false;
	}

	if(packet.type == packet.CONFIG_GET_NUM_INPUTS) {
		if(receiver_ == nullptr) return false;
		printf("Got request for num inputs, replying with %d\n", receiver_->numInputs());
		packet.cfgPayload.count.count = receiver_->numInputs();
		return true;
	}

	if(packet.type == packet.CONFIG_GET_INPUT_NAME) {
		if(receiver_ == nullptr) return false;
		if(receiver_->numInputs() <= packet.cfgPayload.name.index) return false;
		const std::string& name = receiver_->inputName(packet.cfgPayload.name.index);
		packet.cfgPayload.name.name = name;
		printf("Got request for input #%d, replying with \"%s\"\n", packet.cfgPayload.name.index, name.c_str());
		return true;
	}

	if(packet.type == packet.CONFIG_GET_MIX) {
		if(receiver_ == nullptr) return false;
		if(receiver_->numInputs() <= packet.cfgPayload.mix.input) return false;
		axisMixToMixPacket(packet.cfgPayload.mix.input, receiver_->mixForInput(packet.cfgPayload.mix.input), packet.cfgPayload.mix);
		printf("Got request for mix #%d, replying with mix", packet.cfgPayload.mix.input);
		return true;
	}

	if(packet.type == packet.CONFIG_SET_MIX) {
		if(receiver_ == nullptr) return false;
		if(receiver_->numInputs() <= packet.cfgPayload.mix.input) return false;
		AxisMix mix;
		InputID input;
		mixPacketToAxisMix(packet.cfgPayload.mix, input, mix);
		receiver_->setMix(input, mix);
		storedStateChanged();
		printf("Got request to set mix for #%d", input);
		return true;
	}

	return false;
}

// ---- Channel change: node side ----

bool MProtocol::handleChannelRequest(const NodeAddr& addr, MConfigPacket& packet) {
	if(!isPairedAsConfigurator(addr)) {
		printf("Rejecting channel change from %s: not a paired configurator\n", addr.toString().c_str());
		return false;
	}
	if(!supportsChannelChange()) return false;
	uint8_t ch = packet.cfgPayload.channel.channel;

	if(packet.type == MConfigPacket::CONFIG_SET_CHANNEL) {
		bool valid = false;
		for(uint8_t c: availableChannels()) if(c == ch) valid = true;
		if(!valid) return false;
		if(channelState_ != CHANNEL_TRIAL) previousChannel_ = currentChannel(); // a repeated request keeps the real old one
		trialChannel_ = ch;
		trialTimeoutMS_ = (unsigned long)packet.cfgPayload.channel.timeoutTenths * 100;
		channelConfigurator_ = addr;
		channelState_ = CHANNEL_SWITCH_PENDING; // switch in step(), after the OK reply has gone out on the old channel
		printf("Channel change to %d requested by %s\n", ch, addr.toString().c_str());
		return true;
	}

	// CONFIRM
	if(channelState_ == CHANNEL_TRIAL && ch == trialChannel_ && addr == channelConfigurator_) {
		commitChannel(ch);
		return true;
	}
	return channelState_ == CHANNEL_IDLE && currentChannel() == ch; // a repeated confirm
}

void MProtocol::stepChannelChange() {
	unsigned long now = millis();
	if(channelState_ == CHANNEL_SWITCH_PENDING) {
		if(setChannel(trialChannel_)) {
			channelState_ = CHANNEL_TRIAL;
			trialStartMS_ = now;
			lastTrialComealiveMS_ = 0;
		} else {
			printf("Could not switch to channel %d\n", trialChannel_);
			channelState_ = CHANNEL_IDLE;
		}
	} else if(channelState_ == CHANNEL_TRIAL) {
		if(now - trialStartMS_ > trialTimeoutMS_) {
			printf("No confirmation for channel %d, falling back to %d\n", trialChannel_, previousChannel_);
			setChannel(previousChannel_);
			channelState_ = CHANNEL_IDLE;
			sendComealiveNow();
		} else if(lastTrialComealiveMS_ == 0 || now - lastTrialComealiveMS_ >= 200) {
			sendComealiveNow(); // "I'm here" on the new channel, until the configurator confirms
			lastTrialComealiveMS_ = now;
		}
	}
}

void MProtocol::commitChannel(uint8_t ch) {
	storedChannel_ = ch;
	channelState_ = CHANNEL_IDLE;
	for(auto& n: pairedNodes_) n.protoSpecific = ch;
	printf("Channel %d committed\n", ch);
	storedStateChanged();
	if(channelChangedCB_ != nullptr) channelChangedCB_(this, ch);
}

// ---- Channel change: configurator side ----

bool MProtocol::changeChannel(uint8_t channel, float timeout) {
	std::vector<NodeDescription> nodes = pairedNodes_;
	return moveNodesToChannel(nodes, channel, timeout);
}

bool MProtocol::moveNodesToChannel(const std::vector<NodeDescription>& nodes, uint8_t channel, float timeout) {
	if(!supportsChannelChange()) return false;
	bool valid = false;
	for(uint8_t c: availableChannels()) if(c == channel) valid = true;
	if(!valid) {
		printf("Channel %d is not available\n", channel);
		return false;
	}
	uint8_t oldChannel = currentChannel();
	// Nodes wait a bit longer than we do before falling back, so they don't leave while we still confirm.
	float nodeTimeout = timeout + 2.0f;
	uint8_t tenths = nodeTimeout * 10 > 255 ? 255 : uint8_t(nodeTimeout * 10);

	// Phase 1: announce on the old channel; everyone must accept.
	for(auto& n: nodes) {
		MConfigPacket req = {}, rep = {};
		req.type = MConfigPacket::CONFIG_SET_CHANNEL;
		req.cfgPayload.channel.channel = channel;
		req.cfgPayload.channel.timeoutTenths = tenths;
		if(!configRequest(n.addr, req, [](const MConfigPacket&) { return true; }, rep)) {
			printf("%s did not accept the channel change -- aborting (nodes that accepted fall back by themselves)\n", n.addr.toString().c_str());
			return false;
		}
	}

	// Phase 2: switch, and wait until every node shows up on the new channel.
	if(!setChannel(channel)) return false;
	std::vector<NodeAddr> missing;
	for(auto& n: nodes) missing.push_back(n.addr);
	unsigned long start = millis();
	while(!missing.empty() && millis() - start < (unsigned long)(timeout * 1000)) {
		MPacket p;
		NodeAddr a;
		std::function<bool(const MPacket&, const NodeAddr&)> isComealive = [&missing](const MPacket& pk, const NodeAddr& from) {
			if(pk.type != MPacket::PACKET_TYPE_PAIRING || pk.payload.pairing.type != MPairingPacket::PAIRING_COMEALIVE) return false;
			for(auto& m: missing) if(m == from) return true;
			return false;
		};
		if(waitForPacket(isComealive, a, p, true, 0.1f)) {
			for(size_t i=0; i<missing.size(); i++) if(missing[i] == a) { missing.erase(missing.begin() + i); break; }
		}
	}
	if(!missing.empty()) {
		printf("%d node(s) did not arrive on channel %d (e.g. %s) -- everyone returns to %d\n",
		       (int)missing.size(), channel, missing[0].toString().c_str(), oldChannel);
		setChannel(oldChannel);
		return false;
	}

	// Phase 3: commit. Confirms are retried; a node that still misses it falls back after its timeout.
	bool allConfirmed = true;
	for(auto& n: nodes) {
		MConfigPacket req = {}, rep = {};
		req.type = MConfigPacket::CONFIG_CONFIRM_CHANNEL;
		req.cfgPayload.channel.channel = channel;
		if(!configRequest(n.addr, req, [](const MConfigPacket&) { return true; }, rep)) {
			printf("Warning: %s did not confirm channel %d and will fall back to %d\n", n.addr.toString().c_str(), channel, oldChannel);
			allConfirmed = false;
		}
	}
	commitChannel(channel);
	return allConfirmed;
}

bool MProtocol::handleParameterRequest(const NodeAddr& addr, MConfigPacket& packet) {
	ParameterRegistry* reg = parameterRegistry_;
	if(reg == nullptr) return false;
	if(!isPaired(addr)) {
		printf("Rejecting parameter request from %s: not paired\n", addr.toString().c_str());
		return false;
	}

	switch(packet.type) {
	case MConfigPacket::CONFIG_GET_NUM_PARAM_GROUPS:
		packet.cfgPayload.count.count = reg->numGroups();
		return true;

	case MConfigPacket::CONFIG_GET_PARAM_GROUP_NAME: {
		ParameterGroup* g = reg->groupAt(packet.cfgPayload.paramGroupName.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramGroupName.name = g->name();
		return true;
	}

	case MConfigPacket::CONFIG_GET_NUM_PARAMS: {
		ParameterGroup* g = reg->groupAt(packet.cfgPayload.paramCount.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramCount.count = g->numParameters();
		return true;
	}

	case MConfigPacket::CONFIG_GET_PARAM_NAME: {
		ParameterGroup* g = reg->groupAt(packet.cfgPayload.paramName.group);
		Parameter* p = g ? g->parameterAt(packet.cfgPayload.paramName.index) : nullptr;
		if(p == nullptr) return false;
		packet.cfgPayload.paramName.name = p->name();
		return true;
	}

	case MConfigPacket::CONFIG_GET_PARAM_INFO: {
		MConfigPacket::ParamInfoPacket& i = packet.cfgPayload.paramInfo;
		ParameterGroup* g = reg->groupAt(i.group);
		Parameter* p = g ? g->parameterAt(i.index) : nullptr;
		if(p == nullptr) return false;
		i.type = p->type();
		i.hasMin = p->hasMin();
		i.hasMax = p->hasMax();
		i.readOnly = p->isReadOnly();
		i.secret = p->isSecret();
		i.reserved = 0;
		i.min = p->minValue().raw;
		i.max = p->maxValue().raw;
		i.step = p->stepValue().raw;
		return true;
	}

	case MConfigPacket::CONFIG_GET_PARAM_VALUE:
	case MConfigPacket::CONFIG_SET_PARAM_VALUE: {
		MConfigPacket::ParamValuePacket& v = packet.cfgPayload.paramValue;
		ParameterGroup* g = reg->groupAt(v.group);
		Parameter* p = g ? g->parameterAt(v.index) : nullptr;
		if(p == nullptr) return false;
		if(packet.type == MConfigPacket::CONFIG_SET_PARAM_VALUE && !isPairedAsConfigurator(addr)) {
			printf("Rejecting parameter change from %s: not a paired configurator\n", addr.toString().c_str());
			return false;
		}
		if(packet.type == MConfigPacket::CONFIG_GET_PARAM_VALUE && p->isSecret()) return false; // never leaves the node
		if(p->type() == Parameter::TYPE_STRING) return handleStringRequest(addr, packet, *g, *p);
		if(packet.type == MConfigPacket::CONFIG_SET_PARAM_VALUE) {
			if(v.type != p->type()) return false;
			ParameterValue nv;
			nv.raw = v.value;
			if(!p->setValue(nv, Parameter::SOURCE_NETWORK)) return false; // read-only or out of bounds
			printf("Parameter %s.%s set to %s by %s\n", g->name().c_str(), p->name().c_str(), p->valueString().c_str(), addr.toString().c_str());
		}
		v.type = p->type();
		v.value = p->value().raw;
		return true;
	}

	case MConfigPacket::CONFIG_SAVE_PARAMS:
		if(!isPairedAsConfigurator(addr)) {
			printf("Rejecting parameter save from %s: not a paired configurator\n", addr.toString().c_str());
			return false;
		}
		return reg->save();

	default:
		return false;
	}
}

static uint8_t stringChecksum(const std::string& s) {
	return uint8_t(crc32((const uint8_t*)s.data(), s.size()) & 0xff);
}

bool MProtocol::handleStringRequest(const NodeAddr& addr, MConfigPacket& packet, ParameterGroup& g, Parameter& p) {
	MConfigPacket::ParamStringPacket& s = packet.cfgPayload.paramString;
	const uint8_t CHUNK = MConfigPacket::STRING_CHUNK_LEN;

	if(packet.type == MConfigPacket::CONFIG_GET_PARAM_VALUE) {
		std::string v = p.stringValue();
		if(s.offset > v.size()) return false;
		s.type = Parameter::TYPE_STRING;
		s.totalLength = uint8_t(v.size());
		s.checksum = stringChecksum(v);
		memset(s.data, 0, CHUNK);
		size_t n = v.size() - s.offset < CHUNK ? v.size() - s.offset : CHUNK;
		memcpy(s.data, v.data() + s.offset, n);
		return true;
	}

	// SET: collect chunks in order; a repeated chunk (lost reply) is acknowledged again without effect.
	if(s.type != Parameter::TYPE_STRING || p.isReadOnly() || s.totalLength > p.maxLength() || s.offset > s.totalLength) return false;
	StringStaging& st = stringStaging_[uint16_t(s.group) << 8 | s.index];
	bool sameValue = st.totalLength == s.totalLength && st.checksum == s.checksum;
	// An applied value only counts as "repeated" while the parameter still holds it -- if the node changed it
	// meanwhile, the same value sent again is a new change.
	if(st.applied && p.stringValue() != st.buf) sameValue = false;
	if(s.offset == 0 && !(sameValue && (st.applied || !st.buf.empty()))) {
		st = StringStaging();               // start of a new value
		st.totalLength = s.totalLength;
		st.checksum = s.checksum;
	}
	if(!sameValue && s.offset != 0) return false;                 // chunk of a value we didn't see start
	if(s.offset < st.buf.size() || st.applied) return true;      // repeat
	if(s.offset > st.buf.size()) return false;                    // gap: a chunk is missing
	size_t n = st.totalLength - s.offset < CHUNK ? st.totalLength - s.offset : CHUNK;
	st.buf.append(s.data, n);
	if(st.buf.size() < st.totalLength) return true;              // more to come

	if(stringChecksum(st.buf) != st.checksum) { st = StringStaging(); return false; }
	if(!p.setString(st.buf, Parameter::SOURCE_NETWORK)) { st = StringStaging(); return false; }
	st.applied = true;
	printf("Parameter %s.%s set by %s\n", g.name().c_str(), p.name().c_str(), addr.toString().c_str());
	return true;
}

bool MProtocol::readRemoteString(const NodeAddr& addr, uint8_t group, uint8_t index, std::string& value) {
	const uint8_t CHUNK = MConfigPacket::STRING_CHUNK_LEN;
	for(int attempt=0; attempt<3; attempt++) {
		std::string v;
		uint8_t total = 0, checksum = 0;
		bool consistent = true;
		for(uint8_t off=0; consistent; off += CHUNK) {
			MConfigPacket req = {}, rep = {};
			req.type = MConfigPacket::CONFIG_GET_PARAM_VALUE;
			req.cfgPayload.paramString.group = group;
			req.cfgPayload.paramString.index = index;
			req.cfgPayload.paramString.type = Parameter::TYPE_STRING;
			req.cfgPayload.paramString.offset = off;
			if(!configRequest(addr, req, [group, index, off](const MConfigPacket& c) {
				return c.cfgPayload.paramString.group == group && c.cfgPayload.paramString.index == index &&
				       c.cfgPayload.paramString.offset == off; }, rep)) return false;
			const MConfigPacket::ParamStringPacket& s = rep.cfgPayload.paramString;
			if(off == 0) { total = s.totalLength; checksum = s.checksum; }
			else if(s.totalLength != total || s.checksum != checksum) { consistent = false; break; } // changed meanwhile
			size_t n = total - off < CHUNK ? total - off : CHUNK;
			v.append(s.data, n);
			if(v.size() >= total) break;
		}
		if(consistent && v.size() == total && stringChecksum(v) == checksum) { value = v; return true; }
	}
	printf("String parameter %d/%d on %s kept changing while reading it\n", group, index, addr.toString().c_str());
	return false;
}

bool MProtocol::setRemoteStringParameter(const NodeDescription& node, uint8_t group, uint8_t index, const std::string& value) {
	const uint8_t CHUNK = MConfigPacket::STRING_CHUNK_LEN;
	std::vector<RemoteParameterGroup>& groups = remoteParameters_[node.addr];
	if(group >= groups.size() || index >= groups[group].parameters.size()) {
		printf("Unknown parameter %d/%d on %s (retrieve parameters first)\n", group, index, node.addr.toString().c_str());
		return false;
	}
	RemoteParameter& p = groups[group].parameters[index];
	if(p.type != Parameter::TYPE_STRING || value.size() > p.maxLength()) return false;

	uint8_t checksum = stringChecksum(value);
	uint8_t off = 0;
	do {
		MConfigPacket req = {}, rep = {};
		req.type = MConfigPacket::CONFIG_SET_PARAM_VALUE;
		MConfigPacket::ParamStringPacket& s = req.cfgPayload.paramString;
		s.group = group;
		s.index = index;
		s.type = Parameter::TYPE_STRING;
		s.offset = off;
		s.totalLength = uint8_t(value.size());
		s.checksum = checksum;
		size_t n = value.size() - off < CHUNK ? value.size() - off : CHUNK;
		memcpy(s.data, value.data() + off, n);
		if(!configRequest(node.addr, req, [group, index, off](const MConfigPacket& c) {
			return c.cfgPayload.paramString.group == group && c.cfgPayload.paramString.index == index &&
			       c.cfgPayload.paramString.offset == off; }, rep)) return false;
		off += CHUNK;
	} while(off < value.size());

	if(!p.secret) p.stringValue = value;
	return true;
}

bool MProtocol::configRequest(const NodeAddr& addr, const MConfigPacket& request,
                              std::function<bool(const MConfigPacket&)> isReply, MConfigPacket& reply) {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_CONFIG;
	packet.payload.config = request;
	packet.payload.config.reply = MConfigPacket::CONFIG_TRANSMIT_REPLY;
	MConfigPacket::ConfigType type = request.type;

	std::function<bool(const MPacket&, const NodeAddr&)> fn = [addr, type, isReply](const MPacket& p, const NodeAddr& a) {
		return a == addr && p.type == MPacket::PACKET_TYPE_CONFIG && p.payload.config.type == type &&
		       (p.payload.config.reply == MConfigPacket::CONFIG_REPLY_OK || p.payload.config.reply == MConfigPacket::CONFIG_REPLY_ERROR) &&
		       isReply(p.payload.config);
	};
	for(int attempt=0; attempt<3; attempt++) { // requests are idempotent, so a lost reply can simply be retried
		sendPacket(addr, packet);
		MPacket replyPacket;
		NodeAddr replyAddr;
		if(waitForPacket(fn, replyAddr, replyPacket, true, 0.3)) {
			reply = replyPacket.payload.config;
			return reply.reply == MConfigPacket::CONFIG_REPLY_OK;
		}
	}
	printf("No reply from %s to config request %d\n", addr.toString().c_str(), type);
	return false;
}

bool MProtocol::retrieveParameters(const NodeDescription& node) {
	const NodeAddr& addr = node.addr;
	MConfigPacket req = {}, rep = {};
	std::vector<RemoteParameterGroup> groups;

	req.type = MConfigPacket::CONFIG_GET_NUM_PARAM_GROUPS;
	if(!configRequest(addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	uint8_t numGroups = rep.cfgPayload.count.count;

	for(uint8_t g=0; g<numGroups; g++) {
		RemoteParameterGroup group;
		req = {};
		req.type = MConfigPacket::CONFIG_GET_PARAM_GROUP_NAME;
		req.cfgPayload.paramGroupName.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramGroupName.group == g; }, rep)) return false;
		group.name = rep.cfgPayload.paramGroupName.name;

		req = {};
		req.type = MConfigPacket::CONFIG_GET_NUM_PARAMS;
		req.cfgPayload.paramCount.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramCount.group == g; }, rep)) return false;
		uint8_t numParams = rep.cfgPayload.paramCount.count;

		for(uint8_t i=0; i<numParams; i++) {
			RemoteParameter p;
			auto same = [g, i](uint8_t rg, uint8_t ri) { return rg == g && ri == i; };

			req = {};
			req.type = MConfigPacket::CONFIG_GET_PARAM_NAME;
			req.cfgPayload.paramName.group = g;
			req.cfgPayload.paramName.index = i;
			if(!configRequest(addr, req, [same](const MConfigPacket& c) { return same(c.cfgPayload.paramName.group, c.cfgPayload.paramName.index); }, rep)) return false;
			p.name = rep.cfgPayload.paramName.name;

			req = {};
			req.type = MConfigPacket::CONFIG_GET_PARAM_INFO;
			req.cfgPayload.paramInfo.group = g;
			req.cfgPayload.paramInfo.index = i;
			if(!configRequest(addr, req, [same](const MConfigPacket& c) { return same(c.cfgPayload.paramInfo.group, c.cfgPayload.paramInfo.index); }, rep)) return false;
			p.type = (Parameter::Type)rep.cfgPayload.paramInfo.type;
			p.hasMin = rep.cfgPayload.paramInfo.hasMin;
			p.hasMax = rep.cfgPayload.paramInfo.hasMax;
			p.readOnly = rep.cfgPayload.paramInfo.readOnly;
			p.secret = rep.cfgPayload.paramInfo.secret;
			p.min.raw = rep.cfgPayload.paramInfo.min;
			p.max.raw = rep.cfgPayload.paramInfo.max;
			p.step.raw = rep.cfgPayload.paramInfo.step;

			if(p.secret) {
				// can't be read
			} else if(p.type == Parameter::TYPE_STRING) {
				if(!readRemoteString(addr, g, i, p.stringValue)) return false;
			} else {
				req = {};
				req.type = MConfigPacket::CONFIG_GET_PARAM_VALUE;
				req.cfgPayload.paramValue.group = g;
				req.cfgPayload.paramValue.index = i;
				if(!configRequest(addr, req, [same](const MConfigPacket& c) { return same(c.cfgPayload.paramValue.group, c.cfgPayload.paramValue.index); }, rep)) return false;
				p.value.raw = rep.cfgPayload.paramValue.value;
			}

			group.parameters.push_back(p);
		}
		groups.push_back(group);
	}

	remoteParameters_[addr] = groups; // only replace the cache after a complete retrieval
	return true;
}

bool MProtocol::retrieveParameterValues(const NodeDescription& node) {
	std::vector<RemoteParameterGroup>& groups = remoteParameters_[node.addr];
	for(size_t g=0; g<groups.size(); g++) {
		for(size_t i=0; i<groups[g].parameters.size(); i++) {
			RemoteParameter& rp = groups[g].parameters[i];
			if(rp.secret) continue;
			if(rp.type == Parameter::TYPE_STRING) {
				if(!readRemoteString(node.addr, g, i, rp.stringValue)) return false;
				continue;
			}
			MConfigPacket req = {}, rep = {};
			req.type = MConfigPacket::CONFIG_GET_PARAM_VALUE;
			req.cfgPayload.paramValue.group = g;
			req.cfgPayload.paramValue.index = i;
			uint8_t gg = g, ii = i;
			if(!configRequest(node.addr, req, [gg, ii](const MConfigPacket& c) {
				return c.cfgPayload.paramValue.group == gg && c.cfgPayload.paramValue.index == ii; }, rep)) return false;
			groups[g].parameters[i].value.raw = rep.cfgPayload.paramValue.value;
		}
	}
	return true;
}

bool MProtocol::setRemoteParameter(const NodeDescription& node, uint8_t group, uint8_t index, double value) {
	std::vector<RemoteParameterGroup>& groups = remoteParameters_[node.addr];
	if(group >= groups.size() || index >= groups[group].parameters.size()) {
		printf("Unknown parameter %d/%d on %s (retrieve parameters first)\n", group, index, node.addr.toString().c_str());
		return false;
	}
	RemoteParameter& p = groups[group].parameters[index];
	if(p.type == Parameter::TYPE_STRING) {
		printf("%s is a string parameter, use setRemoteStringParameter()\n", p.name.c_str());
		return false;
	}

	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_SET_PARAM_VALUE;
	req.cfgPayload.paramValue.group = group;
	req.cfgPayload.paramValue.index = index;
	req.cfgPayload.paramValue.type = p.type;
	req.cfgPayload.paramValue.value = Parameter::fromDouble(p.type, value).raw;
	if(!configRequest(node.addr, req, [group, index](const MConfigPacket& c) {
		return c.cfgPayload.paramValue.group == group && c.cfgPayload.paramValue.index == index; }, rep)) return false;
	p.value.raw = rep.cfgPayload.paramValue.value; // the value the node actually has now
	return true;
}

bool MProtocol::saveRemoteParameters(const NodeDescription& node) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_SAVE_PARAMS;
	return configRequest(node.addr, req, [](const MConfigPacket&) { return true; }, rep);
}

bool MProtocol::incomingPairingPacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MPairingPacket& packet) {
	if(packet.type == MPairingPacket::PAIRING_DISCOVERY_BROADCAST || packet.type == MPairingPacket::PAIRING_DISCOVERY_REPLY ||
	   packet.type == MPairingPacket::PAIRING_COMEALIVE) {
		noteVersion(addr, packet.pairingPayload.discovery.protocolVersion);
	} else if(packet.type == MPairingPacket::PAIRING_REQUEST) {
		noteVersion(addr, packet.pairingPayload.request.protocolVersion);
	}

	if(packet.type == MPairingPacket::PAIRING_DISCOVERY_BROADCAST) {
		if(!acceptsPairingRequests()) {
			return false;
		}

		// Keeps other builders' nodes out of the discovery list (not a security feature). 0 means "any".
		if(!builderIdMatches(packet.pairingPayload.discovery.builderId)) return true;

		printf("Replying to %s (\"%s\") with broadcast pairing packet\n", 
			          addr.toString().c_str(), std::string(packet.pairingPayload.discovery.name).c_str());
		MPacket reply;
		reply.source = source_;
		reply.type = MPacket::PACKET_TYPE_PAIRING;
		MPairingPacket& p = reply.payload.pairing;
		p.type = p.PAIRING_DISCOVERY_REPLY;
		p.pairingPayload.discovery.builderId = builderId_;
		p.pairingPayload.discovery.stationId = stationId_;
		p.pairingPayload.discovery.stationDetail = stationDetail_;
		p.pairingPayload.discovery.isTransmitter = (transmitter_ != nullptr);
		p.pairingPayload.discovery.isReceiver = (receiver_ != nullptr);
		p.pairingPayload.discovery.isConfigurator = (configurator_ != nullptr);
		p.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION;
		p.pairingPayload.discovery.name = nodeName_;

		bb::rmt::printf("Broadcasting PAIRING_DISCOVERY_REPLY packet\n");
		sendBroadcastPacket(reply);
		// Also straight to the asker: broadcasts are unreliable (Wi-Fi multicast has no retries and is held back
		// for stations in power save; some access points stop forwarding it). The asker deduplicates replies.
		// (ESP-NOW has already registered the asker as a temporary peer.)
		sendPacket(addr, reply);
		return true;
	}

	if(packet.type == MPairingPacket::PAIRING_DISCOVERY_REPLY) {
		if(!builderIdMatches(packet.pairingPayload.discovery.builderId)) return true; // also for older repliers
		for(auto& n: discoveredNodes_) {
			if(n.addr == addr) {
				bb::rmt::printf("Already have node %s\n", addr.toString().c_str());
				return true;
			}
		}

		bb::rmt::printf("Received PAIRING_DISCOVERY_REPLY packet from %s\n", addr.toString().c_str());

		NodeDescription descr = {};
		descr.addr = addr;
		descr.isConfigurator = packet.pairingPayload.discovery.isConfigurator;
		descr.isTransmitter = packet.pairingPayload.discovery.isTransmitter;
		descr.isReceiver = packet.pairingPayload.discovery.isReceiver;
		descr.name = packet.pairingPayload.discovery.name;
		descr.protoSpecific = supportsChannelChange() ? currentChannel() : 0; // Monaco: the channel the node is on

		if(!descr.isConfigurator && !descr.isTransmitter && !descr.isReceiver) {
			bb::rmt::printf("Node \"%s\" at %s is neither configurator nor receiver nor transmitter. Ignoring.\n",
			                std::string(descr.name).c_str(), addr.toString().c_str());
			return false;
		} 

		bb::rmt::printf("Discovered \"%s\" at %s (configurator: %s receiver: %s transmitter: %s).\n",
					std::string(descr.name).c_str(), addr.toString().c_str(),
					descr.isConfigurator ? "yes" : "no",
					descr.isReceiver ? "yes" : "no",
					descr.isTransmitter ? "yes" : "no");
		discoveredNodes_.push_back(descr);
		discoveredTypes_[addr] = packet.pairingPayload.discovery.stationDetail;   // the droid type (DroidType)
		discoveredVersions_[addr] = packet.pairingPayload.discovery.protocolVersion;
		if(packet.pairingPayload.discovery.protocolVersion != MONACO_PROTOCOL_VERSION)
			bb::rmt::printf("\"%s\" speaks Monaco protocol version %d, we speak %d: pairing won't work\n", std::string(descr.name).c_str(),
			                packet.pairingPayload.discovery.protocolVersion, MONACO_PROTOCOL_VERSION);
		return true;
	}

	if(packet.type == MPairingPacket::PAIRING_REQUEST || packet.type == MPairingPacket::PAIRING_PROOF) {
		if(!acceptsPairingRequests()) {
			printf("Received pairing request but not in pairing mode. Ignoring.\n");
			return false;
		}
		// Broadcast transports: only the packets meant for us
		const uint8_t* target = packet.type == MPairingPacket::PAIRING_REQUEST ? packet.pairingPayload.request.target
		                                                                       : packet.pairingPayload.proof.target;
		if(pairingByBroadcast() && !isOwnAddressSuffix(target)) {
			printf("Pairing packet from %s is meant for another node. Ignoring.\n", addr.toString().c_str());
			return true;
		}
		printf("Received pairing %s from %s\n", packet.type == MPairingPacket::PAIRING_REQUEST ? "request" : "proof", addr.toString().c_str());

		MPacket reply;
		reply.source = source_;
		reply.type = MPacket::PACKET_TYPE_PAIRING;
		MPairingPacket::PairingReply& rep = reply.payload.pairing.pairingPayload.reply;
		reply.payload.pairing.type = MPairingPacket::PAIRING_REPLY;
		rep.protocolVersion = MONACO_PROTOCOL_VERSION;
		addressSuffix(addr, rep.target);
		auto refuse = [&](MPairingPacket::PairingReplyResult res) {
			rep.res = res;
			sendPairingPacket(addr, reply);
			return true;
		};

		if(packet.type == MPairingPacket::PAIRING_REQUEST) {
			bb::rmt::printf("Received PAIRING_REQUEST packet from %s\n", addr.toString().c_str());
			const MPairingPacket::PairingRequest& r = packet.pairingPayload.request;
			// Other protocol version? ==> error (the reply tells the requester which version we speak)
			if(r.protocolVersion != MONACO_PROTOCOL_VERSION) {
				printf("Pairing request from %s with protocol version %d, we speak %d. Refusing.\n", addr.toString().c_str(),
				       r.protocolVersion, MONACO_PROTOCOL_VERSION);
				return refuse(MPairingPacket::PAIRING_REPLY_INCOMPATIBLE_VERSION);
			}
			if(!r.pairAsConfigurator && !r.pairAsReceiver && !r.pairAsTransmitter) {
				printf("Received pairing request but as neither configurator nor receiver nor transmitter.\n");
				return refuse(MPairingPacket::PAIRING_REPLY_INVALID_ARGUMENT);
			}
			if(!ownKey_.valid) {
				printf("Pairing request from %s, but we have no pairing key (no password set). Refusing.\n", addr.toString().c_str());
				return refuse(MPairingPacket::PAIRING_REPLY_NO_KEY);
			}
			// The challenge: our key ID and a fresh random number. The requester answers with a proof.
			// The same request again shortly after (a radio that delivers a frame twice -- seen on XBee): the same
			// challenge again. A new nonce would make the proof for the first one look like a wrong password.
			uint8_t rolesByte;
			memcpy(&rolesByte, ((const uint8_t*)&r) + 4, 1);   // request byte 5 (roles and version)
			auto old = challenges_.find(addr);
			bool repeat = old != challenges_.end() && WRAPPEDDIFF(millis(), old->second.sinceMS, ULONG_MAX) < 500 &&
			              old->second.rolesByte == rolesByte && old->second.name == std::string(r.name);
			if(challenges_.size() >= 4 && old == challenges_.end()) challenges_.erase(challenges_.begin());
			PendingChallenge& c = challenges_[addr];
			if(repeat) {
				printf("Same pairing request from %s again: same challenge\n", addr.toString().c_str());
			} else {
				randomBytes(c.nonce, sizeof c.nonce);
				c.rolesByte = rolesByte;
				c.name = r.name;
				c.asConfigurator = r.pairAsConfigurator; c.asTransmitter = r.pairAsTransmitter; c.asReceiver = r.pairAsReceiver;
				c.sinceMS = millis();
			}
			MPacket ch;
			ch.source = source_;
			ch.type = MPacket::PACKET_TYPE_PAIRING;
			ch.payload.pairing.type = MPairingPacket::PAIRING_CHALLENGE;
			addressSuffix(addr, ch.payload.pairing.pairingPayload.challenge.target);
			ch.payload.pairing.pairingPayload.challenge.keyID = ownKey_.keyID();
			memcpy(ch.payload.pairing.pairingPayload.challenge.nonce, c.nonce, sizeof c.nonce);
			sendPairingPacket(addr, ch);
			return true;
		}

		// PAIRING_PROOF: the answer to our challenge
		auto it = challenges_.find(addr);
		if(it == challenges_.end() || WRAPPEDDIFF(millis(), it->second.sinceMS, ULONG_MAX) > 5000) {
			printf("Pairing proof from %s without a challenge. Ignoring.\n", addr.toString().c_str());
			return true;
		}
		PendingChallenge c = it->second;
		challenges_.erase(it); // one try per challenge
		const MPairingPacket::PairingProof& pr = packet.pairingPayload.proof;
		uint8_t extra[1 + sizeof(MaxlenString)];
		extra[0] = c.rolesByte;
		memcpy(extra + 1, &c.name, sizeof(MaxlenString));
		uint8_t mac[SHA256::DIGEST_SIZE];
		pairingMAC(ownKey_, "BBRp", c.nonce, pr.nonce, extra, sizeof extra, mac);
		if(!equalConstantTime(mac, pr.mac, MPairingPacket::MAC_SIZE)) {
			printf("Pairing proof from %s is wrong: another password. Refusing.\n", addr.toString().c_str());
			return refuse(MPairingPacket::PAIRING_REPLY_INVALID_KEY);
		}

		bool already = isPaired(addr);
		if(!already && maxEncryptedPeers() != 0 && linkKeys_.size() >= maxEncryptedPeers()) {
			printf("Can't pair with %s: already %d encrypted peers, the most the transport allows.\n", addr.toString().c_str(), (int)linkKeys_.size());
			return refuse(MPairingPacket::PAIRING_REPLY_TOO_MANY);
		}
		// the key first: the pairing callback (inside Protocol::pairWith()) may store the state right away
		linkKeys_[addr] = linkKeyFor(ownKey_, derivesLinkKeys(), c.nonce, pr.nonce);
		if(!already) {
			NodeDescription descr = {};
			descr.addr = addr;
			descr.name = c.name;
			descr.isConfigurator = c.asConfigurator;
			descr.isReceiver = c.asReceiver;
			descr.isTransmitter = c.asTransmitter;
			Protocol::pairWith(descr);
		} else {
			printf("Already paired to %s: new link key.\n", addr.toString().c_str());
		}
		storedStateChanged();
		rep.res = already ? MPairingPacket::PAIRING_REPLY_ALREADY_PAIRED : MPairingPacket::PAIRING_REPLY_OK;
		uint8_t res = rep.res;
		pairingMAC(ownKey_, "BBRr", c.nonce, pr.nonce, &res, 1, mac);
		memcpy(rep.mac, mac, MPairingPacket::MAC_SIZE);
		sendPairingPacket(addr, reply);   // as broadcast where encryption would drop it, so before or after doesn't matter
		linkKeysChanged();
		return true;
	}

	if(packet.type == MPairingPacket::PAIRING_UNPAIR_INFO) {
		// The sender lifts its pairing with us in the given roles -- its roles, as in a pairing request. Only
		// paired nodes can do that, and only for their own entry. It may arrive several times (see unpairFrom()).
		const MPairingPacket::UnpairInfo& u = packet.pairingPayload.unpairInfo;
		if(!isPaired(addr)) return true; // unknown, or a repeat of an info we already handled
		bb::rmt::printf("Received UNPAIR_INFO from %s (as configurator: %d transmitter: %d receiver: %d)\n",
		                addr.toString().c_str(), u.asConfigurator, u.asTransmitter, u.asReceiver);
		return removePairedNodeRoles(addr, u.asTransmitter, u.asReceiver, u.asConfigurator,
		                             u.asTransmitter && u.asReceiver && u.asConfigurator);
	}

	if(packet.type == MPairingPacket::PAIRING_COMEALIVE) {
		bb::rmt::printf("Received COMEALIVE packet from %s\n", addr.toString().c_str());
		if(nodeCameAliveCB_ != nullptr) {
			nodeCameAliveCB_(addr, packet);
		}
		return true;
	}

	printf("Unknown pairing packet type %d\n", packet.type);
	return false;
}

bool MProtocol::incomingStatePacket(const NodeAddr& addr, MPacket::PacketSource source, uint8_t seqnum, const MStatePacket& s) {
	// Only from nodes we are paired with. (A remote that just booted has its pairings from storage, so its
	// droids' telemetry is accepted right away; an erased remote doesn't take telemetry from old partners.)
	if(!isPaired(addr)) return false;

	Telemetry telem = {};

	telem.batteryStatus = s.battStatus;
	telem.driveStatus = s.driveStatus;
	telem.servoStatus = s.servoStatus;
	telem.overallStatus = s.droidStatus;
	telem.driveMode = s.driveMode;
	telem.estopLatched = s.estopLatched;
	telem.activeTransmitter = s.activeTransmitter;

	telem.speed = float(s.speed)/1000.0f;
	// pitch and roll in (-180, 180] (so a slight lean back is -0.4, not 359.6), heading in [0, 360)
	auto signedAngle = [](uint16_t v) { float a = float(v)*360.0f/1024.0f; return a > 180.0f ? a - 360.0f : a; };
	telem.imuPitch = signedAngle(s.pitch);
	telem.imuRoll = signedAngle(s.roll);
	telem.imuHeading = float(s.heading)*360.0f/1024.0f;

	telem.batteryCurrent = float(s.battCurrent)*0.1f;
	// 0 on the wire: no voltage measured (it would be 3.0 V; nothing runs on that)
	telem.batteryVoltage = s.battVoltage == 0 ? 0 : 3+float(s.battVoltage)*0.1f;

	telemetryReceived(addr, seqnum, telem);

	return true;
}

bool MProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
	discoveredNodes_.clear();
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_PAIRING;
	MPairingPacket& p = packet.payload.pairing;
	p.type = p.PAIRING_DISCOVERY_BROADCAST;
	p.pairingPayload.discovery.builderId = builderId_;
	p.pairingPayload.discovery.stationId = stationId_;
	p.pairingPayload.discovery.stationDetail = stationDetail_;
	p.pairingPayload.discovery.isTransmitter = (transmitter_ != nullptr);
	p.pairingPayload.discovery.isReceiver = (receiver_ != nullptr);
	p.pairingPayload.discovery.isConfigurator = (configurator_ != nullptr);
	p.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION;
	p.pairingPayload.discovery.name = nodeName_;

	std::vector<uint8_t> channels = supportsChannelChange() ? availableChannels() : std::vector<uint8_t>();
	if(channels.size() <= 1) {
		discoverOnCurrentChannel(packet, timeout);
		return true;
	}

	// Search every channel: nodes may be on another one (after a channel change we missed, or new ones).
	// Each discovered node remembers its channel (protoSpecific); pairWith() adopts it onto ours.
	// Our own channel first and longest: that's where paired nodes and most others are.
	ControlPause pause(this);
	uint8_t home = currentChannel();
	float evenShare = timeout / channels.size();
	float homeDwell = timeout * 0.4f;
	if(homeDwell > 2.0f) homeDwell = 2.0f;
	if(homeDwell < evenShare) homeDwell = evenShare;
	discoverOnCurrentChannel(packet, homeDwell);

	float perChannel = (timeout - homeDwell) / (channels.size() - 1);
	if(perChannel < 0.3f) perChannel = 0.3f;
	for(uint8_t ch: channels) {
		if(ch == home || !setChannel(ch)) continue;
		discoverOnCurrentChannel(packet, perChannel);
	}
	// Back home, whatever it takes: on another channel we'd be cut off from all paired nodes.
	for(int i=0; i<3; i++) if(setChannel(home)) return true;
	printf("Could not switch back to channel %d\n", home);
	return false;
}

void MProtocol::discoverOnCurrentChannel(MPacket& packet, float timeout) {
	// A few times right away: broadcasts can get lost, and there is no retransmission. Replies are deduplicated.
	for(int i=0; i<3; i++) {
		sendBroadcastPacket(packet);
		delay(5);
	}
	unsigned long msSinceDiscoveryPacket = millis();
	// By the clock, not by counting passes: step() can take a while (slow machines, a busy droid or remote),
	// and the caller's timeout must still hold
	unsigned long start = millis(), timeoutMs = timeout > 0 ? (unsigned long)(timeout * 1000.0f) : 0;

	while(WRAPPEDDIFF(millis(), start, ULONG_MAX) < timeoutMs) {
		step();

		if(WRAPPEDDIFF(millis(), msSinceDiscoveryPacket, ULONG_MAX) > 1000) {
			bb::rmt::printf("Broadcasting PAIRING_DISCOVERY_BROADCAST packet\n");
			sendBroadcastPacket(packet);
			msSinceDiscoveryPacket = millis();
		}
		delay(10);
	}
}

bool MProtocol::unpairFrom(const NodeDescription& node, bool asTransmitter, bool asReceiver, bool asConfigurator) {
	if(!isPaired(node.addr)) return false;

	// Tell the node, so it can drop us too. No reply: it may be switched off or out of range, and we unpair
	// either way. The info is idempotent, so send it a few times against packet loss.
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_PAIRING;
	MPairingPacket& p = packet.payload.pairing;
	p.type = MPairingPacket::PAIRING_UNPAIR_INFO;
	p.pairingPayload.unpairInfo.asConfigurator = asConfigurator;
	p.pairingPayload.unpairInfo.asTransmitter = asTransmitter;
	p.pairingPayload.unpairInfo.asReceiver = asReceiver;
	printf("Sending UNPAIR_INFO to %s\n", node.addr.toString().c_str());
	for(int i=0; i<3; i++) {
		sendPacket(node.addr, packet);
		delay(5);
	}

	return Protocol::unpairFrom(node, asTransmitter, asReceiver, asConfigurator);
}

bool MProtocol::pairWith(const NodeDescription& descr) {
	// The key given for this pairing only is used up, whatever happens
	struct ClearNext { PairingKey& k; ~ClearNext() { k = PairingKey(); } } clearNext{nextKey_};
	uint8_t home = currentChannel();
	uint8_t nodeChannel = descr.protoSpecific;
	if(!supportsChannelChange()) return pairWithOnCurrentChannel(descr);
	ControlPause pause(this);
	if(nodeChannel == 0 || nodeChannel == home) return pairWithOnCurrentChannel(descr);

	// Discovered on another channel. With nothing else paired here (a new setup), we join it there: the node may
	// be paired with others on its channel (a remote that drives it), and moving it would cut them off.
	bool othersPaired = false;
	for(auto& n: pairedNodes_) if(n.addr != descr.addr) othersPaired = true;
	if(!othersPaired) {
		printf("%s is on channel %d, we are on %d: joining it there\n", descr.addr.toString().c_str(), nodeChannel, home);
		uint8_t oldStored = storedChannel_;
		if(!setChannel(nodeChannel)) return false;
		storedChannel_ = nodeChannel;           // before pairing: the pairing callback stores the protocol
		if(!pairWithOnCurrentChannel(descr)) {
			storedChannel_ = oldStored;
			setChannel(home);
			return false;
		}
		return true;
	}

	// Others are paired on our channel: pair there, then move the node to ours.
	printf("%s is on channel %d, we are on %d: pairing there, then moving it here\n", descr.addr.toString().c_str(), nodeChannel, home);
	if(!setChannel(nodeChannel)) return false;
	if(!pairWithOnCurrentChannel(descr)) {
		setChannel(home);
		return false;
	}
	std::vector<NodeDescription> nodes;
	for(auto& n: pairedNodes_) if(n.addr == descr.addr) nodes.push_back(n);
	bool moved = moveNodesToChannel(nodes, home, 3.0f);
	if(currentChannel() != home) setChannel(home);
	if(!moved) printf("Paired with %s, but could not move it to channel %d -- it stays on %d\n", descr.addr.toString().c_str(), home, nodeChannel);
	return moved;
}

bool MProtocol::pairWithOnCurrentChannel(const NodeDescription& descr) {
	NodeAddr addr = descr.addr;
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_PAIRING;
	MPairingPacket& p = packet.payload.pairing;

	p.type = p.PAIRING_REQUEST;
	addressSuffix(addr, p.pairingPayload.request.target);
	p.pairingPayload.request.pairAsConfigurator = true;
	p.pairingPayload.request.pairAsReceiver = (receiver_ != nullptr);
	p.pairingPayload.request.pairAsTransmitter = (transmitter_ != nullptr);
	p.pairingPayload.request.protocolVersion = MONACO_PROTOCOL_VERSION;
	p.pairingPayload.request.name = nodeName_;
	lastPairingError_ = PAIRING_ERROR_NONE;
	uint8_t rolesByte;
	memcpy(&rolesByte, ((const uint8_t*)&p.pairingPayload.request) + 4, 1);
	MaxlenString name = p.pairingPayload.request.name;

	printf("Sending PAIRING_REQUEST packet to %s\n", addr.toString().c_str());
	sendPairingPacket(addr, packet);

	// A pairing packet from the node, of the given type, meant for us
	bool byBroadcast = pairingByBroadcast();
	auto fromNode = [this, addr, byBroadcast](const MPacket& q, const NodeAddr& a, bool challengeToo) {
		if(q.type != MPacket::PACKET_TYPE_PAIRING || !(a == addr)) return false;
		const MPairingPacket& pp = q.payload.pairing;
		if(pp.type == MPairingPacket::PAIRING_REPLY) return !byBroadcast || isOwnAddressSuffix(pp.pairingPayload.reply.target);
		if(challengeToo && pp.type == MPairingPacket::PAIRING_CHALLENGE)
			return !byBroadcast || isOwnAddressSuffix(pp.pairingPayload.challenge.target);
		return false;
	};
	// Version and error checks on a pairing reply; true if it says OK or ALREADY_PAIRED
	auto checkReply = [this, addr](const MPairingPacket::PairingReply& r) {
		noteVersion(addr, r.protocolVersion);
		// A node with another protocol version: one from before 1.0 doesn't check and says OK (with version 0),
		// newer ones refuse. Either way we don't pair.
		if(r.protocolVersion != MONACO_PROTOCOL_VERSION) {
			printf("%s speaks Monaco protocol version %d, we speak %d. Not pairing.\n", addr.toString().c_str(),
			       r.protocolVersion, MONACO_PROTOCOL_VERSION);
			lastPairingError_ = r.protocolVersion < MONACO_PROTOCOL_VERSION ? PAIRING_ERROR_PEER_TOO_OLD : PAIRING_ERROR_PEER_TOO_NEW;
			return false;
		}
		switch(r.res) {
		case MPairingPacket::PAIRING_REPLY_OK: case MPairingPacket::PAIRING_REPLY_ALREADY_PAIRED: return true;
		case MPairingPacket::PAIRING_REPLY_INVALID_KEY: lastPairingError_ = PAIRING_ERROR_WRONG_PASSWORD; break;
		case MPairingPacket::PAIRING_REPLY_NO_KEY: lastPairingError_ = PAIRING_ERROR_PEER_NO_KEY; break;
		case MPairingPacket::PAIRING_REPLY_TOO_MANY: lastPairingError_ = PAIRING_ERROR_TOO_MANY; break;
		default: lastPairingError_ = PAIRING_ERROR_REFUSED; break;
		}
		printf("Pairing reply: Error %d.\n", r.res);
		return false;
	};

	MPacket in;
	NodeAddr inAddr;
	if(!waitForPacket([&](const MPacket& q, const NodeAddr& a) { return fromNode(q, a, true); }, inAddr, in, true, pairingReplyTimeout())) {
		printf("Timed out waiting for pairing challenge.\n");
		lastPairingError_ = PAIRING_ERROR_TIMEOUT;
		return false;
	}
	if(in.payload.pairing.type == MPairingPacket::PAIRING_REPLY) { // refused right away (version, no key, ...)
		checkReply(in.payload.pairing.pairingPayload.reply);
		if(lastPairingError_ == PAIRING_ERROR_NONE) lastPairingError_ = PAIRING_ERROR_REFUSED; // OK without a proof: old firmware
		return false;
	}

	// The challenge: which key, and the node's random number
	MPairingPacket::PairingChallenge ch = in.payload.pairing.pairingPayload.challenge;
	lastChallengeKeyID_ = ch.keyID;
	const PairingKey& key = nextKey_.valid ? nextKey_ : ownKey_;
	if(!key.valid) {
		printf("No pairing key (no password set): can't pair.\n");
		lastPairingError_ = PAIRING_ERROR_NO_KEY;
		return false;
	}
	if(key.keyID() != ch.keyID) {
		printf("%s uses another password (key ID %08x, ours %08x).\n", addr.toString().c_str(), (unsigned)ch.keyID, (unsigned)key.keyID());
		lastPairingError_ = PAIRING_ERROR_WRONG_PASSWORD;
		return false;
	}

	MPacket proof;
	proof.source = source_;
	proof.type = MPacket::PACKET_TYPE_PAIRING;
	MPairingPacket::PairingProof& pr = proof.payload.pairing.pairingPayload.proof;
	proof.payload.pairing.type = MPairingPacket::PAIRING_PROOF;
	addressSuffix(addr, pr.target);
	randomBytes(pr.nonce, sizeof pr.nonce);
	uint8_t extra[1 + sizeof(MaxlenString)];
	extra[0] = rolesByte;
	memcpy(extra + 1, &name, sizeof(MaxlenString));
	uint8_t mac[SHA256::DIGEST_SIZE];
	pairingMAC(key, "BBRp", ch.nonce, pr.nonce, extra, sizeof extra, mac);
	memcpy(pr.mac, mac, MPairingPacket::MAC_SIZE);
	uint8_t reqNonce[MPairingPacket::PROOF_NONCE_SIZE];
	memcpy(reqNonce, pr.nonce, sizeof reqNonce);
	sendPairingPacket(addr, proof);

	if(!waitForPacket([&](const MPacket& q, const NodeAddr& a) { return fromNode(q, a, false); }, inAddr, in, true, pairingReplyTimeout())) {
		printf("Timed out waiting for pairing reply.\n");
		lastPairingError_ = PAIRING_ERROR_TIMEOUT;
		return false;
	}
	const MPairingPacket::PairingReply& r = in.payload.pairing.pairingPayload.reply;
	if(!checkReply(r)) return false;
	// The node proves it knows the key too -- else it's someone pretending to be it
	uint8_t res = r.res;
	pairingMAC(key, "BBRr", ch.nonce, reqNonce, &res, 1, mac);
	if(!equalConstantTime(mac, r.mac, MPairingPacket::MAC_SIZE)) {
		printf("%s's pairing reply doesn't prove the key. Not pairing.\n", addr.toString().c_str());
		lastPairingError_ = PAIRING_ERROR_NOT_AUTHENTIC;
		return false;
	}
	PairingKey link = linkKeyFor(key, derivesLinkKeys(), ch.nonce, reqNonce);
	if(r.res == MPairingPacket::PAIRING_REPLY_ALREADY_PAIRED) printf("Node reports it is already paired with us: new link key.\n");

	// the key first: the pairing callback (inside Protocol::pairWith()) may store the state right away
	bool hadKey = linkKeys_.count(addr) != 0;
	PairingKey oldLink = hadKey ? linkKeys_[addr] : PairingKey();
	linkKeys_[addr] = link;
	bool ok = false;
	if(isPaired(addr)) ok = true; // re-pairing a node we already know (e.g. loaded from storage, so not in the discovery list)
	else {
		for(auto& n: discoveredNodes_) {
			if(!(n.addr == addr)) continue;
			if(!n.isConfigurator && !n.isReceiver && !n.isTransmitter) {
				printf("Huh. This node is neither configurator nor receiver nor transmitter. Ignoring.\n");
				if(hadKey) linkKeys_[addr] = oldLink; else linkKeys_.erase(addr);
				return false;
			}
			printf("Pairing with %s (configurator: %d receiver: %d transmitter: %d)\n",
			n.addr.toString().c_str(), n.isConfigurator, n.isReceiver, n.isTransmitter);
			ok = Protocol::pairWith(descr); // this calls pairingCB_() too
			break;
		}
		if(!ok) {
			printf("Node sent a pairing reply but is not in our discovery list. Ignoring.\n");
			if(hadKey) linkKeys_[addr] = oldLink; else linkKeys_.erase(addr);
			return false;
		}
	}
	storedStateChanged();
	linkKeysChanged();
	return true;
}

bool MProtocol::retrieveInputs(const NodeDescription& descr) {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_CONFIG;
	MConfigPacket& c = packet.payload.config;
	c.type = MConfigPacket::CONFIG_GET_NUM_INPUTS;
	c.reply = MConfigPacket::CONFIG_TRANSMIT_REPLY;
	c.cfgPayload.count.count = 0;

	printf("MProtocol: Retrieve Inputs in %s\n", descr.addr.toString().c_str());

	sendPacket(descr.addr, packet);

	MPacket replyPacket;
	NodeAddr replyAddr;
	NodeAddr addr = descr.addr;
	std::function<bool(const MPacket&, const NodeAddr&)> fn = [addr](const MPacket& p, const NodeAddr& a) {
		return a == addr && 
		       p.type == p.PACKET_TYPE_CONFIG && 
			   p.payload.config.type == MConfigPacket::CONFIG_GET_NUM_INPUTS &&
			   p.payload.config.reply == MConfigPacket::CONFIG_REPLY_OK;
	};
	if(waitForPacket(fn, replyAddr, replyPacket, true, 0.5) == false) {
		printf("Timed out waiting for num inputs reply.\n");
		return false;
	}

	printf("Received num inputs reply -- %d inputs\n", replyPacket.payload.config.cfgPayload.count.count);

	MixManager& mgr = mixManager(addr);
	mgr.clearMixes();

	std::vector<std::string>& names = inputs_[addr];
	names.clear();

	uint8_t count = replyPacket.payload.config.cfgPayload.count.count;
	for(uint8_t i=0; i<count; i++) {
		printf("Requesting name of input %d... ", i);
		c.type = MConfigPacket::CONFIG_GET_INPUT_NAME;
		c.cfgPayload.name.index = i;

		sendPacket(descr.addr, packet);
		
		std::function<bool(const MPacket&, const NodeAddr&)> fnName = [addr, i](const MPacket& p, const NodeAddr& a) {
			return a == addr && 
			       p.type == p.PACKET_TYPE_CONFIG && 
				   p.payload.config.type == MConfigPacket::CONFIG_GET_INPUT_NAME &&
				   p.payload.config.reply == MConfigPacket::CONFIG_REPLY_OK &&
				   p.payload.config.cfgPayload.name.index == i; // not a late reply for another input
		};
		if(waitForPacket(fnName, replyAddr, replyPacket, true, 0.5) == false) {
			printf("Timed out waiting for name of input %d.\n", i);
			return false;
		}
		
		std::string name = replyPacket.payload.config.cfgPayload.name.name;
		printf("got \"%s\".\n", name.c_str());

		printf("Requesting mix for input %d... ", i);

		c.type = MConfigPacket::CONFIG_GET_MIX;
		c.cfgPayload.mix.input = i;

		sendPacket(descr.addr, packet);
		
		std::function<bool(const MPacket&, const NodeAddr&)> fnMix = [addr, i](const MPacket& p, const NodeAddr& a) {
			return a == addr && 
			       p.type == p.PACKET_TYPE_CONFIG && 
				   p.payload.config.type == MConfigPacket::CONFIG_GET_MIX &&
				   p.payload.config.reply == MConfigPacket::CONFIG_REPLY_OK &&
				   p.payload.config.cfgPayload.mix.input == i; // not a late reply for another input
		};
		if(waitForPacket(fnMix, replyAddr, replyPacket, true, 0.5) == false) {
			printf("Timed out waiting for mix of input %d.\n", i);
			return false;
		}

		AxisMix mix;
		InputID replyInput; // == i, checked above. Don't let it overwrite the loop variable.
		mixPacketToAxisMix(replyPacket.payload.config.cfgPayload.mix, replyInput, mix);

		printf("got (%d %d/%d/%d/%d/%d & %d %d/%d/%d/%d/%d type %d)\n",
		       mix.axis1, mix.interp1.i0, mix.interp1.i25, mix.interp1.i50, mix.interp1.i75, mix.interp1.i100,
		       mix.axis2, mix.interp2.i0, mix.interp2.i25, mix.interp2.i50, mix.interp2.i75, mix.interp2.i100,
			   mix.mixType);
			   
		names.push_back(name);
		mgr.setMix(i, mix);
	}

	return true;
}

bool MProtocol::sendMixes(const NodeDescription& descr) {
	MixManager& mgr = mixManager(descr.addr);

	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_CONFIG;
	MConfigPacket& c = packet.payload.config;
	c.type = MConfigPacket::CONFIG_SET_MIX;
	c.reply = MConfigPacket::CONFIG_TRANSMIT_REPLY;

	for(auto& m: mgr.mixes()) {
		Interpolator i1 = m.second.interp1;
		Interpolator i2 = m.second.interp2;
		AxisID a1 = m.second.axis1;
		AxisID a2 = m.second.axis2;
		MixType t = m.second.mixType;

		c.cfgPayload.mix.input = m.first;
		c.cfgPayload.mix.a1 = a1;
		c.cfgPayload.mix.a2 = a2;
		c.cfgPayload.mix.i1_0 = i1.i0;
		c.cfgPayload.mix.i1_25 = i1.i25;
		c.cfgPayload.mix.i1_50 = i1.i50;
		c.cfgPayload.mix.i1_75 = i1.i75;
		c.cfgPayload.mix.i1_100 = i1.i100;
		c.cfgPayload.mix.i2_0 = i2.i0;
		c.cfgPayload.mix.i2_25 = i2.i25;
		c.cfgPayload.mix.i2_50 = i2.i50;
		c.cfgPayload.mix.i2_75 = i2.i75;
		c.cfgPayload.mix.i2_100 = i2.i100;
		c.cfgPayload.mix.m = t;

		sendPacket(descr.addr, packet);
	}
	return true;
}

bool MProtocol::retrieveMixes(const NodeDescription& descr) {
	printf("Mix retrieval not implemented\n");
	return false;
}


bool MProtocol::step() {
	if(failsafeMissing()) return false;
	if(channelState_ != CHANNEL_IDLE) stepChannelChange();
	if(!isForwarding()) stepComealive(); // a bridge isn't a node of its own
	if(!telemStreams_.empty() && !isForwarding()) stepTelemetryStreams();

    return Protocol::step();
}

void MProtocol::bumpSeqnum() {
	seqnum_ = (seqnum_ + 1) % MAX_SEQUENCE_NUMBER;
}

bool MProtocol::sendTelemetry(const Telemetry& telem) {
	return Protocol::sendTelemetry(telem);
}

// Telemetry wire encoding helpers. All clamp to the field's range instead of overflowing.
static long clampRound(float v, long lo, long hi) {
	if(isnan(v)) return 0;
	long r = lroundf(constrain(v, float(lo), float(hi)));
	return constrain(r, lo, hi);
}

// Degrees (any value) to 10 bit, 360/1024 deg per step.
static uint16_t encodeAngle10(float deg) {
	if(isnan(deg) || isinf(deg)) return 0;
	float a = deg - 360.0f * floorf(deg / 360.0f);     // [0, 360); not fmodf(), newlib's goes through double
	return uint16_t(lroundf(a * 1024.0f / 360.0f)) & 0x3ff; // 360 deg rounds to 1024, which is 0 deg
}

bool MProtocol::sendTelemetry(const NodeAddr& configuratorAddr, const Telemetry& telem) {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_STATE;
	MStatePacket& s = packet.payload.state;

	s.battStatus = telem.batteryStatus;
	s.driveStatus = telem.driveStatus;
	s.servoStatus = telem.servoStatus;
	s.droidStatus = telem.overallStatus;
	s.driveMode = telem.driveMode;
	// From the receiver only: the droid's own telem.estopLatched isn't meant to be set (and was stack garbage in D-O)
	s.estopLatched = receiver_ != nullptr && receiver_->estopLatched();
	s.activeTransmitter = hasActiveTx_ && activeTx_ == configuratorAddr;

	s.speed = int16_t(clampRound(telem.speed*1000.0f, -2048, 2047));      // 12 bit signed, mm/s
	s.pitch = encodeAngle10(telem.imuPitch);
	s.roll = encodeAngle10(telem.imuRoll);
	s.heading = encodeAngle10(telem.imuHeading);
	s.battCurrent = uint8_t(clampRound(telem.batteryCurrent*10.0f, 0, 63));        // 0.1 A steps, 0..6.3 A
	s.battVoltage = uint8_t(clampRound((telem.batteryVoltage-3.0f)*10.0f, 0, 255)); // 0.1 V steps from 3 V, 3..28.5 V

	//bb::rmt::printf("Sending telemetry to %s\n", configuratorAddr.toString().c_str());
	return sendPacket(configuratorAddr, packet);
}

bool MProtocol::isPairedAsTransmitter(const NodeAddr& addr) {
	for(auto& d: pairedNodes_) {
		if(d.addr == addr && d.isTransmitter == true) return true;
	}
	return false;
}

bool MProtocol::requestEstopReset(const NodeDescription& node) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_RESET_ESTOP;
	return configRequest(node.addr, req, [](const MConfigPacket&) { return true; }, rep);
}

bool MProtocol::isPairedAsConfigurator(const NodeAddr& addr) {
	for(auto& d: pairedNodes_) {
		if(d.addr == addr && d.isConfigurator == true) return true;
	}
	return false;
}



MPacket MProtocol::makeComealivePacket() {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_PAIRING;
	MPairingPacket& p = packet.payload.pairing;
	p.type = p.PAIRING_COMEALIVE;
	p.pairingPayload.discovery.builderId = builderId_;
	p.pairingPayload.discovery.stationId = stationId_;
	p.pairingPayload.discovery.stationDetail = stationDetail_;
	p.pairingPayload.discovery.isTransmitter = (transmitter_ != nullptr);
	p.pairingPayload.discovery.isReceiver = (receiver_ != nullptr);
	p.pairingPayload.discovery.isConfigurator = (configurator_ != nullptr);
	p.pairingPayload.discovery.protocolVersion = MONACO_PROTOCOL_VERSION;
	p.pairingPayload.discovery.name = nodeName_;
	return packet;
}

void MProtocol::sendComealive() {
	if(sentComealive_ == true) return;
	sendComealiveNow();
	// Also directly to every paired node: reaches partners whose broadcast path is broken and refreshes their
	// address caches (e.g. a stale ARP entry after re-flashing a UDP node).
	for(auto& n: pairedNodes_) {
		MPacket packet = makeComealivePacket();
		sendPacket(n.addr, packet);
	}
	sentComealive_ = true;
	bb::rmt::printf("Comealive sent!\n");
}

void MProtocol::stepComealive() {
	if(sentComealive_ == false) {
		sendComealive();
		comealiveMS_ = millis();
		return;
	}
	if(!repeatComealive_) return;
	if(receiver_ == nullptr || !pairedNodes_.empty()) {
		repeatComealive_ = false;
		return;
	}
	if(channelState_ != CHANNEL_IDLE || millis() - comealiveMS_ < comealivePauseMS_) return;
	sendComealiveNow();
	comealiveMS_ = millis();
	comealivePauseMS_ = comealivePauseMS_*2 < COMEALIVE_MAX_MS ? comealivePauseMS_*2 : COMEALIVE_MAX_MS;
}

void MProtocol::sendComealiveNow() {
	MPacket packet = makeComealivePacket();
	sendBroadcastPacket(packet);
}

// ------------------------------------------------------------------------------------------------
// Extended telemetry (see BBRTelemetry.h)
// ------------------------------------------------------------------------------------------------

static const unsigned long TELEM_LEASE_MS = 5000;   // a stream stops unless renewed within this time

bool MProtocol::handleTelemetryRequest(const NodeAddr& addr, MConfigPacket& packet) {
	if(!isPaired(addr)) {
		printf("Rejecting telemetry request from %s: not paired\n", addr.toString().c_str());
		return false;
	}
	if(packet.type == MConfigPacket::CONFIG_GET_MODEL) {
		packet.cfgPayload.model.droidType = stationDetail_;
		packet.cfgPayload.model.name = modelName_;
		return true;
	}
	TelemetryRegistry* reg = telemetryRegistry_;
	if(reg == nullptr) return false;

	switch(packet.type) {
	case MConfigPacket::CONFIG_GET_NUM_TELEM_GROUPS:
		packet.cfgPayload.count.count = reg->numGroups();
		return true;

	case MConfigPacket::CONFIG_GET_TELEM_GROUP_NAME: {
		TelemetryGroup* g = reg->groupAt(packet.cfgPayload.paramGroupName.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramGroupName.name = g->name();
		return true;
	}

	case MConfigPacket::CONFIG_GET_NUM_TELEM_CHANNELS: {
		TelemetryGroup* g = reg->groupAt(packet.cfgPayload.paramCount.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramCount.count = g->numChannels();
		return true;
	}

	case MConfigPacket::CONFIG_GET_TELEM_CHANNEL_NAME: {
		TelemetryGroup* g = reg->groupAt(packet.cfgPayload.paramName.group);
		TelemetryChannel* c = g ? g->channelAt(packet.cfgPayload.paramName.index) : nullptr;
		if(c == nullptr) return false;
		packet.cfgPayload.paramName.name = c->name();
		return true;
	}

	case MConfigPacket::CONFIG_GET_TELEM_CHANNEL_INFO: {
		MConfigPacket::TelemInfoPacket& i = packet.cfgPayload.telemInfo;
		TelemetryGroup* g = reg->groupAt(i.group);
		TelemetryChannel* c = g ? g->channelAt(i.index) : nullptr;
		int si = reg->streamIndex(i.group, i.index);
		if(c == nullptr || si < 0) return false;
		i.unit = c->unit();
		i.scale = c->scale();
		i.streamIndex = si > 255 ? 255 : si;
		return true;
	}

	case MConfigPacket::CONFIG_TELEM_STREAM: {
		MConfigPacket::TelemStreamPacket& sp = packet.cfgPayload.telemStream;
		if(sp.rateHz != 0 && !supportsExtendedTelemetry()) {
			printf("Refusing telemetry stream to %s: not on this transport\n", addr.toString().c_str());
			return false;
		}
		unsigned n = reg->numChannels();
		if(n > 96) n = 96;   // 16 packets of 6 values
		sp.channels = n;
		sp.parts = (n + 5) / 6;
		for(size_t i=0; i<telemStreams_.size(); i++) {
			if(telemStreams_[i].addr == addr) {
				if(sp.rateHz == 0) { telemStreams_.erase(telemStreams_.begin() + i); return true; }
				telemStreams_[i].rateHz = sp.rateHz;
				telemStreams_[i].leaseUntil = millis() + TELEM_LEASE_MS;
				return true;
			}
		}
		if(sp.rateHz == 0) return true;
		if(n == 0 || telemStreams_.size() >= 4) return false;
		TelemetryStream s;
		s.addr = addr;
		s.rateHz = sp.rateHz;
		s.leaseUntil = millis() + TELEM_LEASE_MS;
		telemStreams_.push_back(s);
		printf("Telemetry stream to %s: %d channels, %d packets per frame, %d Hz\n", addr.toString().c_str(), n, sp.parts, sp.rateHz);
		return true;
	}

	default:
		return false;
	}
}

void MProtocol::stepTelemetryStreams() {
	TelemetryRegistry* reg = telemetryRegistry_;
	unsigned long now = millis();
	for(size_t i=0; i<telemStreams_.size(); i++) {
		TelemetryStream& s = telemStreams_[i];
		if((long)(now - s.leaseUntil) > 0 || reg == nullptr) {
			printf("Telemetry stream to %s ended (not renewed)\n", s.addr.toString().c_str());
			telemStreams_.erase(telemStreams_.begin() + i);
			i--;
			continue;
		}
		unsigned long interval = 1000 / s.rateHz;
		if(s.lastFrameMS != 0 && now - s.lastFrameMS < interval) continue;
		// keep the rate exact on average, but don't try to catch up after a stall
		s.lastFrameMS = (s.lastFrameMS != 0 && now - s.lastFrameMS < 2 * interval) ? s.lastFrameMS + interval : now;

		unsigned n = reg->numChannels();
		if(n > 96) n = 96;
		uint8_t parts = (n + 5) / 6;
		for(uint8_t p=0; p<parts; p++) {
			MPacket packet;
			packet.type = MPacket::PACKET_TYPE_STATE;
			packet.extended = 1;
			packet.source = source_;
			MTelemetryPacket& t = packet.payload.telemetry;
			t.timestamp = uint16_t(now & 0xffff);
			t.frame = s.frame;
			t.part = p;
			t.parts = parts - 1;
			for(uint8_t v=0; v<6; v++) {
				TelemetryChannel* c = ((unsigned)(p * 6 + v) < n) ? reg->channelInStream(p * 6 + v) : nullptr;
				t.values[v] = c ? c->encoded() : 0;
			}
			sendPacket(s.addr, packet);
		}
		s.frame++;
	}
}

bool MProtocol::incomingTelemetryPacket(const NodeAddr& addr, const MTelemetryPacket& t) {
	if(!isPaired(addr)) return false;
	TelemetryAssembly& a = telemAssembly_[addr];
	uint8_t parts = t.parts + 1;
	// a new frame: hand on the previous one if it wasn't complete (complete ones went out right away)
	if(a.active && (a.frame.frame != t.frame || a.frame.parts != parts)) {
		if(telemFrameCB_) telemFrameCB_(addr, a.frame);
		a.active = false;
	}
	if(!a.active) {
		if(a.frame.frame == t.frame && a.frame.parts == parts && a.frame.receivedParts != 0 && a.frame.complete()) return true; // late duplicate
		a.frame = TelemetryFrame();
		a.frame.timestamp = t.timestamp;
		a.frame.frame = t.frame;
		a.frame.parts = parts;
		a.frame.raw.assign(parts * 6, 0);
		a.active = true;
	}
	if(t.part >= parts) return false;
	for(uint8_t v=0; v<6; v++) a.frame.raw[t.part * 6 + v] = t.values[v];
	a.frame.receivedParts |= (1u << t.part);
	if(a.frame.complete()) {
		if(telemFrameCB_) telemFrameCB_(addr, a.frame);
		a.active = false;   // the frame stays in a.frame, to recognise late duplicates
	}
	return true;
}

bool MProtocol::retrieveModel(const NodeDescription& node, uint8_t& droidType, std::string& modelName) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_GET_MODEL;
	if(!configRequest(node.addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	droidType = rep.cfgPayload.model.droidType;
	modelName = rep.cfgPayload.model.name;
	return true;
}

bool MProtocol::retrieveVersion(const NodeDescription& node, NodeVersion& version) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_GET_VERSION;
	if(!configRequest(node.addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	const MConfigPacket::VersionPacket& v = rep.cfgPayload.version;
	version.libMajor = v.libMajor; version.libMinor = v.libMinor; version.libPatch = v.libPatch;
	version.protocolVersion = v.protocolVersion;
	version.firmware = v.firmware;
	return true;
}

void MProtocol::noteVersion(const NodeAddr& addr, uint8_t version) {
	auto it = announcedVersions_.find(addr);
	bool changed = it == announcedVersions_.end() || it->second != version;
	announcedVersions_[addr] = version;
	if(changed && isPaired(addr) && version != MONACO_PROTOCOL_VERSION)
		printf("Paired node %s now speaks Monaco protocol version %d, we speak %d: ignoring it -- update the %s\n", addr.toString().c_str(),
		       version, MONACO_PROTOCOL_VERSION, version < MONACO_PROTOCOL_VERSION ? "other node's firmware" : "firmware here");
}

MProtocol::PairingError MProtocol::versionError(const NodeAddr& addr) const {
	auto it = announcedVersions_.find(addr);
	if(it == announcedVersions_.end() || it->second == MONACO_PROTOCOL_VERSION) return PAIRING_ERROR_NONE;
	for(auto& n: pairedNodes_) {
		if(n.addr == addr) return it->second < MONACO_PROTOCOL_VERSION ? PAIRING_ERROR_PEER_TOO_OLD : PAIRING_ERROR_PEER_TOO_NEW;
	}
	return PAIRING_ERROR_NONE;
}

bool MProtocol::handleActionRequest(const NodeAddr& addr, MConfigPacket& packet) {
	if(!isPaired(addr)) return false;
	if(receiver_ == nullptr) {   // e.g. a remote: no actions
		if(packet.type != MConfigPacket::CONFIG_GET_NUM_ACTION_GROUPS) return false;
		packet.cfgPayload.count.count = 0;
		return true;
	}
	ActionRegistry* reg = &receiver_->actions();
	switch(packet.type) {
	case MConfigPacket::CONFIG_GET_NUM_ACTION_GROUPS:
		packet.cfgPayload.count.count = reg->numGroups();
		return true;
	case MConfigPacket::CONFIG_GET_ACTION_GROUP_NAME: {
		ActionGroup* g = reg->groupAt(packet.cfgPayload.paramGroupName.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramGroupName.name = g->name();
		return true;
	}
	case MConfigPacket::CONFIG_GET_NUM_ACTIONS: {
		ActionGroup* g = reg->groupAt(packet.cfgPayload.paramCount.group);
		if(g == nullptr) return false;
		packet.cfgPayload.paramCount.count = g->numActions();
		return true;
	}
	case MConfigPacket::CONFIG_GET_ACTION_INFO: {
		MConfigPacket::ActionInfoPacket& p = packet.cfgPayload.actionInfo;
		Action* a = reg->actionAt(p.group, p.index);
		if(a == nullptr) return false;
		p.type = a->type();
		p.state = a->state();
		p.name = a->name();
		return true;
	}
	case MConfigPacket::CONFIG_DO_ACTION: {
		MConfigPacket::ActionPacket& p = packet.cfgPayload.action;
		// Only the transmitter that drives, while it drives: link up, no E-stop
		if(!hasActiveTx_ || !(activeTx_ == addr) || !controlLinkUp() || receiver_->estopLatched()) {
			static unsigned long lastWarning = 0;   // a held action asks 10 times a second
			if(lastWarning == 0 || millis() - lastWarning > 2000) {
				lastWarning = millis() | 1;
				printf("Rejecting action from %s: %s\n", addr.toString().c_str(),
				       receiver_->estopLatched() ? "E-stop latched" :
				       !(hasActiveTx_ && activeTx_ == addr) ? "not the active transmitter" : "no link");
			}
			return false;
		}
		if(!reg->perform(p.group, p.index, p.value)) return false;
		Action* a = reg->actionAt(p.group, p.index);
		p.state = a != nullptr && a->state();
		return true;
	}
	default:
		return false;
	}
}

bool MProtocol::retrieveActions(const NodeDescription& node, std::vector<RemoteActionGroup>& groups) {
	const NodeAddr& addr = node.addr;
	MConfigPacket req = {}, rep = {};
	std::vector<RemoteActionGroup> result;
	req.type = MConfigPacket::CONFIG_GET_NUM_ACTION_GROUPS;
	if(!configRequest(addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	uint8_t numGroups = rep.cfgPayload.count.count;
	for(uint8_t g = 0; g < numGroups; g++) {
		RemoteActionGroup group;
		req = {};
		req.type = MConfigPacket::CONFIG_GET_ACTION_GROUP_NAME;
		req.cfgPayload.paramGroupName.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramGroupName.group == g; }, rep)) return false;
		group.name = rep.cfgPayload.paramGroupName.name;
		req = {};
		req.type = MConfigPacket::CONFIG_GET_NUM_ACTIONS;
		req.cfgPayload.paramCount.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramCount.group == g; }, rep)) return false;
		uint8_t n = rep.cfgPayload.paramCount.count;
		for(uint8_t i = 0; i < n; i++) {
			req = {};
			req.type = MConfigPacket::CONFIG_GET_ACTION_INFO;
			req.cfgPayload.actionInfo.group = g;
			req.cfgPayload.actionInfo.index = i;
			if(!configRequest(addr, req, [g, i](const MConfigPacket& c) {
				return c.cfgPayload.actionInfo.group == g && c.cfgPayload.actionInfo.index == i; }, rep)) return false;
			RemoteAction a;
			a.name = rep.cfgPayload.actionInfo.name;
			a.type = ActionType(rep.cfgPayload.actionInfo.type);
			a.state = rep.cfgPayload.actionInfo.state;
			group.actions.push_back(a);
		}
		result.push_back(group);
	}
	groups = result;
	return true;
}

bool MProtocol::performAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value, bool* state) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_DO_ACTION;
	req.cfgPayload.action.group = group;
	req.cfgPayload.action.index = index;
	req.cfgPayload.action.value = value;
	if(!configRequest(node.addr, req, [group, index](const MConfigPacket& c) {
		return c.cfgPayload.action.group == group && c.cfgPayload.action.index == index; }, rep)) return false;
	if(state != nullptr) *state = rep.cfgPayload.action.state;
	return true;
}

bool MProtocol::sendAction(const NodeDescription& node, uint8_t group, uint8_t index, ActionValue value) {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_CONFIG;
	MConfigPacket& req = packet.payload.config;
	req = {};
	req.type = MConfigPacket::CONFIG_DO_ACTION;
	req.reply = MConfigPacket::CONFIG_TRANSMIT_NOREPLY;   // nodes up to 1.1 answer anyway; the answer is dropped here
	req.cfgPayload.action.group = group;
	req.cfgPayload.action.index = index;
	req.cfgPayload.action.value = value;
	return sendPacket(node.addr, packet);
}

bool MProtocol::requestTelemetryStream(const NodeDescription& node, uint8_t rateHz, uint8_t* channels, uint8_t* parts) {
	MConfigPacket req = {}, rep = {};
	req.type = MConfigPacket::CONFIG_TELEM_STREAM;
	req.cfgPayload.telemStream.rateHz = rateHz;
	if(!configRequest(node.addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	if(channels) *channels = rep.cfgPayload.telemStream.channels;
	if(parts) *parts = rep.cfgPayload.telemStream.parts;
	return true;
}

bool MProtocol::sendTelemetryStreamRequest(const NodeDescription& node, uint8_t rateHz) {
	MPacket packet;
	packet.source = source_;
	packet.type = MPacket::PACKET_TYPE_CONFIG;
	MConfigPacket& req = packet.payload.config;
	req = {};
	req.type = MConfigPacket::CONFIG_TELEM_STREAM;
	req.reply = MConfigPacket::CONFIG_TRANSMIT_REPLY;   // the node answers as always; the answer is dropped here
	req.cfgPayload.telemStream.rateHz = rateHz;
	return sendPacket(node.addr, packet);
}

bool MProtocol::retrieveTelemetryChannels(const NodeDescription& node, std::vector<RemoteTelemetryChannel>& channels) {
	const NodeAddr& addr = node.addr;
	MConfigPacket req = {}, rep = {};
	std::vector<RemoteTelemetryChannel> result;

	req.type = MConfigPacket::CONFIG_GET_NUM_TELEM_GROUPS;
	if(!configRequest(addr, req, [](const MConfigPacket&) { return true; }, rep)) return false;
	uint8_t numGroups = rep.cfgPayload.count.count;

	for(uint8_t g=0; g<numGroups; g++) {
		req = {};
		req.type = MConfigPacket::CONFIG_GET_TELEM_GROUP_NAME;
		req.cfgPayload.paramGroupName.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramGroupName.group == g; }, rep)) return false;
		std::string groupName = rep.cfgPayload.paramGroupName.name;

		req = {};
		req.type = MConfigPacket::CONFIG_GET_NUM_TELEM_CHANNELS;
		req.cfgPayload.paramCount.group = g;
		if(!configRequest(addr, req, [g](const MConfigPacket& c) { return c.cfgPayload.paramCount.group == g; }, rep)) return false;
		uint8_t num = rep.cfgPayload.paramCount.count;

		for(uint8_t i=0; i<num; i++) {
			RemoteTelemetryChannel c;
			c.group = groupName;
			auto same = [g, i](uint8_t rg, uint8_t ri) { return rg == g && ri == i; };
			req = {};
			req.type = MConfigPacket::CONFIG_GET_TELEM_CHANNEL_NAME;
			req.cfgPayload.paramName.group = g;
			req.cfgPayload.paramName.index = i;
			if(!configRequest(addr, req, [same](const MConfigPacket& p) { return same(p.cfgPayload.paramName.group, p.cfgPayload.paramName.index); }, rep)) return false;
			c.name = rep.cfgPayload.paramName.name;

			req = {};
			req.type = MConfigPacket::CONFIG_GET_TELEM_CHANNEL_INFO;
			req.cfgPayload.telemInfo.group = g;
			req.cfgPayload.telemInfo.index = i;
			if(!configRequest(addr, req, [same](const MConfigPacket& p) { return same(p.cfgPayload.telemInfo.group, p.cfgPayload.telemInfo.index); }, rep)) return false;
			c.unit = (TelemetryUnit)rep.cfgPayload.telemInfo.unit;
			c.scale = rep.cfgPayload.telemInfo.scale;
			c.streamIndex = rep.cfgPayload.telemInfo.streamIndex;
			result.push_back(c);
		}
	}
	channels = result;
	return true;
}
