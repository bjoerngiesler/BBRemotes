#if !defined(BBRMBLEPROTOCOL_H)
#define BBRMBLEPROTOCOL_H

#include "BBRConfig.h"
#if BBR_HAS_BLE

#include "../BBRMProtocol.h"
#include <NimBLEDevice.h>
#include <deque>
#include <mutex>
#include <vector>

namespace bb {
namespace rmt {

/**
 * Monaco over Bluetooth LE (NimBLE). A pipe for Monaco packets: everything above it -- pairing, mixes,
 * parameters, telemetry, stored state -- is the same as over ESP-NOW or UDP.
 *
 * - Every node runs a GATT server with the Monaco service: one characteristic peers write packets to (write
 *   without response), one that notifies packets to them. A node that connects to another (as central) uses
 *   the other's server; the other answers through notifications. So one connection carries both directions,
 *   whichever side opened it.
 * - Every node advertises (connectable). While it accepts pairing requests, the advertisement carries its
 *   PAIRING_DISCOVERY_REPLY packet (manufacturer data, company ID 0xFFFF + "BB"), so discoverNodes() is a
 *   scan and nobody has to listen for broadcasts.
 * - The node that started a pairing connects; after a restart or a lost link it reconnects by itself, every
 *   RECONNECT_INTERVAL_MS. (Stored in the paired node's protoSpecific: bit 0 "we connect", bit 1 "random
 *   address".) The other node only waits.
 * - Broadcasts go to every connected node. COMEALIVE, which other transports broadcast at boot, is sent to
 *   each node once its link is up for the first time after boot.
 * - Node address = the BLE address, most significant byte first (like ESP-NOW MAC addresses).
 * - No channels (BLE hops by itself), no BLE security: Monaco pairs by itself.
 */
class MBLEProtocol: public MProtocol, public NimBLEServerCallbacks, public NimBLECharacteristicCallbacks,
                    public NimBLEClientCallbacks, public NimBLEScanCallbacks {
public:
    static const unsigned long RECONNECT_INTERVAL_MS = 2000;
    //! A connection that has neither a paired nor a discovered node behind it is closed after this long.
    static const unsigned long IDLE_LINK_TIMEOUT_MS = 15000;

    MBLEProtocol();
    virtual ~MBLEProtocol() override;

    virtual ProtocolType protocolType() override { return MONACO_BLE; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    virtual bool discoverNodes(float timeout = 5) override;
    virtual bool pairWith(const NodeDescription& descr) override;
    virtual bool acceptsPairingRequests() override;

    virtual bool step() override;
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) override;
    virtual bool transmitRawBroadcast(const MPacket& packet) override;
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                               NodeAddr& addr, MPacket& packet, bool handleOthers, float timeout) override;

    //! Transmit power in dBm (ESP32: -12..+9, S3/C3: -24..+20). Lower it next to other 2.4 GHz radios (XBee).
    bool setTxPower(int dbm);
    //! Number of nodes we currently have a working link to.
    unsigned int numLinks();
    //! True if there is a working link to the node.
    bool isLinked(const NodeAddr& addr);

    // NimBLE callbacks (NimBLE's task: they only queue events)
    void onConnect(NimBLEServer* server, NimBLEConnInfo& info) override;
    void onDisconnect(NimBLEServer* server, NimBLEConnInfo& info, int reason) override;
    void onWrite(NimBLECharacteristic* chr, NimBLEConnInfo& info) override;
    void onSubscribe(NimBLECharacteristic* chr, NimBLEConnInfo& info, uint16_t subValue) override;
    void onConnect(NimBLEClient* client) override;
    void onConnectFail(NimBLEClient* client, int reason) override;
    void onDisconnect(NimBLEClient* client, int reason) override;
    void onResult(const NimBLEAdvertisedDevice* dev) override;

protected:
    static const uint16_t FLAG_WE_CONNECT = 1, FLAG_RANDOM_ADDR = 2;

    // A connection to a node, as central (client) or peripheral (server side), or both.
    struct Link {
        NodeAddr addr;
        uint8_t addrType = BLE_ADDR_PUBLIC;
        NimBLEClient* client = nullptr;              // we are central
        NimBLERemoteCharacteristic* remoteRx = nullptr;
        bool clientReady = false, connecting = false;
        unsigned long lastAttemptMS = 0;
        uint16_t serverHandle = BLE_HS_CONN_HANDLE_NONE; // they are central
        bool serverSubscribed = false;
        unsigned long upSinceMS = 0;
        bool comealiveSent = false;
        bool ready() const { return clientReady || serverSubscribed; }
    };
    std::vector<Link> links_;
    Link* findLink(const NodeAddr& addr);
    Link& link(const NodeAddr& addr);
    Link* linkByServerHandle(uint16_t handle);
    Link* linkByClient(NimBLEClient* client);

    // Events from NimBLE's task, handled in step() / waitForPacket()
    enum EventType : uint8_t { EV_PACKET, EV_SERVER_CONNECTED, EV_SERVER_DISCONNECTED, EV_SERVER_SUBSCRIBED,
                               EV_CLIENT_CONNECTED, EV_CLIENT_FAILED, EV_CLIENT_DISCONNECTED, EV_ADVERTISEMENT };
    struct Event {
        EventType type;
        NodeAddr addr;
        uint8_t addrType;
        uint16_t handle;
        NimBLEClient* client;
        MPacket packet;
    };
    static const size_t MAX_QUEUE_LENGTH = 48;
    std::deque<Event> events_;
    std::mutex eventsMutex_;
    unsigned int droppedPackets_ = 0;
    void queue(const Event& e);
    //! Handles a connection event; returns false for packets (the caller decides about those).
    bool handleEvent(const Event& e);

    bool startClient(Link& l, bool blocking);
    bool setupClient(Link& l);
    void maintainLinks();
    void updateAdvertising(bool force = false);
    void linkUp(Link& l);

    static NodeAddr toNodeAddr(const NimBLEAddress& a);
    NimBLEAddress toBLEAddress(const NodeAddr& addr, uint8_t type);
    uint8_t knownAddrType(const NodeAddr& addr);

    bool initialized_ = false;
    NimBLEServer* server_ = nullptr;
    NimBLECharacteristic* rxChar_ = nullptr;   // peers write to it
    NimBLECharacteristic* txChar_ = nullptr;   // we notify through it
    int advertisingMode_ = -1;                 // what the advertisement carries now: 0 nothing, 1 discovery reply
    std::vector<uint8_t> advertised_;          // manufacturer data being advertised
    std::vector<std::pair<NodeAddr, uint8_t>> seenAddrTypes_;
};

}; // rmt
}; // bb

#endif // BBR_HAS_BLE
#endif // BBRMBLEPROTOCOL_H
