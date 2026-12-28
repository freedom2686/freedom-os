#ifndef X25519_H
#define X25519_H
/* Curve25519 / X25519 (RFC 7748) - для ECDHE у TLS. Усі 32-байтні значення - молодший байт перший. */
#include <stdint.h>
void x25519_clamp(uint8_t k[32]);                                /* застосувати до щойно згенерованого приватного скаляра */
void x25519(uint8_t out[32], const uint8_t scalar[32], const uint8_t u[32]);   /* out = scalar * u (u-координата) */
extern const uint8_t x25519_base[32];                             /* базова точка кривої, u = 9 */
#endif
