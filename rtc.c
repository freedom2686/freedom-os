/* Читання годинника CMOS. Читаємо двічі й порівнюємо - щоб не впіймати момент оновлення посеред читання. */
#include "rtc.h"
#include "klib.h"

static inline void outb(uint16_t p, uint8_t v) { __asm__ volatile("outb %0, %1" : : "a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }

static uint8_t cmos(uint8_t reg) { outb(0x70, reg); return inb(0x71); }
static int updating(void) { outb(0x70, 0x0A); return inb(0x71) & 0x80; }

struct rtc_raw { uint8_t sec, min, hour, day, mon, year, regb; };
static void cmos_read(struct rtc_raw *r) {
    while (updating()) { }
    r->sec = cmos(0x00); r->min = cmos(0x02); r->hour = cmos(0x04);
    r->day = cmos(0x07); r->mon = cmos(0x08); r->year = cmos(0x09);
    r->regb = cmos(0x0B);
}
static int raw_eq(const struct rtc_raw *a, const struct rtc_raw *b) {
    return a->sec == b->sec && a->min == b->min && a->hour == b->hour &&
           a->day == b->day && a->mon == b->mon && a->year == b->year;
}
static uint8_t bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }

uint32_t rtc_now_unix(void) {
    struct rtc_raw a, b;
    int tries = 0;
    cmos_read(&a);
    do { cmos_read(&b); if (raw_eq(&a, &b)) break; a = b; } while (++tries < 8);

    int bin = b.regb & 0x04, hr24 = b.regb & 0x02;
    uint8_t sec = bin ? b.sec : bcd(b.sec);
    uint8_t min = bin ? b.min : bcd(b.min);
    uint8_t hour_raw = b.hour, pm = hour_raw & 0x80;
    uint8_t hour = bin ? (uint8_t)(hour_raw & 0x7F) : bcd((uint8_t)(hour_raw & 0x7F));
    if (!hr24) { if (hour == 12) hour = 0; if (pm) hour = (uint8_t)(hour + 12); }
    uint8_t day = bin ? b.day : bcd(b.day);
    uint8_t mon = bin ? b.mon : bcd(b.mon);
    uint32_t year2 = bin ? b.year : bcd(b.year);
    int year = (int)(year2 < 70 ? 2000 + year2 : 1900 + year2);     /* реєстр CMOS дає лише 2 цифри */

    if (mon < 1 || mon > 12 || day < 1 || day > 31 || hour > 23 || min > 59 || sec > 60) return 0;
    int64_t days = ks_days_from_civil(year, mon, day);
    int64_t secs = days * 86400 + hour * 3600 + min * 60 + sec;
    return secs > 0 && secs < 0x100000000LL ? (uint32_t)secs : 0;
}
