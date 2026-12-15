#if !defined(BBRMBLEPROTOCOL_H)
#define BBRMBLEPROTOCOL_H

#include "BBRConfig.h"
#if BBR_HAS_MONACO_BLE

#include "../BBRMProtocol.h"
#include "BBRMBLEBackend.h"
#include <deque>
#include <map>
#include <mutex>
#include <vector>

namespace bb {
namespace rmt {

/**
 * Monaco over Bluetooth LE. A pipe for Monaco packets: everything above it -- pairing, mixes, parameters,
 * telemetry, stored state -- is the same as over ESP-NOW or UDP. The platform's BLE stack is behind an
 * MBLEBackend (NimBLE on the ESP32, CoreBluetooth on macOS, BlueZ on Linux).
 *
 * - Node address = the node's Monaco ID, 6 bytes: on an ESP32 its public BLE address (so it matches the
 *   address ESP-NOW would use), on a PC a random ID the application keeps (setNodeId()). BLE addresses
 *   themselves are only used to connect: computers change theirs, and macOS doesn't even show them. Nodes
 *   exchange IDs when a link comes up (see MBLEBackend).
 * - Every node advertises one service UUID with its ID, its roles, whether it accepts pairing requests,
 *   and its builder ID (idUUID()), plus its name. discoverNodes() is a scan.
 * - One connection carries both directions, whichever side opened it. The node that started a pairing
 *   connects; after a restart or a lost link it reconnects by itself: it scans (lightly) until the other
 *   node advertises, then connects to where it saw it (computers change their BLE address). (Stored in the
 *   paired node's protoSpecific bit 0.)
 * - Broadcasts go to every linked node. COMEALIVE, which other transports broadcast at boot, goes to each
 *   paired node once its link is up for the first time after boot.
 * - No channels (BLE hops by itself), no BLE security: Monaco pairs by itself.
 */
class MBLEProtocol: public MProtocol {
public:
    virtual std::string channelInfo() override { return "Not available for Bluetooth LE"; }
    static const unsigned long RECONNECT_INTERVAL_MS = 2000;
    //! A link that has neither a paired nor a discovered node behind it is closed after this long.
    static const unsigned long IDLE_LINK_TIMEOUT_MS = 15000;
    //! How long pairing waits for a connection to a discovered node.
    static const unsigned long CONNECT_TIMEOUT_MS = 30000;   // a peer may want Bluetooth pairing confirmed first

    //! `backend` nullptr: the platform's (createPlatformMBLEBackend()). The protocol owns it.
    MBLEProtocol(MBLEBackend* backend = nullptr);
    virtual ~MBLEProtocol() override;

    virtual ProtocolType protocolType() override { return MONACO_BLE; }

    //! Before init(): the Monaco ID. Needed on a PC (keep it, peers store it when pairing); an ESP32
    //! uses its BLE address if none is set.
    void setNodeId(const NodeAddr& id) { nodeId_ = id; }
    const NodeAddr& nodeId() const { return nodeId_; }

    virtual bool init(const std::string& nodeName) override;
    virtual void deinit() override;

    virtual bool discoverNodes(float timeout = 0) override;
    virtual bool pairWith(const NodeDescription& descr) override;
    virtual bool acceptsPairingRequests() override;

    virtual bool step() override;
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) override;
    virtual bool transmitRawBroadcast(const MPacket& packet) override;
    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr&)> fn,
                               NodeAddr& addr, MPacket& packet, bool handleOthers, float timeout) override;

    //! Transmit power in dBm, where the platform allows it (ESP32: -12..+9, S3/C3: -24..+20). Lower it next
    //! to other 2.4 GHz radios (XBee).
    bool setTxPower(int dbm);
    //! Number of nodes we currently have a working link to.
    unsigned int numLinks();
    //! True if there is a working link to the node.
    bool isLinked(const NodeAddr& addr);

    //! The advertised service UUID: MBLE_ADV_PREFIX + roles + builder ID + ID. Roles: bit 0 transmitter,
    //! 1 receiver, 2 configurator, 7 accepts pairing requests.
    static std::string idUUID(const NodeAddr& id, uint8_t roles, uint8_t builderId);
    //! Parses such a UUID; false if it isn't one.
    static bool parseIdUUID(const std::string& uuid, NodeAddr& id, uint8_t& roles, uint8_t& builderId);

protected:
    static const uint16_t FLAG_WE_CONNECT = 1;
    static const uint8_t ROLE_TRANSMITTER = 1, ROLE_RECEIVER = 2, ROLE_CONFIGURATOR = 4, ROLE_PAIRING = 0x80;

    struct Link {
        NodeAddr id;
        int conn = -1;                  // the connection we send on; -1: no link
        bool connecting = false;
        unsigned long lastAttemptMS = 0, upSinceMS = 0;
        bool comealiveSent = false;
    };
    std::vector<Link> links_;
    std::map<int, NodeAddr> conns_;     // every ready connection and whose it is
    struct Sighting { std::string ref; std::string name; unsigned long ms; };
    std::map<NodeAddr, Sighting> seen_; // where nodes were last seen advertising

    Link* findLink(const NodeAddr& id);
    Link& link(const NodeAddr& id);

    std::deque<MBLEEvent> events_;      // from the backend (any thread), handled in step() / waitForPacket()
    std::mutex eventsMutex_;
    unsigned int droppedPackets_ = 0;
    static const size_t MAX_QUEUE_LENGTH = 48;
    void queue(const MBLEEvent& e);
    //! Handles a backend event; returns true if it was a Monaco packet (put into `addr` / `packet`).
    bool handleEvent(const MBLEEvent& e, NodeAddr& addr, MPacket& packet);
    std::deque<MBLEEvent> takeEvents();

    static const unsigned long FIND_TIMEOUT_MS = 4000;
    bool startConnect(Link& l);
    //! Scans until the node advertises (or timeoutMS); true if it was seen.
    bool findNode(const NodeAddr& id, unsigned long timeoutMS);
    bool waitForLink(const NodeAddr& id, unsigned long timeoutMS);
    void maintainLinks();
    void updateAdvertising();
    void updateScanning();
    void linkUp(Link& l);

    MBLEBackend* backend_;
    bool initialized_ = false;
    NodeAddr nodeId_ = {};
    std::string advertisedUUID_, advertisedName_;
    bool discovering_ = false;
    static const unsigned long FORWARD_DISCOVERY_MS = 3000;
    unsigned long forwardDiscoveryUntilMS_ = 0;   // a bridge: scanning for a forwarded search until then
    int scanState_ = 0;                 // 0 off, 1 light, 2 aggressive
    unsigned long scanStartedMS_ = 0;
};

}; // rmt
}; // bb

#endif // BBR_HAS_MONACO_BLE
#endif // BBRMBLEPROTOCOL_H
