#include "crypto.h"
#include "idt.h"

extern void *memcpy(void *restrict dest, const void *restrict src, size_t n);
extern void *memset(void *s, int c, size_t n);

static inline uint32_t rotl32(uint32_t x, int n) {
    return (x << n) | (x >> (32 - n));
}

static inline uint32_t rotr32(uint32_t x, int n) {
    return (x >> n) | (x << (32 - n));
}

static inline uint32_t load_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | ((uint32_t)p[3]);
}

static inline void store_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);  p[3] = (uint8_t)(v);
}

static inline uint32_t load_le32(const uint8_t *p) {
    return ((uint32_t)p[0])       | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void store_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v);       p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

void crypto_memzero(void *buf, size_t len) {
    volatile uint8_t *p = (volatile uint8_t *)buf;
    while (len--) {
        *p++ = 0;
    }
}

int crypto_ct_equal(const void *a, const void *b, size_t len) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) {
        diff |= (uint8_t)(pa[i] ^ pb[i]);
    }
    return (diff == 0) ? 1 : 0;
}

/* --------------------------------------------------------------------------
 * Entropy helper (RDRAND if CPUID says supported + RDTSC + PIT ticks)
 * -------------------------------------------------------------------------- */

static int g_has_rdrand = -1;
static uint64_t g_entropy_seq = 0x9E3779B97F4A7C15ULL;

static int cpu_has_rdrand(void) {
    if (g_has_rdrand >= 0) return g_has_rdrand;
    uint32_t a = 1, b = 0, c = 0, d = 0;
    __asm__ volatile ("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    g_has_rdrand = (c & (1U << 30)) ? 1 : 0;
    return g_has_rdrand;
}

static uint64_t read_rdtsc(void) {
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    return ((uint64_t)hi << 32) | lo;
}

static int try_rdrand64(uint64_t *out) {
    if (!cpu_has_rdrand()) return 0;
    uint8_t ok = 0;
    uint64_t val = 0;
    for (int i = 0; i < 8; i++) {
        __asm__ volatile (".byte 0x48, 0x0f, 0xc7, 0xf0; setc %1"
                          : "=a"(val), "=qm"(ok) : : "cc");
        if (ok) { *out = val; return 1; }
    }
    return 0;
}

const char *crypto_entropy_source(void) {
    return cpu_has_rdrand() ? "RDRAND+RDTSC+PIT" : "RDTSC+PIT (best-effort, non-TRNG)";
}

void crypto_entropy_bytes(uint8_t *out, size_t len) {
    uint8_t seed[32];
    uint64_t ts = read_rdtsc();
    uint64_t tk = pit_get_ticks();
    uint64_t hw = 0;
    (void)try_rdrand64(&hw);
    uint64_t st = (uint64_t)(uintptr_t)&seed;
    g_entropy_seq = g_entropy_seq * 6364136223846793005ULL + (ts ^ tk ^ hw ^ st);

    for (size_t i = 0; i < 8; i++) {
        seed[i]      = (uint8_t)(ts >> (i * 8));
        seed[8 + i]  = (uint8_t)(tk >> (i * 8));
        seed[16 + i] = (uint8_t)(hw >> (i * 8));
        seed[24 + i] = (uint8_t)(g_entropy_seq >> (i * 8));
    }

    uint8_t block[CRYPTO_SHA256_LEN];
    size_t pos = 0;
    uint32_t ctr = 0;
    while (pos < len) {
        uint8_t mix[36];
        memcpy(mix, seed, 32);
        store_be32(mix + 32, ctr++);
        sha256(mix, sizeof(mix), block);
        size_t take = (len - pos > CRYPTO_SHA256_LEN) ? CRYPTO_SHA256_LEN : (len - pos);
        memcpy(out + pos, block, take);
        pos += take;
    }
    crypto_memzero(seed, sizeof(seed));
    crypto_memzero(block, sizeof(block));
}

/* --------------------------------------------------------------------------
 * FIPS 180-4 SHA-256
 * -------------------------------------------------------------------------- */

static const uint32_t g_sha256_k[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

typedef struct {
    uint32_t h[8];
    uint64_t total_len;
    uint8_t  buf[64];
    size_t   buf_len;
} sha256_ctx_t;

static void sha256_transform(sha256_ctx_t *ctx, const uint8_t block[64]) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = load_be32(block + i * 4);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19)  ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = ctx->h[0], b = ctx->h[1], c = ctx->h[2], d = ctx->h[3];
    uint32_t e = ctx->h[4], f = ctx->h[5], g = ctx->h[6], h = ctx->h[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + g_sha256_k[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    ctx->h[0] += a; ctx->h[1] += b; ctx->h[2] += c; ctx->h[3] += d;
    ctx->h[4] += e; ctx->h[5] += f; ctx->h[6] += g; ctx->h[7] += h;
}

static void sha256_init(sha256_ctx_t *ctx) {
    ctx->h[0] = 0x6a09e667U; ctx->h[1] = 0xbb67ae85U;
    ctx->h[2] = 0x3c6ef372U; ctx->h[3] = 0xa54ff53aU;
    ctx->h[4] = 0x510e527fU; ctx->h[5] = 0x9b05688cU;
    ctx->h[6] = 0x1f83d9abU; ctx->h[7] = 0x5be0cd19U;
    ctx->total_len = 0;
    ctx->buf_len   = 0;
}

static void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, size_t len) {
    ctx->total_len += len;
    while (len > 0) {
        size_t take = 64 - ctx->buf_len;
        if (take > len) take = len;
        memcpy(ctx->buf + ctx->buf_len, data, take);
        ctx->buf_len += take;
        data += take;
        len  -= take;
        if (ctx->buf_len == 64) {
            sha256_transform(ctx, ctx->buf);
            ctx->buf_len = 0;
        }
    }
}

static void sha256_final(sha256_ctx_t *ctx, uint8_t out[CRYPTO_SHA256_LEN]) {
    uint64_t bit_len = ctx->total_len * 8ULL;
    ctx->buf[ctx->buf_len++] = 0x80;
    if (ctx->buf_len > 56) {
        while (ctx->buf_len < 64) ctx->buf[ctx->buf_len++] = 0;
        sha256_transform(ctx, ctx->buf);
        ctx->buf_len = 0;
    }
    while (ctx->buf_len < 56) ctx->buf[ctx->buf_len++] = 0;
    for (int i = 0; i < 8; i++) {
        ctx->buf[56 + i] = (uint8_t)(bit_len >> (56 - i * 8));
    }
    sha256_transform(ctx, ctx->buf);
    for (int i = 0; i < 8; i++) store_be32(out + i * 4, ctx->h[i]);
    crypto_memzero(ctx, sizeof(*ctx));
}

void sha256(const uint8_t *data, size_t len, uint8_t out[CRYPTO_SHA256_LEN]) {
    sha256_ctx_t ctx;
    sha256_init(&ctx);
    if (data && len > 0) sha256_update(&ctx, data, len);
    sha256_final(&ctx, out);
}

/* --------------------------------------------------------------------------
 * RFC 2104 HMAC-SHA256
 * -------------------------------------------------------------------------- */

void hmac_sha256(const uint8_t *key, size_t key_len,
                 const uint8_t *msg, size_t msg_len,
                 uint8_t out[CRYPTO_SHA256_LEN]) {
    uint8_t kpad[64];
    memset(kpad, 0, sizeof(kpad));
    if (key && key_len > 64) {
        sha256(key, key_len, kpad);
    } else if (key && key_len > 0) {
        memcpy(kpad, key, key_len);
    }

    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) {
        ipad[i] = (uint8_t)(kpad[i] ^ 0x36);
        opad[i] = (uint8_t)(kpad[i] ^ 0x5c);
    }

    uint8_t inner[CRYPTO_SHA256_LEN];
    sha256_ctx_t ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, ipad, 64);
    if (msg && msg_len > 0) sha256_update(&ctx, msg, msg_len);
    sha256_final(&ctx, inner);

    sha256_init(&ctx);
    sha256_update(&ctx, opad, 64);
    sha256_update(&ctx, inner, CRYPTO_SHA256_LEN);
    sha256_final(&ctx, out);

    crypto_memzero(kpad, sizeof(kpad));
    crypto_memzero(ipad, sizeof(ipad));
    crypto_memzero(opad, sizeof(opad));
    crypto_memzero(inner, sizeof(inner));
}

/* --------------------------------------------------------------------------
 * PBKDF2-HMAC-SHA256 (1-block 32-byte output)
 * -------------------------------------------------------------------------- */

void pbkdf2_sha256(const uint8_t *pass, size_t pass_len,
                   const uint8_t *salt, size_t salt_len,
                   uint32_t rounds, uint8_t out_key[CRYPTO_KEY_LEN]) {
    uint8_t sblk[CRYPTO_SALT_LEN + 4];
    if (salt_len > CRYPTO_SALT_LEN) salt_len = CRYPTO_SALT_LEN;
    if (salt && salt_len > 0) memcpy(sblk, salt, salt_len);
    store_be32(sblk + salt_len, 1U);

    uint8_t u[CRYPTO_SHA256_LEN];
    uint8_t t[CRYPTO_SHA256_LEN];
    hmac_sha256(pass, pass_len, sblk, salt_len + 4, u);
    memcpy(t, u, CRYPTO_SHA256_LEN);

    for (uint32_t r = 1; r < rounds; r++) {
        uint8_t next[CRYPTO_SHA256_LEN];
        hmac_sha256(pass, pass_len, u, CRYPTO_SHA256_LEN, next);
        memcpy(u, next, CRYPTO_SHA256_LEN);
        for (int i = 0; i < CRYPTO_SHA256_LEN; i++) t[i] ^= u[i];
        crypto_memzero(next, sizeof(next));
    }

    memcpy(out_key, t, CRYPTO_KEY_LEN);
    crypto_memzero(u, sizeof(u));
    crypto_memzero(t, sizeof(t));
}

/* --------------------------------------------------------------------------
 * RFC 8439 ChaCha20
 * -------------------------------------------------------------------------- */

#define QROUND(a, b, c, d) \
    a += b; d ^= a; d = rotl32(d, 16); \
    c += d; b ^= c; b = rotl32(b, 12); \
    a += b; d ^= a; d = rotl32(d, 8);  \
    c += d; b ^= c; b = rotl32(b, 7);

static void chacha20_block(const uint8_t key[32], const uint8_t nonce[12],
                           uint32_t counter, uint8_t out[64]) {
    uint32_t st[16];
    st[0] = 0x61707865U; st[1] = 0x3320646eU;
    st[2] = 0x79622d32U; st[3] = 0x6b206574U;
    for (int i = 0; i < 8; i++) st[4 + i] = load_le32(key + i * 4);
    st[12] = counter;
    st[13] = load_le32(nonce + 0);
    st[14] = load_le32(nonce + 4);
    st[15] = load_le32(nonce + 8);

    uint32_t w[16];
    for (int i = 0; i < 16; i++) w[i] = st[i];

    for (int r = 0; r < 10; r++) {
        QROUND(w[0], w[4], w[8],  w[12]);
        QROUND(w[1], w[5], w[9],  w[13]);
        QROUND(w[2], w[6], w[10], w[14]);
        QROUND(w[3], w[7], w[11], w[15]);
        QROUND(w[0], w[5], w[10], w[15]);
        QROUND(w[1], w[6], w[11], w[12]);
        QROUND(w[2], w[7], w[8],  w[13]);
        QROUND(w[3], w[4], w[9],  w[14]);
    }

    for (int i = 0; i < 16; i++) store_le32(out + i * 4, w[i] + st[i]);
    crypto_memzero(w, sizeof(w));
    crypto_memzero(st, sizeof(st));
}

void chacha20_xor(const uint8_t key[CRYPTO_KEY_LEN],
                  const uint8_t nonce[CRYPTO_NONCE_LEN],
                  uint32_t counter,
                  const uint8_t *in, uint8_t *out, size_t len) {
    uint8_t ks[64];
    size_t pos = 0;
    while (pos < len) {
        chacha20_block(key, nonce, counter++, ks);
        size_t take = (len - pos > 64) ? 64 : (len - pos);
        for (size_t i = 0; i < take; i++) out[pos + i] = (uint8_t)(in[pos + i] ^ ks[i]);
        pos += take;
    }
    crypto_memzero(ks, sizeof(ks));
}

/* --------------------------------------------------------------------------
 * Authenticated Vault Envelope (NYXVLT01, Encrypt-then-MAC)
 * Layout: magic(8) | version(2) | count(2) | salt(16) | nonce(12) | len(4) | ct(len) | tag(32)
 * -------------------------------------------------------------------------- */

static void derive_enc_mac_keys(const uint8_t *pass, size_t pass_len,
                                const uint8_t salt[CRYPTO_SALT_LEN],
                                uint8_t enc_key[CRYPTO_KEY_LEN],
                                uint8_t mac_key[CRYPTO_KEY_LEN]) {
    uint8_t master[CRYPTO_KEY_LEN];
    pbkdf2_sha256(pass, pass_len, salt, CRYPTO_SALT_LEN, CRYPTO_PBKDF2_ROUNDS, master);
    static const uint8_t enc_lbl[3] = { 'E', 'N', 'C' };
    static const uint8_t mac_lbl[3] = { 'M', 'A', 'C' };
    hmac_sha256(master, CRYPTO_KEY_LEN, enc_lbl, sizeof(enc_lbl), enc_key);
    hmac_sha256(master, CRYPTO_KEY_LEN, mac_lbl, sizeof(mac_lbl), mac_key);
    crypto_memzero(master, sizeof(master));
}

int vault_seal(const uint8_t *pass, size_t pass_len,
               uint16_t entry_count,
               const uint8_t *plaintext, size_t pt_len,
               uint8_t *out_blob, size_t out_cap, size_t *out_len) {
    size_t need = NYX_VAULT_HDR_LEN + pt_len + CRYPTO_TAG_LEN;
    if (!out_blob || need > out_cap) return -1;

    uint8_t salt[CRYPTO_SALT_LEN];
    uint8_t nonce[CRYPTO_NONCE_LEN];
    crypto_entropy_bytes(salt, sizeof(salt));
    crypto_entropy_bytes(nonce, sizeof(nonce));

    memcpy(out_blob, NYX_VAULT_MAGIC, 8);
    out_blob[8]  = (uint8_t)(NYX_VAULT_VERSION & 0xFF);
    out_blob[9]  = (uint8_t)(NYX_VAULT_VERSION >> 8);
    out_blob[10] = (uint8_t)(entry_count & 0xFF);
    out_blob[11] = (uint8_t)(entry_count >> 8);
    memcpy(out_blob + 12, salt, CRYPTO_SALT_LEN);
    memcpy(out_blob + 28, nonce, CRYPTO_NONCE_LEN);
    store_le32(out_blob + 40, (uint32_t)pt_len);

    uint8_t enc_key[CRYPTO_KEY_LEN], mac_key[CRYPTO_KEY_LEN];
    derive_enc_mac_keys(pass, pass_len, salt, enc_key, mac_key);

    if (pt_len > 0 && plaintext) {
        chacha20_xor(enc_key, nonce, 1U, plaintext, out_blob + NYX_VAULT_HDR_LEN, pt_len);
    }

    hmac_sha256(mac_key, CRYPTO_KEY_LEN,
                out_blob, NYX_VAULT_HDR_LEN + pt_len,
                out_blob + NYX_VAULT_HDR_LEN + pt_len);

    crypto_memzero(enc_key, sizeof(enc_key));
    crypto_memzero(mac_key, sizeof(mac_key));
    if (out_len) *out_len = need;
    return 0;
}

int vault_open(const uint8_t *pass, size_t pass_len,
               const uint8_t *blob, size_t blob_len,
               uint16_t *out_entry_count,
               uint8_t *out_pt, size_t out_cap, size_t *out_len) {
    if (!blob || blob_len < NYX_VAULT_HDR_LEN + CRYPTO_TAG_LEN) return -1;
    if (!crypto_ct_equal(blob, NYX_VAULT_MAGIC, 8)) return -1;

    uint16_t ver = (uint16_t)blob[8] | ((uint16_t)blob[9] << 8);
    if (ver != NYX_VAULT_VERSION) return -1;
    uint16_t count = (uint16_t)blob[10] | ((uint16_t)blob[11] << 8);
    uint32_t ct_len = load_le32(blob + 40);
    if ((size_t)NYX_VAULT_HDR_LEN + ct_len + CRYPTO_TAG_LEN != blob_len) return -1;
    if (ct_len > out_cap) return -1;

    const uint8_t *salt  = blob + 12;
    const uint8_t *nonce = blob + 28;
    const uint8_t *ct    = blob + NYX_VAULT_HDR_LEN;
    const uint8_t *tag   = ct + ct_len;

    uint8_t enc_key[CRYPTO_KEY_LEN], mac_key[CRYPTO_KEY_LEN];
    derive_enc_mac_keys(pass, pass_len, salt, enc_key, mac_key);

    uint8_t calc[CRYPTO_TAG_LEN];
    hmac_sha256(mac_key, CRYPTO_KEY_LEN, blob, NYX_VAULT_HDR_LEN + ct_len, calc);

    int ok = crypto_ct_equal(calc, tag, CRYPTO_TAG_LEN);
    crypto_memzero(calc, sizeof(calc));
    crypto_memzero(mac_key, sizeof(mac_key));

    if (!ok) {
        crypto_memzero(enc_key, sizeof(enc_key));
        return -2; /* Authentication failed (wrong passphrase or tampered) */
    }

    if (ct_len > 0 && out_pt) {
        chacha20_xor(enc_key, nonce, 1U, ct, out_pt, ct_len);
    }
    crypto_memzero(enc_key, sizeof(enc_key));
    if (out_entry_count) *out_entry_count = count;
    if (out_len) *out_len = ct_len;
    return 0;
}

/* --------------------------------------------------------------------------
 * Boot-Time Known-Answer Self-Tests (KAT)
 * -------------------------------------------------------------------------- */

int crypto_selftest(void) {
    /* 1. SHA-256("abc") FIPS 180-4 */
    static const uint8_t exp_sha[32] = {
        0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea,
        0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
        0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c,
        0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad
    };
    uint8_t got_sha[32];
    sha256((const uint8_t *)"abc", 3, got_sha);
    if (!crypto_ct_equal(got_sha, exp_sha, 32)) return -1;

    /* 2. HMAC-SHA256 RFC 4231 Test Case 1 */
    uint8_t hk[20];
    memset(hk, 0x0b, 20);
    static const uint8_t exp_hmac[32] = {
        0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53,
        0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
        0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7,
        0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7
    };
    uint8_t got_hmac[32];
    hmac_sha256(hk, 20, (const uint8_t *)"Hi There", 8, got_hmac);
    if (!crypto_ct_equal(got_hmac, exp_hmac, 32)) return -2;

    /* 3. ChaCha20 RFC 8439 Section 2.4.2 (first 16 bytes of ciphertext) */
    uint8_t ck[32];
    for (int i = 0; i < 32; i++) ck[i] = (uint8_t)i;
    static const uint8_t cn[12] = {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4a, 0x00, 0x00, 0x00, 0x00
    };
    static const uint8_t pt16[17] = "Ladies and Gentl";
    static const uint8_t exp_ct16[16] = {
        0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80,
        0x41, 0xba, 0x07, 0x28, 0xdd, 0x0d, 0x69, 0x81
    };
    uint8_t got_ct16[16];
    chacha20_xor(ck, cn, 1U, pt16, got_ct16, 16);
    if (!crypto_ct_equal(got_ct16, exp_ct16, 16)) return -3;

    return 0;
}
