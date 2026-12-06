/*
  BBRCrypto.h -- what pairing with a password needs: SHA-256, HMAC-SHA256, PBKDF2-HMAC-SHA256, and the pairing key
  made from a password. Portable C++ without dependencies, so that droids, remotes, Monaco Deck, the simulator and
  the build script (Python's hashlib) all compute the same key. Not fast, and not hardened against side channels:
  enough for deriving a key once and for a few HMACs per pairing.
*/
#if !defined(BBRCRYPTO_H)
#define BBRCRYPTO_H

#include <stdint.h>
#include <stddef.h>
#include <string>

namespace bb {
namespace rmt {

class SHA256 {
public:
    static const size_t DIGEST_SIZE = 32;
    static const size_t BLOCK_SIZE = 64;
    SHA256() { reset(); }
    void reset();
    void update(const void* data, size_t len);
    void finish(uint8_t digest[DIGEST_SIZE]);
    static void hash(const void* data, size_t len, uint8_t digest[DIGEST_SIZE]);
private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[BLOCK_SIZE];
    size_t bufLen_;
    uint64_t total_;
};

//! HMAC-SHA256 (RFC 2104) over the concatenation of up to three parts (any can be nullptr with length 0)
void hmacSHA256(const uint8_t* key, size_t keyLen, const void* d1, size_t l1, const void* d2, size_t l2,
                const void* d3, size_t l3, uint8_t out[SHA256::DIGEST_SIZE]);
//! Random bytes for pairing nonces: the hardware generator on ESP32, the OS's on hosts, Arduino's random() (seeded
//! from an analog pin and the clock) elsewhere -- good enough for nonces, which only have to be unpredictable
//! enough not to repeat.
void randomBytes(uint8_t* out, size_t len);
//! Compares in constant time (MACs)
bool equalConstantTime(const uint8_t* a, const uint8_t* b, size_t len);
//! PBKDF2-HMAC-SHA256 (RFC 8018)
void pbkdf2SHA256(const void* password, size_t pwLen, const void* salt, size_t saltLen, uint32_t iterations,
                  uint8_t* out, size_t outLen);

/**
 * The key a droid's pairings and transport encryption come from, made from a password with PBKDF2 (salt
 * PAIRING_SALT, PAIRING_ITERATIONS rounds, 16 bytes). The build script (scripts/bbr_pairing_key.py) computes the
 * same key and passes it to the compiler as BBR_PAIRING_KEY, so the password itself never reaches the droid.
 * keyID() is a short, non-secret fingerprint: a remote compares it with its own keys to choose one.
 */
struct PairingKey {
    static const size_t SIZE = 16;
    static constexpr const char* PAIRING_SALT = "BBRemotes pairing key v1";
    static const uint32_t PAIRING_ITERATIONS = 4096;

    uint8_t bytes[SIZE] = {0};
    bool valid = false;

    static PairingKey fromPassword(const std::string& password);
    //! From 32 hex digits (BBR_PAIRING_KEY); invalid if malformed
    static PairingKey fromHex(const std::string& hex);
    std::string toHex() const;
    //! First 4 bytes of HMAC(key, "id")
    uint32_t keyID() const;
    bool operator==(const PairingKey& o) const;
    bool operator!=(const PairingKey& o) const { return !(*this == o); }
};

}; // namespace rmt
}; // namespace bb

#endif // BBRCRYPTO_H
