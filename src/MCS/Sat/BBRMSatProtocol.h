#if !defined(BBRMSATPROTOCOL_H)
#define BBRMSATPROTOCOL_H

#include "../BBRMProtocol.h"
#include <set>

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
    virtual NodeAddr radioAddress() override { return bridgeAddr_; }
    //! The bridge's radio, as it said with its address (INVALID_PROTOCOL until then)
    ProtocolType bridgeRadio() const { return bridgeRadio_; }
    //! Bridge on XBee: searches and pairs as MXBProtocol does (unencrypted and with our key), through the bridge
    virtual bool discoverNodes(float timeout = 0) override;
    virtual bool pairWith(const NodeDescription& descr) override;
    virtual void overrideRadioKey(bool active, const PairingKey& key = PairingKey()) override;

    /**
     * Channels: the bridge's radio's, switched with "~channel" lines. Only once the bridge has said its channel
     * (with its address); older bridges don't, and stay on theirs. Discovery then searches all channels through
     * the bridge, a pairing joins the droid's channel or moves it (MProtocol::pairWith()), and the channel is
     * stored with the protocol and set again when the bridge reports in.
     */
    virtual bool supportsChannelChange() override { return bridgeChannel_ != 0; }
    virtual uint8_t currentChannel() override { return bridgeChannel_; }
    virtual std::vector<uint8_t> availableChannels() override;
    virtual bool setChannel(uint8_t channel) override;
    //! Through the bridge ("~spectrum"), if it said with its address that it can (bridges from 1.1.1 on, on ESP-NOW
    //! or XBee in API mode). Blocks for one to a few seconds; packets arriving meanwhile are handled.
    virtual bool supportsSpectrumMeasurement() override { return bridgeSpectrum_; }
    virtual std::string channelInfo() override;
    virtual bool measureSpectrum(SpectrumMeasurement& result) override;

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
    //! The bridge's radio encrypts with our link keys (ESP-NOW): sent as "~key" lines, on changes and every few
    //! seconds (a bridge that restarted has forgotten them)
    virtual void linkKeysChanged() override;
    // Once the bridge has told its radio address ("~addr" line, see SatBridge), pairing goes by broadcast with
    // the addressee's address suffix, as on ESP-NOW (else an encrypting bridge's peer can't receive it)
    virtual bool pairingByBroadcast() override { return !bridgeAddr_.isZero(); }
    virtual bool isOwnAddressSuffix(const uint8_t suffix[3]) override;
    NodeAddr bridgeAddr_;
    ProtocolType bridgeRadio_ = INVALID_PROTOCOL;
    std::set<NodeAddr> foundEncrypted_;
    bool radioKeyAck_ = false;
    uint8_t bridgeChannel_ = 0;      // the bridge's radio channel, 0 = unknown / can't change
    int channelReply_ = 0;           // 0: none yet, 1: ok, -1: failed (set by receiveOne() for setChannel())
    bool restoreChannel_ = false;    // the bridge reported in: switch it to the stored channel (in step())
    bool bridgeSpectrum_ = false;    // the bridge answers "~spectrum" (it said so in "~addr")
    int spectrumReply_ = 0;          // 0: none yet, 1: measured, -1: failed (set by receiveOne() for measureSpectrum())
    SpectrumMeasurement spectrum_;   // the bridge's last answer
    std::string text_;               // text outside Sat lines, for "~addr", "~channel", "~spectrum"
    void sendKeys(bool all);
    std::map<NodeAddr, PairingKey> sentKeys_;
    unsigned long lastKeysMs_ = 0;
    bool keysCleared_ = false;       // told the bridge to forget the keys of an earlier run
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
