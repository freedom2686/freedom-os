#ifndef CRYPTO_H
#define CRYPTO_H
/* Криптографія, потрібна для WPA2-PSK: SHA-1, HMAC, PBKDF2, PRF, AES-128, розгортання ключів, CCMP. */
#include <stdint.h>

struct sha1 { uint32_t h[5]; uint8_t buf[64]; uint32_t len; };
void sha1_init(struct sha1 *s);
void sha1_add(struct sha1 *s, const void *data, uint32_t n);
void sha1_end(struct sha1 *s, uint8_t out[20]);
void hmac_sha1(const uint8_t *key, uint32_t klen, const uint8_t *data, uint32_t n, uint8_t out[20]);

/* PBKDF2(пароль, SSID, 4096 ітерацій, 32 байти) - порціями, щоб не зупиняти систему */
struct pbkdf2 { char pass[64]; uint8_t ssid[36]; uint32_t ssid_len, block, iter; uint8_t u[20], t[20], out[40]; };
void pbkdf2_start(struct pbkdf2 *p, const char *pass, const uint8_t *ssid, uint32_t ssid_len);
int  pbkdf2_step(struct pbkdf2 *p, int iterations);         /* 1 = готово, ключ у p->out[0..31] */

void wpa_prf(const uint8_t *key, uint32_t klen, const char *label, const uint8_t *data, uint32_t n, uint8_t *out, uint32_t outlen);

struct aes128 { uint8_t rk[176]; };
void aes_key(struct aes128 *a, const uint8_t key[16]);
void aes_enc(const struct aes128 *a, const uint8_t in[16], uint8_t out[16]);
void aes_dec(const struct aes128 *a, const uint8_t in[16], uint8_t out[16]);
void aes_wrap(const uint8_t kek[16], const uint8_t *in, uint32_t n, uint8_t *out);      /* n кратне 8; out: n + 8 */
int  aes_unwrap(const uint8_t kek[16], const uint8_t *in, uint32_t n, uint8_t *out);    /* out: n - 8; 0 = ok */

/* CCM з параметрами CCMP: nonce 13 байт, MIC 8 байт */
void ccm_encrypt(const struct aes128 *a, const uint8_t nonce[13], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, uint8_t mic[8]);
int  ccm_decrypt(const struct aes128 *a, const uint8_t nonce[13], const uint8_t *aad, uint32_t alen, uint8_t *data, uint32_t n, const uint8_t mic[8]);

int  ct_differ(const uint8_t *a, const uint8_t *b, uint32_t n);    /* порівняння за сталий час */
void rnd_bytes(uint8_t *out, uint32_t n);
#endif
