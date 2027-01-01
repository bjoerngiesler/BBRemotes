#if !defined(BBRMUDPPROTOCOL_H)
#define BBRMUDPPROTOCOL_H

#include "BBRConfig.h"
#if BBR_HAS_UDP

#include "../BBRMProtocol.h"
#include <deque>

#if BBR_UDP_WIFININA
class WiFiUDP;
#endif

namespace bb {
namespace rmt {

/**
 * Monaco-over-UDP Protocol.
 *
 * Every node has its own unicast socket (address = IPv4 address + port, see NodeAddr::fromIPAddress()).
 * Broadcast packets (discovery, come-alive) go to an IPv4 multicast group instead of a broadcast address,
 * with multicast loopback enabled, so that any number of nodes can run as processes on the same computer
 * as well as on different machines in the same network. All nodes that should see each other must use
 * the same group and group port.
 *
 * On the ESP32 the WiFi network connection must be up before init() (WiFi.begin() and wait for
 * WL_CONNECTED). On a PC, see host/ for building the library without Arduino.
 *
 * On boards with a NINA Wi-Fi module (MKR WiFi 1010, Nano 33 IoT; BBR_UDP_WIFININA) the network must be up as
 * well: joined (WiFi.begin()) or an access point of its own (WiFi.beginAP()). The protocol then uses one socket
 * of the module, bound to the group port and joined to the group, for everything: the node's address is its IP
 * and the group port, and setLocalPort() and setInterface() have no effect. One socket because WiFiNINA keeps
 * a 1500 byte receive buffer per socket, which counts on a 32 KB SAMD21. init() also switches the module's
 * power saving off (WiFi.noLowPowerMode()), which would otherwise delay packets.
 */
class MUDPProtocol: public MProtocol {
public:
    virtual std::string channelInfo() override { return "Not available for UDP"; }
    static const uint16_t DEFAULT_GROUP_PORT = 7701;
    //! Default unicast port. A node must keep its address across restarts, because paired peers store it.
    //! If it is taken (another node on the same computer), the next free one up to +9 is used.
    static const uint16_t DEFAULT_LOCAL_PORT = 7710;
    static const char* const DEFAULT_GROUP; // "239.255.66.82"

    MUDPProtocol();
    virtual ~MUDPProtocol() override;

    virtual ProtocolType protocolType() override { return MONACO_UDP; }

    //! Call before init(). Group and group port must be the same on all nodes; default DEFAULT_GROUP:DEFAULT_GROUP_PORT.
    void setMulticastGroup(const char* group, uint16_t groupPort);
    //! Call before init(). Unicast port of this node. Default DEFAULT_LOCAL_PORT (or the next free one); an
    //! explicit port must be free. 0 lets the OS pick one, which changes on every start -- peers that paired
    //! before can't reach the node then.
    void setLocalPort(uint16_t port) { localPortSetting_ = port; }
    //! Call before init(). IPv4 address of the interface to use, e.g. "127.0.0.1" to keep everything on
    //! this computer (works without network and without macOS "Local Network" permission). Default
    //! nullptr: the interface the route to the multicast group goes through, i.e. the LAN.
    void setInterface(const char* ip) { interfaceSetting_ = ip ? inet_addr_(ip) : 0; }

    //! Called at the start of every init(), before any socket is opened: the place to bring up the network
    //! (e.g. connect to WiFi or start an access point) and to call setInterface(). Returning false makes
    //! init() fail. Static, because protocols are also created and initialized by the ProtocolFactory.
    static void setNetworkSetupCallback(std::function<bool(MUDPProtocol&)> cb) { networkSetupCB_ = cb; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    //! This node's own address (valid after init()).
    const NodeAddr& localAddress() const { return localAddr_; }

    virtual bool acceptsPairingRequests() override;

    virtual bool step() override;

    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) override;
    virtual bool transmitRawBroadcast(const MPacket& packet) override;

    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                               NodeAddr& addr, MPacket& packet,
                               bool handleOthers, float timeout) override;

    virtual void describe(ProtocolDescription& desc) override;

    /**
     * Simulated radio channels, for testing channel handling without radios (e.g. on a PC): with n > 0, the
     * protocol pretends to have channels 1..n. Every datagram carries the sender's channel in one extra byte,
     * and packets from other channels are ignored. All nodes of a test must use the same setting.
     */
    void setSimulatedChannels(uint8_t n) { simChannels_ = n; simChannel_ = 1; }
    virtual bool supportsChannelChange() override { return simChannels_ > 0; }
    virtual uint8_t currentChannel() override { return simChannels_ > 0 ? simChannel_ : 0; }
    virtual std::vector<uint8_t> availableChannels() override;
    virtual bool setChannel(uint8_t channel) override;

protected:
    struct AddrAndPacket {
        NodeAddr addr;
        MPacket packet;
    };

    void closeSockets();
    //! Reads one valid packet from either socket. Returns false if none is waiting.
    bool receiveOne(AddrAndPacket& ap);
    //! Checks a datagram of n bytes from ip:port. Returns false if it is to be ignored (our own, another
    //! simulated channel, wrong size or CRC); counts bad packets.
    bool acceptDatagram(const uint8_t* buf, int n, uint32_t ipNetOrder, uint16_t port, AddrAndPacket& ap);
#if BBR_UDP_WIFININA
    WiFiUDP* udp_ = nullptr;
#else
    bool receiveFrom(int sock, AddrAndPacket& ap);
#endif
    bool sendTo(uint32_t ipNetOrder, uint16_t port, const MPacket& packet);
    //! Failed sends repeat with every packet: the first is explained in full, then one summary every
    //! SEND_ERROR_REPORT_MS while the same error goes on, and a note once sends have gone through for that long.
    void reportSendFailure(uint32_t ipNetOrder, uint16_t port, int code, const char* text);
    void reportSendSuccess();
    void resetSendErrors() { sendErrorCode_ = 0; sendFailures_ = sendFailuresTotal_ = 0; }

    int unicastSock_ = -1, groupSock_ = -1;
    uint32_t groupIP_;              // network byte order
    uint16_t groupPort_ = DEFAULT_GROUP_PORT;
    uint16_t localPortSetting_ = DEFAULT_LOCAL_PORT;
    uint32_t interfaceSetting_ = 0; // network byte order, 0 = automatic
    static uint32_t inet_addr_(const char* ip);
    static std::function<bool(MUDPProtocol&)> networkSetupCB_;
    uint32_t localIP_ = 0;          // network byte order
    NodeAddr localAddr_ = {};
    bool initialized_ = false;

    // Packets that arrived during waitForPacket(handleOthers=false) and didn't match; handled by the next step().
    static const size_t MAX_QUEUE_LENGTH = 32;
    std::deque<AddrAndPacket> pending_;
    unsigned int badPackets_ = 0;

    static const unsigned long SEND_ERROR_REPORT_MS = 5000;
    int sendErrorCode_ = 0;           // error of the failures being counted; 0 = sending works
    unsigned int sendFailures_ = 0;   // failures since the last message
    unsigned int sendFailuresTotal_ = 0;
    unsigned long sendErrorReportMs_ = 0, lastSendFailureMs_ = 0;
    uint8_t simChannels_ = 0, simChannel_ = 1;
};

}; // rmt
}; // bb

#endif // BBR_HAS_UDP
#endif // BBRMUDPPROTOCOL_H
