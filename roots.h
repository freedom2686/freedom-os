#ifndef ROOTS_H
#define ROOTS_H
/* Вбудовані довірені корені (станом на 2026-12-29): підмножина Mozilla/curl cacert.pem (ISRG Root X1/X2,
 * Amazon, DigiCert, GlobalSign, Sectigo/USERTrust, Google Trust Services, Microsoft, SSL.com, GoDaddy, COMODO)
 * плюс нові "ISRG Root YR/YE" (RSA/ECDSA) - Let's Encrypt вже випускає ними більшість сертифікатів, а в
 * офіційний пакет Mozilla вони на цей момент ще не потрапили, тож узято напряму з живих TLS-з'єднань.
 * Покриває переважну більшість сайтів, але не весь список Mozilla - невідомий видавець означає, що тут
 * просто немає цього кореня, а не обов'язково щось підозріле. Відкликання (OCSP/CRL) не перевіряється. */
#include "x509.h"
void roots_init(void);                 /* розібрати вбудовані сертифікати (один раз, ліниво з roots_find) */
int  roots_find(const uint8_t *issuer_der, uint32_t issuer_len, struct x509_pubkey *out);   /* 1 = знайдено */
int  roots_count(void);
const char *roots_name(int i);
#endif
