/* Вбудовані корені: знаходить правильний корінь за іменем видавця і перевіряє підпис ним - на двох
 * реальних ланцюжках (www.debian.org через нове "ISRG Root YR", en.wikipedia.org через "ISRG Root YE"),
 * знятих 2026-12-29. Самі ці ролі ще не в офіційному пакеті Mozilla - embed.c бере їх із живих з'єднань. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../roots.h"
#include "certs_gen.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint32_t hexdec(const char *s, uint8_t *o) {
    uint32_t n = 0; unsigned v;
    while (s[n * 2]) { sscanf(s + n * 2, "%2x", &v); o[n] = (uint8_t)v; n++; }
    return n;
}

int main(void) {
    CHECK(roots_count() >= 20);
    for (int i = 0; i < roots_count(); i++) CHECK(roots_name(i)[0]);

    static uint8_t d1b[4096], d2b[4096], w1b[4096], w2b[4096];
    struct x509_cert d1, d2, w1, w2;
    uint32_t d1n = hexdec(D1_DER, d1b), d2n = hexdec(D2_DER, d2b);
    uint32_t w1n = hexdec(W1_DER, w1b), w2n = hexdec(W2_DER, w2b);
    CHECK(x509_parse(d1b, d1n, &d1) == 1 && x509_parse(d2b, d2n, &d2) == 1);
    CHECK(x509_parse(w1b, w1n, &w1) == 1 && x509_parse(w2b, w2n, &w2) == 1);

    struct x509_pubkey pub;
    CHECK(roots_find(d2.issuer, d2.issuer_len, &pub) == 1);           /* шукаємо "ISRG Root YR" за іменем видавця d2 */
    CHECK(pub.type == X509_KEY_RSA);
    CHECK(x509_verify_signature(&d1, &d2.pub) == 1);
    CHECK(x509_verify_signature(&d2, &pub) == 1);                    /* повний ланцюжок аж до вбудованого кореня */

    CHECK(roots_find(w2.issuer, w2.issuer_len, &pub) == 1);           /* "ISRG Root YE" */
    CHECK(pub.type == X509_KEY_P384);
    CHECK(x509_verify_signature(&w1, &w2.pub) == 1);
    CHECK(x509_verify_signature(&w2, &pub) == 1);

    uint8_t bogus[40] = "not a real issuer name, just junk bytes";
    CHECK(roots_find(bogus, sizeof bogus, &pub) == 0);                /* невідомий видавець - не знайдено, не впало */

    printf("roots ok\n");
    return 0;
}
