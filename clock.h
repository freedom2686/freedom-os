#ifndef CLOCK_H
#define CLOCK_H
/* Системний час: UTC від RTC або NTP, далі рахується тіками; часові пояси з переходом на літній час. */
#include <stdint.h>

struct civil { int year, mon, day, hour, min, sec, wday; };      /* wday: 0 - неділя */
void civil_from_unix(int64_t t, struct civil *c);

enum { DST_NONE, DST_EU, DST_US, DST_AU };
struct zone { const char *id, *name; int std_min; uint8_t rule; };
#define ZONES 16
extern const struct zone zones[ZONES];
int  zone_offset(int z, int64_t utc);                            /* зсув від UTC у хвилинах на цю мить */
int  zone_is_dst(int z, int64_t utc);

enum { CS_NONE, CS_RTC, CS_NTP };                                /* звідки взято час */

void clock_init(void);                   /* налаштування з /home/user/.clock і час із RTC */
uint32_t clock_now_unix(void);           /* UTC, секунди від 1970; 0 - час невідомий */
int64_t clock_local(void);               /* місцевий час вибраного поясу */

int  clock_zone(void);       void clock_set_zone(int z);
int  clock_rtc_local(void);  void clock_set_rtc_local(int on);   /* RTC зберігає місцевий час, а не UTC */
int  clock_auto(void);       void clock_set_auto(int on);        /* синхронізувати з інтернетом самостійно */

int  clock_from_rtc(void);               /* 0 = ok */
void clock_request_sync(void);           /* синхронізацію виконає задача timesync */
int  clock_sync(void);                   /* NTP зараз (блокує); NET_OK або помилка мережі */
void clock_poll(void);                   /* крок задачі timesync, раз на секунду */

int  clock_source(void);
int  clock_busy(void);                   /* запит чекає або виконується */
int  clock_error(void);                  /* помилка останньої спроби NTP (0 - не було) */
const char *clock_server(void);          /* сервер останньої вдалої синхронізації */
uint32_t clock_generation(void);         /* змінюється, коли треба перемалювати */

/* вікно "Дата й час" (clockui.c) */
#define CLOCK_WIN_W 540
#define CLOCK_WIN_H 505
void clockui_draw(int cx, int cy, int cw, int ch);
void clockui_press(int x, int y);
#endif
