#ifndef RSA_H
#define RSA_H
/* RSA: лише перевірка підписів PKCS#1 v1.5 з SHA-256 (для TLS ServerKeyExchange і x.509). Без приватного ключа. */
#include <stdint.h>
#define RSA_MAX_BYTES 512                  /* 4096 біт - максимум (bignum.h: BN_MAX_WORDS=128) */
/* n - модуль (старший байт перший, nlen байт, до 512 - RSA-4096); e - показник (зазвичай 65537);
 * sig - підпис (той самий розмір, що n); hash - SHA-256(підписаних даних). 1 = підпис дійсний. */
int rsa_pkcs1_verify_sha256(const uint8_t *n, uint32_t nlen, uint32_t e, const uint8_t *sig, uint32_t siglen, const uint8_t hash[32]);
int rsa_pkcs1_verify_sha384(const uint8_t *n, uint32_t nlen, uint32_t e, const uint8_t *sig, uint32_t siglen, const uint8_t hash[48]);
#endif
