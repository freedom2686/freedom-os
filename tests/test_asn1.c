/* DER: короткі й довгі форми довжини, вкладені SEQUENCE, пошкоджені дані - make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../asn1.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

int main(void) {
    /* SEQUENCE { INTEGER 5, OCTET STRING "hi", [0] { BOOLEAN true } } - коротка форма довжини */
    uint8_t buf[] = { 0x30, 0x0C, 0x02, 0x01, 0x05, 0x04, 0x02, 'h', 'i', 0xA0, 0x03, 0x01, 0x01, 0xFF };
    const uint8_t *p = buf, *end = buf + sizeof buf;
    struct asn1 seq;
    CHECK(asn1_next(&p, end, &seq) && seq.tag == ASN1_SEQ && seq.len == 12 && p == end);
    CHECK(seq.tlv == buf && seq.tlv_len == sizeof buf);

    const uint8_t *q = seq.data, *qend = seq.data + seq.len;
    struct asn1 a;
    CHECK(asn1_next(&q, qend, &a) && a.tag == ASN1_INT && asn1_small_int(&a) == 5);
    CHECK(asn1_next(&q, qend, &a) && a.tag == ASN1_OCTSTR && a.len == 2 && !memcmp(a.data, "hi", 2));
    CHECK(asn1_next(&q, qend, &a) && a.tag == ASN1_CTX(0) && a.len == 3);
    const uint8_t *r = a.data, *rend = a.data + a.len;
    struct asn1 bl;
    CHECK(asn1_next(&r, rend, &bl) && bl.tag == ASN1_BOOL && bl.data[0] == 0xFF);
    CHECK(q == qend && r == rend);                      /* нічого зайвого не лишилось */
    CHECK(!asn1_next(&q, qend, &a));                    /* за кінцем - помилка, не читання поза межами */

    /* довга форма довжини: один і два байти */
    uint8_t long1[3 + 130] = { 0x04, 0x81, 130 };
    p = long1; end = long1 + sizeof long1;
    CHECK(asn1_next(&p, end, &a) && a.tag == ASN1_OCTSTR && a.len == 130 && p == end);

    uint8_t long2[4 + 300] = { 0x04, 0x82, 0x01, 0x2C };     /* 0x012C = 300 */
    p = long2; end = long2 + sizeof long2;
    CHECK(asn1_next(&p, end, &a) && a.len == 300 && p == end);

    /* некоректні випадки: не повинно ламатись чи читати поза масивом */
    uint8_t bad1[] = { 0x04, 0x05, 'a', 'b' };                        /* довжина більша за наявні дані */
    p = bad1; end = bad1 + sizeof bad1; CHECK(!asn1_next(&p, end, &a));
    uint8_t bad2[] = { 0x04, 0x81, 0x7F, 1 };                         /* довга форма для значення < 0x80 (не мінімальна) */
    p = bad2; end = bad2 + sizeof bad2; CHECK(!asn1_next(&p, end, &a));
    uint8_t bad3[] = { 0x04 };                                        /* обірвано після тегу */
    p = bad3; end = bad3 + sizeof bad3; CHECK(!asn1_next(&p, end, &a));
    uint8_t bad4[] = { 0x1F, 0x81, 0x00, 0x01, 'x' };                 /* багатобайтний номер тегу - не підтримуємо */
    p = bad4; end = bad4 + sizeof bad4; CHECK(!asn1_next(&p, end, &a));
    uint8_t bad5[6 + 16] = { 0x04, 0x85, 0, 0, 0, 1, 0 };             /* 5 байт довжини - забагато, не підтримуємо */
    p = bad5; end = bad5 + sizeof bad5; CHECK(!asn1_next(&p, end, &a));
    uint8_t bad6[] = { 0x04, 0x84, 0xFF, 0xFF, 0xFF, 0xFF };          /* 4 байти довжини, але це 0xFFFFFFFF - й близько немає стільки даних */
    p = bad6; end = bad6 + sizeof bad6; CHECK(!asn1_next(&p, end, &a));
    CHECK(!asn1_next(&p, p, &a));                                     /* порожній діапазон */

    static const uint8_t ecdsa_oid[] = { 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 };
    uint8_t oidbuf[] = { 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02 };
    p = oidbuf; end = oidbuf + sizeof oidbuf;
    CHECK(asn1_next(&p, end, &a) && oid_eq(&a, ecdsa_oid, sizeof ecdsa_oid));
    oidbuf[9] ^= 1; p = oidbuf; CHECK(asn1_next(&p, end, &a) && !oid_eq(&a, ecdsa_oid, sizeof ecdsa_oid));

    printf("asn1 ok\n");
    return 0;
}
