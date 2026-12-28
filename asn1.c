/* DER - дані з мережі, тож усі межі і довжини перевіряємо явно (ніколи не довіряємо вкладеним полям). */
#include "asn1.h"
#include "klib.h"

int asn1_next(const uint8_t **pp, const uint8_t *end, struct asn1 *out) {
    const uint8_t *p = *pp;
    if (p >= end) return 0;
    const uint8_t *tlv = p;
    uint8_t tag = *p++;
    if ((tag & 0x1F) == 0x1F) return 0;                 /* багатобайтний номер тегу - не підтримуємо (не потрібен у x.509) */
    if (p >= end) return 0;
    uint32_t len;
    uint8_t b0 = *p++;
    if (!(b0 & 0x80)) len = b0;
    else {
        uint32_t n = b0 & 0x7F;
        if (n == 0 || n > 4 || (uint32_t)(end - p) < n) return 0;          /* невизначена довжина (BER) теж не підтримуємо */
        len = 0;
        for (uint32_t i = 0; i < n; i++) len = (len << 8) | *p++;
        if (len < 0x80 || (n > 1 && len < (1u << (8 * (n - 1))))) return 0; /* не мінімальна форма довжини - відхилити */
    }
    if (len > (uint32_t)(end - p)) return 0;
    out->tag = tag; out->len = len; out->data = p;
    out->tlv = tlv; out->tlv_len = (uint32_t)(p + len - tlv);
    *pp = p + len;
    return 1;
}

int oid_eq(const struct asn1 *a, const uint8_t *oid, uint32_t n) {
    return a->tag == ASN1_OID && a->len == n && !memcmp(a->data, oid, n);
}

int asn1_small_int(const struct asn1 *a) {
    if (a->tag != ASN1_INT || !a->len || a->len > 4) return -1;
    if (a->data[0] & 0x80) return -1;                   /* від'ємне - не наш випадок */
    int v = 0;
    for (uint32_t i = 0; i < a->len; i++) v = (v << 8) | a->data[i];
    return v;
}
