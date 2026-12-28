#ifndef TLS_H
#define TLS_H
/* TLS 1.2 (RFC 5246), клієнт: лише ECDHE (X25519, RFC 8422/7748) + AES-128-GCM (RFC 5288), сертифікати -
 * RSA-SHA256/384 чи ECDSA-P256/384-SHA256/384 (x509.c). Без сесій, ALPN, клієнтських сертифікатів, TLS 1.3. */
#include <stdint.h>
enum {
    TLS_OK = 0, TLS_EALERT = -60, TLS_EPROTO = -61, TLS_EUNTRUSTED = -62, TLS_EHOSTNAME = -63,
    TLS_EEXPIRED = -64, TLS_ECIPHER = -65, TLS_ECERT = -66, TLS_ENOMEM = -67, TLS_ECLOSED = -68
};
/* ip/port - усередині встановлюється TCP-з'єднання (як tcp_open); hostname - для SNI й перевірки сертифіката.
 * Повертає номер з'єднання (невід'ємний) або код помилки TLS_E... чи NET_E... (від'ємний). */
int  tls_open(uint32_t ip, uint16_t port, const char *hostname, volatile int *abort);
int  tls_send(int c, const void *data, uint32_t len);
int  tls_recv(int c, void *buf, uint32_t max, uint32_t timeout, volatile int *abort);   /* 0 = сервер закрив */
void tls_close(int c);
const char *tls_strerror(int e);
#endif
