/* Прості (не найшвидші) реалізації; перевірені стандартними векторами у tests/test_crypto.c. */
#include "crypto.h"
#include "klib.h"

/* ================= SHA-1 / HMAC ================= */
static uint32_t rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

static void sha1_block(struct sha1 *s, const uint8_t *p) {
    uint32_t w[80], a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4];
    for (int i = 0; i < 16; i++) w[i] = get32(p + i * 4);
    for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & c) | (~b & d);          k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                   k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                   k = 0xCA62C1D6; }
        uint32_t t = rol(a, 5) + f + e + k + w[i];
        e = d; d = c; c = rol(b, 30); b = a; a = t;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e;
}
void sha1_init(struct sha1 *s) {
    s->h[0] = 0x67452301; s->h[1] = 0xEFCDAB89; s->h[2] = 0x98BADCFE; s->h[3] = 0x10325476; s->h[4] = 0xC3D2E1F0;
    s->len = 0;
}
void sha1_add(struct sha1 *s, const void *data, uint32_t n) {
    const uint8_t *p = data;
    while (n) {
        uint32_t o = s->len & 63, k = 64 - o;
        if (k > n) k = n;
        memcpy(s->buf + o, p, k);
        s->len += k; p += k; n -= k;
        if (!(s->len & 63)) sha1_block(s, s->buf);
    }
}
void sha1_end(struct sha1 *s, uint8_t out[20]) {
    uint32_t bits = s->len * 8, hi = s->len >> 29;
    uint8_t l[8], x = 0x80;
    sha1_add(s, &x, 1);
    x = 0;
    while ((s->len & 63) != 56) sha1_add(s, &x, 1);
    put32(l, hi); put32(l + 4, bits);
    sha1_add(s, l, 8);
    for (int i = 0; i < 5; i++) put32(out + i * 4, s->h[i]);
}
void hmac_sha1(const uint8_t *key, uint32_t klen, const uint8_t *data, uint32_t n, uint8_t out[20]) {
    uint8_t k[64], in[20];
    struct sha1 s;
    memset(k, 0, 64);
    if (klen > 64) { sha1_init(&s); sha1_add(&s, key, klen); sha1_end(&s, k); }
    else memcpy(k, key, klen);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36;
    sha1_init(&s); sha1_add(&s, k, 64); sha1_add(&s, data, n); sha1_end(&s, in);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36 ^ 0x5C;
    sha1_init(&s); sha1_add(&s, k, 64); sha1_add(&s, in, 20); sha1_end(&s, out);
}

/* ================= SHA-256 / HMAC / TLS PRF (для TLS, tls.c) ================= */
static uint32_t ror(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
static const uint32_t sha256_k[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2,
};
static void sha256_block(struct sha256 *s, const uint8_t *p) {
    uint32_t w[64], v[8];
    for (int i = 0; i < 16; i++) w[i] = get32(p + i * 4);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) v[i] = s->h[i];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ror(v[4], 6) ^ ror(v[4], 11) ^ ror(v[4], 25);
        uint32_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint32_t t1 = v[7] + S1 + ch + sha256_k[i] + w[i];
        uint32_t S0 = ror(v[0], 2) ^ ror(v[0], 13) ^ ror(v[0], 22);
        uint32_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        uint32_t t2 = S0 + maj;
        for (int k = 7; k > 0; k--) v[k] = v[k - 1];
        v[4] += t1; v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) s->h[i] += v[i];
}
void sha256_init(struct sha256 *s) {
    static const uint32_t h0[8] = { 0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19 };
    memcpy(s->h, h0, sizeof h0);
    s->len = 0;
}
void sha256_add(struct sha256 *s, const void *data, uint32_t n) {
    const uint8_t *p = data;
    while (n) {
        uint32_t o = (uint32_t)(s->len & 63), k = 64 - o;
        if (k > n) k = n;
        memcpy(s->buf + o, p, k);
        s->len += k; p += k; n -= k;
        if (!(s->len & 63)) sha256_block(s, s->buf);
    }
}
void sha256_end(struct sha256 *s, uint8_t out[32]) {
    uint64_t bits = s->len * 8;
    uint8_t l[8], x = 0x80;
    sha256_add(s, &x, 1);
    x = 0;
    while ((s->len & 63) != 56) sha256_add(s, &x, 1);
    for (int i = 0; i < 8; i++) l[i] = (uint8_t)(bits >> (56 - 8 * i));
    sha256_add(s, l, 8);
    for (int i = 0; i < 8; i++) put32(out + i * 4, s->h[i]);
}
void hmac_sha256(const uint8_t *key, uint32_t klen, const uint8_t *data, uint32_t n, uint8_t out[32]) {
    uint8_t k[64], in[32];
    struct sha256 s;
    memset(k, 0, 64);
    if (klen > 64) { sha256_init(&s); sha256_add(&s, key, klen); sha256_end(&s, k); }
    else memcpy(k, key, klen);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36;
    sha256_init(&s); sha256_add(&s, k, 64); sha256_add(&s, data, n); sha256_end(&s, in);
    for (int i = 0; i < 64; i++) k[i] ^= 0x36 ^ 0x5C;
    sha256_init(&s); sha256_add(&s, k, 64); sha256_add(&s, in, 32); sha256_end(&s, out);
}
void tls_prf(const uint8_t *secret, uint32_t slen, const char *label, const uint8_t *seed, uint32_t seedlen, uint8_t *out, uint32_t outlen) {
    uint8_t s[128];                                    /* S = label+seed: у TLS 1.2 завжди невеликий (випадкові числа по 32 байти) */
    uint8_t buf[32 + 128], a[32];
    uint32_t ll = (uint32_t)strlen(label), sn = ll + seedlen;
    memcpy(s, label, ll); memcpy(s + ll, seed, seedlen);
    hmac_sha256(secret, slen, s, sn, a);                /* A(1) = HMAC(secret, S) */
    while (outlen) {
        uint8_t h[32];
        memcpy(buf, a, 32); memcpy(buf + 32, s, sn);
        hmac_sha256(secret, slen, buf, 32 + sn, h);     /* P_hash: HMAC(secret, A(i) + S) */
        uint32_t k = outlen < 32 ? outlen : 32;
        memcpy(out, h, k);
        out += k; outlen -= k;
        hmac_sha256(secret, slen, a, 32, a);             /* A(i+1) = HMAC(secret, A(i)) */
    }
}

/* ================= SHA-384 (FIPS 180-4; ядро SHA-512, 48-байтний зрізаний вивід) =================
 * Потрібен лише для сертифікатів: багато CA й досі підписують проміжні сертифікати SHA-384 (ecdsa-with-SHA384,
 * sha384WithRSAEncryption), навіть якщо лист - SHA-256/P-256. Константи - дробові частини кубічних коренів
 * перших 80 простих чисел (FIPS 180-4 §4.2.3), тут узяті напряму з цього означення. */
static uint64_t ror64(uint64_t v, int n) { return (v >> n) | (v << (64 - n)); }
static const uint64_t sha384_k[80] = {
    0x428A2F98D728AE22ULL, 0x7137449123EF65CDULL, 0xB5C0FBCFEC4D3B2FULL, 0xE9B5DBA58189DBBCULL,
    0x3956C25BF348B538ULL, 0x59F111F1B605D019ULL, 0x923F82A4AF194F9BULL, 0xAB1C5ED5DA6D8118ULL,
    0xD807AA98A3030242ULL, 0x12835B0145706FBEULL, 0x243185BE4EE4B28CULL, 0x550C7DC3D5FFB4E2ULL,
    0x72BE5D74F27B896FULL, 0x80DEB1FE3B1696B1ULL, 0x9BDC06A725C71235ULL, 0xC19BF174CF692694ULL,
    0xE49B69C19EF14AD2ULL, 0xEFBE4786384F25E3ULL, 0x0FC19DC68B8CD5B5ULL, 0x240CA1CC77AC9C65ULL,
    0x2DE92C6F592B0275ULL, 0x4A7484AA6EA6E483ULL, 0x5CB0A9DCBD41FBD4ULL, 0x76F988DA831153B5ULL,
    0x983E5152EE66DFABULL, 0xA831C66D2DB43210ULL, 0xB00327C898FB213FULL, 0xBF597FC7BEEF0EE4ULL,
    0xC6E00BF33DA88FC2ULL, 0xD5A79147930AA725ULL, 0x06CA6351E003826FULL, 0x142929670A0E6E70ULL,
    0x27B70A8546D22FFCULL, 0x2E1B21385C26C926ULL, 0x4D2C6DFC5AC42AEDULL, 0x53380D139D95B3DFULL,
    0x650A73548BAF63DEULL, 0x766A0ABB3C77B2A8ULL, 0x81C2C92E47EDAEE6ULL, 0x92722C851482353BULL,
    0xA2BFE8A14CF10364ULL, 0xA81A664BBC423001ULL, 0xC24B8B70D0F89791ULL, 0xC76C51A30654BE30ULL,
    0xD192E819D6EF5218ULL, 0xD69906245565A910ULL, 0xF40E35855771202AULL, 0x106AA07032BBD1B8ULL,
    0x19A4C116B8D2D0C8ULL, 0x1E376C085141AB53ULL, 0x2748774CDF8EEB99ULL, 0x34B0BCB5E19B48A8ULL,
    0x391C0CB3C5C95A63ULL, 0x4ED8AA4AE3418ACBULL, 0x5B9CCA4F7763E373ULL, 0x682E6FF3D6B2B8A3ULL,
    0x748F82EE5DEFB2FCULL, 0x78A5636F43172F60ULL, 0x84C87814A1F0AB72ULL, 0x8CC702081A6439ECULL,
    0x90BEFFFA23631E28ULL, 0xA4506CEBDE82BDE9ULL, 0xBEF9A3F7B2C67915ULL, 0xC67178F2E372532BULL,
    0xCA273ECEEA26619CULL, 0xD186B8C721C0C207ULL, 0xEADA7DD6CDE0EB1EULL, 0xF57D4F7FEE6ED178ULL,
    0x06F067AA72176FBAULL, 0x0A637DC5A2C898A6ULL, 0x113F9804BEF90DAEULL, 0x1B710B35131C471BULL,
    0x28DB77F523047D84ULL, 0x32CAAB7B40C72493ULL, 0x3C9EBE0A15C9BEBCULL, 0x431D67C49C100D4CULL,
    0x4CC5D4BECB3E42B6ULL, 0x597F299CFC657E2AULL, 0x5FCB6FAB3AD6FAECULL, 0x6C44198C4A475817ULL,
};
static uint64_t get64(const uint8_t *p) { return ((uint64_t)get32(p) << 32) | get32(p + 4); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)(v >> 32)); put32(p + 4, (uint32_t)v); }

static void sha384_block(struct sha384 *s, const uint8_t *p) {
    uint64_t w[80], v[8];
    for (int i = 0; i < 16; i++) w[i] = get64(p + i * 8);
    for (int i = 16; i < 80; i++) {
        uint64_t s0 = ror64(w[i - 15], 1) ^ ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        uint64_t s1 = ror64(w[i - 2], 19) ^ ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (int i = 0; i < 8; i++) v[i] = s->h[i];
    for (int i = 0; i < 80; i++) {
        uint64_t S1 = ror64(v[4], 14) ^ ror64(v[4], 18) ^ ror64(v[4], 41);
        uint64_t ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
        uint64_t t1 = v[7] + S1 + ch + sha384_k[i] + w[i];
        uint64_t S0 = ror64(v[0], 28) ^ ror64(v[0], 34) ^ ror64(v[0], 39);
        uint64_t maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
        uint64_t t2 = S0 + maj;
        for (int k = 7; k > 0; k--) v[k] = v[k - 1];
        v[4] += t1; v[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) s->h[i] += v[i];
}
void sha384_init(struct sha384 *s) {
    static const uint64_t h0[8] = {
        0xCBBB9D5DC1059ED8ULL, 0x629A292A367CD507ULL, 0x9159015A3070DD17ULL, 0x152FECD8F70E5939ULL,
        0x67332667FFC00B31ULL, 0x8EB44A8768581511ULL, 0xDB0C2E0D64F98FA7ULL, 0x47B5481DBEFA4FA4ULL,
    };
    memcpy(s->h, h0, sizeof h0);
    s->lenlo = s->lenhi = 0;
}
void sha384_add(struct sha384 *s, const void *data, uint32_t n) {
    const uint8_t *p = data;
    while (n) {
        uint32_t o = (uint32_t)(s->lenlo & 127), k = 128 - o;
        if (k > n) k = n;
        memcpy(s->buf + o, p, k);
        if ((s->lenlo += k) < k) s->lenhi++;             /* перенос за межі 64 біт (теоретичний - для коректності) */
        p += k; n -= k;
        if (!(s->lenlo & 127)) sha384_block(s, s->buf);
    }
}
void sha384_end(struct sha384 *s, uint8_t out[48]) {
    uint64_t bitslo = s->lenlo << 3, bitshi = (s->lenhi << 3) | (s->lenlo >> 61);
    uint8_t x = 0x80;
    sha384_add(s, &x, 1);
    x = 0;
    while ((s->lenlo & 127) != 112) sha384_add(s, &x, 1);   /* лишити 16 байт для довжини (128-16=112) */
    uint8_t l[16];
    put64(l, bitshi); put64(l + 8, bitslo);
    sha384_add(s, l, 16);
    for (int i = 0; i < 6; i++) put64(out + i * 8, s->h[i]);     /* SHA-384: лише перші 6 слів (48 байт) */
}

void pbkdf2_start(struct pbkdf2 *p, const char *pass, const uint8_t *ssid, uint32_t ssid_len) {
    memset(p, 0, sizeof *p);
    ks_cpy(p->pass, pass, sizeof p->pass);
    p->ssid_len = ssid_len > 32 ? 32 : ssid_len;
    memcpy(p->ssid, ssid, p->ssid_len);
}
int pbkdf2_step(struct pbkdf2 *p, int iterations) {
    const uint8_t *key = (const uint8_t *)p->pass;
    uint32_t klen = (uint32_t)strlen(p->pass);
    while (iterations-- > 0 && p->block < 2) {
        if (p->iter == 0) {
            put32(p->ssid + p->ssid_len, p->block + 1);
            hmac_sha1(key, klen, p->ssid, p->ssid_len + 4, p->u);
            memcpy(p->t, p->u, 20);
        } else {
            uint8_t nu[20];
            hmac_sha1(key, klen, p->u, 20, nu);
            memcpy(p->u, nu, 20);
            for (int i = 0; i < 20; i++) p->t[i] ^= p->u[i];
        }
        if (++p->iter == 4096) { memcpy(p->out + 20 * p->block, p->t, 20); p->block++; p->iter = 0; }
    }
    return p->block == 2;
}

void wpa_prf(const uint8_t *key, uint32_t klen, const char *label, const uint8_t *data, uint32_t n, uint8_t *out, uint32_t outlen) {
    uint8_t buf[128], h[20];
    uint32_t l = (uint32_t)strlen(label);
    if (l + n + 2 > sizeof buf) return;
    memcpy(buf, label, l); buf[l] = 0;
    memcpy(buf + l + 1, data, n);
    for (uint8_t i = 0; outlen; i++) {
        uint32_t k = outlen < 20 ? outlen : 20;
        buf[l + 1 + n] = i;
        hmac_sha1(key, klen, buf, l + n + 2, h);
        memcpy(out, h, k);
        out += k; outlen -= k;
    }
}

/* ================= AES-128 ================= */
static uint8_t sbox[256], inv[256];
static int tables = 0;

static uint8_t xt(uint8_t v) { return (uint8_t)((v << 1) ^ ((v & 0x80) ? 0x1B : 0)); }
static uint8_t mul(uint8_t a, uint8_t b) { uint8_t r = 0; while (b) { if (b & 1) r ^= a; a = xt(a); b >>= 1; } return r; }
static void aes_tables(void) {                         /* S-блок обчислюємо, а не зберігаємо */
    uint8_t p = 1, q = 1;
    do {
        p = (uint8_t)(p ^ xt(p));                      /* p *= 3 */
        q ^= (uint8_t)(q << 1); q ^= (uint8_t)(q << 2); q ^= (uint8_t)(q << 4);        /* q /= 3 */
        if (q & 0x80) q ^= 0x09;
        uint8_t x = (uint8_t)(q ^ (q << 1 | q >> 7) ^ (q << 2 | q >> 6) ^ (q << 3 | q >> 5) ^ (q << 4 | q >> 4));
        sbox[p] = x ^ 0x63;
    } while (p != 1);
    sbox[0] = 0x63;
    for (int i = 0; i < 256; i++) inv[sbox[i]] = (uint8_t)i;
    tables = 1;
}
void aes_key(struct aes128 *a, const uint8_t key[16]) {
    if (!tables) aes_tables();
    memcpy(a->rk, key, 16);
    uint8_t rc = 1;
    for (int i = 16; i < 176; i += 4) {
        uint8_t t[4];
        memcpy(t, a->rk + i - 4, 4);
        if (i % 16 == 0) {
            uint8_t x = t[0];
            t[0] = sbox[t[1]] ^ rc; t[1] = sbox[t[2]]; t[2] = sbox[t[3]]; t[3] = sbox[x];
            rc = xt(rc);
        }
        for (int k = 0; k < 4; k++) a->rk[i + k] = a->rk[i - 16 + k] ^ t[k];
    }
}
void aes_enc(const struct aes128 *a, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ a->rk[i];
    for (int r = 1; r <= 10; r++) {
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++) t[c * 4 + k] = sbox[s[((c + k) & 3) * 4 + k]];
        for (int c = 0; c < 4 && r < 10; c++) {
            uint8_t *q = t + c * 4, x = q[0] ^ q[1] ^ q[2] ^ q[3], q0 = q[0];
            q[0] ^= x ^ xt(q[0] ^ q[1]); q[1] ^= x ^ xt(q[1] ^ q[2]);
            q[2] ^= x ^ xt(q[2] ^ q[3]); q[3] ^= x ^ xt(q[3] ^ q0);
        }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ a->rk[r * 16 + i];
    }
    memcpy(out, s, 16);
}
void aes_dec(const struct aes128 *a, const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = in[i] ^ a->rk[160 + i];
    for (int r = 9; r >= 0; r--) {
        for (int c = 0; c < 4; c++)
            for (int k = 0; k < 4; k++) t[((c + k) & 3) * 4 + k] = inv[s[c * 4 + k]];
        for (int i = 0; i < 16; i++) t[i] ^= a->rk[r * 16 + i];
        for (int c = 0; c < 4 && r > 0; c++) {
            uint8_t q[4];
            memcpy(q, t + c * 4, 4);
            for (int k = 0; k < 4; k++)
                t[c * 4 + k] = mul(q[k], 14) ^ mul(q[(k + 1) & 3], 11) ^ mul(q[(k + 2) & 3], 13) ^ mul(q[(k + 3) & 3], 9);
        }
        memcpy(s, t, 16);
    }
    memcpy(out, s, 16);
}

/* RFC 3394 */
void aes_wrap(const uint8_t kek[16], const uint8_t *in, uint32_t n, uint8_t *out) {
    struct aes128 k; uint8_t b[16];
    aes_key(&k, kek);
    memset(b, 0xA6, 8);
    memmove(out + 8, in, n);
    uint32_t t = 0;
    for (int j = 0; j < 6; j++)
        for (uint32_t i = 8; i <= n; i += 8) {
            memcpy(b + 8, out + i, 8);
            aes_enc(&k, b, b);
            put32(b + 4, get32(b + 4) ^ ++t);
            memcpy(out + i, b + 8, 8);
        }
    memcpy(out, b, 8);
}
int aes_unwrap(const uint8_t kek[16], const uint8_t *in, uint32_t n, uint8_t *out) {
    struct aes128 k; uint8_t b[16], bad = 0;
    if (n < 16 || n % 8) return -1;
    aes_key(&k, kek);
    memcpy(b, in, 8);
    n -= 8;
    memmove(out, in + 8, n);
    uint32_t t = 6 * (n / 8);
    for (int j = 0; j < 6; j++)
        for (uint32_t i = n; i; i -= 8) {
            put32(b + 4, get32(b + 4) ^ t--);
            memcpy(b + 8, out + i - 8, 8);
            aes_dec(&k, b, b);
            memcpy(out + i - 8, b + 8, 8);
        }
    for (int i = 0; i < 8; i++) bad |= b[i] ^ 0xA6;
    return bad ? -1 : 0;
}

/* ================= CCM (RFC 3610, M = 8, L = 2) ================= */
static void ccm_mac(const struct aes128 *a, const uint8_t nonce[13], const uint8_t *aad, uint32_t alen, const uint8_t *data, uint32_t n, uint8_t x[16]) {
    uint8_t b[16];
    b[0] = 0x59; memcpy(b + 1, nonce, 13); put16(b + 14, n);
    aes_enc(a, b, x);
    x[0] ^= (uint8_t)(alen >> 8); x[1] ^= (uint8_t)alen;
    uint32_t o = 2;
    for (uint32_t i = 0; i < alen; i++) { x[o++] ^= aad[i]; if (o == 16) { aes_enc(a, x, x); o = 0; } }
    if (o) aes_enc(a, x, x);
    o = 0;
    for (uint32_t i = 0; i < n; i++) { x[o++] ^= data[i]; if (o == 16) { aes_enc(a, x, x); o = 0; } }
    if (o) aes_enc(a, x, x);
}
static void ccm_ctr(const struct aes128 *a, const uint8_t nonce[13], uint8_t *data, uint32_t n, uint8_t x[16]) {
    uint8_t c[16], s[16];
    c[0] = 1; memcpy(c + 1, nonce, 13); put16(c + 14, 0);
    aes_enc(a, c, s);
    for (int i = 0; i < 16; i++) x[i] ^= s[i];         /* MIC шифрується блоком з лічильником 0 */
    for (uint32_t i = 0; i < n; i++) {
        if (i % 16 == 0) { put16(c + 14, i / 16 + 1); aes_enc(a, c, s); }
        data[i] ^= s[i % 16];
    }
}
void ccm_encrypt(const struct aes128 *a, const uint8_t nonce[13], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, uint8_t mic[8]) {
    uint8_t x[16];
    ccm_mac(a, nonce, aad, alen, data, n, x);
    ccm_ctr(a, nonce, data, n, x);
    memcpy(mic, x, 8);
}
int ccm_decrypt(const struct aes128 *a, const uint8_t nonce[13], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, const uint8_t mic[8]) {
    uint8_t x[16], y[16];
    memset(x, 0, 16);
    memcpy(x, mic, 8);
    ccm_ctr(a, nonce, data, n, x);
    ccm_mac(a, nonce, aad, alen, data, n, y);
    return ct_differ(x, y, 8) ? -1 : 0;
}

/* ================= AES-CTR / GCM (TLS 1.2 AEAD, RFC 5288) ================= */
void aes_ctr(const struct aes128 *a, uint8_t counter[16], uint8_t *data, uint32_t n) {
    uint8_t s[16];
    for (uint32_t i = 0; i < n; i++) {
        if (i % 16 == 0) {
            aes_enc(a, counter, s);
            for (int k = 15; k >= 0 && ++counter[k] == 0; k--) { }      /* лічильник - 128-бітне число, inc по всій ширині */
        }
        data[i] ^= s[i % 16];
    }
}
/* множення в GF(2^128) за стандартом GCM (старший біт - перший); x і y - 16 байт, результат у x */
static void gf128_mul(uint8_t *x, const uint8_t *y) {
    uint8_t z[16], v[16];
    memset(z, 0, 16);
    memcpy(v, y, 16);
    for (int i = 0; i < 128; i++) {
        if (x[i / 8] & (0x80 >> (i % 8))) for (int k = 0; k < 16; k++) z[k] ^= v[k];
        int carry = v[15] & 1;
        for (int k = 15; k > 0; k--) v[k] = (uint8_t)((v[k] >> 1) | (v[k - 1] << 7));
        v[0] >>= 1;
        if (carry) v[0] ^= 0xE1;                        /* поліном x^128+x^7+x^2+x+1, старший біт - перший */
    }
    memcpy(x, z, 16);
}
static void ghash(const uint8_t h[16], const uint8_t *aad, uint32_t alen, const uint8_t *ct, uint32_t clen, uint8_t out[16]) {
    uint8_t y[16] = { 0 }, blk[16];
    uint32_t i;
    for (i = 0; i + 16 <= alen; i += 16) { for (int k = 0; k < 16; k++) y[k] ^= aad[i + k]; gf128_mul(y, h); }
    if (i < alen) { memset(blk, 0, 16); memcpy(blk, aad + i, alen - i); for (int k = 0; k < 16; k++) y[k] ^= blk[k]; gf128_mul(y, h); }
    for (i = 0; i + 16 <= clen; i += 16) { for (int k = 0; k < 16; k++) y[k] ^= ct[i + k]; gf128_mul(y, h); }
    if (i < clen) { memset(blk, 0, 16); memcpy(blk, ct + i, clen - i); for (int k = 0; k < 16; k++) y[k] ^= blk[k]; gf128_mul(y, h); }
    put32(blk, (uint32_t)(alen >> 29)); put32(blk + 4, alen * 8);
    put32(blk + 8, (uint32_t)(clen >> 29)); put32(blk + 12, clen * 8);
    for (int k = 0; k < 16; k++) y[k] ^= blk[k];
    gf128_mul(y, h);
    memcpy(out, y, 16);
}
/* J0 = nonce || 0^31 1 (нонс завжди 12 байт у TLS); тег = GHASH(...) xor E(key, J0); дані шифруються лічильником J0+1 */
void gcm_seal(const struct aes128 *a, const uint8_t nonce[12], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, uint8_t tag[16]) {
    uint8_t h[16] = { 0 }, j0[16], s0[16], ctr[16];
    aes_enc(a, h, h);
    memcpy(j0, nonce, 12); put32(j0 + 12, 1);
    aes_enc(a, j0, s0);
    memcpy(ctr, j0, 16);
    for (int k = 15; k >= 0 && ++ctr[k] == 0; k--) { }
    aes_ctr(a, ctr, data, n);
    ghash(h, aad, alen, data, n, tag);
    for (int k = 0; k < 16; k++) tag[k] ^= s0[k];
}
int gcm_open(const struct aes128 *a, const uint8_t nonce[12], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, const uint8_t tag[16]) {
    uint8_t h[16] = { 0 }, j0[16], s0[16], want[16], ctr[16];
    aes_enc(a, h, h);
    memcpy(j0, nonce, 12); put32(j0 + 12, 1);
    aes_enc(a, j0, s0);
    ghash(h, aad, alen, data, n, want);
    for (int k = 0; k < 16; k++) want[k] ^= s0[k];
    if (ct_differ(want, tag, 16)) return -1;
    memcpy(ctr, j0, 16);
    for (int k = 15; k >= 0 && ++ctr[k] == 0; k--) { }
    aes_ctr(a, ctr, data, n);
    return 0;
}

int ct_differ(const uint8_t *a, const uint8_t *b, uint32_t n) {
    uint8_t d = 0;
    for (uint32_t i = 0; i < n; i++) d |= a[i] ^ b[i];
    return d != 0;
}

/* ================= випадкові числа ================= */
static void cpuid1(uint32_t *ecx) {
    uint32_t a = 1, b, c = 0, d;
    __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
    *ecx = c;
}
/* Пул SHA-1, у який щоразу домішуємо лічильник тактів і, якщо процесор уміє, RDRAND.
 * Без RDRAND непередбачуваність тримається лише на часі подій - для прототипу прийнятно. */
void rnd_bytes(uint8_t *out, uint32_t n) {
    static uint8_t pool[20];
    static uint32_t ctr;
    static int has_rdrand = -1;
    if (has_rdrand < 0) { uint32_t c; cpuid1(&c); has_rdrand = (int)((c >> 30) & 1); }
    while (n) {
        uint32_t mix[4] = { 0, 0, 0, ++ctr };
        uint8_t h[20];
        struct sha1 s;
        __asm__ volatile("rdtsc" : "=a"(mix[0]), "=d"(mix[1]));
        if (has_rdrand) __asm__ volatile(".byte 0x0F, 0xC7, 0xF0" : "=a"(mix[2]) : : "cc");     /* rdrand %eax */
        sha1_init(&s); sha1_add(&s, pool, 20); sha1_add(&s, mix, sizeof mix); sha1_end(&s, h);
        sha1_init(&s); sha1_add(&s, h, 20); sha1_add(&s, "pool", 4); sha1_end(&s, pool);       /* вихід не розкриває пул */
        uint32_t k = n < 20 ? n : 20;
        memcpy(out, h, k);
        out += k; n -= k;
    }
}
