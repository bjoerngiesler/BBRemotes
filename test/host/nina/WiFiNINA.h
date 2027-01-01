// A stand-in for Arduino's WiFiNINA on the PC, for testing MUDPProtocol's WiFiNINA path (BBR_UDP_WIFININA) without
// a board: only what the protocol uses, on top of the host's sockets. It behaves like the NINA module as far as the
// protocol can tell: one WiFiUDP object per socket, parsePacket() / read() / remoteIP(), beginPacket() / write() /
// endPacket(). The "board" is on the loopback interface (127.0.0.1).
//
// The real module's socket bound to the group port gets unicast and multicast alike. On a PC, other nodes have the
// group port open too (SO_REUSEPORT), so a unicast to 127.0.0.1:<group port> could reach any of them. The stand-in
// therefore opens two sockets: one bound to 127.0.0.1:<port>, which the system prefers for unicast because its
// address is the more specific match, and one bound to the group address for the multicasts.
#pragma once

#include <Arduino.h>
#include <HostNet.h>
#include <stdint.h>
#include <string.h>

enum {
    WL_NO_MODULE = 255, WL_IDLE_STATUS = 0, WL_NO_SSID_AVAIL = 1, WL_SCAN_COMPLETED = 2, WL_CONNECTED = 3,
    WL_CONNECT_FAILED = 4, WL_CONNECTION_LOST = 5, WL_DISCONNECTED = 6, WL_AP_LISTENING = 7, WL_AP_CONNECTED = 8,
    WL_AP_FAILED = 9
};

class IPAddress {
public:
    IPAddress() { memset(b_, 0, 4); }
    IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) { b_[0] = a; b_[1] = b; b_[2] = c; b_[3] = d; }
    uint8_t operator[](int i) const { return b_[i]; }
    uint8_t& operator[](int i) { return b_[i]; }
    uint32_t netOrder() const { uint32_t r; memcpy(&r, b_, 4); return r; }
    static IPAddress fromNetOrder(uint32_t v) { IPAddress a; memcpy(a.b_, &v, 4); return a; }
private:
    uint8_t b_[4];
};

class WiFiClass {
public:
    uint8_t status() { return status_; }
    IPAddress localIP() { return IPAddress(127, 0, 0, 1); }
    void noLowPowerMode() { lowPower_ = false; }
    void lowPowerMode() { lowPower_ = true; }
    bool lowPower() const { return lowPower_; }
    uint8_t status_ = WL_AP_LISTENING; // tests may change it
private:
    bool lowPower_ = true;
};

inline WiFiClass WiFi;

class WiFiUDP {
public:
    ~WiFiUDP() { stop(); }

    uint8_t beginMulticast(IPAddress group, uint16_t port) {
        stop();
        uni_ = open(IPAddress(127, 0, 0, 1), port);
        grp_ = open(group, port);
        if(uni_ < 0 || grp_ < 0) { stop(); return 0; }
        ip_mreq mreq = {};
        mreq.imr_multiaddr.s_addr = group.netOrder();
        mreq.imr_interface.s_addr = htonl(INADDR_LOOPBACK);
        if(hostnet::setOption(grp_, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) != 0) { stop(); return 0; }
        in_addr ifAddr = {};
        ifAddr.s_addr = htonl(INADDR_LOOPBACK);
        uint8_t ttl = 1, loop = 1;
        hostnet::setOption(uni_, IPPROTO_IP, IP_MULTICAST_IF, &ifAddr, sizeof(ifAddr));
        hostnet::setOption(uni_, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
        hostnet::setOption(uni_, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
        return 1;
    }

    void stop() {
        hostnet::close(uni_);
        hostnet::close(grp_);
        uni_ = grp_ = -1;
        len_ = pos_ = 0;
    }

    // Like WiFiNINA: the size of the next datagram, 0 if there is none; what is left of the previous one is dropped.
    int parsePacket() {
        len_ = pos_ = 0;
        if(receive(uni_) || receive(grp_)) return len_;
        return 0;
    }
    int read(uint8_t* buf, size_t len) {
        size_t n = len_ - pos_ < len ? len_ - pos_ : len;
        memcpy(buf, buf_ + pos_, n);
        pos_ += n;
        return (int)n;
    }
    IPAddress remoteIP() { return IPAddress::fromNetOrder(remote_.sin_addr.s_addr); }
    uint16_t remotePort() { return ntohs(remote_.sin_port); }

    int beginPacket(IPAddress ip, uint16_t port) {
        if(uni_ < 0) return 0;
        dst_ = {};
        dst_.sin_family = AF_INET;
        dst_.sin_addr.s_addr = ip.netOrder();
        dst_.sin_port = htons(port);
        outLen_ = 0;
        return 1;
    }
    size_t write(const uint8_t* buf, size_t size) {
        if(outLen_ + size > sizeof(out_)) size = sizeof(out_) - outLen_;
        memcpy(out_ + outLen_, buf, size);
        outLen_ += size;
        return size;
    }
    int endPacket() {
        return ::sendto(uni_, (const char*)out_, outLen_, 0, (sockaddr*)&dst_, sizeof(dst_)) == (int)outLen_ ? 1 : 0;
    }

private:
    static int open(IPAddress addr, uint16_t port) {
        int s = hostnet::socket(AF_INET, SOCK_DGRAM, 0);
        if(s < 0) return -1;
        hostnet::setIntOption(s, SOL_SOCKET, SO_REUSEADDR, 1);
#if defined(SO_REUSEPORT)
        hostnet::setIntOption(s, SOL_SOCKET, SO_REUSEPORT, 1);
#endif
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = addr.netOrder();
        a.sin_port = htons(port);
        if(::bind(s, (sockaddr*)&a, sizeof(a)) != 0) { hostnet::close(s); return -1; }
        hostnet::setNonBlocking(s);
        return s;
    }
    bool receive(int s) {
        if(s < 0) return false;
        socklen_t al = sizeof(remote_);
        int n = (int)::recvfrom(s, (char*)buf_, sizeof(buf_), 0, (sockaddr*)&remote_, &al);
        if(n <= 0) return false;
        len_ = (size_t)n;
        return true;
    }

    int uni_ = -1, grp_ = -1;
    uint8_t buf_[1500], out_[1500];
    size_t len_ = 0, pos_ = 0, outLen_ = 0;
    sockaddr_in remote_ = {}, dst_ = {};
};
