#ifndef NYX_CRYPTO_H
#define NYX_CRYPTO_H

#include <stdint.h>
#include <stddef.h>

#define CRYPTO_SHA256_LEN   32
#define CRYPTO_KEY_LEN      32
#define CRYPTO_SALT_LEN     16
#define CRYPTO_NONCE_LEN    12
#define CRYPTO_TAG_LEN      32
#define CRYPTO_PBKDF2_ROUNDS 2048U

/* Authenticated Nyx Vault binary format (NYXVLT01, Encrypt-then-MAC) */
#define NYX_VAULT_MAGIC     "NYXVLT01"
#define NYX_VAULT_VERSION   1U
#define NYX_VAULT_HDR_LEN   (8U + 2U + 2U + CRYPTO_SALT_LEN + CRYPTO_NONCE_LEN + 4U) /* 44 bytes */

void crypto_memzero(void *buf, size_t len);
int  crypto_ct_equal(const void *a, const void *b, size_t len);

/* Best-effort entropy (RDRAND if present + RDTSC + PIT ticks + jitter). */
void crypto_entropy_bytes(uint8_t *out, size_t len);
const char *crypto_entropy_source(void);

/* FIPS 180-4 SHA-256 */
void sha256(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA256_LEN]);

/* RFC 2104 HMAC-SHA256 */
void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[CRYPTO_SHA256_LEN]);

/* PBKDF2-HMAC-SHA256 (32-byte derived key) */
void pbkdf2_sha256(const uint8_t *pass, size_t pass_len,
                   const uint8_t *salt, size_t salt_len,
                   uint32_t rounds, uint8_t out_key[CRYPTO_KEY_LEN]);

/* RFC 8439 ChaCha20 stream cipher (XOR in-place or out) */
void chacha20_xor(const uint8_t key[CRYPTO_KEY_LEN],
                  const uint8_t nonce[CRYPTO_NONCE_LEN],
                  uint32_t counter,
                  const uint8_t *in, uint8_t *out, size_t len);

/* Authenticated Encrypt-then-MAC envelope helpers (NYXVLT01) */
int vault_seal(const uint8_t *pass, size_t pass_len,
               uint16_t entry_count,
               const uint8_t *plaintext, size_t pt_len,
               uint8_t *out_blob, size_t out_cap, size_t *out_len);

/* Returns 0 on success, -1 invalid format, -2 authentication failed (wrong key/tampered). */
int vault_open(const uint8_t *pass, size_t pass_len,
               const uint8_t *blob, size_t blob_len,
               uint16_t *out_entry_count,
               uint8_t *out_pt, size_t out_cap, size_t *out_len);

/* Boot-time Known-Answer Self-Tests (SHA-256, HMAC-SHA256, ChaCha20). */
int crypto_selftest(void);

#endif /* NYX_CRYPTO_H */
