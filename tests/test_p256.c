/* ECDSA P-256: підпис обчислено бібліотекою Python ecdsa (перевірено нею ж) - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../p256.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void hex(const char *s, uint8_t *o) { unsigned v; for (int i = 0; i < 32; i++) { sscanf(s + i * 2, "%2x", &v); o[i] = (uint8_t)v; } }

int main(void) {
    uint8_t qx[32], qy[32], h[32], r[32], s[32], t[32];
    hex("3f3b04f3e0638ef54c2f167f13655fc8f02f84a3d3b17803bc53a3724fe6e2ac", qx);
    hex("0f26520c61da673beb891f073b6edd89aae9fde75d78106ed2c2e04b9cec5fa6", qy);
    hex("1d8642e161a632037f94cc7a179b1df09f20b31734744ab4f80a0488f56291b3", h);
    hex("f1a7a7a7c3417258ab3979cbf1e50b62b5aa03e4c1cc80e0bd8ad942fdb3d40e", r);
    hex("72092bf7a1626d30b9ea2faad2c8ac2a21444196bf964684a9cf58b8221a118d", s);

    CHECK(p256_verify(qx, qy, h, r, s) == 1);
    memcpy(t, h, 32); t[0] ^= 1; CHECK(p256_verify(qx, qy, t, r, s) == 0);         /* підмінений хеш */
    memcpy(t, r, 32); t[0] ^= 1; CHECK(p256_verify(qx, qy, h, t, s) == 0);         /* підмінений r */
    memcpy(t, s, 32); t[0] ^= 1; CHECK(p256_verify(qx, qy, h, r, t) == 0);         /* підмінений s */
    memcpy(t, qx, 32); t[0] ^= 1; CHECK(p256_verify(t, qy, h, r, s) == 0);         /* чужий ключ */
    memset(t, 0, 32); CHECK(p256_verify(qx, qy, h, t, s) == 0);                    /* r=0 */
    CHECK(p256_verify(qx, qy, h, r, t) == 0);                                      /* s=0 */
    memset(t, 0xFF, 32); CHECK(p256_verify(qx, qy, h, t, s) == 0);                 /* r >= n (явно поза діапазоном) */

    uint8_t bx[32], by[32];                                                       /* точка не на кривій */
    memset(bx, 0, 32); bx[31] = 1; memset(by, 0, 32); by[31] = 2;
    CHECK(p256_verify(bx, by, h, r, s) == 0);

    /* ECDH: вектор NIST CAVS (KAS ECC CDH, P-256, COUNT = 0) */
    uint8_t d[32], ox[32], oy[32], ex[32];
    hex("7d7dc5f71eb29ddaf80d6214632eeae03d9058af1fb6d22ed80badb62bc1a534", d);
    hex("700c48f77f56584c5cc632ca65640db91b6bacce3a4df6b42ce7cc838833d287", bx); hex("db71e509e3fd9b060ddb20ba5c51dcc5948d46fbf640dfe0441782cab85fa4ac", by);
    CHECK(p256_mul(ox, oy, d, bx, by) == 1); hex("46fc62106420ff012e54a434fbdd2d25ccc5852060561e68040dd7778997bd7b", ex); CHECK(!memcmp(ox, ex, 32));
    CHECK(p256_mul(ox, oy, d, 0, 0) == 1); hex("ead218590119e8876b29146ff89ca61770c4edbbf97d38ce385ed281d8a6b230", ex); CHECK(!memcmp(ox, ex, 32));
    by[31] ^= 1; CHECK(p256_mul(ox, oy, d, bx, by) == 0);                         /* точка поза кривою */
    memset(d, 0, 32); CHECK(p256_mul(ox, oy, d, 0, 0) == 0); memset(d, 0xFF, 32); CHECK(p256_mul(ox, oy, d, 0, 0) == 0);

    printf("p256 ok\n");
    return 0;
}
