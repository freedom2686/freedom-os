/* Точки в проєктивних координатах Якобі (X,Y,Z) ~ афінні (X/Z^2, Y/Z^3): це дозволяє додавати й подвоювати
 * точки без модулярного обернення на кожному кроці - воно потрібне лише раз, у кінці. Формули - стандартні
 * (explicit-formulas database: dbl-2001-b для a=-3, add-2007-bl) і однакові для P-256 і P-384 (в обох a=-3) -
 * тож усе параметризовано кривою (p, n, b, базова точка, кількість 32-бітних слів), код один. Час виконання не
 * сталий: для перевірки підписів це байдуже, а ключі ECDH одноразові. */
#include "p256.h"
#include "bignum.h"

struct curve { const uint32_t *p, *n, *b, *gx, *gy; int nw; };

static const uint32_t P256_P[8] = { 0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0x00000000u,0x00000000u,0x00000000u,0x00000001u,0xFFFFFFFFu };
static const uint32_t P256_N[8] = { 0xFC632551u,0xF3B9CAC2u,0xA7179E84u,0xBCE6FAADu,0xFFFFFFFFu,0xFFFFFFFFu,0x00000000u,0xFFFFFFFFu };
static const uint32_t P256_B[8] = { 0x27D2604Bu,0x3BCE3C3Eu,0xCC53B0F6u,0x651D06B0u,0x769886BCu,0xB3EBBD55u,0xAA3A93E7u,0x5AC635D8u };
static const uint32_t P256_GX[8] = { 0xD898C296u,0xF4A13945u,0x2DEB33A0u,0x77037D81u,0x63A440F2u,0xF8BCE6E5u,0xE12C4247u,0x6B17D1F2u };
static const uint32_t P256_GY[8] = { 0x37BF51F5u,0xCBB64068u,0x6B315ECEu,0x2BCE3357u,0x7C0F9E16u,0x8EE7EB4Au,0xFE1A7F9Bu,0x4FE342E2u };
static const struct curve CURVE_P256 = { P256_P, P256_N, P256_B, P256_GX, P256_GY, 8 };

static const uint32_t P384_P[12] = { 0xFFFFFFFFu,0x00000000u,0x00000000u,0xFFFFFFFFu,0xFFFFFFFEu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu };
static const uint32_t P384_N[12] = { 0xCCC52973u,0xECEC196Au,0x48B0A77Au,0x581A0DB2u,0xF4372DDFu,0xC7634D81u,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu,0xFFFFFFFFu };
static const uint32_t P384_B[12] = { 0xD3EC2AEFu,0x2A85C8EDu,0x8A2ED19Du,0xC656398Du,0x5013875Au,0x0314088Fu,0xFE814112u,0x181D9C6Eu,0xE3F82D19u,0x988E056Bu,0xE23EE7E4u,0xB3312FA7u };
static const uint32_t P384_GX[12] = { 0x72760AB7u,0x3A545E38u,0xBF55296Cu,0x5502F25Du,0x82542A38u,0x59F741E0u,0x8BA79B98u,0x6E1D3B62u,0xF320AD74u,0x8EB1C71Eu,0xBE8B0537u,0xAA87CA22u };
static const uint32_t P384_GY[12] = { 0x90EA0E5Fu,0x7A431D7Cu,0x1D7E819Du,0x0A60B1CEu,0xB5F0B8C0u,0xE9DA3113u,0x289A147Cu,0xF8F41DBDu,0x9292DC29u,0x5D9E98BFu,0x96262C6Fu,0x3617DE4Au };
static const struct curve CURVE_P384 = { P384_P, P384_N, P384_B, P384_GX, P384_GY, 12 };

struct jpoint { uint32_t x[P384_WORDS], y[P384_WORDS], z[P384_WORDS]; };

static void mulm(const struct curve *c, uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_mulmod(r, a, b, c->p, c->nw); }
static void addm(const struct curve *c, uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_addmod(r, a, b, c->p, c->nw); }
static void subm(const struct curve *c, uint32_t *r, const uint32_t *a, const uint32_t *b) { bn_submod(r, a, b, c->p, c->nw); }
static void sqrm(const struct curve *c, uint32_t *r, const uint32_t *a) { mulm(c, r, a, a); }
static int is_zero_mod(const struct curve *c, const uint32_t *a) { return bn_is_zero(a, c->nw); }

static void jac_set_infinity(const struct curve *c, struct jpoint *p) {
    for (int i = 0; i < c->nw; i++) { p->x[i] = 0; p->y[i] = 0; p->z[i] = 0; }
}
static int jac_is_infinity(const struct curve *c, const struct jpoint *p) { return is_zero_mod(c, p->z); }

/* 2P, формула для a=-3 (dbl-2001-b); коректно обробляє P=∞ */
static void jac_double(const struct curve *c, struct jpoint *r, const struct jpoint *p) {
    if (jac_is_infinity(c, p)) { jac_set_infinity(c, r); return; }
    uint32_t delta[P384_WORDS], gamma[P384_WORDS], beta[P384_WORDS], alpha[P384_WORDS], t1[P384_WORDS], t2[P384_WORDS], t3[P384_WORDS];
    sqrm(c, delta, p->z);
    sqrm(c, gamma, p->y);
    mulm(c, beta, p->x, gamma);
    subm(c, t1, p->x, delta); addm(c, t2, p->x, delta); mulm(c, t3, t1, t2);
    addm(c, alpha, t3, t3); addm(c, alpha, alpha, t3);              /* alpha = 3*(x-delta)*(x+delta) */
    uint32_t x3[P384_WORDS], y3[P384_WORDS], z3[P384_WORDS], b8[P384_WORDS];
    sqrm(c, x3, alpha);
    addm(c, b8, beta, beta); addm(c, b8, b8, b8); addm(c, b8, b8, b8);    /* 8*beta */
    subm(c, x3, x3, b8);
    addm(c, t1, p->y, p->z); sqrm(c, t1, t1); subm(c, t1, t1, gamma); subm(c, z3, t1, delta);
    addm(c, t1, beta, beta); addm(c, t1, t1, beta); addm(c, t1, t1, beta); subm(c, t1, t1, x3);   /* 4*beta - x3 */
    mulm(c, y3, alpha, t1);
    sqrm(c, t2, gamma); addm(c, t2, t2, t2); addm(c, t2, t2, t2); addm(c, t2, t2, t2);             /* 8*gamma^2 */
    subm(c, y3, y3, t2);
    for (int i = 0; i < c->nw; i++) { r->x[i] = x3[i]; r->y[i] = y3[i]; r->z[i] = z3[i]; }
}

/* P+Q, загальна формула Якобі (add-2007-bl); P==Q чи P==-Q - окремо (повертає 1, якщо впав у ці випадки) */
static int jac_add_try(const struct curve *c, struct jpoint *r, const struct jpoint *p, const struct jpoint *q) {
    if (jac_is_infinity(c, p)) { *r = *q; return 0; }
    if (jac_is_infinity(c, q)) { *r = *p; return 0; }
    uint32_t z1z1[P384_WORDS], z2z2[P384_WORDS], u1[P384_WORDS], u2[P384_WORDS], s1[P384_WORDS], s2[P384_WORDS];
    uint32_t h[P384_WORDS], i2[P384_WORDS], j[P384_WORDS], rr[P384_WORDS], v[P384_WORDS], t1[P384_WORDS], t2[P384_WORDS];
    sqrm(c, z1z1, p->z); sqrm(c, z2z2, q->z);
    mulm(c, u1, p->x, z2z2); mulm(c, u2, q->x, z1z1);
    mulm(c, t1, q->z, z2z2); mulm(c, s1, p->y, t1);
    mulm(c, t1, p->z, z1z1); mulm(c, s2, q->y, t1);
    subm(c, h, u2, u1);
    if (is_zero_mod(c, h)) return 1;                     /* P==±Q: подвоєння або нескінченність - обробляє викликач */
    addm(c, t1, h, h); sqrm(c, i2, t1);
    mulm(c, j, h, i2);
    subm(c, t1, s2, s1); addm(c, rr, t1, t1);
    mulm(c, v, u1, i2);
    sqrm(c, t1, rr); subm(c, t1, t1, j); addm(c, t2, v, v); subm(c, r->x, t1, t2);
    subm(c, t1, v, r->x); mulm(c, t1, rr, t1); addm(c, t2, s1, s1); mulm(c, t2, t2, j); subm(c, r->y, t1, t2);
    addm(c, t1, p->z, q->z); sqrm(c, t1, t1); subm(c, t1, t1, z1z1); subm(c, t1, t1, z2z2); mulm(c, r->z, t1, h);
    return 0;
}
static void jac_add(const struct curve *c, struct jpoint *r, const struct jpoint *p, const struct jpoint *q) {
    struct jpoint t;
    if (jac_add_try(c, &t, p, q)) {
        uint32_t ysum[P384_WORDS];
        addm(c, ysum, p->y, q->y);                       /* H=0: P==Q (подвоїти) або P==-Q (сума y = 0, нескінченність) */
        if (is_zero_mod(c, ysum)) jac_set_infinity(c, &t); else jac_double(c, &t, p);
    }
    *r = t;
}

static void jac_mul(const struct curve *c, struct jpoint *r, const struct jpoint *p, const uint32_t *k, int kbits) {
    struct jpoint acc;
    jac_set_infinity(c, &acc);
    for (int bit = kbits - 1; bit >= 0; bit--) {
        jac_double(c, &acc, &acc);
        if ((k[bit / 32] >> (bit % 32)) & 1u) jac_add(c, &acc, &acc, p);
    }
    *r = acc;
}

/* true, якщо (x,y) задовольняє y^2 = x^3 - 3x + b (mod p) і лежить у [0,p) */
static int on_curve(const struct curve *c, const uint32_t *x, const uint32_t *y) {
    if (bn_cmp(x, c->p, c->nw) >= 0 || bn_cmp(y, c->p, c->nw) >= 0) return 0;
    uint32_t lhs[P384_WORDS], x3[P384_WORDS], t[P384_WORDS], rhs[P384_WORDS];
    sqrm(c, lhs, y);
    sqrm(c, t, x); mulm(c, x3, t, x);
    addm(c, t, x, x); addm(c, t, t, x);                   /* 3x */
    subm(c, rhs, x3, t);
    addm(c, rhs, rhs, c->b);
    return !bn_cmp(lhs, rhs, c->nw);
}

static int ecc_verify(const struct curve *c, const uint8_t *qxb, const uint8_t *qyb, const uint8_t *hashb,
                       const uint8_t *rb8, const uint8_t *sb8) {
    int nw = c->nw, bytes = nw * 4;
    uint32_t Qx[P384_WORDS], Qy[P384_WORDS], r[P384_WORDS], s[P384_WORDS], e[P384_WORDS];
    bn_from_be(Qx, qxb, (uint32_t)bytes, nw); bn_from_be(Qy, qyb, (uint32_t)bytes, nw);
    bn_from_be(r, rb8, (uint32_t)bytes, nw); bn_from_be(s, sb8, (uint32_t)bytes, nw);
    bn_from_be(e, hashb, (uint32_t)bytes, nw);
    if (!on_curve(c, Qx, Qy)) return 0;
    if (bn_is_zero(r, nw) || bn_cmp(r, c->n, nw) >= 0) return 0;
    if (bn_is_zero(s, nw) || bn_cmp(s, c->n, nw) >= 0) return 0;

    uint32_t w[P384_WORDS], u1[P384_WORDS], u2[P384_WORDS];
    bn_modinv(w, s, c->n, nw);
    bn_mulmod(u1, e, w, c->n, nw);
    bn_mulmod(u2, r, w, c->n, nw);

    struct jpoint g, q, r1, r2, res;
    for (int i = 0; i < nw; i++) { g.x[i] = c->gx[i]; g.y[i] = c->gy[i]; g.z[i] = 0; }
    g.z[0] = 1;
    for (int i = 0; i < nw; i++) { q.x[i] = Qx[i]; q.y[i] = Qy[i]; q.z[i] = 0; }
    q.z[0] = 1;
    jac_mul(c, &r1, &g, u1, bytes * 8);
    jac_mul(c, &r2, &q, u2, bytes * 8);
    jac_add(c, &res, &r1, &r2);
    if (jac_is_infinity(c, &res)) return 0;

    uint32_t zinv[P384_WORDS], zinv2[P384_WORDS], x[P384_WORDS], v[P384_WORDS];
    bn_modinv(zinv, res.z, c->p, nw);
    sqrm(c, zinv2, zinv);
    mulm(c, x, res.x, zinv2);                             /* афінний x; y не потрібен - перевіряємо лише x mod n */
    if (bn_cmp(x, c->n, nw) >= 0) bn_sub(v, x, c->n, nw); else for (int i = 0; i < nw; i++) v[i] = x[i];
    return !bn_cmp(v, r, nw);
}

int p256_verify(const uint8_t qx[32], const uint8_t qy[32], const uint8_t hash[32], const uint8_t r[32], const uint8_t s[32]) {
    return ecc_verify(&CURVE_P256, qx, qy, hash, r, s);
}
int p384_verify(const uint8_t qx[48], const uint8_t qy[48], const uint8_t hash[48], const uint8_t r[48], const uint8_t s[48]) {
    return ecc_verify(&CURVE_P384, qx, qy, hash, r, s);
}
int p256_mul(uint8_t ox[32], uint8_t oy[32], const uint8_t kb[32], const uint8_t *px, const uint8_t *py) {
    const struct curve *c = &CURVE_P256;
    uint32_t k[P384_WORDS], zi[P384_WORDS], z2[P384_WORDS], x[P384_WORDS], y[P384_WORDS];
    struct jpoint p, r;
    bn_from_be(k, kb, 32, 8);
    if (bn_is_zero(k, 8) || bn_cmp(k, c->n, 8) >= 0) return 0;
    for (int i = 0; i < 8; i++) { p.x[i] = c->gx[i]; p.y[i] = c->gy[i]; p.z[i] = i == 0; }
    if (px) { bn_from_be(p.x, px, 32, 8); bn_from_be(p.y, py, 32, 8); if (!on_curve(c, p.x, p.y)) return 0; }      /* чужа точка поза кривою видала б біти ключа */
    jac_mul(c, &r, &p, k, 256);
    if (jac_is_infinity(c, &r)) return 0;
    bn_modinv(zi, r.z, c->p, 8);
    sqrm(c, z2, zi); mulm(c, x, r.x, z2); mulm(c, z2, z2, zi); mulm(c, y, r.y, z2);
    bn_to_be(ox, 32, x, 8); bn_to_be(oy, 32, y, 8);
    return 1;
}
