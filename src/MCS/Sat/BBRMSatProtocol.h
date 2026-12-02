#if !defined(BBRMSATPROTOCOL_H)
#define BBRMSATPROTOCOL_H

#include "../BBRMProtocol.h"

namespace bb {
namespace rmt {

/**
 * Monaco over a serial line to a SatBridge ("satellite"): the bridge sits on a radio (ESP-NOW, XBee, ...) and
 * forwards packets with their addresses in both directions (see serializeSatLine()). For everything else this
 * is an ordinary Monaco protocol -- pairing, mixes, parameters and telemetry run end to end -- so a
 * microcontroller without that radio (e.g. an MKR WiFi 1010 in a droid) or a PC program can talk to remotes
 * as if it had the radio itself. Peers see the bridge's radio address as this node's address.
 */
class MSatProtocol: public MProtocol {
public:
    static const unsigned long DEFAULT_BAUD = 230400;

    MSatProtocol();

    //! Opens Serial1 at DEFAULT_BAUD and uses it.
    virtual bool init(const std::string& nodeName) override;
    //! Uses the given serial link (any Arduino Stream: UART, USB CDC, ...), which must already be open.
    bool init(const std::string& nodeName, Stream* serial);

    virtual ProtocolType protocolType() override { return MONACO_SAT; }

    virtual bool acceptsPairingRequests() override;

    virtual bool step() override;
    virtual bool transmitRaw(const NodeAddr& addr, const MPacket& packet) override;
    virtual bool transmitRawBroadcast(const MPacket& packet) override;

    virtual bool waitForPacket(std::function<bool(const MPacket&, const NodeAddr& )> fn, 
                               NodeAddr& addr, MPacket& packet, 
                               bool handleOthers, float timeout) override;


    virtual void printInfo() override;

    /**
     * For a Monaco remote as the bridge (Monaco Remotes): sends `command` (e.g. "rss satbridge ble 3") until the remote
     * confirms bridge mode, or says it already is in it -- once a second, so a remote that is still booting (e.g.
     * just powered through this USB port) gets it too, but no more once the remote has taken it (echoed it, or
     * says it is setting up the radio: an XBee takes several seconds, and commands arriving meanwhile only queue
     * up). Call before init(). Returns false if no confirmation came within `timeoutSeconds`. Text the remote
     * prints meanwhile goes to `log`, line by line, if given.
     */
    static bool startRemoteBridge(Stream* serial, const std::string& command, float timeoutSeconds = 30,
                                  std::function<void(const std::string&)> log = nullptr);

    //! Text the other end sends outside Sat lines (e.g. a SatBridge's log), byte by byte -- for diagnostics.
    void setOtherTextCallback(std::function<void(char)> cb) { otherTextCB_ = cb; }

protected:
    //! Through a bridge on BLE, the bridge first has to find and connect to the node.
    virtual float pairingReplyTimeout() override { return 6.0f; }
    //! Reads one packet from the serial line if a complete line is available.
    bool receiveOne(NodeAddr& addr, MPacket& packet);
    SatLineReader reader_;
    std::function<void(char)> otherTextCB_;
    Stream* ser_;
};

};
};

#endif // BBRMSATPROTOCOL_H
