/*
  udp_simbridge -- SimBridge on the PC: a Monaco receiver over UDP that serves the browser simulations
  over a local WebSocket. No ESP32 needed between remote and simulation, only IP networking.

  Like examples/SimBridge (the ESP-NOW/USB variant) it has D-O's inputs and default mixes, so a remote
  set up for D-O works unchanged. Remotes pair with it as "SimBridge". It speaks the same line protocol
  as SimBridge, over WebSocket text messages on ws://localhost:7702 instead of USB serial:

    bridge -> sim:   BBR vel=0.123 turn=-0.050 headP=0.000 headR=0.010 headH=-0.200 nod=0.000 drvVel=0 drvPos=0
                     BBR timeout
    sim -> bridge:   TEL speed=0.42 pitch=-3.1 roll=0 heading=271.5 mode=1 [batt=11.8]

  Any number of WebSocket clients (simulation pages, scripts) can connect; all get the BBR lines, and
  TEL lines from any of them are forwarded to the paired remote(s).

    ./udp_simbridge [name] [ws-port]     defaults: "SimBridge", 7702

  The remote reaches the PC over the LAN (or the remote's own access point), so by default this uses the
  LAN interface; BBR_UDP_IF=<ip> picks one explicitly. On macOS the terminal app needs the Local Network
  permission.
*/
#include <LibBBRemotes.h>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <vector>
#include <string>

using namespace bb::rmt;

// ------------------------------------------------------------------------------------------------
// Minimal WebSocket server (RFC 6455): text messages only, no fragmentation, no extensions.
// ------------------------------------------------------------------------------------------------

static void sha1(const uint8_t* data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::vector<uint8_t> m(data, data + len);
    uint64_t bits = uint64_t(len) * 8;
    m.push_back(0x80);
    while(m.size() % 64 != 56) m.push_back(0);
    for(int i=7; i>=0; i--) m.push_back(uint8_t(bits >> (i*8)));
    auto rol = [](uint32_t v, int n) { return (v << n) | (v >> (32-n)); };
    for(size_t off=0; off<m.size(); off+=64) {
        uint32_t w[80];
        for(int i=0; i<16; i++) w[i] = (m[off+4*i]<<24) | (m[off+4*i+1]<<16) | (m[off+4*i+2]<<8) | m[off+4*i+3];
        for(int i=16; i<80; i++) w[i] = rol(w[i-3] ^ w[i-8] ^ w[i-14] ^ w[i-16], 1);
        uint32_t a=h[0], b=h[1], c=h[2], d=h[3], e=h[4];
        for(int i=0; i<80; i++) {
            uint32_t f, k;
            if(i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999; }
            else if(i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
            else if(i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
            else            { f = b ^ c ^ d;                   k = 0xCA62C1D6; }
            uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for(int i=0; i<5; i++) for(int j=0; j<4; j++) out[4*i+j] = uint8_t(h[i] >> (24 - 8*j));
}

static std::string base64(const uint8_t* d, size_t len) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    for(size_t i=0; i<len; i+=3) {
        uint32_t v = d[i] << 16 | (i+1 < len ? d[i+1] << 8 : 0) | (i+2 < len ? d[i+2] : 0);
        s += t[(v >> 18) & 63]; s += t[(v >> 12) & 63];
        s += i+1 < len ? t[(v >> 6) & 63] : '=';
        s += i+2 < len ? t[v & 63] : '=';
    }
    return s;
}

struct WSClient {
    int fd;
    bool open = false;       // handshake done
    std::string in;          // bytes received, not yet parsed
};

static int listenFd = -1;
static std::vector<WSClient> clients;

static bool wsListen(uint16_t port) {
    listenFd = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // only this computer
    a.sin_port = htons(port);
    if(bind(listenFd, (sockaddr*)&a, sizeof(a)) != 0 || listen(listenFd, 4) != 0) {
        Serial.printf("Could not listen on port %u: %s\n", port, strerror(errno));
        return false;
    }
    fcntl(listenFd, F_SETFL, O_NONBLOCK);
    return true;
}

static void wsSendRaw(WSClient& c, const std::string& data) {
    size_t off = 0;
    while(off < data.size()) {
        ssize_t n = send(c.fd, data.data() + off, data.size() - off, 0);
        if(n <= 0) {
            if(n < 0 && errno == EAGAIN) { usleep(200); continue; } // tiny messages; the socket buffer is rarely full
            c.open = false; close(c.fd); c.fd = -1; return;
        }
        off += n;
    }
}

static void wsSendFrame(WSClient& c, uint8_t opcode, const std::string& payload) {
    std::string f;
    f += char(0x80 | opcode);
    if(payload.size() < 126) f += char(payload.size());
    else { f += char(126); f += char(payload.size() >> 8); f += char(payload.size() & 0xff); }
    wsSendRaw(c, f + payload);
}

static void wsBroadcast(const std::string& text) {
    for(auto& c: clients) if(c.open && c.fd >= 0) wsSendFrame(c, 1, text);
}

static void handleLine(char* line); // TEL lines from clients

// Parses as many complete frames as are buffered. Returns false if the client should be dropped.
static bool wsParse(WSClient& c) {
    if(!c.open) {
        size_t end = c.in.find("\r\n\r\n");
        if(end == std::string::npos) return c.in.size() < 8192;
        std::string req = c.in.substr(0, end);
        c.in.erase(0, end + 4);
        size_t k = req.find("Sec-WebSocket-Key:");
        if(k == std::string::npos) return false;
        size_t s = req.find_first_not_of(' ', k + 18), e = req.find("\r\n", s);
        std::string key = req.substr(s, e == std::string::npos ? std::string::npos : e - s) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
        uint8_t digest[20];
        sha1((const uint8_t*)key.data(), key.size(), digest);
        wsSendRaw(c, "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Accept: " + base64(digest, 20) + "\r\n\r\n");
        c.open = (c.fd >= 0);
        Serial.printf("Simulation connected (%d client(s))\n", (int)clients.size());
    }
    while(c.open && c.in.size() >= 2) {
        const uint8_t* b = (const uint8_t*)c.in.data();
        uint8_t opcode = b[0] & 0x0f;
        bool masked = b[1] & 0x80;
        uint64_t len = b[1] & 0x7f;
        size_t hdr = 2;
        if(len == 126) { if(c.in.size() < 4) return true; len = (b[2] << 8) | b[3]; hdr = 4; }
        else if(len == 127) return false; // we never expect messages that big
        if(len > 4096) return false;
        size_t total = hdr + (masked ? 4 : 0) + len;
        if(c.in.size() < total) return true;
        std::string payload = c.in.substr(hdr + (masked ? 4 : 0), len);
        if(masked) for(size_t i=0; i<len; i++) payload[i] ^= b[hdr + (i % 4)];
        c.in.erase(0, total);
        if(opcode == 1) { // text: may contain several lines
            size_t p = 0;
            while(p < payload.size()) {
                size_t q = payload.find('\n', p);
                std::string line = payload.substr(p, q == std::string::npos ? std::string::npos : q - p);
                if(!line.empty()) handleLine(&line[0]);
                if(q == std::string::npos) break;
                p = q + 1;
            }
        } else if(opcode == 8) { wsSendFrame(c, 8, ""); return false; }   // close
        else if(opcode == 9) wsSendFrame(c, 10, payload);                // ping -> pong
    }
    return c.fd >= 0;
}

static void wsStep() {
    int fd;
    while((fd = accept(listenFd, nullptr, nullptr)) >= 0) {
        fcntl(fd, F_SETFL, O_NONBLOCK);
        int one = 1;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one)); // control data: latency over throughput
        clients.push_back({fd});
    }
    for(auto& c: clients) {
        char buf[2048];
        ssize_t n;
        bool alive = true;
        while(alive && (n = recv(c.fd, buf, sizeof(buf), 0)) != 0) {
            if(n < 0) { if(errno != EAGAIN && errno != EWOULDBLOCK) alive = false; break; }
            c.in.append(buf, n);
        }
        if(n == 0) alive = false;
        if(alive) alive = wsParse(c);
        if(!alive && c.fd >= 0) { close(c.fd); c.fd = -1; Serial.printf("Simulation disconnected\n"); }
    }
    std::vector<WSClient> keep;
    for(auto& c: clients) if(c.fd >= 0) keep.push_back(c);
    clients.swap(keep);
}

// ------------------------------------------------------------------------------------------------
// Receiver: same inputs and mixes as examples/SimBridge (NewDODroid's defaults, head roll/heading inverted)
// ------------------------------------------------------------------------------------------------

static MUDPProtocol protocol;

static float turn = 0, vel = 0, headP = 0, headR = 0, headH = 0, nod = 0, vol = 0;
static float drvVel = 0, drvPos = 0, headAnneal = 0, playGreet = 0, playHappy = 0, playSad = 0;
static float twitch1 = 0, twitch2 = 0, twitch3 = 0;

static void handleLine(char* line) {
    if(strncmp(line, "TEL ", 4) != 0) return;
    Telemetry t = {};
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
    protocol.sendTelemetry(t);
}

int main(int argc, char** argv) {
    const char* name = argc > 1 ? argv[1] : "SimBridge";
    uint16_t wsPort = argc > 2 ? atoi(argv[2]) : 7702;

    if(getenv("BBR_UDP_IF") != nullptr) protocol.setInterface(getenv("BBR_UDP_IF"));
    if(!protocol.init(name)) return 1;
    if(!wsListen(wsPort)) return 1;

    Receiver* rx = protocol.createReceiver();
    InputID turnI = rx->addInput("turn", turn);
    InputID velI = rx->addInput("vel", vel);
    InputID headPI = rx->addInput("headP", headP);
    InputID headRI = rx->addInput("headR", headR);
    InputID headHI = rx->addInput("headH", headH);
    InputID nodI = rx->addInput("nod", nod);
    InputID volI = rx->addInput("vol", vol);
    InputID drvVelI = rx->addInput("drvVel", drvVel);
    InputID drvPosI = rx->addInput("drvPos", drvPos);
    InputID headAnnealI = rx->addInput("headAnneal", headAnneal);
    InputID playGreetI = rx->addInput("playGreet", playGreet);
    InputID playHappyI = rx->addInput("playHappy", playHappy);
    InputID playSadI = rx->addInput("playSad", playSad);
    InputID twitch1I = rx->addInput("twitch1", twitch1);
    rx->addInput("twitch2", twitch2);
    rx->addInput("twitch3", twitch3);

    rx->setMix(turnI, AxisMix(0, INTERP_LIN_CENTERED));
    rx->setMix(velI, AxisMix(1, INTERP_LIN_CENTERED));
    rx->setMix(headPI, AxisMix(2, INTERP_LIN_CENTERED));
    rx->setMix(headRI, AxisMix(3, INTERP_LIN_CENTERED_INV)); // inverted: remote roll sign is opposite to head roll
    rx->setMix(headHI, AxisMix(4, INTERP_LIN_CENTERED_INV)); // inverted: remote heading is clockwise-positive
    rx->setMix(volI, AxisMix(8, INTERP_LIN_POSITIVE));
    rx->setMix(playGreetI, AxisMix(11, INTERP_LIN_POSITIVE));
    rx->setMix(playHappyI, AxisMix(12, INTERP_LIN_POSITIVE));
    rx->setMix(headAnnealI, AxisMix(13, INTERP_LIN_POSITIVE));
    rx->setMix(playSadI, AxisMix(14, INTERP_LIN_POSITIVE));
    rx->setMix(drvVelI, AxisMix(15, INTERP_LIN_POSITIVE));
    rx->setMix(nodI, AxisMix(1+SECONDARY_ADD, INTERP_LIN_CENTERED));
    rx->setMix(drvPosI, AxisMix(15+SECONDARY_ADD, INTERP_LIN_POSITIVE));
    rx->setMix(twitch1I, AxisMix(16+SECONDARY_ADD, INTERP_LIN_POSITIVE));

    rx->setDataFinishedCallback([](const NodeAddr&, uint8_t) {
        char line[200];
        snprintf(line, sizeof(line), "BBR vel=%.3f turn=%.3f headP=%.3f headR=%.3f headH=%.3f nod=%.3f drvVel=%.0f drvPos=%.0f",
                 vel, turn, headP, headR, headH, nod, drvVel, drvPos);
        wsBroadcast(line);
    });
    protocol.setCommTimeoutWatchdog(0.5, [](Protocol*, float) { wsBroadcast("BBR timeout"); });
    protocol.setPairingCallback([](Protocol*, const NodeDescription& n) {
        Serial.printf("Paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
    });

    Serial.printf("SimBridge ready: pair your remote with \"%s\", connect the simulation to ws://localhost:%u\n", name, wsPort);
    while(true) {
        protocol.step();
        wsStep();
        delay(2);
    }
}
