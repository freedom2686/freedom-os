/* Годинник: пояси проти системної бази tzdata, CMOS у всіх чотирьох форматах, NTP і налаштування. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../clock.h"
#include "../rtc.h"
#include "../net.h"
#include "../fs.h"
#include "../mem.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)
static uint32_t ticks = 1000;
uint32_t sched_now(void) { return ticks; }

/* ---- імітація CMOS ---- */
static uint8_t reg[128], idx;
void outb(uint16_t p, uint8_t v) { if (p == 0x70) idx = v & 127; else reg[idx] = v; }
uint8_t inb(uint16_t p) { (void)p; return idx == 0x0A ? 0 : reg[idx]; }

/* ---- мережа і NTP-сервер ---- */
static int online = 1, mode;                      /* mode: 0 добре, 1 тиша, 2 чужа відповідь, 3 kiss-of-death */
static uint32_t ntp_sec, ntp_frac;
static struct netif nif;
struct netif *net_active(void) { return online ? &nif : 0; }
int net_resolve(const char *h, uint32_t *ip, volatile int *a) { (void)h; (void)a; *ip = 1; return 0; }
int net_udp_query(uint32_t ip, uint16_t port, const void *req, uint32_t n, void *resp, uint32_t max, uint32_t timeout) {
    (void)ip; (void)timeout;
    CHECK(port == 123 && n == 48 && max >= 48);
    if (mode == 1) return NET_ETIMEOUT;
    uint8_t *a = resp;
    memset(a, 0, 48);
    a[0] = 0x24; a[1] = mode == 3 ? 0 : 2;
    memcpy(a + 24, (const uint8_t *)req + 40, 8);
    if (mode == 2) a[24] ^= 1;
    for (int i = 0; i < 4; i++) { a[40 + i] = (uint8_t)(ntp_sec >> (24 - 8 * i)); a[44 + i] = (uint8_t)(ntp_frac >> (24 - 8 * i)); }
    return 48;
}

static void check_zones(void) {
    for (int z = 0; z < ZONES; z++) {
        setenv("TZ", zones[z].id, 1); tzset();
        for (int64_t t = 1735689600; t < 2082758400; t += 900) {          /* 2025..2035, кожні 15 хв */
            time_t tt = (time_t)t; struct tm m; localtime_r(&tt, &m);
            if (zone_offset(z, t) * 60 != m.tm_gmtoff) { printf("FAIL %s at %lld: %d, tzdata %ld\n", zones[z].id, (long long)t, zone_offset(z, t), m.tm_gmtoff / 60); exit(1); }
        }
    }
    setenv("TZ", "UTC", 1); tzset();
    for (uint32_t i = 0; i < 200000; i++) {
        time_t t = (time_t)(i * 21473u); struct tm m; gmtime_r(&t, &m); struct civil c; civil_from_unix(t, &c);
        CHECK(c.year == m.tm_year + 1900 && c.mon == m.tm_mon + 1 && c.day == m.tm_mday && c.hour == m.tm_hour && c.min == m.tm_min && c.sec == m.tm_sec && c.wday == m.tm_wday);
    }
}

static uint8_t heap_mem[1 << 20];
int main(void) {
    heap_init(heap_mem, sizeof heap_mem); fs_init();
    fs_create(0, "/home", FS_DIR); fs_create(0, "/home/user", FS_DIR);
    check_zones();
    printf("zones ok\n");

    static const uint8_t formats[] = { 0x02, 0x06, 0x00, 0x04 };            /* BCD/двійковий, 24/12 годин */
    static const uint32_t times[] = { 1798588800u, 1798588800u + 43200, 1798675199u, 1782907509u };
    for (int f = 0; f < 4; f++) for (int i = 0; i < 4; i++) { reg[0x0B] = formats[f]; rtc_set_unix(times[i]); CHECK(reg[0x0B] == formats[f] && rtc_now_unix() == times[i]); }
    printf("rtc ok\n");

    reg[0x0B] = 0x02; rtc_set_unix(1798588800u);                            /* 2026-12-30 00:00 */
    clock_init();
    CHECK(clock_source() == CS_RTC && clock_now_unix() == 1798588800u && !strcmp(zones[clock_zone()].id, "Europe/Kyiv"));
    ticks += 5000 * 100; CHECK(clock_now_unix() == 1798588800u + 5000 && clock_local() == 1798588800 + 5000 + 7200);
    clock_set_rtc_local(1); CHECK(clock_now_unix() == 1798588800u - 7200);
    clock_set_zone(5); CHECK(clock_now_unix() == 1798588800u);             /* UTC */
    clock_set_zone(8); clock_set_auto(0);
    clock_init(); CHECK(clock_zone() == 8 && clock_rtc_local() == 1 && clock_auto() == 0);
    clock_poll(); CHECK(clock_source() == CS_RTC);                          /* авто вимкнено */
    printf("settings ok\n");

    ntp_sec = 1798592400u + 2208988800u; ntp_frac = 0x80000000u;
    for (mode = 1; mode <= 3; mode++) { uint32_t was = clock_now_unix(); CHECK(clock_sync() != NET_OK && clock_now_unix() == was && clock_error()); }
    mode = 0; online = 0; CHECK(clock_sync() == NET_ENOIF); online = 1;
    clock_request_sync(); CHECK(clock_busy()); clock_poll();
    CHECK(!clock_busy() && clock_source() == CS_NTP && clock_now_unix() == 1798592400u && !clock_error());
    ticks += 50; CHECK(clock_now_unix() == 1798592401u);                    /* пів секунди з відповіді + пів секунди тіками */
    CHECK(rtc_now_unix() == 1798592400u + 7200);                            /* записано в RTC місцевим часом */
    ntp_sec = 100; ntp_frac = 0; CHECK(clock_sync() == NET_OK && clock_now_unix() == 2085978596u);      /* ера 2036+ */
    printf("ntp ok\n");
    return 0;
}
