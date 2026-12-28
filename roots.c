/* Розбір вбудованих коренів (один раз, ліниво) і пошук за іменем видавця (сирий DER Name, побайтове
 * порівняння - спрощення без нормалізації RFC 5280, як і для решти ланцюжка в x509.c). */
#include "roots.h"
#include "roots_data.h"
#include "klib.h"

struct root_entry { const char *hex; uint32_t len; const char *name; };
static const struct root_entry entries[] = {
    { ROOT_ISRG_ROOT_X1_HEX, ROOT_ISRG_ROOT_X1_LEN, "ISRG Root X1" },
    { ROOT_AMAZON_ROOT_CA1_HEX, ROOT_AMAZON_ROOT_CA1_LEN, "Amazon Root CA 1" },
    { ROOT_AMAZON_ROOT_CA2_HEX, ROOT_AMAZON_ROOT_CA2_LEN, "Amazon Root CA 2" },
    { ROOT_AMAZON_ROOT_CA3_HEX, ROOT_AMAZON_ROOT_CA3_LEN, "Amazon Root CA 3" },
    { ROOT_AMAZON_ROOT_CA4_HEX, ROOT_AMAZON_ROOT_CA4_LEN, "Amazon Root CA 4" },
    { ROOT_DIGICERT_GLOBAL_G2_HEX, ROOT_DIGICERT_GLOBAL_G2_LEN, "DigiCert Global Root G2" },
    { ROOT_DIGICERT_GLOBAL_G3_HEX, ROOT_DIGICERT_GLOBAL_G3_LEN, "DigiCert Global Root G3" },
    { ROOT_GLOBALSIGN_R46_HEX, ROOT_GLOBALSIGN_R46_LEN, "GlobalSign Root R46" },
    { ROOT_GLOBALSIGN_ECC_R5_HEX, ROOT_GLOBALSIGN_ECC_R5_LEN, "GlobalSign ECC Root CA - R5" },
    { ROOT_USERTRUST_RSA_HEX, ROOT_USERTRUST_RSA_LEN, "USERTrust RSA Certification Authority" },
    { ROOT_USERTRUST_ECC_HEX, ROOT_USERTRUST_ECC_LEN, "USERTrust ECC Certification Authority" },
    { ROOT_GTS_ROOT_R1_HEX, ROOT_GTS_ROOT_R1_LEN, "GTS Root R1" },
    { ROOT_MICROSOFT_RSA_2017_HEX, ROOT_MICROSOFT_RSA_2017_LEN, "Microsoft RSA Root CA 2017" },
    { ROOT_MICROSOFT_ECC_2017_HEX, ROOT_MICROSOFT_ECC_2017_LEN, "Microsoft ECC Root CA 2017" },
    { ROOT_SSLCOM_RSA_HEX, ROOT_SSLCOM_RSA_LEN, "SSL.com Root CA RSA" },
    { ROOT_SSLCOM_ECC_HEX, ROOT_SSLCOM_ECC_LEN, "SSL.com Root CA ECC" },
    { ROOT_GODADDY_G2_HEX, ROOT_GODADDY_G2_LEN, "Go Daddy Root CA - G2" },
    { ROOT_COMODO_RSA_HEX, ROOT_COMODO_RSA_LEN, "COMODO RSA Certification Authority" },
    { ROOT_ISRG_ROOT_X2_HEX, ROOT_ISRG_ROOT_X2_LEN, "ISRG Root X2" },
    { ROOT_GTS_ROOT_R4_HEX, ROOT_GTS_ROOT_R4_LEN, "GTS Root R4" },
    { ROOT_ISRG_ROOT_YR_HEX, ROOT_ISRG_ROOT_YR_LEN, "ISRG Root YR" },
    { ROOT_ISRG_ROOT_YE_HEX, ROOT_ISRG_ROOT_YE_LEN, "ISRG Root YE" },
    { ROOT_GLOBALSIGN_R3_HEX, ROOT_GLOBALSIGN_R3_LEN, "GlobalSign Root CA - R3" },
    { ROOT_SSLCOM_ECC_2022_HEX, ROOT_SSLCOM_ECC_2022_LEN, "SSL.com TLS ECC Root CA 2022" },
};
#define NROOTS ((int)(sizeof entries / sizeof entries[0]))

static struct x509_cert parsed[NROOTS];
static uint8_t bufs[NROOTS][4096];     /* x509_cert зберігає вказівники у вхідний буфер - кожному кореню свій, назавжди */
static int ok[NROOTS];
static int inited = 0;

static void hex_decode(const char *s, uint8_t *o, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        uint8_t v = 0;
        for (int k = 0; k < 2; k++) {
            char c = s[i * 2 + k];
            v = (uint8_t)(v << 4) | (uint8_t)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
        }
        o[i] = v;
    }
}

void roots_init(void) {
    if (inited) return;
    inited = 1;
    for (int i = 0; i < NROOTS; i++) {
        uint32_t n = entries[i].len;
        if (n > sizeof bufs[i]) { ok[i] = 0; continue; }
        hex_decode(entries[i].hex, bufs[i], n);
        ok[i] = x509_parse(bufs[i], n, &parsed[i]);
    }
}

int roots_find(const uint8_t *issuer_der, uint32_t issuer_len, struct x509_pubkey *out) {
    roots_init();
    for (int i = 0; i < NROOTS; i++) {
        if (!ok[i]) continue;
        if (parsed[i].subject_len == issuer_len && !memcmp(parsed[i].subject, issuer_der, issuer_len)) {
            *out = parsed[i].pub;
            return 1;
        }
    }
    return 0;
}
int roots_count(void) { return NROOTS; }
const char *roots_name(int i) { return i >= 0 && i < NROOTS ? entries[i].name : ""; }
