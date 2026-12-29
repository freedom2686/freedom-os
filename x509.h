#ifndef X509_H
#define X509_H
/* Розбір сертифіката X.509 (RFC 5280), потрібного для перевірки TLS: алгоритми - лише RSA-PKCS1v1.5-SHA256
 * і ECDSA-P256-SHA256 (підпис і відкритий ключ, незалежно одне від одного); RSASSA-PSS, інші криві,
 * стиснені точки EC - не підтримуються (сертифікат відхиляється). Ім'я видавця/суб'єкта порівнюємо
 * побайтово (сирий DER Name), без нормалізації per RFC 5280 - спрощення. */
#include <stdint.h>

/* sig_alg (чим підписано ЦЕЙ сертифікат) і pub.type (яким є його ВЛАСНИЙ ключ) - незалежні осі:
 * підпис SHA-256 чи SHA-384 роблять і RSA-, і EC-ключем, а ключ видавця - P-256 чи P-384 - окреме питання.
 * У реальних CA вони завжди узгоджені (SHA-256 з P-256, SHA-384 з P-384) - лише ці дві пари й підтримуємо. */
enum { X509_RSA_SHA256, X509_ECDSA_SHA256, X509_RSA_SHA384, X509_ECDSA_SHA384 };
enum { X509_KEY_RSA, X509_KEY_P256, X509_KEY_P384 };
#define X509_MAX_SAN 100

struct x509_pubkey {
    int type;                           /* X509_KEY_* */
    uint8_t rsa_n[512]; uint32_t rsa_nlen; uint32_t rsa_e;
    uint8_t ec_x[48], ec_y[48];          /* P-256: перші 32 байти; P-384: усі 48 */
};
struct x509_cert {
    const uint8_t *tbs; uint32_t tbs_len;              /* для перевірки підпису видавцем */
    const uint8_t *issuer; uint32_t issuer_len;         /* сирі DER-байти Name (разом з тегом SEQUENCE) */
    const uint8_t *subject; uint32_t subject_len;
    int sig_alg;                                        /* X509_RSA_SHA256 тощо - яким алгоритмом підписано ЦЕЙ сертифікат */
    uint8_t sig[512]; uint32_t sig_len;
    struct x509_pubkey pub;
    int is_ca, has_path_len, path_len;
    uint8_t nb_tag, na_tag;
    const uint8_t *nb; uint32_t nb_len;                 /* UTCTime/GeneralizedTime - сирі байти */
    const uint8_t *na; uint32_t na_len;
    struct { const uint8_t *s; uint32_t n; } san[X509_MAX_SAN]; int nsan;
    const uint8_t *cn; uint32_t cn_len;                 /* запасний варіант, якщо немає SAN */
};

int x509_parse(const uint8_t *der, uint32_t len, struct x509_cert *out);          /* 1 = ok */
int x509_time_check(uint8_t tag, const uint8_t *s, uint32_t n, int64_t now, int after);  /* after: 0=notBefore,1=notAfter; 1=ok */
int x509_verify_signature(const struct x509_cert *subj, const struct x509_pubkey *issuer_pub);
/* Підпис ECDSA (DER) ключем P-256 або P-384; хеш - 32 чи 48 байтів, крива від нього не залежить (FIPS 186-4) */
int x509_ecdsa_verify(const struct x509_pubkey *pub, const uint8_t *hash, uint32_t hlen, const uint8_t *sig, uint32_t slen);
int x509_hostname_match(const struct x509_cert *c, const char *host);
#endif
