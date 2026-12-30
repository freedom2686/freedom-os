/* Прості операції з великими числами: множення "у стовпчик" і ділення словами, без Монтгомері.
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

/* r (nw слів) = a (awords слів) mod m (nw слів, ненульовий): ділення стовпчиком по 32 біти (Кнут, т. 2, алгоритм D).
 * Цифру частки оцінюємо за двома старшими словами m, зсунутого так, щоб його старший біт був 1: тоді оцінка завелика
 * щонайбільше на 1, і цю одиницю виправляє додавання назад. */
void bn_mod(uint32_t *r, const uint32_t *a, int awords, const uint32_t *m, int nw) {
    uint32_t u[2 * BN_MAX_WORDS + 1], v[BN_MAX_WORDS];
    int n = nw, s = 0;
    while (n && !m[n - 1]) n--;
    while (awords && !a[awords - 1]) awords--;
    if (!n || awords < n) { for (int i = 0; i < nw; i++) r[i] = n && i < awords ? a[i] : 0; return; }
    if (n == 1) {
        uint64_t t = 0;
        for (int i = awords - 1; i >= 0; i--) t = (t << 32 | a[i]) % m[0];
        for (int i = 0; i < nw; i++) r[i] = 0;
        r[0] = (uint32_t)t;
        return;
    }
    while (!(m[n - 1] << s >> 31)) s++;
    for (int i = n - 1; i >= 0; i--) v[i] = m[i] << s | (s && i ? m[i - 1] >> (32 - s) : 0);
    u[awords] = s ? a[awords - 1] >> (32 - s) : 0;
    for (int i = awords - 1; i >= 0; i--) u[i] = a[i] << s | (s && i ? a[i - 1] >> (32 - s) : 0);
    for (int j = awords - n; j >= 0; j--) {
        uint64_t num = (uint64_t)u[j + n] << 32 | u[j + n - 1], q, rem, carry = 0, borrow = 0;
        if (u[j + n] >= v[n - 1]) q = 0xFFFFFFFFu; else q = num / v[n - 1];
        rem = num - q * v[n - 1];
        while (!(rem >> 32) && q * v[n - 2] > (rem << 32 | u[j + n - 2])) { q--; rem += v[n - 1]; }
        for (int i = 0; i < n; i++) {
            uint64_t p = q * v[i] + carry, t = (uint64_t)u[i + j] - (uint32_t)p - borrow;
            carry = p >> 32; u[i + j] = (uint32_t)t; borrow = t >> 63;
        }
        uint64_t t = (uint64_t)u[j + n] - carry - borrow;
        u[j + n] = (uint32_t)t;
        if (t >> 63) {                                 /* оцінка була на 1 завелика */
            uint64_t c = 0;
            for (int i = 0; i < n; i++) { c += (uint64_t)u[i + j] + v[i]; u[i + j] = (uint32_t)c; c >>= 32; }
            u[j + n] += (uint32_t)c;
        }
    }
    for (int i = 0; i < nw; i++) r[i] = i < n ? u[i] >> s | (s ? u[i + 1] << (32 - s) : 0) : 0;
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
