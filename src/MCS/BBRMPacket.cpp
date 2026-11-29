#include "BBRMPacket.h"
#include <string>

using namespace bb::rmt;

static void appendHex(std::string& s, const uint8_t* data, size_t len) {
    static const char* hex = "0123456789abcdef";
    for(size_t i=0; i<len; i++) { s += hex[data[i] >> 4]; s += hex[data[i] & 0xf]; }
}

static bool parseHex(const char* s, uint8_t* out, size_t len) {
    for(size_t i=0; i<len; i++) {
        uint8_t v = 0;
        for(int k=0; k<2; k++) {
            char c = s[2*i+k];
            uint8_t d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 :
                        (c >= 'A' && c <= 'F') ? c - 'A' + 10 : 0xff;
            if(d == 0xff) return false;
            v = (v << 4) | d;
        }
        out[i] = v;
    }
    return true;
}

std::string bb::rmt::serializeSatLine(const NodeAddr& addr, const MPacket& packet) {
    std::string s;
    s.reserve(SAT_LINE_LENGTH);
    s += '[';
    appendHex(s, addr.byte, sizeof(addr.byte));
    s += '/';
    appendHex(s, (const uint8_t*)&packet, sizeof(packet));
    s += ']';
    return s;
}

bool bb::rmt::deserializeSatLine(const std::string& line, NodeAddr& addr, MPacket& packet) {
    if(line.size() != SAT_LINE_LENGTH || line[0] != '[' || line[1 + 2*sizeof(NodeAddr)] != '/' || line.back() != ']') return false;
    NodeAddr a;
    MPacket p;
    if(!parseHex(line.c_str() + 1, a.byte, sizeof(a.byte))) return false;
    if(!parseHex(line.c_str() + 2 + 2*sizeof(NodeAddr), (uint8_t*)&p, sizeof(p))) return false;
    if(p.calculateCRC() != p.crc) return false;
    addr = a;
    packet = p;
    return true;
}

bool SatLineReader::feed(char c) {
    if(complete_) { line_.clear(); complete_ = false; }
    outside_ = false;
    if(c == '[') line_.clear();
    else if(line_.empty()) { outside_ = true; return false; } // outside a line
    line_ += c;
    if(line_.size() > SAT_LINE_LENGTH) { line_.clear(); return false; }
    if(c == ']') { complete_ = true; return true; }
    return false;
}

std::string bb::rmt::serializePacket(const MPacket& packet) {
    char buf[3];
    memset(buf, 0, 3);
    std::string retval = "[";
    for(unsigned int i=0; i<sizeof(packet); i++) {
        sprintf(buf, "%02x", ((uint8_t*)(&packet))[i]);
        retval += buf;
    }
    retval += "]";
    return retval;
}

bool bb::rmt::deserializePacket(MPacket &packet, const std::string& str) {
    if(str.size() != 2*sizeof(packet)+2) {
        Serial.print("Error deserializing packet: Wrong size string - expected ");
        Serial.print(sizeof(packet));
        Serial.print(" characters, got ");
        Serial.println(str.size());
        return false;
    }
    if(str.rfind('[', 0) != 0) {
        Serial.println("Error deserializing packet: Packet doesn't start with '['\n");
        return false;
    }
    if(str.rfind(']', str.size()-1) != str.size()-1) {
        Serial.println("Error deserializing packet: Packet doesn't end with ']'\n");
        return false;
    }
    uint8_t* p = ((uint8_t*)&packet);
    const char* s = str.c_str()+1;
    //bb::rmt::printf("%s -- ", str.c_str());
    for(unsigned int i=0; i<sizeof(packet); i++) {
        int a;
        sscanf(s, "%02x", &a);
        *p = (uint8_t)a;
        s += 2;
        p += 1;
    }
    //bb::rmt::printf("%s\n", serializePacket(packet).c_str());

    uint8_t crc = packet.calculateCRC();
    if(crc != packet.crc) {
        Serial.println("Error deserializing packet: Wrong CRC\n");
        return false;
    }
    return true;
}

static const uint8_t crc7Table[256] = {
	0x00, 0x12, 0x24, 0x36, 0x48, 0x5a, 0x6c, 0x7e,
	0x90, 0x82, 0xb4, 0xa6, 0xd8, 0xca, 0xfc, 0xee,
	0x32, 0x20, 0x16, 0x04, 0x7a, 0x68, 0x5e, 0x4c,
	0xa2, 0xb0, 0x86, 0x94, 0xea, 0xf8, 0xce, 0xdc,
	0x64, 0x76, 0x40, 0x52, 0x2c, 0x3e, 0x08, 0x1a,
	0xf4, 0xe6, 0xd0, 0xc2, 0xbc, 0xae, 0x98, 0x8a,
	0x56, 0x44, 0x72, 0x60, 0x1e, 0x0c, 0x3a, 0x28,
	0xc6, 0xd4, 0xe2, 0xf0, 0x8e, 0x9c, 0xaa, 0xb8,
	0xc8, 0xda, 0xec, 0xfe, 0x80, 0x92, 0xa4, 0xb6,
	0x58, 0x4a, 0x7c, 0x6e, 0x10, 0x02, 0x34, 0x26,
	0xfa, 0xe8, 0xde, 0xcc, 0xb2, 0xa0, 0x96, 0x84,
	0x6a, 0x78, 0x4e, 0x5c, 0x22, 0x30, 0x06, 0x14,
	0xac, 0xbe, 0x88, 0x9a, 0xe4, 0xf6, 0xc0, 0xd2,
	0x3c, 0x2e, 0x18, 0x0a, 0x74, 0x66, 0x50, 0x42,
	0x9e, 0x8c, 0xba, 0xa8, 0xd6, 0xc4, 0xf2, 0xe0,
	0x0e, 0x1c, 0x2a, 0x38, 0x46, 0x54, 0x62, 0x70,
	0x82, 0x90, 0xa6, 0xb4, 0xca, 0xd8, 0xee, 0xfc,
	0x12, 0x00, 0x36, 0x24, 0x5a, 0x48, 0x7e, 0x6c,
	0xb0, 0xa2, 0x94, 0x86, 0xf8, 0xea, 0xdc, 0xce,
	0x20, 0x32, 0x04, 0x16, 0x68, 0x7a, 0x4c, 0x5e,
	0xe6, 0xf4, 0xc2, 0xd0, 0xae, 0xbc, 0x8a, 0x98,
	0x76, 0x64, 0x52, 0x40, 0x3e, 0x2c, 0x1a, 0x08,
	0xd4, 0xc6, 0xf0, 0xe2, 0x9c, 0x8e, 0xb8, 0xaa,
	0x44, 0x56, 0x60, 0x72, 0x0c, 0x1e, 0x28, 0x3a,
	0x4a, 0x58, 0x6e, 0x7c, 0x02, 0x10, 0x26, 0x34,
	0xda, 0xc8, 0xfe, 0xec, 0x92, 0x80, 0xb6, 0xa4,
	0x78, 0x6a, 0x5c, 0x4e, 0x30, 0x22, 0x14, 0x06,
	0xe8, 0xfa, 0xcc, 0xde, 0xa0, 0xb2, 0x84, 0x96,
	0x2e, 0x3c, 0x0a, 0x18, 0x66, 0x74, 0x42, 0x50,
	0xbe, 0xac, 0x9a, 0x88, 0xf6, 0xe4, 0xd2, 0xc0,
	0x1c, 0x0e, 0x38, 0x2a, 0x54, 0x46, 0x70, 0x62,
	0x8c, 0x9e, 0xa8, 0xba, 0xc4, 0xd6, 0xe0, 0xf2
};

static uint8_t calcCRC7(const uint8_t *buffer, size_t len) {
	uint8_t crc = 0;
	while(len--) {
		crc = crc7Table[crc ^ *buffer++];
	}
	return crc;
}

uint8_t MPacket::calculateCRC() const {
	return calcCRC7((const uint8_t*)this, sizeof(MPacket)-1);
}