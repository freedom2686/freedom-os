#ifndef BIGNUM_H
#define BIGNUM_H
/* Довільна точність без ділення "по слову" (лише генерик): використовується RSA (до 4096 біт),
 * P-256 (256 біт, модуль поля і порядок кривої) і X25519 (256 біт, модуль 2^255-19).
 * Усі функції беруть явну кількість 32-бітних слів nw (молодше слово - d[0]) і не виділяють пам'ять. */
#include <stdint.h>
#define BN_MAX_WORDS 128                   /* 4096 біт - максимум (RSA-4096) */

int      bn_cmp(const uint32_t *a, const uint32_t *b, int nw);                 /* -1, 0, 1 */
int      bn_is_zero(const uint32_t *a, int nw);
uint32_t bn_add(uint32_t *r, const uint32_t *a, const uint32_t *b, int nw);     /* повертає перенос 0/1 */
uint32_t bn_sub(uint32_t *r, const uint32_t *a, const uint32_t *b, int nw);     /* повертає позику 0/1; r = a - b (mod 2^(32*nw)) */
uint32_t bn_shl1(uint32_t *r, int nw);                                          /* r <<= 1; повертає виштовхнутий старший біт */

void bn_mul(uint32_t *r /* 2*nw */, const uint32_t *a, const uint32_t *b, int nw);
void bn_mod(uint32_t *r /* nw */, const uint32_t *a, int awords, const uint32_t *m, int nw);  /* r = a mod m (бінарне ділення) */
void bn_mulmod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw); /* r = a*b mod m */
void bn_addmod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw);
void bn_submod(uint32_t *r, const uint32_t *a, const uint32_t *b, const uint32_t *m, int nw);
/* r = base^exp mod m; exp - будь-якої довжини (ew слів), base автоматично зводиться mod m */
void bn_modexp(uint32_t *r, const uint32_t *base, const uint32_t *exp, int ew, const uint32_t *m, int nw);
void bn_modinv(uint32_t *r, const uint32_t *a, const uint32_t *m, int nw);      /* за малою теоремою Ферма: m - просте */

void bn_from_be(uint32_t *r, const uint8_t *b, uint32_t blen, int nw);         /* DER INTEGER, SEC1 - старший байт перший */
void bn_to_be(uint8_t *b, uint32_t blen, const uint32_t *a, int nw);
void bn_from_le(uint32_t *r, const uint8_t *b, uint32_t blen, int nw);         /* RFC 7748 (X25519) - молодший байт перший */
void bn_to_le(uint8_t *b, uint32_t blen, const uint32_t *a, int nw);
#endif
