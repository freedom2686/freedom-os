#ifndef ASN1_H
#define ASN1_H
/* Мінімальний розбір DER (підмножина BER для X.509): лише однобайтні теги (<31, усім потрібним вистачає). */
#include <stdint.h>

#define ASN1_BOOL     0x01
#define ASN1_INT      0x02
#define ASN1_BITSTR   0x03
#define ASN1_OCTSTR   0x04
#define ASN1_NULL     0x05
#define ASN1_OID      0x06
#define ASN1_UTF8STR  0x0C
#define ASN1_SEQ      0x30
#define ASN1_SET      0x31
#define ASN1_PRINTSTR 0x13
#define ASN1_T61STR   0x14
#define ASN1_IA5STR   0x16
#define ASN1_UTCTIME  0x17
#define ASN1_GENTIME  0x18
#define ASN1_BMPSTR   0x1E
#define ASN1_CTX(n)   (0xA0 | (n))          /* контекстно-залежний конструйований [n] */
#define ASN1_CTXP(n)  (0x80 | (n))          /* контекстно-залежний примітивний [n] */

struct asn1 {
    uint8_t tag;
    uint32_t len;
    const uint8_t *data;                    /* вміст (без тегу й довжини) */
    const uint8_t *tlv;                     /* початок усього TLV (тег+довжина+вміст) - для хешування підпису */
    uint32_t tlv_len;
};
/* розібрати один TLV, що починається з *pp (у межах [*pp, end)); посувають *pp на кінець елемента.
 * 0 = помилка (вихід за межі, недопустима довжина чи тег із довгим номером). */
int  asn1_next(const uint8_t **pp, const uint8_t *end, struct asn1 *out);
/* ASN1_OID: порівняти вміст (out->data, out->len) із готовими DER-байтами ідентифікатора */
int  oid_eq(const struct asn1 *a, const uint8_t *oid, uint32_t n);
/* ASN1_INT: мала невід'ємна константа (version, тощо); -1 , якщо не влазить у int */
int  asn1_small_int(const struct asn1 *a);
#endif
