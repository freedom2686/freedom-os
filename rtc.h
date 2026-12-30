#ifndef RTC_H
#define RTC_H
#include <stdint.h>
/* Годинник CMOS (порти 0x70/0x71): потрібен, щоб перевіряти термін дії сертифікатів TLS (ядро інакше не
 * знає поточної дати) і для команди 'date'. Системний час (RTC + NTP) - у clock.c. */
uint32_t rtc_now_unix(void);     /* секунди від 1970-01-01 UTC; 0, якщо CMOS дає абсурдну дату */
void rtc_set_unix(uint32_t t);   /* записати дату й час у CMOS (як є, без поясів) */
#endif
