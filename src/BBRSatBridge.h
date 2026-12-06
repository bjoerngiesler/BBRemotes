#if !defined(BBRSATBRIDGE_H)
#define BBRSATBRIDGE_H

#include "MCS/BBRMProtocol.h"
#include "MCS/Sat/BBRMSatProtocol.h"
#include <set>

namespace bb {
namespace rmt {

/**
 * Transparent bridge between a Monaco radio protocol (ESP-NOW, XBee, UDP, ...) and a serial line, where the
 * other end runs MSatProtocol: an MKR WiFi 1010 in a droid, a PC gateway, ... The bridge is not a node of its
 * own; it forwards packets unchanged, with their addresses (see serializeSatLine()), in both directions.
 *
 *     MESPProtocol radio;
 *     SatBridge bridge(&radio, &Serial1);
 *     Serial1.begin(2000000);           // open the serial link (any Arduino Stream: UART, USB CDC, ...)
 *     radio.init("SatBridge");          // initialize the radio as usual
 *     bridge.begin();                   // puts the radio into forward mode
 *     while(true) { bridge.step(); delay(1); }
 *
 * Can be switched on and off at runtime (begin() / end()), e.g. as a mode of a remote.
 */
class SatBridge {
public:
    SatBridge(MProtocol* radio, Stream* serial): radio_(radio), serial_(serial) {}
    ~SatBridge() { end(); }

    //! Start bridging (the serial link must already be open).
    bool begin();
    //! Stop bridging: the radio protocol works normally again.
    void end();
    bool isRunning() const { return running_; }

    //! Call often: runs the radio protocol (which forwards what it receives) and forwards serial lines.
    void step();

    // Statistics
    unsigned long packetsToSerial() const { return toSerial_; }
    unsigned long packetsToRadio() const { return toRadio_; }
    unsigned long invalidLines() const { return invalid_; }
    unsigned long sendFailures() const { return sendFailures_; }

    /**
     * Text lines from the serial side that aren't Monaco packets (outside '[' ... ']'), e.g. a console command
     * such as "rss satbridge ble 3" to switch the bridge to another radio or channel while it is bridging.
     * Called from step(), with the line without its line end. The callback may end() the bridge.
     */
    void setTextLineCallback(std::function<void(const std::string&)> cb) { textLineCB_ = cb; }

    /**
     * Timing report: every `intervalMs` the bridge writes a text line to the serial side (outside [...] lines,
     * so MSatProtocol only logs it) with the longest times of the interval, in ms: a whole step(), the radio
     * part (receiving and forwarding), one write to the serial side, one send to the radio, and the time between
     * two step() calls (the caller's loop), and the longest gaps between packets arriving from the radio and
     * from the serial side. For finding what holds up the packets. 0 switches it off.
     */
    void setTimingReport(unsigned long intervalMs) { reportMs_ = intervalMs; }

protected:
    MProtocol* radio_;
    Stream* serial_;
    SatLineReader reader_;
    bool running_ = false;
    std::string text_;
    std::function<void(const std::string&)> textLineCB_;
    std::set<NodeAddr> keyed_;       // nodes the other end sent link keys for (MSatProtocol: "~key" lines)
    //! "~key <addr> <32 hex digits | ->": the other end's link key for a node (see MProtocol::setForwardKey())
    bool handleKeyLine(const std::string& line);
    unsigned long toSerial_ = 0, toRadio_ = 0, invalid_ = 0, sendFailures_ = 0;
    // timing report (microseconds, maxima since the last report)
    unsigned long reportMs_ = 5000, lastReport_ = 0, lastStepEnd_ = 0;
    unsigned long maxStep_ = 0, maxRadio_ = 0, maxWrite_ = 0, maxSend_ = 0, maxGap_ = 0;
    // longest gaps between packets: arriving from the radio (to serial), and from serial (to the radio)
    unsigned long lastFromRadio_ = 0, lastFromSerial_ = 0, maxFromRadioGap_ = 0, maxFromSerialGap_ = 0;
    void timingReport();
};

}; // rmt
}; // bb

#endif // BBRSATBRIDGE_H
