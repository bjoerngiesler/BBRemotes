// Host implementation of the minimal Arduino API in host/include/Arduino.h.
#include <Arduino.h>
#include <chrono>
#include <thread>

HardwareSerial Serial, Serial1;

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
