// Minimal Arduino API for building BBRemotes on a PC (macOS, Linux, Windows). Real time: millis() and delay()
// use the system clock. Serial prints to stdout; Serial1 (XBee, Sat) is a dummy that never receives.
// Only what the library itself needs -- not a general Arduino emulation.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <cstdarg>
#include <string>
#include <functional>
#include <deque>
#include <vector>
#include <mutex>

#if !defined(BBR_HOST)
#define BBR_HOST 1
#endif

#define HEX 16
#define DEC 10

struct String {
    std::string s;
    String(const char* c="") : s(c ? c : "") {}
    String(const std::string& x) : s(x) {}
    String(char c) : s(1, c) {}
    String(unsigned long v, int base) { char b[24]; snprintf(b, sizeof b, base == HEX ? "%lx" : "%lu", v); s = b; }
    String(int v) : s(std::to_string(v)) {}
    unsigned length() const { return s.size(); }
    char operator[](unsigned i) const { return s[i]; }
    const char* c_str() const { return s.c_str(); }
    void trim() { size_t a = s.find_first_not_of(" \r\n\t"), b = s.find_last_not_of(" \r\n\t"); s = (a == std::string::npos) ? "" : s.substr(a, b-a+1); }
    bool equals(const char* o) const { return s == o; }
    bool operator==(const char* o) const { return s == o; }
    bool operator!=(const char* o) const { return s != o; }
    String& operator+=(char c) { s += c; return *this; }
    String operator+(const String& o) const { return String(s + o.s); }
    String operator+(const char* o) const { return String(s + o); }
};
inline String operator+(const char* a, const String& b) { return String(std::string(a) + b.s); }

struct Print {
    int printf(const char* fmt, ...) __attribute__((format(printf, 2, 3))) {
        va_list a; va_start(a, fmt); int n = vprintf(fmt, a); va_end(a); fflush(stdout); return n;
    }
    void print(const char* s) { fputs(s, stdout); fflush(stdout); }
    void print(const String& s) { print(s.c_str()); }
    void print(unsigned long v) { ::printf("%lu", v); }
    void println(const char* s = "") { puts(s); fflush(stdout); }
    void println(const String& s) { println(s.c_str()); }
    void println(unsigned long v) { ::printf("%lu\n", v); }
};

// By default, writes go to stdout and nothing is ever received. connect() links two ports like a null-modem
// cable -- each one's writes become the other's input -- e.g. to test MSatProtocol and SatBridge. openDevice()
// uses a real serial port instead (e.g. a SatBridge on USB). Thread-safe.
struct HardwareSerial: public Print {
    void begin(unsigned long baud) { baud_ = baud; }
    //! Host only: the baud rate of the last begin(), for a simulated device on the other end
    unsigned long baud() const { return baud_; }
    //! As on the ESP32; what doesn't fit is lost, as on the boards. Default here: unlimited.
    size_t setRxBufferSize(size_t size) { std::lock_guard<std::mutex> l(m_); rxSize_ = size; return size; }
    void end();
    void flush() { fflush(stdout); }
    void connect(HardwareSerial* peer) { peer_ = peer; peer->peer_ = this; }
    //! Host only: use a real serial device, e.g. "/dev/cu.usbmodem1101" or "COM5". Returns false if it can't be opened.
    bool openDevice(const char* path, unsigned long baud = 115200);
    int available() {
        if(fd_ >= 0) return deviceAvailable();
        std::lock_guard<std::mutex> l(m_); return int(rx_.size());
    }
    int read() {
        if(fd_ >= 0) return deviceRead();
        std::lock_guard<std::mutex> l(m_);
        if(rx_.empty()) return -1;
        int c = rx_.front(); rx_.pop_front(); return c;
    }
    size_t write(uint8_t c) { return write(&c, 1); }
    size_t write(const char* s) { return write((const uint8_t*)s, strlen(s)); }
    size_t write(const uint8_t* data, size_t len) {
        if(fd_ >= 0) return deviceWrite(data, len);
        if(peer_ == nullptr) { fwrite(data, 1, len, stdout); return len; }
        std::lock_guard<std::mutex> l(peer_->m_);
        size_t n = peer_->rxSize_ == 0 ? len : std::min(len, peer_->rxSize_ - std::min(peer_->rxSize_, peer_->rx_.size()));
        peer_->rx_.insert(peer_->rx_.end(), data, data + n);
        return len;
    }
    operator bool() const { return true; }
private:
    int deviceAvailable();
    int deviceRead();
    size_t deviceWrite(const uint8_t* data, size_t len);
    std::deque<uint8_t> rx_;
    size_t rxSize_ = 0;
    std::atomic<unsigned long> baud_{0};
    std::mutex m_;
    HardwareSerial* peer_ = nullptr;
    intptr_t fd_ = -1;   // the open device: a file descriptor, on Windows a HANDLE
};
typedef HardwareSerial Stream; // the host has only one serial class
extern HardwareSerial Serial, Serial1;

#define constrain(a,l,h) ((a)<(l)?(l):((a)>(h)?(h):(a)))

//! Host only: the serial ports present now, for a user to pick from: on macOS the USB serial devices
//! (/dev/cu.usbmodem*, ...), on Linux /dev/serial/by-id/* (else /dev/ttyACM*, /dev/ttyUSB*), on Windows COM1, COM5, ...
std::vector<std::string> hostSerialPorts();

unsigned long millis();
unsigned long micros();
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);
