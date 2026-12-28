/* X.509: власний ланцюжок RSA (локальний CA, OpenSSL) і справжній ланцюжок ECDSA (example.com, 2026-12-28) -
 * make test. certs_gen.h згенеровано tests/gen_certs (не редагувати вручну). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../x509.h"
#include "certs_gen.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint32_t hexdec(const char *s, uint8_t *o) {
    uint32_t n = 0; unsigned v;
    while (s[n * 2]) { sscanf(s + n * 2, "%2x", &v); o[n] = (uint8_t)v; n++; }
    return n;
}
static int name_eq(const struct x509_cert *a_subject_holder, const uint8_t *subj, uint32_t slen, const uint8_t *issuer, uint32_t ilen) {
    (void)a_subject_holder;
    return slen == ilen && !memcmp(subj, issuer, slen);
}

int main(void) {
    static uint8_t rootb[4096], interb[4096], leafb[4096];
    static uint8_t d1b[4096], d2b[4096], d3b[4096];
    struct x509_cert root, inter, leaf, d1, d2, d3;

    uint32_t rn = hexdec(ROOT_DER, rootb), in = hexdec(INTER_DER, interb), ln = hexdec(LEAF_DER, leafb);
    CHECK(x509_parse(rootb, rn, &root) == 1);
    CHECK(x509_parse(interb, in, &inter) == 1);
    CHECK(x509_parse(leafb, ln, &leaf) == 1);

    CHECK(name_eq(0, leaf.issuer, leaf.issuer_len, inter.subject, inter.subject_len));
    CHECK(name_eq(0, inter.issuer, inter.issuer_len, root.subject, root.subject_len));
    CHECK(name_eq(0, root.issuer, root.issuer_len, root.subject, root.subject_len));   /* самопідписаний */

    CHECK(x509_verify_signature(&leaf, &inter.pub) == 1);
    CHECK(x509_verify_signature(&inter, &root.pub) == 1);
    CHECK(x509_verify_signature(&root, &root.pub) == 1);           /* корінь підписаний сам собою */
    CHECK(x509_verify_signature(&leaf, &root.pub) == 0);           /* leaf підписаний inter, не root напряму */
    CHECK(x509_verify_signature(&inter, &inter.pub) == 0);

    CHECK(leaf.pub.type == X509_KEY_RSA && inter.pub.type == X509_KEY_RSA && root.pub.type == X509_KEY_RSA);
    CHECK(!leaf.is_ca);
    CHECK(inter.is_ca && inter.has_path_len && inter.path_len == 0);
    CHECK(!root.has_path_len || root.is_ca);                        /* кореневий сертифікат тут без basicConstraints - не перевіряємо is_ca */

    CHECK(leaf.nsan == 2);
    CHECK(x509_hostname_match(&leaf, "freedomos.test") == 1);
    CHECK(x509_hostname_match(&leaf, "FreedomOS.Test") == 1);       /* без урахування регістру */
    CHECK(x509_hostname_match(&leaf, "other.test") == 0);
    CHECK(x509_hostname_match(&leaf, "sub.wild.test") == 1);        /* "*.wild.test" */
    CHECK(x509_hostname_match(&leaf, "a.b.wild.test") == 0);        /* шаблон - рівно один лейбл */
    CHECK(x509_hostname_match(&leaf, "wild.test") == 0);

    CHECK(x509_time_check(leaf.nb_tag, leaf.nb, leaf.nb_len, 1811808000, 0) == 1);     /* 2027-06-01, notBefore ok */
    CHECK(x509_time_check(leaf.na_tag, leaf.na, leaf.na_len, 1811808000, 1) == 1);     /* 2027-06-01, notAfter ok */
    CHECK(x509_time_check(leaf.nb_tag, leaf.nb, leaf.nb_len, 1577836800, 0) == 0);     /* 2020-01-01: до notBefore */
    CHECK(x509_time_check(leaf.na_tag, leaf.na, leaf.na_len, 2208988800, 1) == 0);     /* 2040-01-01: після notAfter */
    CHECK(x509_time_check(leaf.nb_tag, leaf.nb, leaf.nb_len, 1798493963, 0) == 1);     /* точна секунда notBefore - межа включно */
    CHECK(x509_time_check(leaf.nb_tag, leaf.nb, leaf.nb_len, 1798493962, 0) == 0);
    CHECK(x509_time_check(leaf.na_tag, leaf.na, leaf.na_len, 2113853963, 1) == 1);     /* точна секунда notAfter - межа включно */
    CHECK(x509_time_check(leaf.na_tag, leaf.na, leaf.na_len, 2113853964, 1) == 0);

    /* підмінений байт сигнатури - перевірка має провалитись, а не впасти */
    struct x509_cert tampered = leaf;
    tampered.sig[0] ^= 1;
    CHECK(x509_verify_signature(&tampered, &inter.pub) == 0);
    tampered = leaf; tampered.tbs = leafb; tampered.tbs_len = 10;   /* урізаний tbs: інший хеш, теж 0, не збій */
    CHECK(x509_verify_signature(&tampered, &inter.pub) == 0);

    /* пошкоджений вхід: обрізаний і випадково зіпсований DER не повинен падати (лише повертати 0) */
    struct x509_cert tmp;
    for (uint32_t n = 0; n <= ln; n += 7) CHECK(x509_parse(leafb, n, &tmp) == 0 || n == ln);
    static uint8_t mangled[4096];
    for (int seed = 0; seed < 500; seed++) {
        memcpy(mangled, leafb, ln);
        uint32_t x = (uint32_t)seed * 2654435761u;
        for (int k = 0; k < 1 + (int)(x % 5); k++) { x = x * 1103515245u + 12345u; mangled[x % ln] = (uint8_t)(x >> 16); }
        x509_parse(mangled, ln, &tmp);                               /* результат байдужий - головне, не впасти (ASan) */
    }

    /* справжній ланцюжок RSA-SHA256 (www.debian.org, знятий через TLS 2026-12-28): leaf -> Let's Encrypt YR1 -> ISRG Root YR.
     * "ISRG Root YR" тут підписаний застарілим крос-підписом ISRG Root X1, але в нашому тесті він сам - довірений корінь
     * (так само, як реальний клієнт довіряє йому за збігом DN/ключа, а не перевіряючи його власний підпис). */
    uint32_t d1n = hexdec(D1_DER, d1b), d2n = hexdec(D2_DER, d2b), d3n = hexdec(D3_DER, d3b);
    CHECK(x509_parse(d1b, d1n, &d1) == 1 && x509_parse(d2b, d2n, &d2) == 1 && x509_parse(d3b, d3n, &d3) == 1);
    CHECK(d1.pub.type == X509_KEY_RSA && d2.pub.type == X509_KEY_RSA && d3.pub.type == X509_KEY_RSA);
    CHECK(name_eq(0, d1.issuer, d1.issuer_len, d2.subject, d2.subject_len));
    CHECK(name_eq(0, d2.issuer, d2.issuer_len, d3.subject, d3.subject_len));
    CHECK(x509_verify_signature(&d1, &d2.pub) == 1);
    CHECK(x509_verify_signature(&d2, &d3.pub) == 1);                 /* "ISRG Root YR" тут - довірений корінь */
    CHECK(x509_hostname_match(&d1, "www.debian.org") == 1);
    CHECK(x509_hostname_match(&d1, "notdebian.org") == 0);
    CHECK(d2.is_ca);

    /* справжній ланцюжок ECDSA (example.com, 2026-12-28): leaf P-256/SHA-256 -> Cloudflare ECC CA (P-256/SHA-384)
     * -> SSL.com Transit (P-384/SHA-384) -> SSL.com Root (P-384) - перевіряє підтримку SHA-384/P-384-як-видавця. */
    static uint8_t c1b[4096], c2b[4096], c3b[4096], c4b[4096];
    struct x509_cert c1, c2, c3, c4;
    uint32_t c1n = hexdec(C1_DER, c1b), c2n = hexdec(C2_DER, c2b), c3n = hexdec(C3_DER, c3b), c4n = hexdec(C4_DER, c4b);
    CHECK(x509_parse(c1b, c1n, &c1) == 1 && x509_parse(c2b, c2n, &c2) == 1);
    CHECK(x509_parse(c3b, c3n, &c3) == 1 && x509_parse(c4b, c4n, &c4) == 1);
    CHECK(c1.sig_alg == X509_ECDSA_SHA256 && c2.sig_alg == X509_ECDSA_SHA384 && c3.sig_alg == X509_ECDSA_SHA384);
    CHECK(name_eq(0, c1.issuer, c1.issuer_len, c2.subject, c2.subject_len));
    CHECK(name_eq(0, c2.issuer, c2.issuer_len, c3.subject, c3.subject_len));
    CHECK(name_eq(0, c3.issuer, c3.issuer_len, c4.subject, c4.subject_len));
    CHECK(x509_verify_signature(&c1, &c2.pub) == 1);
    CHECK(x509_verify_signature(&c2, &c3.pub) == 1);
    CHECK(x509_verify_signature(&c3, &c4.pub) == 1);                 /* "SSL.com TLS ECC Root CA 2022" тут - довірений корінь */
    CHECK(x509_hostname_match(&c1, "example.com") == 1);
    CHECK(x509_hostname_match(&c1, "notexample.com") == 0);
    CHECK(c2.is_ca && c3.is_ca);

    printf("x509 ok\n");
    return 0;
}
