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
