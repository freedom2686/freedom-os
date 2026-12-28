/* Драбина Монтгомері (RFC 7748 §5): приватний скаляр - секретний, тож cswap - без розгалужень (за часом). */
#include "x25519.h"
#include "bignum.h"

#define NW 8
static const uint32_t P[NW] = { 0xFFFFFFEDu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0x7FFFFFFFu };   /* 2^255-19 */
const uint8_t x25519_base[32] = { 9 };

static void addm(uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_addmod(r, a, b, P, NW); }
static void subm(uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_submod(r, a, b, P, NW); }
static void mulm(uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_mulmod(r, a, b, P, NW); }
static void sqrm(uint32_t *r, const uint32_t *a) { mulm(r, a, a); }
static void mul_small(uint32_t *r, const uint32_t *a, uint32_t k) { uint32_t kk[NW] = { k }; mulm(r, a, kk); }

static void cswap(uint32_t swap, uint32_t *a, uint32_t *b) {      /* branchless: без умовних переходів, що залежать від swap */
    uint32_t mask = (uint32_t)(-(int32_t)swap);
    for (int i = 0; i < NW; i++) {
        uint32_t t = mask & (a[i] ^ b[i]);
        a[i] ^= t; b[i] ^= t;
    }
}

void x25519_clamp(uint8_t k[32]) {
    k[0] &= 248; k[31] &= 127; k[31] |= 64;
}

void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t u8[32]) {
    uint32_t x1[NW], x2[NW] = { 1 }, z2[NW] = { 0 }, x3[NW], z3[NW] = { 1 };
    uint8_t ub[32];
    for (int i = 0; i < 32; i++) ub[i] = u8[i];
    ub[31] &= 0x7F;                                     /* RFC 7748: маскувати старший біт - для сумісності зі старими реалізаціями */
    bn_from_le(x1, ub, 32, NW);
    if (bn_cmp(x1, P, NW) >= 0) bn_sub(x1, x1, P, NW);  /* на випадок u з мережі, що трохи більше за p (теж для сумісності) */
    for (int i = 0; i < NW; i++) x3[i] = x1[i];

    uint32_t swap = 0;
    for (int t = 254; t >= 0; t--) {
        uint32_t kt = (scalar[t / 8] >> (t % 8)) & 1u;
        swap ^= kt;
        cswap(swap, x2, x3); cswap(swap, z2, z3);
        swap = kt;

        uint32_t A[NW], AA[NW], B[NW], BB[NW], E[NW], C[NW], D[NW], DA[NW], CB[NW], t1[NW], t2[NW];
        addm(A, x2, z2); sqrm(AA, A);
        subm(B, x2, z2); sqrm(BB, B);
        subm(E, AA, BB);
        addm(C, x3, z3);
        subm(D, x3, z3);
        mulm(DA, D, A);
        mulm(CB, C, B);
        addm(t1, DA, CB); sqrm(x3, t1);
        subm(t1, DA, CB); sqrm(t2, t1); mulm(z3, x1, t2);
        mulm(x2, AA, BB);
        mul_small(t1, E, 121665);                        /* a24 = (486662-2)/4 */
        addm(t1, AA, t1);
        mulm(z2, E, t1);
    }
    cswap(swap, x2, x3); cswap(swap, z2, z3);

    uint32_t zinv[NW], res[NW];
    bn_modinv(zinv, z2, P, NW);
    mulm(res, x2, zinv);
    bn_to_le(out, 32, res, NW);
}
