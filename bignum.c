/* Прості (не найшвидші) операції з великими числами: лише множення і бінарне ділення, без Монтгомері.
 * Застосовується до публічних значень (перевірка підписів, протокол Діффі-Геллмана), не до секретних
 * RSA-експонент - час виконання не приховуємо. */
#include "bignum.h"

int bn_cmp(const uint32_t *a, const uint32_t *b, int nw) {
    for (int i = nw - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    return 0;
}
int bn_is_zero(const uint32_t *a, int nw) {
    for (int i = 0; i < nw; i++) if (a[i]) return 0;
    return 1;
}
uint32_t bn_add(uint32_t *r, const uint32_t *a, const uint32_t *b, int nw) {
    uint64_t c = 0;
    for (int i = 0; i < nw; i++) { c += (uint64_t)a[i] + b[i]; r[i] = (uint32_t)c; c >>= 32; }
    return (uint32_t)c;
}
uint32_t bn_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, int nw) {
    uint64_t borrow = 0;
    for (int i = 0; i < nw; i++) {
        uint64_t t = (uint64_t)a[i] - b[i] - borrow;
        r[i] = (uint32_t)t;
        borrow = (t >> 32) ? 1 : 0;
    }
    return (uint32_t)borrow;
}
uint32_t bn_shl1(uint32_t *r, int nw) {
    uint32_t carry = 0;
    for (int i = 0; i < nw; i++) {
        uint32_t nc = r[i] >> 31;
        r[i] = (r[i] << 1) | carry;
        carry = nc;
    }
    return carry;
}

void bn_mul(uint32_t *r, const uint32_t *a, const uint32_t *b, int nw) {
    for (int i = 0; i < 2 * nw; i++) r[i] = 0;
    for (int i = 0; i < nw; i++) {
        uint64_t carry = 0;
        for (int j = 0; j < nw; j++) {
            uint64_t t = (uint64_t)a[i] * b[j] + r[i + j] + carry;
            r[i + j] = (uint32_t)t;
            carry = t >> 32;
        }
        r[i + nw] = (uint32_t)carry;                   /* i+nw ще не займалось - просто зберігаємо перенос */
    }
}

/* r (nw слів) = a (awords слів) mod m (nw слів, ненульовий): побітове довге ділення, старший біт a - перший.
 * Доведення коректності кроку: інваріант 0<=r<m; value=2r+bit<2m (<2^(32*nw+1)); якщо виштовхнутий при
 * зсуві старший біт=1, то value>=2^(32*nw)>m завжди (бо m<2^(32*nw)), і віднімання з переповненням
 * (bn_sub по 32*nw бітах) дає рівно потрібний залишок завдяки тому, що воно теж "позичає" той самий 2^(32*nw). */
void bn_mod(uint32_t *r, const uint32_t *a, int awords, const uint32_t *m, int nw) {
    for (int i = 0; i < nw; i++) r[i] = 0;
    for (int bit = awords * 32 - 1; bit >= 0; bit--) {
        uint32_t carry = bn_shl1(r, nw);
        r[0] |= (a[bit / 32] >> (bit % 32)) & 1u;
        if (carry || bn_cmp(r, m, nw) >= 0) bn_sub(r, r, m, nw);
    }
}
void bn_mulmod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw) {
    uint32_t t[2 * BN_MAX_WORDS];
    bn_mul(t, a, b, nw);
    bn_mod(r, t, 2 * nw, m, nw);
}
void bn_addmod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw) {
    if (bn_add(r, a, b, nw) || bn_cmp(r, m, nw) >= 0) bn_sub(r, r, m, nw);
}
void bn_submod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw) {
    if (bn_sub(r, a, b, nw)) bn_add(r, r, m, nw);       /* позика: справжній результат від'ємний - додати модуль */
}

void bn_modexp(uint32_t *r, const uint32_t *base, const uint32_t *exp, int ew, const uint32_t *m, int nw) {
    uint32_t b[BN_MAX_WORDS], acc[BN_MAX_WORDS];
    bn_mod(b, base, nw, m, nw);                         /* нормалізувати base (підпис з мережі - не довіряємо) */
    for (int i = 0; i < nw; i++) acc[i] = 0;
    acc[0] = bn_is_zero(m, nw) ? 0 : 1;                  /* acc = 1 (mod m); m=0 неможливий у коректному виклику */
    int top = ew * 32 - 1;
    while (top >= 0 && !((exp[top / 32] >> (top % 32)) & 1u)) top--;    /* пропустити старші нульові біти */
    for (int bit = top; bit >= 0; bit--) {
        bn_mulmod(acc, acc, acc, m, nw);
        if ((exp[bit / 32] >> (bit % 32)) & 1u) bn_mulmod(acc, acc, b, m, nw);
    }
    for (int i = 0; i < nw; i++) r[i] = acc[i];
}
void bn_modinv(uint32_t *r, const uint32_t *a, const uint32_t *m, int nw) {
    uint32_t e[BN_MAX_WORDS], two[BN_MAX_WORDS] = { 2 };
    bn_sub(e, m, two, nw);                              /* a^(m-2) mod m: за малою теоремою Ферма (m - просте) */
    bn_modexp(r, a, e, nw, m, nw);
}

void bn_from_be(uint32_t *r, const uint8_t *b, uint32_t blen, int nw) {
    for (int i = 0; i < nw; i++) r[i] = 0;
    for (uint32_t i = 0; i < blen; i++) {
        uint32_t bitpos = (blen - 1 - i) * 8;
        uint32_t w = bitpos / 32;
        if ((int)w < nw) r[w] |= (uint32_t)b[i] << (bitpos % 32);
    }
}
void bn_to_be(uint8_t *b, uint32_t blen, const uint32_t *a, int nw) {
    for (uint32_t i = 0; i < blen; i++) {
        uint32_t bitpos = (blen - 1 - i) * 8;
        uint32_t w = bitpos / 32;
        b[i] = (int)w < nw ? (uint8_t)(a[w] >> (bitpos % 32)) : 0;
    }
}
void bn_from_le(uint32_t *r, const uint8_t *b, uint32_t blen, int nw) {
    for (int i = 0; i < nw; i++) r[i] = 0;
    for (uint32_t i = 0; i < blen; i++) {
        uint32_t w = i / 4;
        if ((int)w < nw) r[w] |= (uint32_t)b[i] << ((i % 4) * 8);
    }
}
void bn_to_le(uint8_t *b, uint32_t blen, const uint32_t *a, int nw) {
    for (uint32_t i = 0; i < blen; i++) {
        uint32_t w = i / 4;
        b[i] = (int)w < nw ? (uint8_t)(a[w] >> ((i % 4) * 8)) : 0;
    }
}
