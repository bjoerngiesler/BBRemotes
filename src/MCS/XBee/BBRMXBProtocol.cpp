#include <vector>

#include "BBRMXBProtocol.h"
#include "BBRTypes.h"

using namespace bb;
using namespace bb::rmt;

// The XBee runs in API mode 2 at XBEE_BPS, saved in the XBee, so it starts that way. Everything, AT commands
// included, goes through API frames. Only provision() uses the text mode ("+++"), for an XBee that isn't set up yet.
static const unsigned long XBEE_BPS = 230400;

bb::rmt::MXBProtocol::MXBProtocol() {
	uart_ = &Serial1;
	ready_ = false;
	chan_ = DEFAULT_RCHAN;
	pan_ = DEFAULT_RPAN;
	hwAddress_.fromXBeeAddress(0, 0);
}

bool MXBProtocol::init(const std::string& nodeName, uint16_t chan, uint16_t pan, HardwareSerial *uart) {
	if(!wireFormatOK()) return false; // see BBRMPacket.h
	if(ready_) {
		printf("Already initialized\n");
		return true;
	}

	if(uart == nullptr) {
		printf("UART is nullptr -- that won't work\n");
		return false;
	}

	uart_ = uart;
	nodeName_ = nodeName;

	bool save = false;
	uart_->begin(XBEE_BPS);
	ready_ = (probe(2000, save) || provision(save)) && configure(chan, pan, save);
	pendingRX_.clear(); // what arrived meanwhile is old
	if(!ready_) printf("XBee: not ready\n");
	return ready_;
}

// A reply with the right frame ID, command and checksum proves the baud rate and the API mode. Radio packets that
// arrive in between don't matter: they are frames, too. Retries, as the XBee may still be starting up.
bool MXBProtocol::probe(unsigned long timeoutMS, bool& save) {
	unsigned long start = millis();
	std::vector<uint8_t> resp;
	do {
		if(!apiCommand("AP", nullptr, 0, resp, 100, true) || resp.empty()) continue;
		if(resp.back() == 2) return true;
		// API mode 1, without escaping. This command needs none, so it gets through; then ask again.
		uint8_t ap = 2;
		apiCommand("AP", &ap, 1, resp, 100, true);
		save = true;
	} while(millis() - start < timeoutMS);
	return false;
}

// For a new XBee (9600 bps, transparent) or one set up differently: text mode, once. configure() saves the result.
bool MXBProtocol::provision(bool& save) {
	// 230400 twice: if its first "OK" got lost, the XBee stays in text mode for 10 s and ignores the other rates
	static const unsigned long rates[] = { XBEE_BPS, 9600, 115200, 57600, 38400, 19200, XBEE_BPS };
	for(unsigned long bps: rates) {
		printf("XBee: no reply in API mode, trying +++ at %lu bps\n", bps);
		uart_->begin(bps);
		waitForOK(1100);	// the XBee wants 1 s of silence from us before and after the "+++"
		uart_->write("+++");
		if(!waitForOK(2200)) continue;
		uart_->write("ATBD=8\r");
		bool ok = waitForOK(1000);
		uart_->write("ATAP=2\r");
		ok = waitForOK(1000) && ok;
		uart_->write("ATCN\r");	// leave text mode, which applies both
		waitForOK(1000);
		uart_->begin(XBEE_BPS);
		if(ok && probe(2000, save)) {
			save = true;
			return true;
		}
	}
	return false;
}

// Keeps reading all the time: radio packets fill the UART's buffer (256 bytes) in a fraction of a second, and an "OK"
// that doesn't fit any more is lost.
bool MXBProtocol::waitForOK(unsigned long timeoutMS) {
	static const char ok[] = "OK\r";
	uint8_t matched = 0;
	unsigned long start = millis();
	while(millis() - start < timeoutMS) {
		if(!uart_->available()) { delay(1); continue; }
		char c = char(uart_->read());
		matched = c == ok[matched] ? matched + 1 : (c == 'O' ? 1 : 0);
		if(matched == 3) return true;
	}
	return false;
}

bool MXBProtocol::getParam(const char* cmd, uint32_t& value) {
	std::vector<uint8_t> resp;
	for(int i=0; i<3; i++) {
		if(!apiCommand(cmd, nullptr, 0, resp) || resp.empty()) continue;
		value = 0;
		for(uint8_t b: resp) value = (value << 8) | b;
		return true;
	}
	return false;
}

bool MXBProtocol::setParam(const char* cmd, uint32_t value, uint8_t numBytes) {
	uint32_t current;
	if(getParam(cmd, current) && current == value) return true;
	uint8_t param[4];
	for(uint8_t i=0; i<numBytes; i++) param[i] = uint8_t(value >> (8 * (numBytes - 1 - i)));
	std::vector<uint8_t> resp;
	for(int i=0; i<3; i++) if(apiCommand(cmd, param, numBytes, resp)) return true;
	printf("XBee: could not set %s\n", cmd);
	return false;
}

// These settings are made at every start, so they needn't be saved in the XBee -- only baud rate and API mode do.
bool MXBProtocol::configure(uint16_t chan, uint16_t pan, bool save) {
	uint32_t addrH, addrL, fw = 0, sc = 0;
	if(!getParam("SH", addrH) || !getParam("SL", addrL)) return false;
	getParam("VR", fw);
	hwAddress_.fromXBeeAddress(addrH, addrL);
	printf("XBee: %lx:%lx, firmware %lx\n", (unsigned long)addrH, (unsigned long)addrL, (unsigned long)fw);

	// FIXME Things to try for range:
	// Play with Clear Channel Assessment setting (CA)
	// Play with energy detect, and possibly auto-channel association
	// Play with transmit power (PL)

	// MAC mode: 0 is Digi mode w/ACKs, 1 802.15.4 no ACKS, 2 802.15.4 with ACKS, 3 is Digi mode no ACKS.
	// 0: the receiver acknowledges each unicast, the MAC retries up to 3 times if the acknowledgement is missing,
	// and filters the duplicates a lost acknowledgement causes. (Was 3: every packet went out once, 2-23 % were
	// lost.) Nodes with different MM don't understand each other: every XBee node needs this library version.
	setParam("MM", 0, 1);

	// No extra retry rounds (RR) on top of the MAC's: if a receiver is gone, frames would pile up in the XBee and
	// the latency grow -- for control data only the newest state matters. Config requests retry by themselves.
	setParam("RR", 0, 1);

	// MY = FFFE: 64 bit addresses
	if(!setParam("CH", chan, 1) || !setParam("ID", pan, 2) || !setParam("MY", 0xfffe, 2)) return false;
	chan_ = chan;
	pan_ = pan;

	// which channels the radio supports / scans (also used for the spectrum measurement)
	if(getParam("SC", sc) && sc != 0) scanMask_ = sc;

	// Unencrypted until paired (linkKeysChanged() switches it on): an XBee may still encrypt from before a restart
	encryptionKnown_ = setParam("EE", 0, 1);
	encrypting_ = false;

	std::vector<uint8_t> resp;
	std::string name = nodeName_.substr(0, MAX_NAME_LENGTH);
	if(!name.empty()) apiCommand("NI", (const uint8_t*)name.c_str(), name.size(), resp);

	if(save) {
		if(apiCommand("WR", nullptr, 0, resp, 2000)) printf("XBee: API mode at %lu bps saved\n", XBEE_BPS);
		else printf("XBee: could not save the settings\n"); // works until the next power-up, then provision() again
	}
	return true;
}

bool MXBProtocol::step() {
	if(failsafeMissing()) return false;
	if(ready_) {
		if(encryptionPending_) applyEncryption();
		while(!pendingRX_.empty()) {
			PendingPacket pp = pendingRX_.front();
			pendingRX_.pop_front();
			MProtocol::incomingPacket(pp.addr, pp.packet);
		}
		while(uart_->available()) {
			NodeAddr srcAddr;
			uint8_t rssi;
			MPacket packet;
			if(receivePacket(srcAddr, rssi, packet)) MProtocol::incomingPacket(srcAddr, packet);
		}
	}

	return MProtocol::step();
}

bool MXBProtocol::transmitRawBroadcast(const MPacket& packet) {
	NodeAddr addr;
	addr.fromXBeeAddress(0,0xffff);
	return transmitRaw(addr, packet);
}

bool MXBProtocol::transmitRaw(const NodeAddr& dest, const MPacket& packet) {
	if(!ready_) return false;
	uint8_t buf[11+sizeof(packet)];
	// Unicasts with acknowledgement (MAC retries, see MM in init()); broadcasts can't be acknowledged.
	// Telemetry (state packets) goes out without: with acknowledged traffic in both directions -- control packets
	// one way, telemetry back -- the acknowledged exchanges fail often enough that the control stream lost 2-3
	// packets in a row several times a second (gaps of 100-200 ms at 10 Hz telemetry, stalls of seconds at
	// 25 Hz; more retries, RR=2, made it worse). Without ACKs on the telemetry the control stream stays at 25
	// packets/s with gaps under ~100 ms even at 25 Hz telemetry. Telemetry is a periodic state, the newest
	// value counts: an occasional lost packet doesn't matter.
	bool ack = !(dest.addrHi() == 0 && dest.addrLo() == 0xffff) && packet.type != MPacket::PACKET_TYPE_STATE;
	uint8_t frameID = 0;
	if(ack && packet.type == MPacket::PACKET_TYPE_CONTROL) ack = controlAck(dest, packet.payload.control.estop, frameID);

	buf[0] = 0x0;  // transmit request - 64bit frame. This is deprecated.
	buf[1] = frameID;  // 0: no response frame
	buf[2] = (dest.addrHi() >> 24) & 0xff;
	buf[3] = (dest.addrHi() >> 16) & 0xff;
	buf[4] = (dest.addrHi() >> 8) & 0xff;
	buf[5] = dest.addrHi() & 0xff;
	buf[6] = (dest.addrLo() >> 24) & 0xff;
	buf[7] = (dest.addrLo() >> 16) & 0xff;
	buf[8] = (dest.addrLo() >> 8) & 0xff;
	buf[9] = dest.addrLo() & 0xff;
	if(ack == false) {
		buf[10] = 1;						// disable ACK
	} else {
		buf[10] = 0;						// Use default value of TO
	}

	memcpy(&(buf[11]), &packet, sizeof(packet));
	//printf("Sending %d bytes with 0x%x to 0x%lx:%lx - ", sizeof(packet)+11, buf[0], dest.addrHi(), dest.addrLo());
	//for(int i=2; i<=9; i++) printf("%02x", buf[i]);
	//printf("\n");

	APIFrame frame(buf, 11+sizeof(packet));
	return send(frame);
}

// A packet nobody acknowledges takes the XBee 76 ms instead of 12 (retries). With a droid switched off or out of range,
// the control packets to it would queue up for 2 s: hardly anything from other nodes gets received, and an E-stop waits
// at the end of the queue. So after GONE_AFTER missing acknowledgements in a row control packets go out without, except
// one every GONE_PROBE_MS to see whether the receiver is back, and E-stops.
bool MXBProtocol::controlAck(const NodeAddr& dest, bool estop, uint8_t& frameID) {
	if(!controlAcks_ && !estop) return false;
	size_t i = 0;
	while(i < ackStates_.size() && !(ackStates_[i].addr == dest)) i++;
	if(i == ackStates_.size()) {
		if(i >= 255) return true;
		ackStates_.push_back({dest, 0, 0});
	}
	AckState& s = ackStates_[i];
	if(s.missed >= GONE_AFTER && !estop) {
		if(millis() - s.probeMS < GONE_PROBE_MS) return false;
		s.probeMS = millis();
	}
	frameID = uint8_t(i + 1);
	return true;
}

void MXBProtocol::handleTXStatus(const APIFrame& frame) {
	if(frame.length() < 3) return;
	uint8_t id = frame.data()[1], status = frame.data()[2];
	if(id == 0 || id > ackStates_.size()) return;
	AckState& s = ackStates_[id - 1];
	if(status == 0) s.missed = 0;
	else if(status == 1 && s.missed < GONE_AFTER && ++s.missed == GONE_AFTER) s.probeMS = millis();   // 1: no ACK
}

bool MXBProtocol::receivePacket(NodeAddr& srcAddr, uint8_t& rssi, MPacket& packet) {
	APIFrame frame;
	return receive(frame) && unpackRXFrame(frame, srcAddr, rssi, packet);
}

bool MXBProtocol::unpackRXFrame(APIFrame& frame, NodeAddr& srcAddr, uint8_t& rssi, MPacket& packet) {
	if(frame.is16BitRXPacket()) { // 16bit address frame
		printf("16bit address packet! (%d):", frame.length());
		for(int i = 0; i < frame.length() && i < 40; i++) printf(" %02x", frame.data()[i]);
		printf("\n");
		if(frame.length() != sizeof(MPacket) + 5) {
			printf("Invalid API Mode 16bit addr packet size %d (expected %d)\n", frame.length(), sizeof(MPacket) + 5);
			return false;
		}
		srcAddr.fromXBeeAddress(0, uint32_t(frame.data()[1] << 8) | frame.data()[2]);
		rssi = frame.data()[3];
		memcpy(&packet, &(frame.data()[5]), sizeof(packet));
	} else if(frame.is64BitRXPacket()) { // 64bit address frame
		if(frame.length() != sizeof(MPacket) + 11) {
			printf("Invalid API Mode 64bit addr packet size %d (expected %d -- MPacket is %d)\n", frame.length(), sizeof(MPacket) + 11, sizeof(MPacket));
			return false;
		}
		srcAddr.fromXBeeAddress((uint32_t(frame.data()[1]) << 24) | (uint32_t(frame.data()[2]) << 16) |
				                (uint32_t(frame.data()[3]) <<  8) | uint32_t(frame.data()[4]),
					        	(uint32_t(frame.data()[5]) << 24) | (uint32_t(frame.data()[6]) << 16) |
				         		(uint32_t(frame.data()[7]) <<  8) | uint32_t(frame.data()[8]));
		rssi = frame.data()[9];
		memcpy(&packet, &(frame.data()[11]), sizeof(packet));
#if 0
		printf("Source addr: 0x%0lx:%0lx \n", srcAddr.addrHi, srcAddr.addrLo);
		printf("Source: %d Type: %d Seqnum: %d\n", packet.source, packet.type, packet.seqnum);
#endif
	} else if(frame.data()[0] == APIFrame::TXSTATUS) {
		handleTXStatus(frame);
		return false;
	} else if(frame.data()[0] == APIFrame::MODEMSTATUS) { // e.g. after the XBee's start
		return false;
	} else if(frame.isATResponse()) { // too late for apiCommand()
		return false;
	} else {
		printf("Unknown frame type 0x%x (%d):", frame.data()[0], frame.length());
		for(int i = 0; i < frame.length() && i < 40; i++) printf(" %02x", frame.data()[i]);
		printf("\n");
		return false;
	}
	if(frame.is16BitRXPacket() || frame.length() != sizeof(MPacket) + 11) {
		printf("Frame (%d):", frame.length());
		for(int i = 0; i < frame.length() && i < 40; i++) printf(" %02x", frame.data()[i]);
		printf("\n");
	}

	return packet.calculateCRC() == packet.crc;
}

bool MXBProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn, 
                                NodeAddr& addr, MPacket& packet, 
                                bool handleOthers, float timeout) {
    if(!ready_) return false;
    bool retval = false;

    while(!pendingRX_.empty()) {
		PendingPacket pp = pendingRX_.front();
		pendingRX_.pop_front();
		if(fn(pp.packet, pp.addr)) {
			addr = pp.addr;
			packet = pp.packet;
			return true;
		}
		if(handleOthers) incomingPacket(pp.addr, pp.packet);
    }

    // By the clock: counting down only while the UART is idle let a busy link (control packets and telemetry
    // from other nodes) stretch a 0.5 s wait to several seconds.
    unsigned long start = millis(), timeoutMs = timeout > 0 ? (unsigned long)(timeout * 1000.0f) : 0;
    while(true) {
		if(millis() - start > timeoutMs) break;
		if(!uart_->available()) {
    	    delay(1);
			continue;
		}

		uint8_t rssi;
		if(receivePacket(addr, rssi, packet) == false) {
			//printf("available, but Receive() failed\n");
			continue;
		}
		
		if(fn(packet, addr) == true) {
			retval = true;
		} else if(handleOthers == true) {
			incomingPacket(addr, packet);
        }
        if(retval == true) return true;
    }
    return false;	
}

bool MXBProtocol::apiCommand(const char* cmd, const uint8_t* param, size_t paramLen, std::vector<uint8_t>& response, unsigned long timeoutMS, bool quiet) {
	if(strlen(cmd) != 2 || paramLen > MAX_NAME_LENGTH) return false;
	static uint8_t frameID = 0;
	frameID = (frameID % 250) + 1; // never 0: 0 means "no response"
	uint8_t buf[4 + MAX_NAME_LENGTH];
	buf[0] = 0x08; // AT command
	buf[1] = frameID;
	buf[2] = cmd[0];
	buf[3] = cmd[1];
	if(paramLen > 0) memcpy(buf + 4, param, paramLen);
	APIFrame frame(buf, 4 + paramLen);
	if(!send(frame)) return false;

	unsigned long start = millis();
	while(millis() - start < timeoutMS) {
		if(!uart_->available()) { delay(1); continue; }
		APIFrame reply;
		if(!receive(reply)) continue;
		if(!reply.isATResponse()) {
			// Data arriving meanwhile (e.g. a discovery reply during a channel switch) must not get lost.
			PendingPacket pp;
			uint8_t rssi;
			if(reply.isRXPacket() && unpackRXFrame(reply, pp.addr, rssi, pp.packet)) {
				if(pendingRX_.size() >= 32) pendingRX_.pop_front();
				pendingRX_.push_back(pp);
			} else if(reply.length() > 0 && reply.data()[0] == APIFrame::TXSTATUS) {
				handleTXStatus(reply);
			}
			continue;
		}
		const uint8_t* d = reply.data();
		uint16_t len = reply.length();
		if(len < 5 || d[1] != frameID || d[2] != cmd[0] || d[3] != cmd[1]) continue;
		if(d[4] != 0) {
			printf("XBee: AT%s returned status %d\n", cmd, d[4]);
			return false;
		}
		response.assign(d + 5, d + len);
		return true;
	}
	if(!quiet) printf("XBee: no response to AT%s\n", cmd);
	return false;
}

// ---- Encryption ----

// XBee AES (EE/KY) is off unless BBR_XBEE_ENCRYPTION is 1. Tested on XBee 3 802.15.4 (firmware 200D): with EE=1
// in MAC mode 0 (Digi mode, which this driver uses for retries and duplicate filtering) the receiver delivers
// garbled frames; MAC mode 2 works for unicasts but then channel changes (ATCH) time out. Until that is solved,
// XBee pairing is authenticated (the password handshake) but the radio doesn't encrypt.
#if !defined(BBR_XBEE_ENCRYPTION)
#define BBR_XBEE_ENCRYPTION 0
#endif

const PairingKey* MXBProtocol::radioKey() const {
	if(!BBR_XBEE_ENCRYPTION) return nullptr;
	if(overrideActive_) return overrideKey_.valid ? &overrideKey_ : nullptr;
	const PairingKey* key = nullptr;
	for(auto& k: linkKeys_) {
		if(!k.second.valid) continue;
		if(key != nullptr && *key != k.second) {
			printf("XBee: paired nodes with different keys -- the radio can only use one (%s's)\n", k.first.toString().c_str());
			continue;
		}
		key = &k.second;
	}
	if(key == nullptr) for(auto& k: forwardKeys_) if(k.second.valid) { key = &k.second; break; }
	return key;
}

bool MXBProtocol::setEncryption(const PairingKey* key) {
	if(!ready_) return false; // step() catches up
	if(encryptionKnown_ && !encrypting_ && key == nullptr) return true;
	if(encryptionKnown_ && encrypting_ && key != nullptr && radioKey_ == *key) return true;
	std::vector<uint8_t> resp;
	if(key != nullptr && !apiCommand("KY", key->bytes, PairingKey::SIZE, resp)) return false;
	uint8_t ee = key != nullptr ? 1 : 0;
	if(!apiCommand("EE", &ee, 1, resp)) { encryptionKnown_ = false; return false; }
	apiCommand("AC", nullptr, 0, resp);   // apply now
	// check: an XBee that kept the old setting would make every packet vanish
	if(!apiCommand("EE", nullptr, 0, resp) || resp.size() != 1 || resp[0] != ee) {
		printf("XBee: EE reads back %d, not %d\n", resp.size() == 1 ? resp[0] : -1, ee);
		encryptionKnown_ = false;
		return false;
	}
	encryptionKnown_ = true;
	encrypting_ = key != nullptr;
	radioKey_ = key != nullptr ? *key : PairingKey();
	// Changing EE restarts the XBee's MAC: unicasts get lost until it reports ready again (AI = 0)
	unsigned long start = millis();
	int ai = -1;
	while(millis() - start < 3000) {
		if(apiCommand("AI", nullptr, 0, resp) && resp.size() == 1) {
			ai = resp[0];
			if(ai == 0) break;
		}
		delay(20);
	}
	printf("XBee: encryption %s (ready after %lu ms, AI %d)\n", key != nullptr ? "on" : "off", millis() - start, ai);
	return true;
}

void MXBProtocol::applyEncryption() {
	encryptionPending_ = !setEncryption(radioKey());
}

void MXBProtocol::setForwardKey(const NodeAddr& addr, const PairingKey& key) {
	if(key.valid) forwardKeys_[addr] = key;
	else forwardKeys_.erase(addr);
	applyEncryption();
}

void MXBProtocol::overrideRadioKey(bool active, const PairingKey& key) {
	overrideActive_ = active;
	overrideKey_ = key;
	applyEncryption();
}

bool MXBProtocol::discoverNodes(float timeout) {
    if(timeout <= 0) timeout = 5;   // 0: this protocol's usual search
	if(!BBR_XBEE_ENCRYPTION) return MProtocol::discoverNodes(timeout);
	PairingKey key = nextKey_.valid ? nextKey_ : ownKey_;
	foundEncrypted_.clear();
	setEncryption(nullptr);
	bool res = MProtocol::discoverNodes(key.valid ? timeout / 2 : timeout);
	if(key.valid && setEncryption(&key)) {
		std::vector<NodeDescription> plain = discoveredNodes_;
		MProtocol::discoverNodes(timeout / 2);
		for(auto& n: discoveredNodes_) foundEncrypted_.insert(n.addr);
		for(auto& p: plain) {
			bool have = false;
			for(auto& n: discoveredNodes_) if(n.addr == p.addr) have = true;
			if(!have) discoveredNodes_.push_back(p);
		}
	}
	applyEncryption();
	return res;
}

bool MXBProtocol::pairWith(const NodeDescription& descr) {
	if(!BBR_XBEE_ENCRYPTION) return MProtocol::pairWith(descr);
	// as the droid was found: encrypted with our key if it's paired already (or we are paired with it)
	PairingKey key = nextKey_.valid ? nextKey_ : ownKey_;
	bool encrypted = key.valid && (foundEncrypted_.count(descr.addr) != 0 || isPaired(descr.addr));
	setEncryption(encrypted ? &key : nullptr);
	bool ok = MProtocol::pairWith(descr);
	applyEncryption();
	return ok;
}

std::vector<uint8_t> MXBProtocol::availableChannels() {
	// The scan mask (ATSC) lists the channels ED measures. Its factory default 0x1FFE covers 12..23, but
	// non-PRO XBees also run on 11 and 24..26 -- the default channel here is 26. So the current channel always counts.
	std::vector<uint8_t> c;
	bool haveCurrent = false;
	for(int i=0; i<16; i++) {
		if(!(scanMask_ & (1 << i))) continue;
		c.push_back(0x0B + i);
		if(0x0B + i == chan_) haveCurrent = true;
	}
	if(!haveCurrent && chan_ >= 0x0B && chan_ <= 0x1A) c.push_back(chan_);
	return c;
}

bool MXBProtocol::setChannel(uint8_t channel) {
	if(!ready_) return false;
	// Not only availableChannels(): the factory scan mask leaves out 26, our default, and the search has to get back
	// there. The XBee refuses channels it can't use.
	if(channel < 0x0B || channel > 0x1A) return false;
	// The XBee finishes what it is sending first (broadcasts, retries), so its answer can take a while. Asking again
	// is harmless, and needed: an unanswered command may have switched the channel or not.
	std::vector<uint8_t> resp;
	bool ok = false;
	for(int i=0; i<CHANNEL_TRIES && !ok; i++) ok = apiCommand("CH", &channel, 1, resp, CHANNEL_TIMEOUT_MS, i < CHANNEL_TRIES-1);
	if(!ok) return false;
	// Packets that came in meanwhile are from the old channel: handle them before chan_ changes, as discovery notes
	// currentChannel() as the node's channel.
	while(!pendingRX_.empty()) {
		PendingPacket pp = pendingRX_.front();
		pendingRX_.pop_front();
		MProtocol::incomingPacket(pp.addr, pp.packet);
	}
	chan_ = channel;
	return true;
}

bool MXBProtocol::measureSpectrum(SpectrumMeasurement& result) {
	if(!ready_) return false;
	// ED with scan duration exponent 2: about 61 ms per channel. The reply has one byte per channel of the
	// scan mask, in ascending order: the energy in -dBm.
	uint8_t duration = 2;
	std::vector<uint8_t> resp;
	if(!apiCommand("ED", &duration, 1, resp, 3000)) return false;
	std::vector<uint8_t> channels = availableChannels();
	result = SpectrumMeasurement();
	result.unit = SpectrumMeasurement::UNIT_DBM;
	result.currentChannel = chan_;
	for(size_t i=0; i<channels.size() && i<resp.size(); i++) {
		result.channels.push_back({channels[i], uint16_t(2405 + 5 * (channels[i] - 11)), -float(resp[i])});
	}
	return !result.channels.empty();
}

static uint32_t total = 0;

//#define MEMDEBUG

static uint8_t *allocBlock(uint32_t size, const char *loc="unknown") {
#if defined(MEMDEBUG)
	bb::printf("Allocing block size %d from \"%s\"...", size, loc);
#endif
	uint8_t *block = new uint8_t[size];
	total += size;
#if defined(MEMDEBUG)
	bb::printf("result: 0x%x, total %d.\n", block, total);
#endif
	return block;
}

static void freeBlock(uint8_t *block, uint32_t size, const char *loc="unknown") {
	delete[] block; // allocated with new[]
	total -= size;
#if defined(MEMDEBUG)
	bb::printf("Deleted block 0x%x, size %d, total %d from \"%s\"\n", block, size, total, loc);
#endif
}

MXBProtocol::APIFrame::APIFrame() {
	data_ = NULL;
	length_ = 0;
	calcChecksum();
}

MXBProtocol::APIFrame::APIFrame(const uint8_t *data, uint16_t length) {
	//data_ = new uint8_t[length];
	data_ = allocBlock(length, "APIFrame(const uint8_t*,uint16_t)");
	length_ = length;
	memcpy(data_, data, length);
	calcChecksum();
}

MXBProtocol::APIFrame::APIFrame(const MXBProtocol::APIFrame& other) {
	//printf("APIFrame 2\n");
	if(other.data_ != NULL) {
		length_ = other.length_;
		data_ = allocBlock(length_, "APIFrame(const APIFrame&)");
//		data_ = new uint8_t[length_];
		memcpy(data_, other.data_, length_);
	} else {
		data_ = NULL;
		length_ = 0;
	}
	checksum_ = other.checksum_;
}

MXBProtocol::APIFrame::APIFrame(uint16_t length) {
	//printf("APIFrame 1\n");
	//data_ = new uint8_t[length];
	data_ = allocBlock(length, "APIFrame(uint16_t)");
	length_ = length;
}

MXBProtocol::APIFrame& MXBProtocol::APIFrame::operator=(const APIFrame& other) {
	//printf("operator=\n");
	if(other.data_ == NULL) {           	// they don't have data
		if(data_ != NULL) {
			freeBlock(data_, length_, "operator=(const APIFrame&) 1");
			//delete data_; 	// ...but we do - delete
		}
		data_ = NULL;						// now we don't have data either
		length_ = 0;
	} else {  								// they do have data
		if(data_ != NULL) {					// and so do we
			if(length_ != other.length_) {	// but it's of a different size
				//delete data_;				// reallocate
				freeBlock(data_, length_, "operator=(const APIFrame&) 2");
				length_ = other.length_;
				//data_ = new uint8_t[length_];
				data_ = allocBlock(length_, "operator=(const APIFrame&) 3");
			}
			memcpy(data_, other.data_, length_); // and copy
		} else {							// and we don't
			length_ = other.length_;		
			//data_ = new uint8_t[length_];
			data_ = allocBlock(length_, "operator=(const APIFrame&) 4");
			memcpy(data_, other.data_, length_);
		}
	}
	checksum_ = other.checksum_;

	return *this;
}

MXBProtocol::APIFrame::~APIFrame() {
	if(data_ != NULL) {
		//delete data_;
		freeBlock(data_, length_, "~APIFrame");
	}
}

void MXBProtocol::APIFrame::calcChecksum() {
	checksum_ = 0;
	if(data_ != NULL) {
		for(uint16_t i=0; i<length_; i++) {
			checksum_ += data_[i];
		}
	}

	checksum_ = 0xff - (checksum_ & 0xff);
}

bool MXBProtocol::APIFrame::verifyChecksum(uint8_t checksum) {
	uint16_t sum = checksum;
	if(data_ != NULL) {
		for(uint16_t i=0; i<length_; i++) {
			sum += data_[i];
		}
	}
	if((sum & 0xff) == 0xff) return true;
	return false;
}

bool MXBProtocol::APIFrame::isATResponse() {
	return data_[0] == ATRESPONSE && length_ > 4;
}

bool MXBProtocol::APIFrame::is16BitRXPacket() {
	return data_[0] == RECEIVE16BIT && length_ > 5;
}

bool MXBProtocol::APIFrame::is64BitRXPacket() {
	return data_[0] == RECEIVE64BIT && length_ > 11;
}

static inline int writeEscapedByte(HardwareSerial* uart, uint8_t byte) {
	int sent = 0;
	if(byte == 0x7d || byte == 0x7e || byte == 0x11 || byte == 0x13) {
		sent += uart->write(0x7d);
		sent += uart->write(byte ^ 0x20);
	} else {
		sent += uart->write(byte);
	}
	return sent;
}

static inline uint8_t readEscapedByte(HardwareSerial* uart) {
	uint8_t byte = uart->read();
	if(byte != 0x7d) return byte;
	// Escaped byte: the second half may not have arrived yet. Wait for it like for any other byte.
	for(int i=0; i<200 && !uart->available(); i++) delayMicroseconds(1);
	return (uart->read()^0x20);
}

bool MXBProtocol::send(const APIFrame& frame) {
	uint16_t length = frame.length();
	const uint8_t *data = frame.data();

	uint8_t lengthMSB = (length >> 8) & 0xff;
	uint8_t lengthLSB = length & 0xff;
	
	uart_->write(0x7e); // start delimiter
	writeEscapedByte(uart_, lengthMSB);
	writeEscapedByte(uart_, lengthLSB);

#if 0
	printf("Writing %d bytes: ", length);
	for(uint16_t i=0; i<length; i++) {
		printf("%x ", data[i]);
	}
	printf("\n");
	printf("Writing checksum %x\n", frame.checksum());
#endif

	for(uint16_t i=0; i<length; i++) {
		writeEscapedByte(uart_, data[i]);
	}
	writeEscapedByte(uart_, frame.checksum());

	return true;
}


static bool waitfor(std::function<bool(void)> fn, uint8_t timeout) {
	while(fn() == false && timeout>0) {
		delayMicroseconds(1);
		timeout = timeout - 1;
	}
	//printf("remaining: %d\n", timeout);
	if(timeout > 0) return true;
	return false;
}

bool MXBProtocol::receive(APIFrame& frame) {
	bool started = false;
	if(receiveFrame(frame, started)) return true;
	if(started) damagedFrames_++;
	return false;
}

bool MXBProtocol::receiveFrame(APIFrame& frame, bool& started) {
	uint8_t byte = 0xff;
	unsigned long garbageBytes = 0;

	while(uart_->available()) {
		byte = uart_->read();
		if(byte == 0x7e) {
			if(garbageBytes != 0) {
				printf("Read %lu garbage bytes\n", garbageBytes);
				garbageBytes = 0;
			}
			break;
		} else {
			garbageBytes++;
			if(garbageBytes > 1000) {
				printf("Read 1000 garbage bytes\n");
				garbageBytes = 0;
			}
		}
	}

	if(byte != 0x7e) {
		//printf("No start delimiter\n");
		return false;
	}
	started = true;

	//if(!uart_->available()) delayMicroseconds(200);
	//if(!uart_->available()) return false;	
	if(waitfor([this]()->bool {return uart_->available();}, 200) == false) return false;
	uint8_t lengthMSB = readEscapedByte(uart_);
	if(waitfor([this]()->bool {return uart_->available();}, 200) == false) return false;
	//if(!uart_->available()) delayMicroseconds(200);
	//if(!uart_->available()) return false;	
	uint8_t lengthLSB = readEscapedByte(uart_);

	if(lengthLSB == 0x7e || lengthMSB == 0x7e) {
		printf("Extra start delimiter found\n");
		return false;		
	}

	uint16_t length = (lengthMSB << 8) | lengthLSB;
	// Our longest frames are RX packets (11 + sizeof(MPacket) bytes) and short AT responses. A larger length
	// means line noise -- don't allocate up to 64 KB for it.
	static const uint16_t MAX_FRAME_LENGTH = 100;
	if(length == 0 || length > MAX_FRAME_LENGTH) {
		printf("Ignoring API frame with implausible length %d\n", length);
		return false;
	}
	frame = APIFrame(length);
	uint8_t *buf = frame.data();
	for(uint16_t i=0; i<length; i++) {
		//printf("Reading byte %d of %d\n", i, length);
		if(waitfor([this]()->bool {return uart_->available();}, 200) == false) return false;
		//if(!uart_->available()) delayMicroseconds(200);
		buf[i] = readEscapedByte(uart_);
	}
	frame.calcChecksum();

	if(waitfor([this]()->bool {return uart_->available();}, 200) == false) return false;
	//if(!uart_->available()) delayMicroseconds(200);
	uint8_t checksum = readEscapedByte(uart_);

	if(frame.verifyChecksum(checksum) == false) {
		//printf("Checksum invalid - expected 0x%x, got 0x%x\n", frame.checksum(), checksum);
		return false;
	}

	return true;
}
