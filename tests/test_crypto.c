/* Криптографія (стандартні вектори) і Wi-Fi: клієнт wifi.c проти симулятора wifi_sim.c. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../crypto.h"
#include "../wifi.h"
#include "../net.h"
#include "../mem.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint32_t now = 1000;
uint32_t sched_now(void) { return now; }
void *kmalloc(uint32_t n) { return malloc(n); }
void kfree(void *p) { free(p); }

/* замість net.c */
void (*net_wire_tap)(const uint8_t *, uint32_t);
static uint8_t wire[2000], got[2000];
static uint32_t wire_len, got_len;
static int (*wl_send)(const uint8_t *, uint32_t);
int net_wire_send(const uint8_t *f, uint32_t n) { memcpy(wire, f, n); wire_len = n; return 0; }
void net_wire_promisc(int on) { (void)on; }
void net_rx(int i, const uint8_t *f, uint32_t n) { CHECK(i == IF_WLAN); memcpy(got, f, n); got_len = n; }
void net_register(int i, const char *a, const char *b, const uint8_t m[6], int (*s)(const uint8_t *, uint32_t), int (*l)(void)) { (void)i; (void)a; (void)b; (void)m; (void)l; wl_send = s; }
void net_unregister(int i) { (void)i; wl_send = 0; }

static uint32_t hex(const char *s, uint8_t *o) {
    uint32_t n = 0; unsigned v;
    while (*s) { if (*s == ' ') { s++; continue; } sscanf(s, "%2x", &v); o[n++] = (uint8_t)v; s += 2; }
    return n;
}
static int same(const uint8_t *a, const char *h) { uint8_t b[256]; uint32_t n = hex(h, b); return !memcmp(a, b, n); }

static void vectors(void) {
    uint8_t o[80], k[32], d[64];
    struct sha1 s; struct aes128 a; struct pbkdf2 p;
    sha1_init(&s); sha1_add(&s, "abc", 3); sha1_end(&s, o);
    CHECK(same(o, "a9993e364706816aba3e25717850c26c9cd0d89d"));
    hmac_sha1((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, o);          /* RFC 2202 */
    CHECK(same(o, "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79"));
    pbkdf2_start(&p, "password", (const uint8_t *)"IEEE", 4);                                               /* IEEE 802.11 */
    while (!pbkdf2_step(&p, 100)) { }
    CHECK(same(p.out, "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e"));
    memset(k, 0x0b, 20);
    wpa_prf(k, 20, "prefix", (const uint8_t *)"Hi There", 8, o, 64);
    CHECK(same(o, "bcd4c650b30b9684951829e0d75f9d54b862175ed9f00606e17d8da35402ffee75df78c3d31e0f889f012120c0862beb67753e7439ae242edb8373698356cf5a"));
    hex("000102030405060708090a0b0c0d0e0f", k); hex("00112233445566778899aabbccddeeff", d);                 /* FIPS-197 */
    aes_key(&a, k); aes_enc(&a, d, o);
    CHECK(same(o, "69c4e0d86a7b0430d8cdb78070b4c55a"));
    aes_dec(&a, o, o); CHECK(!memcmp(o, d, 16));
    aes_wrap(k, d, 16, o);                                                                                  /* RFC 3394 */
    CHECK(same(o, "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5"));
    CHECK(aes_unwrap(k, o, 24, o + 24) == 0 && !memcmp(o + 24, d, 16));
    o[5] ^= 1; CHECK(aes_unwrap(k, o, 24, o + 24) != 0);

    uint8_t f[80]; uint64_t pn;                                                                             /* CCMP: IEEE 802.11, додаток M */
    hex("c97c1f67ce371185514a8a19f2bdd52f", k); aes_key(&a, k);
    hex("0848c32c0fd2e128a57c5030f1844408abaea5b8fcba8033 f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050", f);
    CHECK(ccmp_seal(&a, 0xB5039776E70CULL, 0, f, 24, 20) == 60);
    CHECK(same(f + 24, "0ce70020769703b5 f3d0a2fe9a3dbf2342a643e43246e80c3c04d019 7845ce0b16f97623"));
    CHECK(ccmp_open(&a, f, 24, 60, &pn) == 20 && pn == 0xB5039776E70CULL && same(f + 24, "f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050"));
    struct sha256 s2;
    sha256_init(&s2); sha256_add(&s2, "abc", 3); sha256_end(&s2, o);                                         /* FIPS 180-4 */
    CHECK(same(o, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    hmac_sha256((const uint8_t *)"Jefe", 4, (const uint8_t *)"what do ya want for nothing?", 28, o);          /* RFC 4231 */
    CHECK(same(o, "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843"));
    tls_prf((const uint8_t *)"\x9b\xbe\x43\x6b\xa9\x40\xf0\x17\xb1\x76\x52\x84\x9a\x71\xdb\x35", 16,
            "test label", (const uint8_t *)"\xa0\xba\x9f\x93\x6c\xda\x31\x18\x27\xa6\xf7\x96\xff\xd5\x19\x8c", 16, o, 32);
    CHECK(same(o, "e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a"));                      /* P_hash, RFC 5246 §5 */
    tls_prf((const uint8_t *)"\x9b\xbe\x43\x6b\xa9\x40\xf0\x17\xb1\x76\x52\x84\x9a\x71\xdb\x35", 16,
            "test label", (const uint8_t *)"\xa0\xba\x9f\x93\x6c\xda\x31\x18\x27\xa6\xf7\x96\xff\xd5\x19\x8c", 16, o, 64);
    CHECK(same(o, "e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a6b301791e90d35c9c9a46b4e14baf9af0fa022f7077def17abfd3797c0564bab"));   /* другий блок: перевіряє ланцюжок A(i) */

    /* GCM: вектори перераховано PyCryptodome (перші два - офіційні NIST test case 1/2) */
    uint8_t iv[12], aad[32], pt[64], ct[64], tag[16];
    memset(k, 0, 16); aes_key(&a, k); memset(iv, 0, 12);
    gcm_seal(&a, iv, 0, 0, pt, 0, tag);                                 /* порожній відкритий текст */
    CHECK(same(tag, "58e2fccefa7e3061367f1d57a4e7455a"));
    memset(pt, 0, 16); aes_key(&a, k);
    gcm_seal(&a, iv, 0, 0, pt, 16, tag);
    CHECK(same(pt, "0388dace60b6a392f328c2b971b2fe78") && same(tag, "ab6e47d42cec13bdf53a67b21257bddf"));

    hex("feffe9928665731c6d6a8f9467308308", k); aes_key(&a, k);
    hex("cafebabefacedbaddecaf888", iv);
    hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", pt);
    memcpy(ct, pt, 60);
    gcm_seal(&a, iv, 0, 0, ct, 60, tag);
    CHECK(same(ct, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091"));
    CHECK(same(tag, "cc15abcc191161501aabab46b8fbac85"));
    CHECK(gcm_open(&a, iv, 0, 0, ct, 60, tag) == 0 && !memcmp(ct, pt, 60));

    hex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad);
    memcpy(ct, pt, 60);
    gcm_seal(&a, iv, aad, 20, ct, 60, tag);
    CHECK(same(ct, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091"));
    CHECK(same(tag, "5bc94fbc3221a5db94fae95ae7121a47"));
    CHECK(gcm_open(&a, iv, aad, 20, ct, 60, tag) == 0 && !memcmp(ct, pt, 60));
    ct[0] ^= 1; CHECK(gcm_open(&a, iv, aad, 20, ct, 60, tag) != 0);       /* спотворений шифротекст: тег не збігається */
    ct[0] ^= 1; tag[0] ^= 1; CHECK(gcm_open(&a, iv, aad, 20, ct, 60, tag) != 0);
    ct[0] ^= 1; tag[0] ^= 1; aad[0] ^= 1; CHECK(gcm_open(&a, iv, aad, 20, ct, 60, tag) != 0); aad[0] ^= 1;

    hex("1234567890abcdef1122334455667788", k); aes_key(&a, k);          /* довжина, що перетинає межу блока, і AAD */
    hex("aabbccddeeff001122334455", iv);
    hex("000000000000000100170303001d", aad);
    hex("48656c6c6f2c20776f726c642120546869732069732061207465737420726563", pt);
    memcpy(ct, pt, 32);
    gcm_seal(&a, iv, aad, 14, ct, 32, tag);
    CHECK(same(ct, "74ab5b667337e2b884ba47ec811ef6455039eb57b39f3a826f7765de7cfd06b5"));
    CHECK(same(tag, "976dc24a5c0ba1f66dcb02c4842e07a8"));
    CHECK(gcm_open(&a, iv, aad, 14, ct, 32, tag) == 0 && !memcmp(ct, pt, 32));
    struct sha384 s3;
    sha384_init(&s3); sha384_add(&s3, "abc", 3); sha384_end(&s3, o);
    CHECK(same(o, "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7"));
    sha384_init(&s3); sha384_add(&s3, "", 0); sha384_end(&s3, o);
    CHECK(same(o, "38b060a751ac96384cd9327eb1b1e36a21fdb71114be07434c0cc7bf63f6e1da274edebfe76f65fbd51ad2f14898b95b"));
    { static char million[1000000]; memset(million, 'a', sizeof million);        /* перетинає межу блока (128 байт) багато разів */
      sha384_init(&s3); sha384_add(&s3, million, sizeof million); sha384_end(&s3, o);
      CHECK(same(o, "9d0e1809716474cb086e834e310a4a1ced149e9c00f248527972cec5704c2a5b07b8b3dc38ecc4ebae97ddd87f3d8985")); }
    printf("crypto vectors ok\n");
}

static void spin(int target, int max) { for (int i = 0; i < max && wifi_state() != target; i++) { if (!wifi_poll()) now++; } }
static void settle(void) { for (int i = 0; i < 30; i++) { wifi_poll(); now++; } }

static void data_both_ways(void) {
    uint8_t f[1514], *mac = (uint8_t *)wifi_radio()->mac;
    for (uint32_t n = 60; n <= 1514; n += 727) {
        for (uint32_t i = 0; i < n; i++) f[i] = (uint8_t)(i * 7 + n);
        memset(f, 0xFF, 6); memcpy(f + 6, mac, 6); f[12] = 8; f[13] = 0;
        wire_len = 0; CHECK(wl_send(f, n) == 0);
        CHECK(wire_len == n && !memcmp(wire, f, n));
        for (int group = 0; group < 2; group++) {                   /* особистий і груповий ключ */
            if (group) memset(f, 0xFF, 6); else memcpy(f, mac, 6);
            memcpy(f + 6, "\x52\x55\x0a\x00\x02\x02", 6);
            got_len = 0; net_wire_tap(f, n); settle();
            CHECK(got_len == n && !memcmp(got, f, n));
        }
    }
}

static void wifi(void) {
    CHECK(wifi_connect(SIM_SSID, SIM_PASS) == WE_NOTFOUND);
    CHECK(wifi_sim_start() == 0 && wifi_scan() == 0);
    spin(WS_IDLE, 5000);
    CHECK(wifi_bss_count() == 2);
    CHECK(wifi_connect(SIM_SSID, "short") == WE_PASSWORD);

    CHECK(wifi_connect(SIM_SSID, "wrong password") == 0);
    spin(WS_IDLE, 20000);
    CHECK(wifi_state() == WS_IDLE && wifi_error() == WE_BADPASS);

    CHECK(wifi_connect(SIM_SSID, SIM_PASS) == 0);
    spin(WS_UP, 20000);
    CHECK(wifi_state() == WS_UP);
    data_both_ways();
    CHECK(wifi_scan() != 0);

    CHECK(wifi_connect(SIM_OPEN, "") == 0);
    spin(WS_UP, 5000);
    CHECK(wifi_state() == WS_UP);
    data_both_ways();
    wifi_disconnect(); CHECK(wifi_state() == WS_IDLE);
    wifi_sim_stop(); CHECK(wifi_state() == WS_OFF && !wl_send);
    printf("wifi ok (WPA2 handshake, wrong password, open network)\n");
}

/* Спотворені кадри не повинні псувати пам'ять (ASan) чи пройти перевірку MIC */
static int mangle_tx(const uint8_t *f, uint32_t n) { (void)f; (void)n; return 0; }
static void mangle_ch(int c) { (void)c; }
static uint8_t seedf[4][200]; static uint32_t seedn[4];
static int mangle_poll(void (*rx)(const uint8_t *, uint32_t, int)) {
    for (int i = 0; i < 20; i++) {
        int k = rand() % 4;
        uint32_t n = seedn[k];
        if (rand() % 3 == 0) n = (uint32_t)rand() % (n + 1);
        uint8_t *b = malloc(n ? n : 1);                             /* точний розмір, щоб ASan бачив вихід за межі */
        memcpy(b, seedf[k], n);
        for (int m = rand() % 6; m && n; m--) b[(uint32_t)rand() % n] = (uint8_t)rand();
        rx(b, n, 50);
        free(b);
    }
    return 0;
}
static void fuzz(void) {
    static const uint8_t me[6] = { 2, 0, 0, 0, 0, 9 }, ap[6] = { 2, 0, 0, 0, 0, 1 };
    struct wifi_radio r = { "fuzz", 1, { 2, 0, 0, 0, 0, 9 }, mangle_tx, mangle_ch, mangle_poll };
    for (int i = 0; i < 4; i++) { memset(seedf[i], 0, 200); memcpy(seedf[i] + 4, me, 6); memcpy(seedf[i] + 10, ap, 6); memcpy(seedf[i] + 16, ap, 6); }
    uint8_t *p = seedf[0]; p[0] = 0x80; p[34] = 0x11; p[37] = 4; memcpy(p + 38, "Fuzz", 4); p[42] = 3; p[43] = 1; p[44] = 6; memcpy(p + 45, wifi_rsn_ie, 22); seedn[0] = 67;
    seedf[1][0] = 0xB0; seedf[1][26] = 2; seedn[1] = 30;
    seedf[2][0] = 0x10; seedn[2] = 40;
    p = seedf[3]; p[0] = 8; p[1] = 2; memcpy(p + 24, "\xAA\xAA\x03\0\0\0\x88\x8E", 8); seedn[3] = 32 + eapol_key(p + 32, KI_PAIR | KI_ACK, 1, p, 0, p, 40);
    wifi_attach(&r);
    for (int i = 0; i < 20000; i++) {
        if (wifi_state() == WS_IDLE) { if (wifi_connect("Fuzz", "password1")) wifi_scan(); }
        wifi_poll(); now += 3;
        CHECK(wifi_state() != WS_UP || wifi_bss_get(0));
    }
    wifi_detach();
    printf("wifi fuzz ok\n");
}

int main(void) { vectors(); wifi(); srand(7); fuzz(); return 0; }
