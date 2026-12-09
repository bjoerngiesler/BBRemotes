#include <Arduino.h>

#include "BBRConfig.h"
#if BBR_HAS_UDP

#include "BBRMUDPProtocol.h"
#include "../../BBRTypes.h"

#include <errno.h>
#include <string.h>
#if defined(ESP32)
#include <lwip/sockets.h>
#include <lwip/inet.h>
// The few socket calls that differ between lwIP, POSIX and Winsock (the PC builds: host/include/HostNet.h)
namespace hostnet {
inline bool init() { return true; }
inline int socket(int d, int t, int p) { return ::socket(d, t, p); }
inline void close(int s) { if(s >= 0) ::close(s); }
inline void setNonBlocking(int s) { int f = fcntl(s, F_GETFL, 0); fcntl(s, F_SETFL, f | O_NONBLOCK); }
inline int setIntOption(int s, int l, int n, int v) { return ::setsockopt(s, l, n, &v, sizeof(v)); }
inline int setOption(int s, int l, int n, const void* v, int size) { return ::setsockopt(s, l, n, v, size); }
inline bool transientReceiveError() { return false; }
inline const char* lastError() { return strerror(errno); }
inline int lastErrorCode() { return errno; }
// lwIP has no separate "unreachable" errno for sendto: a packet it can't deliver (no route, or nobody answers ARP
// for the address) sits in a small queue, and once that is full every send fails with ENOMEM ("Not enough space").
inline const char* sendErrorHint(int code) {
    if(code == ENOMEM || code == ENOBUFS)
        return "lwIP's queue for undeliverable packets is full: the destination is not reachable, usually because it is "
               "not in the Wi-Fi network this node is on (or that node is off)";
    if(code == EHOSTUNREACH || code == ENETUNREACH)
        return "there is no route to that address: it is not in the Wi-Fi network this node is on";
    if(code == EAGAIN || code == EWOULDBLOCK)
        return "packets are piling up faster than Wi-Fi sends them";
    return nullptr;
}
}
#else
#include <HostNet.h>
#endif

using namespace bb;
using namespace bb::rmt;

const char* const MUDPProtocol::DEFAULT_GROUP = "239.255.66.82";
std::function<bool(MUDPProtocol&)> MUDPProtocol::networkSetupCB_ = nullptr;

static NodeAddr toNodeAddr(uint32_t ipNetOrder, uint16_t port) {
    NodeAddr a;
    a.fromIPAddress((const uint8_t*)&ipNetOrder, port);
    return a;
}

uint32_t MUDPProtocol::inet_addr_(const char* ip) {
    return inet_addr(ip);
}

MUDPProtocol::MUDPProtocol() {
    groupIP_ = inet_addr(DEFAULT_GROUP);
}

MUDPProtocol::~MUDPProtocol() {
    closeSockets();
}

void MUDPProtocol::setMulticastGroup(const char* group, uint16_t groupPort) {
    groupIP_ = inet_addr(group);
    groupPort_ = groupPort;
}

void MUDPProtocol::closeSockets() {
    hostnet::close(unicastSock_);
    hostnet::close(groupSock_);
    unicastSock_ = groupSock_ = -1;
    initialized_ = false;
    resetSendErrors();
}

void MUDPProtocol::deinit() {
    closeSockets();
    Protocol::deinit();
}

bool MUDPProtocol::init(const std::string& nodeName) {
    if(!wireFormatOK()) return false; // see BBRMPacket.h
    nodeName_ = nodeName;
    if(initialized_) return true;

    if(networkSetupCB_ != nullptr && networkSetupCB_(*this) == false) {
        bb::rmt::printf("UDP: network setup failed\n");
        return false;
    }

    // Find the IP of the interface that multicast goes out on: "connect" a scratch socket to the group
    // (sends nothing) and read back the local address. Falls back to loopback if there is no route.
    localIP_ = htonl(INADDR_LOOPBACK);
    int probe = (interfaceSetting_ != 0) ? -1 : hostnet::socket(AF_INET, SOCK_DGRAM, 0);
    if(interfaceSetting_ != 0) localIP_ = interfaceSetting_;
    if(probe >= 0) {
        sockaddr_in dst = {};
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = groupIP_;
        dst.sin_port = htons(groupPort_);
        if(::connect(probe, (sockaddr*)&dst, sizeof(dst)) == 0) {
            sockaddr_in me = {};
            socklen_t len = sizeof(me);
            if(::getsockname(probe, (sockaddr*)&me, &len) == 0 && me.sin_addr.s_addr != 0) localIP_ = me.sin_addr.s_addr;
        }
        hostnet::close(probe);
    }
    bool loopbackOnly = (localIP_ == htonl(INADDR_LOOPBACK)) && interfaceSetting_ == 0;

    // Unicast socket: our address. Also used to send everything, so receivers see this port as the source.
    unicastSock_ = hostnet::socket(AF_INET, SOCK_DGRAM, 0);
    if(unicastSock_ < 0) {
        bb::rmt::printf("UDP: could not create socket\n");
        return false;
    }
    sockaddr_in local = {};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    // Stable address: the default port, or the next free one if another node on this computer has it.
    int tries = (localPortSetting_ == DEFAULT_LOCAL_PORT) ? 10 : 1;
    bool bound = false;
    for(int i=0; i<tries && !bound; i++) {
        local.sin_port = htons(localPortSetting_ == 0 ? 0 : localPortSetting_ + i);
        bound = (::bind(unicastSock_, (sockaddr*)&local, sizeof(local)) == 0);
    }
    if(!bound) {
        bb::rmt::printf("UDP: could not bind to port %u%s\n", (unsigned int)localPortSetting_, tries > 1 ? " or the next 9" : "");
        closeSockets();
        return false;
    }
    socklen_t len = sizeof(local);
    ::getsockname(unicastSock_, (sockaddr*)&local, &len);
    uint16_t localPort = ntohs(local.sin_port);

    // TTL 1: stay in the local network; loop: deliver to other processes on this host too. lwIP and the BSDs take
    // a byte for these, Linux and Windows an int (Linux accepts a byte too).
#if defined(_WIN32)
    hostnet::setIntOption(unicastSock_, IPPROTO_IP, IP_MULTICAST_TTL, 1);
    hostnet::setIntOption(unicastSock_, IPPROTO_IP, IP_MULTICAST_LOOP, 1);
#else
    uint8_t ttl = 1, loop = 1;
    hostnet::setOption(unicastSock_, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
    hostnet::setOption(unicastSock_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
#endif
    in_addr ifAddr = {};
    ifAddr.s_addr = localIP_;
    hostnet::setOption(unicastSock_, IPPROTO_IP, IP_MULTICAST_IF, &ifAddr, sizeof(ifAddr));
    hostnet::setNonBlocking(unicastSock_);

    // Group socket: receives broadcast packets. Shared by all nodes on this host, hence SO_REUSEADDR/PORT.
    groupSock_ = hostnet::socket(AF_INET, SOCK_DGRAM, 0);
    if(groupSock_ < 0) {
        bb::rmt::printf("UDP: could not create group socket\n");
        closeSockets();
        return false;
    }
    hostnet::setIntOption(groupSock_, SOL_SOCKET, SO_REUSEADDR, 1);
#if defined(SO_REUSEPORT)
    hostnet::setIntOption(groupSock_, SOL_SOCKET, SO_REUSEPORT, 1);
#endif
    sockaddr_in groupBind = {};
    groupBind.sin_family = AF_INET;
    groupBind.sin_addr.s_addr = htonl(INADDR_ANY);
    groupBind.sin_port = htons(groupPort_);
    if(::bind(groupSock_, (sockaddr*)&groupBind, sizeof(groupBind)) != 0) {
        bb::rmt::printf("UDP: could not bind group port %u\n", (unsigned int)groupPort_);
        closeSockets();
        return false;
    }
    ip_mreq mreq = {};
    mreq.imr_multiaddr.s_addr = groupIP_;
    mreq.imr_interface.s_addr = localIP_;
    if(hostnet::setOption(groupSock_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) {
        bb::rmt::printf("UDP: could not join multicast group\n");
        closeSockets();
        return false;
    }
    hostnet::setNonBlocking(groupSock_);

    localAddr_ = toNodeAddr(localIP_, localPort);
    seqnum_ = 0;
    initialized_ = true;
    bb::rmt::printf("UDP: node \"%s\" at %s%s, group %s:%u\n", nodeName.c_str(), localAddr_.toString().c_str(),
                    loopbackOnly ? " (no network route, loopback only)" : "",
                    inet_ntoa(*(in_addr*)&groupIP_), (unsigned int)groupPort_);
    return true;
}

bool MUDPProtocol::receiveFrom(int sock, AddrAndPacket& ap) {
    while(true) {
        uint8_t buf[sizeof(MPacket) + 1];
        sockaddr_in src = {};
        socklen_t len = sizeof(src);
        int n = (int)::recvfrom(sock, (char*)buf, sizeof(buf), 0, (sockaddr*)&src, &len);
        if(n < 0) {
            if(hostnet::transientReceiveError()) continue;
            return false; // EWOULDBLOCK: nothing waiting
        }
        MPacket packet;
        memcpy(&packet, buf, sizeof(packet));
        size_t expected = sizeof(MPacket) + (simChannels_ > 0 ? 1 : 0);
        if(simChannels_ > 0 && n == (int)expected && buf[sizeof(MPacket)] != simChannel_) continue; // another channel

        uint16_t srcPort = ntohs(src.sin_port);
        // Our own multicast packets come back through the loop -- ignore them.
        if(srcPort == localAddr_.port() &&
           (src.sin_addr.s_addr == localIP_ || src.sin_addr.s_addr == htonl(INADDR_LOOPBACK))) continue;

        if(n != (int)expected || packet.calculateCRC() != packet.crc) {
            badPackets_++;
            continue;
        }
        ap.addr = toNodeAddr(src.sin_addr.s_addr, srcPort);
        ap.packet = packet;
        return true;
    }
}

bool MUDPProtocol::receiveOne(AddrAndPacket& ap) {
    if(!initialized_) return false;
    if(receiveFrom(unicastSock_, ap)) return true;
    return receiveFrom(groupSock_, ap);
}

bool MUDPProtocol::step() {
    if(failsafeMissing()) return false;
    if(badPackets_ != 0) {
        bb::rmt::printf("UDP: ignored %u packets with wrong size or CRC\n", badPackets_);
        badPackets_ = 0;
    }

    while(pending_.size()) {
        AddrAndPacket ap = pending_.front();
        pending_.pop_front();
        incomingPacket(ap.addr, ap.packet);
    }

    // Bounded, so a flood can't starve the rest of the runloop.
    AddrAndPacket ap;
    for(int i=0; i<64 && receiveOne(ap); i++) incomingPacket(ap.addr, ap.packet);

    return MProtocol::step();
}

bool MUDPProtocol::sendTo(uint32_t ipNetOrder, uint16_t port, const MPacket& packet) {
    if(!initialized_) return false;

    sockaddr_in dst = {};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = ipNetOrder;
    dst.sin_port = htons(port);
    uint8_t buf[sizeof(MPacket) + 1];
    memcpy(buf, &packet, sizeof(packet));
    buf[sizeof(MPacket)] = simChannel_;
    size_t size = sizeof(MPacket) + (simChannels_ > 0 ? 1 : 0);
    int n = (int)::sendto(unicastSock_, (const char*)buf, size, 0, (sockaddr*)&dst, sizeof(dst));
    if(n != (int)size) {
        int code = (n < 0) ? hostnet::lastErrorCode() : -1; // -1: sent only part of it
        if(code == 0) code = -2;                            // 0 means "no error" in reportSendFailure()
        reportSendFailure(ipNetOrder, port, code, n < 0 ? hostnet::lastError() : "datagram truncated");
        return false;
    }
    reportSendSuccess();
    return true;
}

static std::string ipString(uint32_t ipNetOrder, uint16_t port) {
    const uint8_t* b = (const uint8_t*)&ipNetOrder;
    char s[24];
    snprintf(s, sizeof(s), "%u.%u.%u.%u:%u", b[0], b[1], b[2], b[3], (unsigned int)port);
    return s;
}

void MUDPProtocol::reportSendFailure(uint32_t ipNetOrder, uint16_t port, int code, const char* text) {
    unsigned long now = millis();
    sendFailuresTotal_++;
    lastSendFailureMs_ = now;
    if(code == sendErrorCode_) { // the same error goes on: count it, sum up now and then
        sendFailures_++;
        if(now - sendErrorReportMs_ < SEND_ERROR_REPORT_MS) return;
        bb::rmt::printf("UDP: still failing (%s): %u sends in the last %lus, last to %s\n", text, sendFailures_,
                        (now - sendErrorReportMs_ + 500) / 1000, ipString(ipNetOrder, port).c_str());
    } else {
        bb::rmt::printf("UDP: sending to %s failed (%s)\n", ipString(ipNetOrder, port).c_str(), text);
        const char* hint = hostnet::sendErrorHint(code);
        if(hint != nullptr) bb::rmt::printf("UDP:   That means %s. This node is at %s.\n", hint, localAddr_.toString().c_str());
        bb::rmt::printf("UDP:   Further failures like this are summed up every %lus.\n", SEND_ERROR_REPORT_MS / 1000);
        sendErrorCode_ = code;
    }
    sendFailures_ = 0;
    sendErrorReportMs_ = now;
}

void MUDPProtocol::reportSendSuccess() {
    // lwIP takes a packet now and then while the destination is still unreachable (when an ARP request times out
    // and frees queue space), so one successful send proves little: only a while without failures counts.
    if(sendErrorCode_ == 0 || millis() - lastSendFailureMs_ < SEND_ERROR_REPORT_MS) return;
    bb::rmt::printf("UDP: sending works again, after %u failed sends\n", sendFailuresTotal_);
    resetSendErrors();
}

bool MUDPProtocol::transmitRaw(const NodeAddr& addr, const MPacket& packet) {
    if(!addr.isIPAddress()) {
        bb::rmt::printf("UDP: %s is not an IP address\n", addr.toString().c_str());
        return false;
    }
    uint32_t ip;
    memcpy(&ip, addr.byte, 4);
    return sendTo(ip, addr.port(), packet);
}

bool MUDPProtocol::transmitRawBroadcast(const MPacket& packet) {
    return sendTo(groupIP_, groupPort_, packet);
}

std::vector<uint8_t> MUDPProtocol::availableChannels() {
    std::vector<uint8_t> c;
    for(uint8_t i=1; i<=simChannels_; i++) c.push_back(i);
    return c;
}

bool MUDPProtocol::setChannel(uint8_t channel) {
    if(simChannels_ == 0 || channel < 1 || channel > simChannels_) return false;
    simChannel_ = channel;
    return true;
}

bool MUDPProtocol::acceptsPairingRequests() {
    // Same policy as ESP-NOW: accept while no configurator is set up here, or once one is paired.
    bool isConfigurator = (configurator_ == nullptr);
    for(auto& n: pairedNodes_) {
        if(n.isConfigurator) isConfigurator = true;
    }
    return isConfigurator;
}

bool MUDPProtocol::waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                                 NodeAddr& addr, MPacket& packet,
                                 bool handleOthers, float timeout) {
    unsigned long start = millis();
    while(true) {
        AddrAndPacket ap;
        while(receiveOne(ap)) {
            if(fn(ap.packet, ap.addr) == true) {
                addr = ap.addr;
                packet = ap.packet;
                return true;
            } else if(handleOthers) {
                incomingPacket(ap.addr, ap.packet);
            } else {
                if(pending_.size() >= MAX_QUEUE_LENGTH) pending_.pop_front();
                pending_.push_back(ap);
            }
        }
        if(millis() - start >= (unsigned long)(timeout * 1000)) break;
        delay(1);
    }
    return false;
}

void MUDPProtocol::describe(ProtocolDescription& desc) {
    MProtocol::describe(desc);
    char group[32];
    snprintf(group, sizeof(group), "%s:%u", inet_ntoa(*(in_addr*)&groupIP_), (unsigned int)groupPort_);
    desc.details.push_back({"UDP", initialized_ ? "initialized" : "not initialized"});
    desc.details.push_back({"Local address", localAddr_.toString()});
    desc.details.push_back({"Multicast group", group});
}

#endif // BBR_HAS_UDP
