/* Великі числа: вектори обчислено Python (довільна точність) - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../bignum.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void hex(const char *s, uint8_t *o, uint32_t *n) {
    uint32_t k = 0; unsigned v;
    while (*s) { if (*s == ' ') { s++; continue; } sscanf(s, "%2x", &v); o[k++] = (uint8_t)v; s += 2; }
    *n = k;
}
static int same(const uint8_t *a, const char *h) { uint8_t b[600]; uint32_t n; hex(h, b, &n); return !memcmp(a, b, n); }

/* еталон: побітове ділення */
static void slow_mod(uint32_t *r, const uint32_t *a, int aw, const uint32_t *m, int nw) {
    for (int i = 0; i < nw; i++) r[i] = 0;
    for (int bit = aw * 32 - 1; bit >= 0; bit--) {
        uint32_t c = bn_shl1(r, nw);
        r[0] |= (a[bit / 32] >> (bit % 32)) & 1u;
        if (c || bn_cmp(r, m, nw) >= 0) bn_sub(r, r, m, nw);
    }
}
static void check_mod(void) {
    static const uint32_t edge[] = { 0, 1, 2, 0x7FFFFFFF, 0x80000000u, 0x80000001u, 0xFFFFFFFEu, 0xFFFFFFFFu };
    srand(3);
    for (int k = 0; k < 60000; k++) {
        int nw = 1 + rand() % 12, aw = 1 + rand() % (2 * nw + 2);
        uint32_t a[32], m[16], r[16], q[16];
        for (int i = 0; i < aw; i++) a[i] = rand() % 3 ? edge[rand() % 8] : (uint32_t)rand() * 2654435761u;      /* крайні цифри: саме на них хибить оцінка частки */
        for (int i = 0; i < nw; i++) m[i] = rand() % 3 ? edge[rand() % 8] : (uint32_t)rand() * 2654435761u;
        if (bn_is_zero(m, nw)) m[0] = 1;
        slow_mod(q, a, aw, m, nw); bn_mod(r, a, aw, m, nw);
        CHECK(!memcmp(q, r, (size_t)nw * 4));
    }
    static uint32_t a[256], m[128], r[128], q[128];
    for (int k = 0; k < 40; k++) { for (int i = 0; i < 256; i++) a[i] = (uint32_t)rand() * 2654435761u; for (int i = 0; i < 128; i++) m[i] = (uint32_t)rand() * 2654435761u; slow_mod(q, a, 256, m, 128); bn_mod(r, a, 256, m, 128); CHECK(!memcmp(q, r, sizeof q)); }
}

int main(void) {
    check_mod();
    uint8_t buf[512];
    uint32_t n256[8], a256[8], r256[8], m256[8], t256[8];

    /* bn_mul: 256x256 -> 512 біт */
    uint32_t x[8], y[8], xy[16];
    uint32_t nn;
    hex("d7c2599acf009b926bdca4eee2e26df2562b91ab2f789e73654b0c177df325e9", buf, &nn); bn_from_be(x, buf, nn, 8);
    hex("d463c4fdcc7c4b0236d9705aed197f3ee944eda2e2dae451f3e6847e8df87a8c", buf, &nn); bn_from_be(y, buf, nn, 8);
    bn_mul(xy, x, y, 8);
    bn_to_be(buf, 64, xy, 16);
    CHECK(same(buf, "b30108638e4f434f079858a83d4f92f4d49b31cbd459e6afc7a2163447cc652f7e6b90be9158a5166b046a812bd88bd59bafbfdd98ffa468677d8afacfc1c56c"));

    /* bn_mod: 512 біт mod 256 біт */
    uint32_t big[16], mod[8], rem[8];
    hex("e12792788baba329464d76c44e6d20d4d0a9eed41f69d7c70ac2f403b498c7d670f9708bdff80ec7accf54ef410dc90d2adb45ec5d1985c2a76ce8a7acc28ed7", buf, &nn); bn_from_be(big, buf, nn, 16);
    hex("c1d6157905c08b0ef45a3aa712c8f6a70bc208f44034d706a0283e217aac1e91", buf, &nn); bn_from_be(mod, buf, nn, 8);
    bn_mod(rem, big, 16, mod, 8);
    bn_to_be(buf, 32, rem, 8);
    CHECK(same(buf, "4ffd311a5e41637e45714396d543f98fb79bcae53c89ec6c948362bef2ae9805"));
    CHECK(bn_cmp(rem, mod, 8) < 0);

    /* RSA-2048-подібне modexp з e=65537 */
    static const char *N = "a41d07be473f3a24bd1baebee58c17986d090818383c829b079033b8a7b48c6c39739748d0df02c3cf29b36d58482838f6c4571b1862195cd9599b44cf0cbb768a20faed61158e4cd5a19fe3dd5d9432b5120caa3bc64bfd15db3cde1a624875a3d65e2a5f5b36ac45b4f0afa6139ca32c89bb3f2a776246feeda4b18f39b054d8c5c70f3bd309cf5167451137eaf292e1b85137a88066e3eba57625442440bf908a44c0966ee696675d3924837f18c20ddd1d28a129cbaf6d9911636299788841f98eddf203afb91eafe38ac145c5a5581d4c70297501f5b9e1b944f981c42e82ea1cdfa14dd8a4829c332860c42a8bf5c8ed88ec019a537e051dee5de1fdd5";
    static const char *BASE = "9d7a1d7b282bf8234041f35487d86c669fccbfe0e73d7e7320ad0a757003241e752210a924798ef86d43f27cf2d0613031dcb5d8d2ef1b321fcead377f6261e547d85d8eec7f26e23219072f7955d0f8f66dcd1e54c201c787e892d8f94f61976f1d1fa01d19f4501d295f232278ce3d7e1429d6a18568a07a87ca4399eaa12504ea33256d8743b2237dbd9150e09a04993544873b364f8b906baf6887fa801a2fd88d1601aa428652e2da0439264c12bd4bdc41159dba14b76b7f34b5d04f79535ad30c5baad27f885137c313f07166ebb39c74720c62cca88e238eb3cca90e3b855b871337deb0a0df3bc5618216df0064badc23a9a03f999ed1a7ce974162";
    static const char *RESULT = "238e8550640b2a410cf4a29f44fbe6e7cb0512a3c87f6c0c61a15a3c4e311401eb89a033cb4496e56117b5f0df9a304605356c9dcbe7ec1e32bdd5316da3a5864b80201eec24a632788eddefdfe82b07a60a69ac0b5ebefed2f099e26ae27d99f100dd7775683917959a5b20560206d736ca5cdaa9fa54739d954f6e0960d3fc371db68cb1660e18abae40ecffc2a12a0d307982bfd661f3ff003e32ed96d3326c27a4a001f3612653a5320134895cd7e14da3b45054a20cb37f72e92b18d2abe759dcdba4ae08deea4d5df6fb2aeba4beb2e9c2399fa90fa0112563623a0d6177fc0baf31d2b9305ed2284ee43d084c694545e83a12e4f76af4231f774b5ba1";
    uint32_t rn[64], rb[64], rr[64], exp[64] = { 0x10001 };
    hex(N, buf, &nn); bn_from_be(rn, buf, nn, 64);
    hex(BASE, buf, &nn); bn_from_be(rb, buf, nn, 64);
    bn_modexp(rr, rb, exp, 64, rn, 64);
    bn_to_be(buf, 256, rr, 64);
    CHECK(same(buf, RESULT));

    /* модульна інверсія за модулем простого P-256: a*a^-1 == 1 (mod p) */
    hex("ffffffff00000001000000000000000000000000ffffffffffffffffffffffff", buf, &nn); bn_from_be(m256, buf, nn, 8);
    hex("1234567890abcdef1122334455667788990011223344556677889900aabbccdd", buf, &nn); bn_from_be(a256, buf, nn, 8);
    bn_modinv(r256, a256, m256, 8);
    bn_to_be(buf, 32, r256, 8);
    CHECK(same(buf, "9afda194c0628133a3ccc0a21806c67723cce00319b98cf55aba1a4de5cd1198"));
    bn_mulmod(t256, a256, r256, m256, 8);
    memset(n256, 0, sizeof n256); n256[0] = 1;
    CHECK(!bn_cmp(t256, n256, 8));

    /* базові властивості: порівняння, додавання/віднімання з переносом, мала теорема Ферма на малих числах */
    uint32_t u[2] = { 0xFFFFFFFF, 0 }, v[2] = { 1, 0 }, s[2];
    CHECK(bn_add(s, u, v, 2) == 0 && s[0] == 0 && s[1] == 1);
    CHECK(bn_sub(s, v, u, 2) == 1);                                        /* 1 - 0xFFFFFFFF: позика */
    CHECK(bn_cmp(u, v, 2) > 0 && bn_cmp(v, u, 2) < 0 && bn_cmp(u, u, 2) == 0);
    uint32_t p7[1] = { 7 }, five[1] = { 5 }, g[1];
    bn_modinv(g, five, p7, 1);
    CHECK(g[0] == 3);                                                     /* 5*3=15=2*7+1 */

    printf("bignum ok\n");
    return 0;
}
