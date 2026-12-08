/*
  monaco_simbridge -- SimBridge on the PC: a Monaco receiver that serves browser pages (simulations, the
  remote viewer viewer.html) over a local WebSocket. Reaches the remotes over UDP (remote on Wi-Fi, no extra
  hardware), through a SatBridge on a serial port (remote on ESP-NOW, apps/SatBridge), or over Bluetooth LE.

  Like examples/SimBridge (the ESP-NOW/USB variant) it has D-O's inputs and default mixes, so a remote
  set up for D-O works unchanged. Remotes pair with it as "SimBridge". It speaks the same line protocol
  as SimBridge, over WebSocket text messages on ws://localhost:7702 instead of USB serial:

    bridge -> sim:   AX L JoyH=0.000 JoyV=0.512 ...              raw axes of each packet (for mappings)
                     BBR turn=-0.050 vel=0.123 headP=0.000 ...   all inputs after mixing
                     BBR timeout                                 (formats: ../SimBridge/src/SimBridgeCore.h)
                     NODE paired "LeftRemote" 64:e8:33:7e:b5:8c  a remote paired
                     LOG <text>                                  log output of a SatBridge
    sim -> bridge:   TEL speed=0.42 pitch=-3.1 roll=0 heading=271.5 mode=1 [batt=11.8]
                     ACK <T>                                     flow control, see below
                     DIAG <text>                                 diagnostics: printed and passed on to all clients

  Any number of WebSocket clients (simulation pages, scripts) can connect; all get the BBR lines, and
  TEL lines from any of them are forwarded to the paired remote(s). A message may hold several lines
  (separated by '\n'): lines that come within 10 ms are sent together, after a line "T <ms>" with the wall clock
  time (ms since 1970). A client that answers each message with "ACK <that time>" has at most 2 messages
  unconfirmed, with the newest AX/BBR lines merged meanwhile -- so a busy page (a simulation that handles one
  message per frame) never falls behind.

    ./monaco_simbridge [transport options] [name] [ws-port]     defaults: UDP on the LAN, "SimBridge", 7702

  Transport options: see Transport.h. UDP: the remote reaches the PC over the LAN (or the remote's own access
  point), so this uses the LAN interface unless --loopback or --if <ip> says otherwise; on macOS the terminal
  app needs the Local Network permission. --sat <device>: a SatBridge on that port (e.g. /dev/cu.usbmodem2101);
  remotes see the bridge's ESP-NOW address. --ble: Bluetooth LE.
*/
#include <LibBBRemotes.h>
#include "Transport.h"
#include "../SimBridge/src/SimBridgeCore.h"

#include <HostNet.h>
#include <chrono>
#include <thread>
#include <deque>
#include <algorithm>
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
    // Flow control, for clients that confirm each message with "ACK <its T>" (the droid simulations): at most
    // ACK_WINDOW messages are unconfirmed at a time; lines that come meanwhile are merged into `held`, newest state
    // only. An ACK confirms that message and all before it, so messages that went out before flow control started
    // drain instead of staying queued. A window of 1 (stop and wait) stalls: the browser holds back the small ACK
    // until its previous segment is acknowledged, and our side delays that TCP acknowledgement (up to ~200 ms on
    // macOS) because we have nothing to send while we wait -- with 2, data keeps flowing and carries the TCP acks.
    bool acks = false;
    std::vector<std::string> held;
    std::deque<long long> inflight; // time stamps of the unconfirmed messages, oldest first
    long long lastT = 0;     // time stamp of the newest message sent (unique per client: strictly increasing)
};

static int listenFd = -1;
static std::vector<WSClient> clients;

static bool wsListen(uint16_t port) {
    listenFd = hostnet::socket(AF_INET, SOCK_STREAM, 0);
    if(listenFd < 0) { Serial.printf("Could not create a socket: %s\n", hostnet::lastError()); return false; }
#if !defined(_WIN32)
    hostnet::setIntOption(listenFd, SOL_SOCKET, SO_REUSEADDR, 1);   // on Windows this would let a second copy steal the port
#endif
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // only this computer
    a.sin_port = htons(port);
    if(bind(listenFd, (sockaddr*)&a, sizeof(a)) != 0 || listen(listenFd, 4) != 0) {
        Serial.printf("Could not listen on port %u: %s\n", port, hostnet::lastError());
        return false;
    }
    hostnet::setNonBlocking(listenFd);
    return true;
}

static void wsSendRaw(WSClient& c, const std::string& data) {
    size_t off = 0;
    while(off < data.size()) {
        int n = (int)send(c.fd, data.data() + off, int(data.size() - off), 0);
        if(n <= 0) {
            if(n < 0 && hostnet::wouldBlock()) {   // tiny messages; the socket buffer is rarely full
                std::this_thread::sleep_for(std::chrono::microseconds(200));
                continue;
            }
            c.open = false; hostnet::close(c.fd); c.fd = -1; return;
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

// Lines for the clients are collected and sent as one message once the oldest is BATCH_MS old (wsFlush()). A
// browser handles about one queued message per frame when its frames are heavy (the droid simulations): with a
// message per line -- an AX and a BBR line per packet, two packets per cycle, about 100 per second -- they queue
// up in the page and the simulation lags further and further behind. A remote's left and right packets arrive
// within a few ms, so this makes it about one message per control cycle. Clients split messages into lines.
static const unsigned long BATCH_MS = 10;
static std::string pending;
static unsigned long pendingSinceMs = 0;

static void wsBroadcast(const std::string& text) {
    if(pending.empty()) pendingSinceMs = millis();
    else pending += '\n';
    pending += text;
    if(pending.size() > 16000) pendingSinceMs = millis() - BATCH_MS; // a frame holds at most 64 KB
}

// Each message starts with "T <ms>", the wall clock time it was sent (ms since 1970), so a page on this computer
// can show how long messages take to reach it.
static std::string timestampLine(WSClient& c) {
    using namespace std::chrono;
    long long ms = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    c.lastT = ms > c.lastT ? ms : c.lastT + 1;
    return "T " + std::to_string(c.lastT) + "\n";
}

// Merges lines into a held message: of the AX L / AX R / BBR lines (state), only the newest of each is kept;
// other lines (NODE, LOG) all stay, in order.
static void holdLines(std::vector<std::string>& held, const std::string& text) {
    size_t p = 0;
    while(p <= text.size()) {
        size_t q = text.find('\n', p);
        std::string line = text.substr(p, q == std::string::npos ? std::string::npos : q - p);
        std::string key = line.compare(0, 3, "AX ") == 0 ? line.substr(0, 4) : line.compare(0, 3, "BBR") == 0 ? "BBR" : "";
        if(!key.empty())
            for(size_t i = 0; i < held.size(); i++)
                if(held[i].compare(0, key.size(), key) == 0) { held.erase(held.begin() + i); break; }
        if(!line.empty()) held.push_back(line);
        if(q == std::string::npos) break;
        p = q + 1;
    }
}

static const size_t ACK_WINDOW = 2;

static void sendMessage(WSClient& c, const std::string& body) {
    std::string msg = timestampLine(c) + body;
    c.inflight.push_back(c.lastT);
    if(!c.acks && c.inflight.size() > 8) c.inflight.pop_front(); // not (yet) confirming: only the newest matter
    wsSendFrame(c, 1, msg);
}

static void sendHeld(WSClient& c) {
    std::string body;
    for(size_t i = 0; i < c.held.size(); i++) body += (i ? "\n" : "") + c.held[i];
    c.held.clear();
    sendMessage(c, body);
}

static void wsFlush() {
    if(pending.empty() || millis() - pendingSinceMs < BATCH_MS) return;
    for(auto& c: clients) {
        if(!c.open || c.fd < 0) continue;
        if(!c.acks) sendMessage(c, pending);
        else { holdLines(c.held, pending); if(c.inflight.size() < ACK_WINDOW) sendHeld(c); }
    }
    pending.clear();
}

// How long ACKs take (message sent -> its ACK back), reported every 5 s while a client confirms
static std::vector<long long> ackTimes;
static unsigned long ackReportMs = 0;
static void reportAcks() {
    if(millis() - ackReportMs < 5000) return;
    ackReportMs = millis();
    if(ackTimes.empty()) return;
    std::sort(ackTimes.begin(), ackTimes.end());
    char line[160];
    snprintf(line, sizeof(line), "DIAG simbridge acks=%d round trip median=%lldms 90%%=%lldms max=%lldms",
             (int)ackTimes.size(), ackTimes[ackTimes.size() / 2], ackTimes[ackTimes.size() * 9 / 10], ackTimes.back());
    Serial.printf("%s\n", line);
    wsBroadcast(line);
    ackTimes.clear();
}

static void handleLine(WSClient& c, const std::string& line); // TEL and ACK lines from clients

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
                if(!line.empty()) handleLine(c, line);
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
    while((fd = hostnet::accept(listenFd)) >= 0) {
        hostnet::setNonBlocking(fd);
        hostnet::setIntOption(fd, IPPROTO_TCP, TCP_NODELAY, 1); // control data: latency over throughput
        clients.push_back({fd});
    }
    for(auto& c: clients) {
        char buf[2048];
        int n = -1;
        bool alive = true;
        while(alive && (n = (int)recv(c.fd, buf, sizeof(buf), 0)) != 0) {
            if(n < 0) { if(!hostnet::wouldBlock()) alive = false; break; }
            c.in.append(buf, n);
        }
        if(n == 0) alive = false;
        if(alive) alive = wsParse(c);
        if(!alive && c.fd >= 0) { hostnet::close(c.fd); c.fd = -1; Serial.printf("Simulation disconnected\n"); }
    }
    std::vector<WSClient> keep;
    for(auto& c: clients) if(c.fd >= 0) keep.push_back(c);
    clients.swap(keep);
}

// ------------------------------------------------------------------------------------------------
// Receiver: inputs, mixes and line formats shared with examples/SimBridge (SimBridgeCore.h)
// ------------------------------------------------------------------------------------------------

static MProtocol* protocol = nullptr;

static void handleLine(WSClient& c, const std::string& line) {
    if(line == "ACK" || line.compare(0, 4, "ACK ") == 0) {
        c.acks = true;
        if(line.size() > 4) {
            long long t = atoll(line.c_str() + 4);
            using namespace std::chrono;
            ackTimes.push_back(duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count() - t);
            while(!c.inflight.empty() && c.inflight.front() <= t) c.inflight.pop_front();
        } else c.inflight.clear();
        if(!c.held.empty() && c.inflight.size() < ACK_WINDOW) sendHeld(c);
        return;
    }
    if(line.compare(0, 5, "DIAG ") == 0) { // diagnostics from a page: to the console and to all clients
        Serial.printf("%s\n", line.c_str());
        wsBroadcast(line);
        return;
    }
    Telemetry t;
    std::string copy = line; // parseTelemetry() splits the line in place
    if(simbridge::parseTelemetry(&copy[0], t)) protocol->sendTelemetry(t);
}

int main(int argc, char** argv) {
    if(wantsHelp(argc, argv)) {
        ::printf("monaco_simbridge -- a Monaco receiver with D-O's inputs that serves browser pages over a WebSocket:\n"
               "the remote viewer (viewer.html) and the droid simulations (button \"Network remote\")\n\n"
               "Usage: monaco_simbridge [options] [name] [ws-port]\n\n"
               "  name                  what remotes and transmitters see when they search (default: SimBridge)\n"
               "  ws-port               the WebSocket port (default: 7702, ws://localhost:7702)\n\n"
               "Examples:\n"
               "  monaco_simbridge                                      remotes on Wi-Fi (UDP)\n"
               "  monaco_simbridge --ble                                remotes or a handheld on Bluetooth LE\n"
               "  monaco_simbridge --sat /dev/cu.usbmodem2101           through a SatBridge board (ESP-NOW)\n"
               "  monaco_simbridge --sat /dev/ttyACM0 --sat-bridge xbee through a Monaco remote as an XBee bridge\n\n"
               "%s\n"
               "UDP uses the LAN unless --loopback or --if is given. Pairing and mixes are kept in\n"
               "monaco_simbridge_<name>_<transport>_state.bin in the working directory.\n", transportHelp());
        return 0;
    }
    setvbuf(stdout, nullptr, _IOLBF, 0); // line by line, also into a file: logs survive a crash
    TransportOptions transport;
    std::vector<std::string> args;
    if(!parseTransportOptions(argc, argv, transport, args)) return 1;
    std::string nameStr = args.size() > 0 ? args[0] : "SimBridge";
    const char* name = nameStr.c_str();
    uint16_t wsPort = args.size() > 1 ? atoi(args[1].c_str()) : 7702;

    // A SatBridge's log lines go to the console and to the viewer
    protocol = createTransport(transport, name, false, [](const std::string& line) {
        Serial.printf("[bridge] %s\n", line.c_str());
        wsBroadcast("LOG " + line);
    });
    if(protocol == nullptr) return 1;
    if(!wsListen(wsPort)) return 1;

    Receiver* rx = protocol->createReceiver();
    simbridge::setupInputs(rx);
    // Pairing and mixes (also those a remote sets) survive a restart; the protocol saves them when they change.
    useFileStorage(*protocol, std::string("monaco_simbridge_") + name + "_" + transportKey(transport) + "_state.bin");
    protocol->restore();

    rx->setDataReceivedCallback([](const NodeAddr&, uint8_t, const void* data, uint8_t len) {
        if(len != sizeof(MControlPacket)) return;
        char line[400];
        simbridge::formatAxes(*(const MControlPacket*)data, line, sizeof(line));
        wsBroadcast(line);
    });
    rx->setDataFinishedCallback([](const NodeAddr&, uint8_t) {
        char line[400];
        simbridge::formatInputs(line, sizeof(line));
        wsBroadcast(line);
    });
    // The library has set the inputs to neutral before calling this: pass them on, so the simulation stops too
    protocol->setCommTimeoutWatchdog(0.25, [](Protocol*, float) {
        wsBroadcast("BBR timeout");
        char line[400];
        simbridge::formatInputs(line, sizeof(line));
        wsBroadcast(line);
    });
    protocol->setUnpairingCallback([](Protocol* p, const NodeDescription& n) {
        Serial.printf("Unpaired from \"%s\"\n", std::string(n.name).c_str());
    });
    protocol->setPairingCallback([](Protocol* p, const NodeDescription& n) {
        Serial.printf("Paired with \"%s\" at %s\n", std::string(n.name).c_str(), n.addr.toString().c_str());
        wsBroadcast("NODE paired \"" + std::string(n.name) + "\" " + n.addr.toString());
    });

    Serial.printf("SimBridge ready (%s): pair your remote with \"%s\", connect the simulation to ws://localhost:%u\n",
                  transportDescription(transport, protocol).c_str(), name, wsPort);
    while(true) {
        protocol->step();
        wsFlush();
        wsStep();
        reportAcks();
        delay(2);
    }
}
