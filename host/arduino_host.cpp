// Host implementation of the minimal Arduino API in host/include/Arduino.h.
#include <Arduino.h>
#include <chrono>
#include <thread>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <sys/ioctl.h>

HardwareSerial Serial, Serial1;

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
    if(fd_ >= 0) ::close(fd_);
    fd_ = -1;
}

int HardwareSerial::deviceAvailable() {
    int n = 0;
    if(ioctl(fd_, FIONREAD, &n) != 0) return 0;
    return n;
}

int HardwareSerial::deviceRead() {
    uint8_t c;
    return ::read(fd_, &c, 1) == 1 ? c : -1;
}

size_t HardwareSerial::deviceWrite(const uint8_t* data, size_t len) {
    size_t off = 0;
    unsigned long start = millis();
    while(off < len && millis() - start < 100) {
        ssize_t n = ::write(fd_, data + off, len - off);
        if(n > 0) off += n;
        else if(n < 0 && errno != EAGAIN) break;
        else std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    return off;
}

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
