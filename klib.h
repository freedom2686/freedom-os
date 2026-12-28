#ifndef KLIB_H
#define KLIB_H
/* Мінімум стандартної бібліотеки для ядра. Прототипи збігаються з libc, тож модулі,
 * що їх використовують, збираються і на хості (tests/). */
#include <stdint.h>
#include <stddef.h>
void  *memcpy(void *d, const void *s, size_t n);
void  *memmove(void *d, const void *s, size_t n);
void  *memset(void *d, int c, size_t n);
int    memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);

static inline int ks_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static inline char ks_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
/* порівняти перші n символів без урахування регістру (s може бути коротшим) */
static inline int ks_ieqn(const char *s, const char *lit, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) if (!s[i] || ks_lower(s[i]) != ks_lower(lit[i])) return 0;
    return 1;
}
/* дописати s до рядка d у буфері розміром max (завжди з нулем у кінці) */
static inline void ks_cat(char *d, const char *s, uint32_t max) {
    uint32_t n = 0;
    while (n < max && d[n]) n++;
    if (n >= max) return;
    while (*s && n + 1 < max) d[n++] = *s++;
    d[n] = 0;
}
static inline void ks_cpy(char *d, const char *s, uint32_t max) { d[0] = 0; ks_cat(d, s, max); }
static inline void ks_catu(char *d, uint32_t v, uint32_t max) {
    char t[11]; int i = 10; t[i] = 0;
    if (!v) t[--i] = '0';
    while (v) { t[--i] = (char)('0' + v % 10); v /= 10; }
    ks_cat(d, t + i, max);
}

/* числа у мережевому порядку байтів */
static inline uint32_t get16(const uint8_t *p) { return ((uint32_t)p[0] << 8) | p[1]; }
static inline uint32_t get32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static inline void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static inline void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* днів від 1970-01-01 (вівторок) до громадянської дати y-m-d; алгоритм Говарда Хайнанта (chrono). Потрібно
 * для годинника реального часу (rtc.c) і перевірки терміну дії сертифікатів (x509.c). */
static inline int64_t ks_days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    uint32_t yoe = (uint32_t)(y - era * 400);
    uint32_t doy = (153u * (uint32_t)(m + (m > 2 ? -3 : 9)) + 2u) / 5u + (uint32_t)d - 1u;
    uint32_t doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}
#endif
