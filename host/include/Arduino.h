// Minimal Arduino API for building BBRemotes on a PC (macOS, Linux). Real time: millis() and delay()
// use the system clock. Serial prints to stdout; Serial1 (XBee, Sat) is a dummy that never receives.
// Only what the library itself needs -- not a general Arduino emulation.
#pragma once
#include <cstring>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cmath>
#include <cstdarg>
#include <string>
#include <functional>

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

struct HardwareSerial: public Print {
    void begin(unsigned long) {}
    void end() {}
    void flush() { fflush(stdout); }
    int available() { return 0; }
    int read() { return -1; }
    size_t write(uint8_t c) { putchar(c); return 1; }
    size_t write(const char* s) { fputs(s, stdout); return strlen(s); }
    operator bool() const { return true; }
};
extern HardwareSerial Serial, Serial1;

#define constrain(a,l,h) ((a)<(l)?(l):((a)>(h)?(h):(a)))

unsigned long millis();
unsigned long micros();
void delay(unsigned long ms);
void delayMicroseconds(unsigned int us);
