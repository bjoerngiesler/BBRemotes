// Host implementation of the minimal Arduino API in host/include/Arduino.h.
#include <Arduino.h>
#include <chrono>
#include <thread>
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX   // (MinGW's C++ library defines it too)
#endif
#include <windows.h>
#include <timeapi.h>
#include <string>
#include <algorithm>
#else
#include <glob.h>
#include <algorithm>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>
#endif

HardwareSerial Serial, Serial1;

#if defined(_WIN32)
// Windows: "COM5" (or "\\.\COM5", needed from COM10 on). Reads return at once with what is there; writes give up
// after 100 ms, like the POSIX version.
bool HardwareSerial::openDevice(const char* path, unsigned long baud) {
    end();
    std::string p = path;
    if(p.rfind("\\\\.\\", 0) != 0) p = "\\\\.\\" + p;
    HANDLE h = CreateFileA(p.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if(h == INVALID_HANDLE_VALUE) return false;
    DCB dcb = {};
    dcb.DCBlength = sizeof(dcb);
    if(!GetCommState(h, &dcb)) { CloseHandle(h); return false; }
    dcb.BaudRate = DWORD(baud);  // USB CDC ignores the speed anyway
    dcb.ByteSize = 8;
    dcb.Parity = NOPARITY;
    dcb.StopBits = ONESTOPBIT;
    dcb.fBinary = TRUE;
    dcb.fParity = FALSE;
    dcb.fOutxCtsFlow = dcb.fOutxDsrFlow = FALSE;
    dcb.fDsrSensitivity = FALSE;
    dcb.fOutX = dcb.fInX = FALSE;
    dcb.fNull = FALSE;
    dcb.fAbortOnError = FALSE;
    dcb.fDtrControl = DTR_CONTROL_ENABLE;   // ESP32-S3 USB CDC only sends with DTR set
    dcb.fRtsControl = RTS_CONTROL_ENABLE;
    if(!SetCommState(h, &dcb)) { CloseHandle(h); return false; }
    COMMTIMEOUTS to = {};
    to.ReadIntervalTimeout = MAXDWORD;     // with the two below 0: return at once
    to.WriteTotalTimeoutConstant = 100;
    SetCommTimeouts(h, &to);
    fd_ = intptr_t(h);
    return true;
}

void HardwareSerial::end() {
    if(fd_ >= 0) CloseHandle(HANDLE(fd_));
    fd_ = -1;
}

int HardwareSerial::deviceAvailable() {
    DWORD errors = 0;
    COMSTAT st = {};
    if(!ClearCommError(HANDLE(fd_), &errors, &st)) return 0;
    return int(st.cbInQue);
}

int HardwareSerial::deviceRead() {
    uint8_t c;
    DWORD n = 0;
    return ReadFile(HANDLE(fd_), &c, 1, &n, nullptr) && n == 1 ? c : -1;
}

size_t HardwareSerial::deviceWrite(const uint8_t* data, size_t len) {
    DWORD n = 0;
    if(!WriteFile(HANDLE(fd_), data, DWORD(len), &n, nullptr)) return 0;
    return n;
}
#else
bool HardwareSerial::openDevice(const char* path, unsigned long baud) {
    end();
    int fd = ::open(path, O_RDWR | O_NOCTTY | O_NONBLOCK);
    if(fd < 0) return false;
    termios t;
    if(tcgetattr(fd, &t) != 0) { int e = errno; ::close(fd); errno = e; return false; }  // errno: why, for messages
    cfmakeraw(&t);
    t.c_cflag |= CLOCAL | CREAD;
    speed_t sp = baud >= 230400 ? B230400 : baud >= 115200 ? B115200 : baud >= 57600 ? B57600 : B9600;
    cfsetspeed(&t, sp); // USB CDC ignores the speed anyway
    if(tcsetattr(fd, TCSANOW, &t) != 0) { int e = errno; ::close(fd); errno = e; return false; }
    fd_ = fd;
    return true;
}

void HardwareSerial::end() {
    if(fd_ >= 0) ::close(int(fd_));
    fd_ = -1;
}

int HardwareSerial::deviceAvailable() {
    int n = 0;
    if(ioctl(int(fd_), FIONREAD, &n) != 0) return 0;
    return n;
}

int HardwareSerial::deviceRead() {
    uint8_t c;
    return ::read(int(fd_), &c, 1) == 1 ? c : -1;
}

size_t HardwareSerial::deviceWrite(const uint8_t* data, size_t len) {
    size_t off = 0;
    unsigned long start = millis();
    while(off < len && millis() - start < 100) {
        ssize_t n = ::write(int(fd_), data + off, len - off);
        if(n > 0) off += n;
        else if(n < 0 && errno != EAGAIN) break;
        else std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return off;
}
#endif

std::vector<std::string> hostSerialPorts() {
    std::vector<std::string> ports;
#if defined(_WIN32)
    // What Device Manager lists under "Ports" right now
    HKEY key;
    if(RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DEVICEMAP\\SERIALCOMM", 0, KEY_READ, &key) == ERROR_SUCCESS) {
        for(DWORD i = 0;; i++) {
            char name[256], value[64];
            DWORD nameLen = sizeof(name), valueLen = sizeof(value) - 1, type = 0;
            if(RegEnumValueA(key, i, name, &nameLen, nullptr, &type, (BYTE*)value, &valueLen) != ERROR_SUCCESS) break;
            if(type != REG_SZ) continue;
            value[valueLen] = 0;
            ports.push_back(value);
        }
        RegCloseKey(key);
    }
    std::sort(ports.begin(), ports.end(), [](const std::string& a, const std::string& b) {   // COM2 before COM10
        return a.size() != b.size() ? a.size() < b.size() : a < b; });
#else
    auto add = [&ports](const char* pattern) {
        glob_t g;
        if(glob(pattern, 0, nullptr, &g) == 0) for(size_t i = 0; i < g.gl_pathc; i++) ports.push_back(g.gl_pathv[i]);
        globfree(&g);
    };
#if defined(__APPLE__)
    add("/dev/cu.usbmodem*");
    add("/dev/cu.usbserial*");
    add("/dev/cu.wchusbserial*");
    add("/dev/cu.SLAB_USBtoUART*");
#else
    add("/dev/serial/by-id/*");      // stable, readable names (e.g. ...Espressif_USB_JTAG_serial_debug_unit...)
    if(ports.empty()) { add("/dev/ttyACM*"); add("/dev/ttyUSB*"); }
#endif
    std::sort(ports.begin(), ports.end());
#endif
    return ports;
}

#if defined(_WIN32)
// Windows sleeps in steps of the system timer, 15.6 ms by default: delay(1) would take 15 ms, slowing every loop
// that polls with short delays (control packets, waiting for replies) far below what it does on macOS and Linux.
// 1 ms, for as long as the program runs.
static struct TimerResolution {
    TimerResolution() { timeBeginPeriod(1); }
    ~TimerResolution() { timeEndPeriod(1); }
} timerResolution;
#endif

static const auto startTime = std::chrono::steady_clock::now();

unsigned long millis() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count();
}

unsigned long micros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - startTime).count();
}

void delay(unsigned long ms) {
    std::this_thread::sleep_for(std::chrono::milliseconds(ms));
}

void delayMicroseconds(unsigned int us) {
    std::this_thread::sleep_for(std::chrono::microseconds(us));
}
