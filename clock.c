/* Час рахуємо так: базове значення UTC (з RTC або NTP) + тіки таймера від тієї миті. */
#include "clock.h"
#include "rtc.h"
#include "net.h"
#include "fs.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define HZ 100
#define CLOCK_FILE "/home/user/.clock"
#define NTP_1970 2208988800u             /* секунди між 1900 і 1970 роками */

const struct zone zones[ZONES] = {
    { "Pacific/Honolulu",    "Гонолулу",        -600, DST_NONE },
    { "America/Los_Angeles", "Лос-Анджелес",    -480, DST_US },
    { "America/Chicago",     "Чикаго",          -360, DST_US },
    { "America/New_York",    "Нью-Йорк",        -300, DST_US },
    { "America/Sao_Paulo",   "Сан-Паулу",       -180, DST_NONE },
    { "UTC",                 "UTC",                0, DST_NONE },
    { "Europe/London",       "Лондон",             0, DST_EU },
    { "Europe/Warsaw",       "Варшава, Берлін",   60, DST_EU },
    { "Europe/Kyiv",         "Київ",             120, DST_EU },
    { "Europe/Istanbul",     "Стамбул",          180, DST_NONE },
    { "Asia/Dubai",          "Дубай",            240, DST_NONE },
    { "Asia/Kolkata",        "Делі",             330, DST_NONE },
    { "Asia/Bangkok",        "Бангкок",          420, DST_NONE },
    { "Asia/Shanghai",       "Пекін",            480, DST_NONE },
    { "Asia/Tokyo",          "Токіо",            540, DST_NONE },
    { "Australia/Sydney",    "Сідней",           600, DST_AU },
};
#define KYIV 8

void civil_from_unix(int64_t t, struct civil *c) {
    int64_t days = t / 86400, s = t % 86400;
    if (s < 0) { s += 86400; days--; }
    c->hour = (int)(s / 3600); c->min = (int)(s / 60 % 60); c->sec = (int)(s % 60);
    c->wday = (int)((days % 7 + 11) % 7);                        /* 1970-01-01 - четвер */
    int64_t z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    uint32_t doe = (uint32_t)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    c->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    c->mon = (int)(mp < 10 ? mp + 3 : mp - 9);
    c->year = (int)(yoe + era * 400) + (c->mon <= 2);
}

/* день (від 1970) n-ї неділі місяця; n = 0 - останньої */
static int64_t sunday(int year, int mon, int n) {
    if (!n) {
        int64_t last = ks_days_from_civil(mon == 12 ? year + 1 : year, mon == 12 ? 1 : mon + 1, 1) - 1;
        return last - (last + 4) % 7;
    }
    int64_t first = ks_days_from_civil(year, mon, 1);
    return first + (7 - (first + 4) % 7) % 7 + 7 * (n - 1);
}

int zone_is_dst(int z, int64_t utc) {
    const struct zone *q = &zones[z];
    struct civil c;
    civil_from_unix(utc, &c);
    int64_t std = (int64_t)q->std_min * 60;
    if (q->rule == DST_EU)          /* уся Європа перемикається одночасно: о 01:00 UTC */
        return utc >= sunday(c.year, 3, 0) * 86400 + 3600 && utc < sunday(c.year, 10, 0) * 86400 + 3600;
    if (q->rule == DST_US)          /* о 02:00 за місцевим часом */
        return utc >= sunday(c.year, 3, 2) * 86400 + 7200 - std && utc < sunday(c.year, 11, 1) * 86400 + 7200 - std - 3600;
    if (q->rule == DST_AU)          /* південна півкуля: літо посеред зими за календарем */
        return utc >= sunday(c.year, 10, 1) * 86400 + 7200 - std || utc < sunday(c.year, 4, 1) * 86400 + 7200 - std;
    return 0;
}
int zone_offset(int z, int64_t utc) { return zones[z].std_min + (zone_is_dst(z, utc) ? 60 : 0); }

static int zone = KYIV, rtc_local, autosync = 1, source, last_err, busy;
static volatile int wanted;
static int64_t base;                     /* UTC у мить base_tick (0 - невідомо) */
static uint32_t base_tick, next_try, gen;
static const char *server = "";

static void set_base(int64_t utc, uint32_t tick, int src) {
    uint32_t f = irq_save();
    base = utc; base_tick = tick; source = src; gen++;
    irq_restore(f);
}
uint32_t clock_now_unix(void) {
    uint32_t f = irq_save();
    int64_t t = 0;
    if (base) {
        uint32_t passed = (sched_now() - base_tick) / HZ;
        if (passed >= 3600) { base += passed; base_tick += passed * HZ; passed = 0; }   /* щоб лічильник тіків не переповнився */
        t = base + passed;
    }
    irq_restore(f);
    return (uint32_t)t;
}
int64_t clock_local(void) {
    int64_t t = clock_now_unix();
    return t + zone_offset(zone, t) * 60;
}

static void save(void) {
    char b[64];
    ks_cpy(b, zones[zone].id, sizeof b);
    ks_cat(b, rtc_local ? " 1" : " 0", sizeof b);
    ks_cat(b, autosync ? " 1\n" : " 0\n", sizeof b);
    fs_write_path(0, CLOCK_FILE, b, (uint32_t)strlen(b), 0);
    gen++;
}
static void load(void) {
    zone = KYIV; rtc_local = 0; autosync = 1;
    const struct fs_node *n = fs_get(fs_resolve(0, CLOCK_FILE));
    if (!n || n->type != FS_FILE) return;
    for (int z = 0; z < ZONES; z++) {
        uint32_t l = (uint32_t)strlen(zones[z].id);
        if (n->size >= l + 4 && !memcmp(n->data, zones[z].id, l) && n->data[l] == ' ') {
            zone = z; rtc_local = n->data[l + 1] == '1'; autosync = n->data[l + 3] == '1';
        }
    }
}

int clock_from_rtc(void) {
    int64_t t = rtc_now_unix();
    if (!t) return -1;
    if (rtc_local) {                     /* зсув залежить від самого UTC, тому уточнюємо двічі */
        int64_t utc = t - zones[zone].std_min * 60;
        t -= zone_offset(zone, utc) * 60;
    }
    set_base(t, sched_now(), CS_RTC);
    return 0;
}
static void to_rtc(void) {
    uint32_t t = clock_now_unix();
    if (t) rtc_set_unix(rtc_local ? (uint32_t)clock_local() : t);
}

void clock_init(void) {
    base = 0; source = CS_NONE; last_err = 0; busy = 0; wanted = 0; next_try = 0; server = "";
    load();
    clock_from_rtc();
}

int clock_zone(void) { return zone; }
void clock_set_zone(int z) {
    if (z < 0 || z >= ZONES || z == zone) return;
    zone = z;
    if (rtc_local && source == CS_RTC) clock_from_rtc();         /* той самий RTC означає іншу мить */
    else if (rtc_local) to_rtc();
    save();
}
int clock_rtc_local(void) { return rtc_local; }
void clock_set_rtc_local(int on) {
    rtc_local = !!on;
    if (source == CS_NTP) to_rtc();      /* точний час уже є: переписуємо RTC у новому вигляді */
    else clock_from_rtc();
    save();
}
int clock_auto(void) { return autosync; }
void clock_set_auto(int on) { autosync = !!on; next_try = sched_now(); save(); }

static int ntp_query(const char *host) {
    uint32_t ip;
    int r = net_resolve(host, &ip, 0);
    if (r) return r;
    uint8_t q[48], a[48];
    memset(q, 0, sizeof q);
    q[0] = 0x23;                         /* LI=0, версія 4, клієнт */
    uint32_t t0 = sched_now();
    for (int i = 0; i < 4; i++) { q[40 + i] = (uint8_t)(t0 >> (24 - 8 * i)); q[44 + i] = (uint8_t)(clock_now_unix() >> (24 - 8 * i)); }
    int n = net_udp_query(ip, 123, q, sizeof q, a, sizeof a, 2 * HZ);
    if (n < 0) return n;
    uint32_t t1 = sched_now();
    /* відповідь сервера (режим 4), годинник у нього справний, і це відповідь саме на наш запит */
    if (n < 48 || (a[0] & 7) != 4 || (a[0] >> 6) == 3 || a[1] < 1 || a[1] > 15 || memcmp(a + 24, q + 40, 8)) return NET_EINVAL;
    uint32_t sec = 0, frac = 0;
    for (int i = 0; i < 4; i++) { sec = sec << 8 | a[40 + i]; frac = frac << 8 | a[44 + i]; }
    if (!sec) return NET_EINVAL;
    int64_t utc = (int64_t)sec - NTP_1970;
    if (sec < 0x80000000u) utc += 0x100000000LL;                 /* друга ера NTP (після 2036 року) */
    if (utc <= 0 || utc >= 0x100000000LL) return NET_EINVAL;
    /* частка секунди плюс половина часу туди й назад: переносимо початок секунди в минуле */
    uint32_t into = (uint32_t)(((uint64_t)frac * HZ) >> 32) + (t1 - t0) / 2;
    set_base(utc, t1 - into, CS_NTP);
    return NET_OK;
}

int clock_sync(void) {
    static const char *const hosts[] = { "pool.ntp.org", "time.cloudflare.com", "time.google.com" };
    uint32_t f = irq_save();
    if (busy) { irq_restore(f); return NET_EBUSY; }
    busy = 1; wanted = 0; gen++;
    irq_restore(f);
    int r = NET_ENOIF;
    for (int i = 0; i < 3 && net_active(); i++) {
        r = ntp_query(hosts[i]);
        if (r == NET_OK) { server = hosts[i]; to_rtc(); break; }
    }
    last_err = r;
    next_try = sched_now() + (r == NET_OK ? 3600u : 60u) * HZ;
    busy = 0; gen++;
    return r;
}
void clock_request_sync(void) { wanted = 1; gen++; }
void clock_poll(void) {
    if (wanted || (autosync && net_active() && (int32_t)(sched_now() - next_try) >= 0)) clock_sync();
}
int clock_source(void) { return source; }
int clock_busy(void) { return wanted || busy; }
int clock_error(void) { return last_err; }
const char *clock_server(void) { return server; }
uint32_t clock_generation(void) { return gen; }
