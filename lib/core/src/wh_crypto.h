#pragma once
// Whisper crypto: PBKDF2-HMAC-SHA256 key derivation + AES-256-GCM (96-bit tag) via mbedTLS.
#include <stddef.h>
#include <stdint.h>

namespace wh {

constexpr size_t KEY_LEN = 32;     // AES-256
constexpr size_t NONCE_LEN = 12;   // GCM IV
constexpr size_t TAG_LEN = 12;     // truncated GCM tag (96 bits, NIST SP 800-38D permitted)
constexpr uint32_t KDF_ITERATIONS = 4096;
constexpr size_t MIN_PASSPHRASE = 8;
constexpr size_t MAX_PASSPHRASE = 63;

struct KeyMaterial {
  uint8_t enc[KEY_LEN];   // AES-256-GCM key
  uint16_t netId;         // public network id (in clear in every header) - lets units skip foreign traffic cheaply
  uint8_t fingerprint[4]; // shown on screen so both users can verify they typed the same key
  bool valid;
};

// HMAC-SHA256 (thin wrapper, exposed for tests).
bool hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen, uint8_t out[32]);

// PBKDF2-HMAC-SHA256 implemented on top of HMAC so it is identical on mbedTLS 2.x (ESP32) and 3.x (host).
bool pbkdf2Sha256(const uint8_t* pw, size_t pwLen, const uint8_t* salt, size_t saltLen, uint32_t iterations,
                  uint8_t* out, size_t outLen);

// Derive all key material from a shared passphrase. Returns false if the passphrase is too short/long.
bool deriveKeyMaterial(const char* passphrase, KeyMaterial& out);

// Format fingerprint as "ABCD-1234" (needs 10 bytes).
void formatFingerprint(const uint8_t fp[4], char* out);

// AES-256-GCM. Output ciphertext has the same length as plaintext; tag is TAG_LEN bytes.
bool aeadSeal(const uint8_t key[KEY_LEN], const uint8_t nonce[NONCE_LEN], const uint8_t* aad, size_t aadLen,
              const uint8_t* pt, size_t ptLen, uint8_t* ct, uint8_t tag[TAG_LEN]);
// Returns false if authentication fails (no plaintext is released in that case).
bool aeadOpen(const uint8_t key[KEY_LEN], const uint8_t nonce[NONCE_LEN], const uint8_t* aad, size_t aadLen,
              const uint8_t* ct, size_t ctLen, const uint8_t tag[TAG_LEN], uint8_t* pt);

// Constant-time compare.
bool ctEqual(const uint8_t* a, const uint8_t* b, size_t n);
// Best-effort memory wipe.
void secureZero(void* p, size_t n);

}  // namespace wh
