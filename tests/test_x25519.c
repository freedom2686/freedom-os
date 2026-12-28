/* X25519: вектори перераховано незалежним Python-посібником з RFC 7748 (не бібліотекою) - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../x25519.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static void hex(const char *s, uint8_t *o) { unsigned v; for (int i = 0; i < 32; i++) { sscanf(s + i * 2, "%2x", &v); o[i] = (uint8_t)v; } }
static int same(const uint8_t *a, const char *h) { uint8_t b[32]; hex(h, b); return !memcmp(a, b, 32); }

int main(void) {
    uint8_t priv1[32], pub2[32], out[32];
    hex("986958d1c7450f2aee0e4ef3adb0b0864785053822e5bec1d8e2d8e656143b4b", priv1);
    hex("fede1c68bd576494706e07b239ce527a4d2610be79c2aad7ae81f6f7a7877a1a", pub2);
    x25519_clamp(priv1);

    x25519(out, priv1, x25519_base);
    CHECK(same(out, "c32e688346ebcc8157203fcb8895551a3a98e0f63dd7adc93293a7dc2e413e0f"));

    x25519(out, priv1, pub2);
    CHECK(same(out, "d82a81b7c0077b2a90b2bc7df1f6ef0d66ebb16482b97addd6dade7a9927734e"));

    uint8_t zero[32] = { 0 };                                      /* непомічена u=0: результат - теж 0 (вироджена точка) */
    x25519(out, priv1, zero);
    CHECK(!memcmp(out, zero, 32));

    printf("x25519 ok\n");
    return 0;
}
