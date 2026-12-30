/* Мережевий стек проти маленького сервера в пам'яті: DHCP, ARP, DNS і TCP на каналі, що губить і
 * переставляє кадри, а потім - потік спотворених кадрів. make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../net.h"
#include "../nic.h"
#include "../klib.h"
#include "../mem.h"
#include "../wifi.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint32_t now = 100;
uint32_t sched_now(void) { return now; }
void task_sleep(uint32_t t) { now += t; }
int task_current(void) { return 1; }
int task_create(const char *n, void (*f)(void *), void *a) { (void)n; (void)f; (void)a; return 1; }
void *kmalloc(uint32_t n) { return malloc(n); }
void kfree(void *p) { free(p); }
int wifi_poll(void) { return 0; }
int pci_scan(void) { return 1; }
int pci_count(void) { return 1; }
const struct pci_dev *pci_get(int i) { (void)i; return 0; }
int rtl8139_probe(const struct pci_dev *d, struct nic *o) { (void)d; (void)o; return 0; }

/* ---- канал ---- */
#define QN 512
static struct { uint8_t f[1600]; uint32_t n; } q[QN];
static int qn = 0, loss = 0;
static const uint8_t cmac[6] = { 2, 1, 1, 1, 1, 1 }, smac[6] = { 2, 2, 2, 2, 2, 2 };
#define CIP 0x0A00020Fu
#define SIP 0x0A000202u

static uint32_t sum(const uint8_t *p, uint32_t n, uint32_t s) { for (uint32_t i = 0; i < n; i++) s += i & 1 ? p[i] : (uint32_t)p[i] << 8; return s; }
static uint32_t fold(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return ~s & 0xFFFF; }

static void to_client(const uint8_t *f, uint32_t n) {
    if (loss && rand() % 100 < loss) return;
    CHECK(qn < QN);
    memcpy(q[qn].f, f, n); q[qn].n = n; qn++;
    if (loss && qn > 1 && rand() % 10 == 0) { static uint8_t t[sizeof q[0]]; memcpy(t, &q[qn - 1], sizeof t); q[qn - 1] = q[qn - 2]; memcpy(&q[qn - 2], t, sizeof t); }
}
static void ip_to_client(uint32_t src, int proto, uint8_t *f, uint32_t n) {        /* дані - у f + 34 */
    memcpy(f, cmac, 6); memcpy(f + 6, smac, 6); put16(f + 12, 0x800);
    uint8_t *h = f + 14;
    memset(h, 0, 20); h[0] = 0x45; put16(h + 2, 20 + n); h[8] = 64; h[9] = (uint8_t)proto; put32(h + 12, src); put32(h + 16, CIP);
    put16(h + 10, fold(sum(h, 20, 0)));
    to_client(f, 34 + n);
}
static void l4sum(uint8_t *f, uint32_t src, int proto, uint32_t n, int at) {
    put16(f + 34 + at, 0);
    put16(f + 34 + at, fold(sum(f + 34, n, (src >> 16) + (src & 0xFFFF) + (CIP >> 16) + (CIP & 0xFFFF) + (uint32_t)proto + n)));
}

/* ---- TCP-сервер: віддає size байтів pat(i) ---- */
#define SIZE 300000u
static uint8_t pat(uint32_t i) { return (uint8_t)(i * 31 + (i >> 8)); }
static struct { int st, fin_acked; uint32_t una, nxt, rcv, wnd, t; uint16_t port; char req[64]; uint32_t rn; } S;
static uint32_t max_inflight = 0;
static void srv_seg(uint32_t off, uint32_t n, int fl) {
    static uint8_t f[1600];
    uint8_t *t = f + 34;
    memset(t, 0, 20);
    put16(t, 80); put16(t + 2, S.port); put32(t + 4, 5000 + off); put32(t + 8, S.rcv); t[12] = 0x50; t[13] = (uint8_t)fl; put16(t + 14, 8000);
    for (uint32_t i = 0; i < n; i++) t[20 + i] = pat(off - 1 + i);
    l4sum(f, SIP, 6, 20 + n, 16);
    ip_to_client(SIP, 6, f, 20 + n);
}
static void srv_push(void) {
    if (S.st != 2 || S.rn < 8) return;
    while (S.nxt <= SIZE && S.nxt - S.una < S.wnd && S.nxt - S.una < 40 * 1460u) {
        uint32_t n = SIZE + 1 - S.nxt, room = S.wnd - (S.nxt - S.una);
        if (n > 1460) n = 1460;
        if (n > room) n = room;
        srv_seg(S.nxt, n, 0x10); S.nxt += n;
        if (S.nxt - S.una > max_inflight) max_inflight = S.nxt - S.una;
    }
    if (S.nxt == SIZE + 1) { srv_seg(S.nxt, 0, 0x11); S.nxt++; }
}
static void srv_timer(void) {
    if (now - S.t < 30) return;
    S.t = now;
    if (S.st == 1) srv_seg(0, 0, 0x12);
    if (S.st == 2 && S.una < S.nxt) { S.nxt = S.una; srv_push(); }
    if (S.st == 2 && S.una == S.nxt && S.nxt <= SIZE && S.wnd) srv_push();
}
static void srv_tcp(const uint8_t *t, uint32_t n) {
    uint32_t hl = (t[12] >> 4) * 4u, dl = n - hl, seq = get32(t + 4), ack = get32(t + 8) - 5000;
    CHECK(fold(sum(t - 8, n + 8, 6 + n)) == 0);              /* псевдозаголовок: адреси лежать просто перед TCP */
    if (get32(t - 8) != CIP || get32(t - 4) != SIP) return;  /* під час фазингу адреси бувають зіпсовані */
    if (get16(t + 2) == 81) { S.port = (uint16_t)get16(t); S.rcv = seq + 1; S.st = 0; static uint8_t f[80]; memset(f, 0, 80); uint8_t *o = f + 34; put16(o, 81); put16(o + 2, S.port); put32(o + 8, S.rcv); o[12] = 0x50; o[13] = 0x14; l4sum(f, SIP, 6, 20, 16); ip_to_client(SIP, 6, f, 20); return; }
    if (t[13] & 4) { S.st = 0; return; }
    if (t[13] & 2) { memset(&S, 0, sizeof S); S.st = 1; S.port = (uint16_t)get16(t); S.rcv = seq + 1; S.t = now; srv_seg(0, 0, 0x12); return; }
    if (S.st == 1 && ack == 1) { S.st = 2; S.una = S.nxt = 1; }
    if (S.st != 2) return;
    S.wnd = get16(t + 14);
    if (ack > S.una && ack <= SIZE + 2) { S.una = ack; if (S.nxt < S.una) S.nxt = S.una; S.t = now; }
    if (dl && seq == S.rcv && S.rn + dl < sizeof S.req) { memcpy(S.req + S.rn, t + hl, dl); S.rn += dl; S.rcv += dl; }
    if ((t[13] & 1) && seq + dl == S.rcv) { S.rcv++; S.fin_acked = 1; srv_seg(S.nxt, 0, 0x10); }
    srv_push();
}

/* ---- сервер DHCP / ARP / DNS / ICMP ---- */
static int srv_send(const uint8_t *f, uint32_t n) {
    static uint8_t o[1600];
    CHECK(n <= 1514);
    if (loss && rand() % 100 < loss) return 0;
    if (get16(f + 12) == 0x806) {
        if (get16(f + 20) != 1 || get32(f + 38) != SIP) return 0;
        memcpy(o, f, 42); memcpy(o, cmac, 6); memcpy(o + 6, smac, 6); put16(o + 20, 2); memcpy(o + 22, smac, 6); put32(o + 28, SIP); memcpy(o + 32, cmac, 6); put32(o + 38, CIP);
        to_client(o, 42);
        return 0;
    }
    CHECK(get16(f + 12) == 0x800 && fold(sum(f + 14, 20, 0)) == 0 && get16(f + 16) + 14 == n);
    const uint8_t *p = f + 34;
    if (f[23] == 6) { srv_tcp(p, n - 34); return 0; }
    if (f[23] == 1) {
        memcpy(o + 34, p, n - 34); o[34] = 0; put16(o + 36, 0); put16(o + 36, fold(sum(o + 34, n - 34, 0)));
        ip_to_client(SIP, 1, o, n - 34);
        return 0;
    }
    memset(o, 0, sizeof o);
    uint8_t *u = o + 34, *d = u + 8;
    if (get16(p + 2) == 67) {
        const uint8_t *r = p + 8;
        CHECK(r[242] == 1 || r[242] == 3);
        memcpy(d, r, 240); d[0] = 2; put32(d + 16, CIP);
        uint8_t *x = d + 240;
        *x++ = 53; *x++ = 1; *x++ = r[242] == 1 ? 2 : 5;
        *x++ = 1; *x++ = 4; put32(x, 0xFFFFFF00); x += 4;
        *x++ = 3; *x++ = 4; put32(x, SIP); x += 4;
        *x++ = 6; *x++ = 4; put32(x, SIP); x += 4;
        *x++ = 54; *x++ = 4; put32(x, SIP); x += 4;
        *x++ = 255;
        put16(u, 67); put16(u + 2, 68); put16(u + 4, 308); l4sum(o, SIP, 17, 308, 6);
        ip_to_client(SIP, 17, o, 308);
    } else if (get16(p + 2) == 123) {                     /* луна: повертає запит */
        static uint8_t o[600]; uint8_t *u = o + 34; uint32_t k = get16(p + 4) - 8;
        memcpy(u + 8, p + 8, k); put16(u, 123); put16(u + 2, get16(p)); put16(u + 4, k + 8); l4sum(o, SIP, 17, k + 8, 6);
        ip_to_client(SIP, 17, o, k + 8);
    } else if (get16(p + 2) == 53) {                      /* CNAME + A; "nx..." - немає такого */
        uint32_t ql = n - 42;
        memcpy(d, p + 8, ql); d[2] = 0x81; d[3] = d[13] == 'n' ? 0x83 : 0x80;
        if (d[3] == 0x80) {
            put16(d + 6, 2);
            uint8_t *x = d + ql;
            memcpy(x, "\xC0\x0C\0\5\0\1\0\0\0\1\0\4\1z\xC0\x0C" "\xC0\x0C\0\1\0\1\0\0\0\1\0\4", 28); put32(x + 28, SIP);
            ql += 32;
        }
        put16(u, 53); put16(u + 2, get16(p)); put16(u + 4, ql + 8); l4sum(o, SIP, 17, ql + 8, 6);
        ip_to_client(SIP, 17, o, ql + 8);
    }
    return 0;
}

static int fuzzing = 0;
static int fake_poll(void (*rx)(const uint8_t *, uint32_t)) {
    int n = qn < 64 ? qn : 64;
    static uint8_t batch[64][1600]; uint32_t len[64];
    for (int i = 0; i < n; i++) { memcpy(batch[i], q[i].f, 1600); len[i] = q[i].n; }
    memmove(q, q + n, sizeof q[0] * (size_t)(qn - n)); qn -= n;
    for (int i = 0; i < n; i++) {
        uint8_t *b = malloc(len[i]);
        memcpy(b, batch[i], len[i]);
        rx(b, len[i]);
        for (int k = 0; fuzzing && k < 4; k++) {           /* ще й спотворені копії */
            uint32_t m = rand() % 3 ? len[i] : (uint32_t)rand() % (len[i] + 1);
            uint8_t *c = malloc(m ? m : 1);
            memcpy(c, b, m);
            for (int j = 1 + rand() % 5; j && m > 12; j--) c[12 + (uint32_t)rand() % (m - 12)] = (uint8_t)rand();
            if (m >= 34 && rand() % 2) { put16(c + 24, 0); put16(c + 24, fold(sum(c + 14, 20, 0))); }
            if (m >= 42 && c[23] == 17) put16(c + 40, 0);
            rx(c, m); free(c);
        }
        free(b);
    }
    srv_timer();
    return n;
}
static int fake_link(void) { return 1; }
static void fake_promisc(int on) { (void)on; }
int e1000_probe(const struct pci_dev *d, struct nic *o) {
    (void)d;
    memcpy(o->mac, cmac, 6); o->model = "fake"; o->send = srv_send; o->poll = fake_poll; o->link = fake_link; o->promisc = fake_promisc;
    return 1;
}

static int fetch(int small) {
    static uint8_t b[20000];
    uint32_t got = 0;
    int c = tcp_open(SIP, 80, 0), n;
    if (c < 0) return c;
    CHECK(tcp_send(c, "GET / X\n", 8) == 0);
    while ((n = tcp_recv(c, b, small ? 1 + (uint32_t)rand() % 5000 : sizeof b, 3000, 0)) > 0) {
        for (int i = 0; i < n; i++) CHECK(b[i] == pat(got + (uint32_t)i));
        got += (uint32_t)n;
        if (small && rand() % 20 == 0) now += 5;            /* повільний читач */
    }
    tcp_close(c);
    if (n < 0) return n;
    CHECK(got == SIZE && !memcmp(S.req, "GET / X\n", 8));
    for (int i = 0; i < 400; i++) { if (!net_poll()) now++; }
    CHECK(S.fin_acked);
    return 0;
}

int main(void) {
    uint32_t ip = 0, ms = 99;
    char s[16];
    CHECK(ip_parse("192.168.1.10", &ip) && ip == 0xC0A8010A && !ip_parse("1.2.3", &ip) && !ip_parse("1.2.3.256", &ip) && !ip_parse("1.2.3.4x", &ip));
    ip_str(0xC0A8010A, s); CHECK(!strcmp(s, "192.168.1.10"));
    srand(5);
    net_init();
    CHECK(net_resolve("a.com", &ip, 0) == NET_ENOIF);
    for (int i = 0; i < 50; i++) { net_poll(); now++; }
    struct netif *n = net_active();
    CHECK(n && n->ip == CIP && n->gw == SIP && n->dns == SIP && n->mask == 0xFFFFFF00);
    CHECK(net_ping(SIP, &ms, 0) == 0 && ms < 99);
    CHECK(net_resolve("www.Example.com", &ip, 0) == 0 && ip == SIP);
    CHECK(net_resolve("nx.example", &ip, 0) == NET_EDNS && net_resolve("bad name", &ip, 0) == NET_EDNS && net_resolve("a..b", &ip, 0) == NET_EDNS);
    { uint8_t req[48], ans[64]; memset(req, 0x5A, sizeof req);
      CHECK(net_udp_query(SIP, 123, req, 48, ans, sizeof ans, 200) == 48 && !memcmp(req, ans, 48));
      CHECK(net_udp_query(SIP, 123, req, 48, ans, 10, 200) == 10);
      CHECK(net_udp_query(SIP, 124, req, 48, ans, sizeof ans, 200) == NET_ETIMEOUT); }
    printf("dhcp, arp, icmp, dns, udp ok\n");
    CHECK(tcp_open(SIP, 81, 0) == NET_EREFUSED);
    CHECK(fetch(0) == 0 && fetch(1) == 0);
    CHECK(max_inflight > 20000 && max_inflight <= 65535);
    printf("tcp ok\n");
    loss = 8;
    for (int i = 0; i < 6; i++) CHECK(fetch(i & 1) == 0);
    printf("tcp ok with 8%% loss and reordering\n");
    loss = 0; fuzzing = 1;
    for (int i = 0; i < 150; i++) {                         /* результат може бути будь-яким, але без збоїв пам'яті */
        int c = tcp_open(SIP, 80, 0); uint8_t b[4096]; int k = 0;
        if (c >= 0) { tcp_send(c, "GET / X\n", 8); while (tcp_recv(c, b, sizeof b, 300, 0) > 0 && ++k < 40) { } tcp_close(c); }
        net_ping(SIP, &ms, 0); net_resolve(i & 1 ? "q1.test" : "nq.test", &ip, 0); net_dhcp(0);
        for (int j = 0; j < 100; j++) { net_poll(); now++; }
    }
    fuzzing = 0;
    for (int j = 0; j < 9000; j++) { net_poll(); now++; }
    net_dhcp(0);
    for (int j = 0; j < 200; j++) { net_poll(); now++; }
    CHECK(fetch(0) == 0);                                   /* після атаки стек живий і з'єднання не витекли */
    printf("net fuzz ok\n");
    return 0;
}
