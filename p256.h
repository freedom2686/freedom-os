#ifndef P256_H
#define P256_H
/* NIST P-256 і P-384: перевірка підписів ECDSA (для TLS, x.509) та обмін ключами ECDH на P-256.
 * hash - SHA-256 (32 байти) для P-256, SHA-384 (48 байт, з якого беруться старші 32 для P-256-за-підписом) чи
 * повні 48 байт SHA-384 для P-384 (саме так підписують сучасні CA: P-256+SHA-256 на листі, P-384+SHA-384 вище). */
#include <stdint.h>
#define P384_WORDS 12
/* qx, qy, r, s - по 32 байти (SEC1, старший байт перший); hash - 32 байти (SHA-256). */
int p256_verify(const uint8_t qx[32], const uint8_t qy[32], const uint8_t hash[32], const uint8_t r[32], const uint8_t s[32]);
/* qx, qy, r, s - по 48 байт; hash - 48 байт (SHA-384). */
int p384_verify(const uint8_t qx[48], const uint8_t qy[48], const uint8_t hash[48], const uint8_t r[48], const uint8_t s[48]);
/* ECDH: (ox, oy) = k * (px, py); px = 0 - базова точка (власний відкритий ключ). 1 = ok; 0 - точка не на кривій, k поза
 * [1, n-1] або вийшла нескінченність. Час залежить від k, тож k має бути одноразовим (так і є: новий на кожне з'єднання). */
int p256_mul(uint8_t ox[32], uint8_t oy[32], const uint8_t k[32], const uint8_t *px, const uint8_t *py);
#endif
