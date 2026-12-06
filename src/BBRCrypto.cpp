#include "BBRCrypto.h"
#include <string.h>
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_random.h>
#elif defined(BBR_HOST)
#include <random>
#elif defined(ARDUINO)
#include <Arduino.h>
#endif

using namespace bb::rmt;

static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static inline uint32_t ror(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void SHA256::reset() {
    static const uint32_t H0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(h_, H0, sizeof h_);
    bufLen_ = 0;
    total_ = 0;
}

void SHA256::block(const uint8_t* p) {
    uint32_t w[64];
    for(int i = 0; i < 16; i++) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | p[4 * i + 3];
    for(int i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3], e = h_[4], f = h_[5], g = h_[6], h = h_[7];
    for(int i = 0; i < 64; i++) {
        uint32_t t1 = h + (ror(e, 6) ^ ror(e, 11) ^ ror(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
        uint32_t t2 = (ror(a, 2) ^ ror(a, 13) ^ ror(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h_[0] += a; h_[1] += b; h_[2] += c; h_[3] += d; h_[4] += e; h_[5] += f; h_[6] += g; h_[7] += h;
}

void SHA256::update(const void* data, size_t len) {
    const uint8_t* p = (const uint8_t*)data;
    total_ += len;
    while(len > 0) {
        size_t n = BLOCK_SIZE - bufLen_;
        if(n > len) n = len;
        memcpy(buf_ + bufLen_, p, n);
        bufLen_ += n; p += n; len -= n;
        if(bufLen_ == BLOCK_SIZE) { block(buf_); bufLen_ = 0; }
    }
}

void SHA256::finish(uint8_t digest[DIGEST_SIZE]) {
    uint64_t bits = total_ * 8;
    uint8_t pad = 0x80;
    update(&pad, 1);
    uint8_t zero = 0;
    while(bufLen_ != 56) update(&zero, 1);
    uint8_t len[8];
    for(int i = 0; i < 8; i++) len[i] = uint8_t(bits >> (56 - 8 * i));
    update(len, 8);
    for(int i = 0; i < 8; i++) {
        digest[4 * i] = uint8_t(h_[i] >> 24); digest[4 * i + 1] = uint8_t(h_[i] >> 16);
        digest[4 * i + 2] = uint8_t(h_[i] >> 8); digest[4 * i + 3] = uint8_t(h_[i]);
    }
    reset();
}

void SHA256::hash(const void* data, size_t len, uint8_t digest[DIGEST_SIZE]) {
    SHA256 s;
    s.update(data, len);
    s.finish(digest);
}

void bb::rmt::hmacSHA256(const uint8_t* key, size_t keyLen, const void* d1, size_t l1, const void* d2, size_t l2,
                         const void* d3, size_t l3, uint8_t out[SHA256::DIGEST_SIZE]) {
    uint8_t k[SHA256::BLOCK_SIZE] = {0};
    if(keyLen > SHA256::BLOCK_SIZE) SHA256::hash(key, keyLen, k);
    else memcpy(k, key, keyLen);
    uint8_t pad[SHA256::BLOCK_SIZE];
    SHA256 s;
    for(size_t i = 0; i < SHA256::BLOCK_SIZE; i++) pad[i] = k[i] ^ 0x36;
    s.update(pad, sizeof pad);
    if(l1) s.update(d1, l1);
    if(l2) s.update(d2, l2);
    if(l3) s.update(d3, l3);
    uint8_t inner[SHA256::DIGEST_SIZE];
    s.finish(inner);
    for(size_t i = 0; i < SHA256::BLOCK_SIZE; i++) pad[i] = k[i] ^ 0x5c;
    s.update(pad, sizeof pad);
    s.update(inner, sizeof inner);
    s.finish(out);
}

void bb::rmt::pbkdf2SHA256(const void* password, size_t pwLen, const void* salt, size_t saltLen, uint32_t iterations,
                           uint8_t* out, size_t outLen) {
    const uint8_t* pw = (const uint8_t*)password;
    for(uint32_t blockNum = 1; outLen > 0; blockNum++) {
        uint8_t be[4] = {uint8_t(blockNum >> 24), uint8_t(blockNum >> 16), uint8_t(blockNum >> 8), uint8_t(blockNum)};
        uint8_t u[SHA256::DIGEST_SIZE], t[SHA256::DIGEST_SIZE];
        hmacSHA256(pw, pwLen, salt, saltLen, be, 4, nullptr, 0, u);
        memcpy(t, u, sizeof t);
        for(uint32_t i = 1; i < iterations; i++) {
            hmacSHA256(pw, pwLen, u, sizeof u, nullptr, 0, nullptr, 0, u);
            for(size_t j = 0; j < sizeof t; j++) t[j] ^= u[j];
        }
        size_t n = outLen < sizeof t ? outLen : sizeof t;
        memcpy(out, t, n);
        out += n; outLen -= n;
    }
}

void bb::rmt::randomBytes(uint8_t* out, size_t len) {
#if defined(ARDUINO_ARCH_ESP32)
    esp_fill_random(out, len);
#elif defined(BBR_HOST)
    static std::random_device rd;
    for(size_t i = 0; i < len; i++) out[i] = uint8_t(rd());
#elif defined(ARDUINO)
    static bool seeded = false;
    if(!seeded) { randomSeed(analogRead(A0) ^ micros()); seeded = true; }
    for(size_t i = 0; i < len; i++) out[i] = uint8_t(random(256));
#else
    for(size_t i = 0; i < len; i++) out[i] = uint8_t(rand());
#endif
}

bool bb::rmt::equalConstantTime(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t d = 0;
    for(size_t i = 0; i < len; i++) d |= a[i] ^ b[i];
    return d == 0;
}

PairingKey PairingKey::fromPassword(const std::string& password) {
    PairingKey k;
    pbkdf2SHA256(password.data(), password.size(), PAIRING_SALT, strlen(PAIRING_SALT), PAIRING_ITERATIONS, k.bytes, SIZE);
    k.valid = true;
    return k;
}

PairingKey PairingKey::fromHex(const std::string& hex) {
    PairingKey k;
    if(hex.size() != 2 * SIZE) return k;
    auto nib = [](char c) -> int {
        if(c >= '0' && c <= '9') return c - '0';
        if(c >= 'a' && c <= 'f') return c - 'a' + 10;
        if(c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for(size_t i = 0; i < SIZE; i++) {
        int hi = nib(hex[2 * i]), lo = nib(hex[2 * i + 1]);
        if(hi < 0 || lo < 0) return PairingKey();
        k.bytes[i] = uint8_t(hi << 4 | lo);
    }
    k.valid = true;
    return k;
}

std::string PairingKey::toHex() const {
    static const char* d = "0123456789abcdef";
    std::string s;
    for(size_t i = 0; i < SIZE; i++) { s += d[bytes[i] >> 4]; s += d[bytes[i] & 15]; }
    return s;
}

uint32_t PairingKey::keyID() const {
    uint8_t mac[SHA256::DIGEST_SIZE];
    hmacSHA256(bytes, SIZE, "id", 2, nullptr, 0, nullptr, 0, mac);
    return uint32_t(mac[0]) | uint32_t(mac[1]) << 8 | uint32_t(mac[2]) << 16 | uint32_t(mac[3]) << 24;
}

bool PairingKey::operator==(const PairingKey& o) const { return valid == o.valid && memcmp(bytes, o.bytes, SIZE) == 0; }
