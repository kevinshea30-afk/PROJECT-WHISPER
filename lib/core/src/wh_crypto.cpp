#include "wh_crypto.h"

#include <stdio.h>
#include <string.h>

#include "mbedtls/gcm.h"
#include "mbedtls/md.h"

namespace wh {

static const char KDF_SALT[] = "WHISPER/v1/kdf";

bool hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen, uint8_t out[32]) {
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!info) return false;
  return mbedtls_md_hmac(info, key, keyLen, msg, msgLen, out) == 0;
}

bool pbkdf2Sha256(const uint8_t* pw, size_t pwLen, const uint8_t* salt, size_t saltLen, uint32_t iterations,
                  uint8_t* out, size_t outLen) {
  if (iterations == 0 || saltLen > 64) return false;
  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!info) return false;
  mbedtls_md_context_t ctx;
  mbedtls_md_init(&ctx);
  bool ok = mbedtls_md_setup(&ctx, info, 1) == 0 && mbedtls_md_hmac_starts(&ctx, pw, pwLen) == 0;
  uint8_t block[64 + 4];
  uint8_t u[32], t[32];
  uint32_t blockIndex = 1;
  size_t done = 0;
  while (ok && done < outLen) {
    memcpy(block, salt, saltLen);
    block[saltLen + 0] = (uint8_t)(blockIndex >> 24);
    block[saltLen + 1] = (uint8_t)(blockIndex >> 16);
    block[saltLen + 2] = (uint8_t)(blockIndex >> 8);
    block[saltLen + 3] = (uint8_t)(blockIndex);
    ok = mbedtls_md_hmac_reset(&ctx) == 0 && mbedtls_md_hmac_update(&ctx, block, saltLen + 4) == 0 &&
         mbedtls_md_hmac_finish(&ctx, u) == 0;
    memcpy(t, u, 32);
    for (uint32_t i = 1; ok && i < iterations; i++) {
      ok = mbedtls_md_hmac_reset(&ctx) == 0 && mbedtls_md_hmac_update(&ctx, u, 32) == 0 &&
           mbedtls_md_hmac_finish(&ctx, u) == 0;
      for (int j = 0; j < 32; j++) t[j] ^= u[j];
    }
    size_t take = (outLen - done) < 32 ? (outLen - done) : 32;
    memcpy(out + done, t, take);
    done += take;
    blockIndex++;
  }
  mbedtls_md_free(&ctx);
  secureZero(u, sizeof u);
  secureZero(t, sizeof t);
  return ok;
}

bool deriveKeyMaterial(const char* passphrase, KeyMaterial& out) {
  memset(&out, 0, sizeof out);
  if (!passphrase) return false;
  size_t n = strlen(passphrase);
  if (n < MIN_PASSPHRASE || n > MAX_PASSPHRASE) return false;
  uint8_t master[32];
  if (!pbkdf2Sha256((const uint8_t*)passphrase, n, (const uint8_t*)KDF_SALT, sizeof(KDF_SALT) - 1, KDF_ITERATIONS,
                    master, sizeof master))
    return false;
  uint8_t tmp[32];
  bool ok = hmacSha256(master, 32, (const uint8_t*)"enc", 3, out.enc);
  ok = ok && hmacSha256(master, 32, (const uint8_t*)"net", 3, tmp);
  if (ok) out.netId = (uint16_t)((tmp[0] << 8) | tmp[1]);
  ok = ok && hmacSha256(master, 32, (const uint8_t*)"fpr", 3, tmp);
  if (ok) memcpy(out.fingerprint, tmp, 4);
  secureZero(master, sizeof master);
  secureZero(tmp, sizeof tmp);
  out.valid = ok;
  if (!ok) secureZero(&out, sizeof out);
  return ok;
}

void formatFingerprint(const uint8_t fp[4], char* out) {
  snprintf(out, 10, "%02X%02X-%02X%02X", fp[0], fp[1], fp[2], fp[3]);
}

bool aeadSeal(const uint8_t key[KEY_LEN], const uint8_t nonce[NONCE_LEN], const uint8_t* aad, size_t aadLen,
              const uint8_t* pt, size_t ptLen, uint8_t* ct, uint8_t tag[TAG_LEN]) {
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, KEY_LEN * 8) == 0 &&
            mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, ptLen, nonce, NONCE_LEN, aad, aadLen, pt, ct, TAG_LEN,
                                      tag) == 0;
  mbedtls_gcm_free(&g);
  return ok;
}

bool aeadOpen(const uint8_t key[KEY_LEN], const uint8_t nonce[NONCE_LEN], const uint8_t* aad, size_t aadLen,
              const uint8_t* ct, size_t ctLen, const uint8_t tag[TAG_LEN], uint8_t* pt) {
  mbedtls_gcm_context g;
  mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, KEY_LEN * 8) == 0 &&
            mbedtls_gcm_auth_decrypt(&g, ctLen, nonce, NONCE_LEN, aad, aadLen, tag, TAG_LEN, ct, pt) == 0;
  mbedtls_gcm_free(&g);
  if (!ok && ctLen) secureZero(pt, ctLen);
  return ok;
}

bool ctEqual(const uint8_t* a, const uint8_t* b, size_t n) {
  uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= (uint8_t)(a[i] ^ b[i]);
  return d == 0;
}

void secureZero(void* p, size_t n) {
  volatile uint8_t* v = (volatile uint8_t*)p;
  while (n--) *v++ = 0;
}

}  // namespace wh
