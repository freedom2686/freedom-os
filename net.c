/* Мережевий стек. Увесь стан змінюється лише з вимкненими перериваннями (irq_save), тому задачі
 * можуть викликати його паралельно. Усе, що приходить з мережі, вважаємо ворожим: довжини й
 * контрольні суми перевіряємо до використання. */
#include "net.h"
#include "nic.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"
#include "crypto.h"
#include "wifi.h"

#define HZ 100u
#define BCAST 0xFFFFFFFFu

static struct netif ifs[NET_IFS];
static struct nic wire;
static int have_wire = 0;
void (*net_wire_tap)(const uint8_t *frame, uint32_t len) = 0;

static const uint8_t mac_bcast[6] = { 255, 255, 255, 255, 255, 255 };
static uint8_t pkt[1600];                              /* кадр, що складається (лише під irq_save) */

static int due(uint32_t t) { return (int32_t)(sched_now() - t) >= 0; }
static uint32_t rnd32(void) { uint8_t b[4]; rnd_bytes(b, 4); return get32(b); }

/* ================= адреси і контрольні суми ================= */
int ip_parse(const char *s, uint32_t *ip) {
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) {
        uint32_t n = 0; int d = 0;
        while (*s >= '0' && *s <= '9' && d < 4) { n = n * 10 + (uint32_t)(*s++ - '0'); d++; }
        if (!d || n > 255) return 0;
        v = (v << 8) | n;
        if (i < 3 && *s++ != '.') return 0;
    }
    if (*s) return 0;
    *ip = v;
    return 1;
}
void ip_str(uint32_t ip, char out[16]) {
    out[0] = 0;
    for (int i = 3; i >= 0; i--) { ks_catu(out, (ip >> (8 * i)) & 255, 16); if (i) ks_cat(out, ".", 16); }
}

static uint32_t sum16(const uint8_t *p, uint32_t n, uint32_t s) {
    for (; n > 1; n -= 2, p += 2) s += get16(p);
    if (n) s += (uint32_t)p[0] << 8;
    return s;
}
static uint16_t csum_end(uint32_t s) { while (s >> 16) s = (s & 0xFFFF) + (s >> 16); return (uint16_t)~s; }
static uint16_t l4_csum(uint32_t src, uint32_t dst, uint8_t proto, const uint8_t *p, uint32_t n) {
    uint32_t s = (src >> 16) + (src & 0xFFFF) + (dst >> 16) + (dst & 0xFFFF) + proto + n;
    return csum_end(sum16(p, n, s));
}

/* ================= надсилання ================= */
static int eth_out(struct netif *nif, const uint8_t dst[6], uint16_t type, uint32_t payload) {
    memcpy(pkt, dst, 6); memcpy(pkt + 6, nif->mac, 6); put16(pkt + 12, type);
    nif->tx_frames++;
    return nif->send(pkt, 14 + payload);
}
/* дані протоколу вже лежать у pkt + 34 */
static int ip_out(struct netif *nif, const uint8_t mac[6], uint32_t dst, uint8_t proto, uint32_t len) {
    static uint16_t ident;
    uint8_t *h = pkt + 14;
    h[0] = 0x45; h[1] = 0; put16(h + 2, 20 + len); put16(h + 4, ident++); put16(h + 6, 0x4000);
    h[8] = 64; h[9] = proto; put16(h + 10, 0); put32(h + 12, nif->ip); put32(h + 16, dst);
    put16(h + 10, csum_end(sum16(h, 20, 0)));
    return eth_out(nif, mac, 0x0800, 20 + len);
}
static int udp_out(struct netif *nif, const uint8_t mac[6], uint32_t dst, uint16_t sport, uint16_t dport, uint32_t len) {
    uint8_t *u = pkt + 34;                             /* дані лежать у pkt + 42 */
    put16(u, sport); put16(u + 2, dport); put16(u + 4, 8 + len); put16(u + 6, 0);
    uint16_t c = l4_csum(nif->ip, dst, 17, u, 8 + len);
    put16(u + 6, c ? c : 0xFFFF);
    return ip_out(nif, mac, dst, 17, 8 + len);
}

/* ================= ARP ================= */
#define ARP_N 16
static struct { struct netif *nif; uint32_t ip, at; uint8_t mac[6]; } arp[ARP_N];

static int arp_find(struct netif *nif, uint32_t ip) {
    for (int i = 0; i < ARP_N; i++) if (arp[i].nif == nif && arp[i].ip == ip) return i;
    return -1;
}
static void arp_learn(struct netif *nif, uint32_t ip, const uint8_t *mac, int create) {
    int i = arp_find(nif, ip);
    if (i < 0) {
        if (!create || !ip) return;
        i = 0;
        for (int k = 0; k < ARP_N; k++) {
            if (!arp[k].nif) { i = k; break; }
            if ((int32_t)(arp[k].at - arp[i].at) < 0) i = k;           /* витіснити найстаріший */
        }
    }
    arp[i].nif = nif; arp[i].ip = ip; arp[i].at = sched_now();
    memcpy(arp[i].mac, mac, 6);
}
static void arp_send(struct netif *nif, int op, const uint8_t *tmac, uint32_t tip) {
    uint8_t *a = pkt + 14;
    put16(a, 1); put16(a + 2, 0x0800); a[4] = 6; a[5] = 4; put16(a + 6, (uint32_t)op);
    memcpy(a + 8, nif->mac, 6); put32(a + 14, nif->ip);
    if (op == 1) memset(a + 18, 0, 6); else memcpy(a + 18, tmac, 6);
    put32(a + 24, tip);
    eth_out(nif, op == 1 ? mac_bcast : tmac, 0x0806, 28);
}
static void arp_rx(struct netif *nif, const uint8_t *a, uint32_t len) {
    if (len < 28 || get16(a) != 1 || get16(a + 2) != 0x0800 || a[4] != 6 || a[5] != 4 || !nif->ip) return;
    uint32_t sip = get32(a + 14), tip = get32(a + 24);
    uint8_t smac[6];
    memcpy(smac, a + 8, 6);
    if (sip == nif->ip) return;
    arp_learn(nif, sip, smac, tip == nif->ip);
    if (get16(a + 6) == 1 && tip == nif->ip) arp_send(nif, 2, smac, sip);
}

/* ================= DHCP ================= */
static void dhcp_send(struct netif *nif, int type) {
    uint8_t *d = pkt + 42;
    memset(d, 0, 300);
    d[0] = 1; d[1] = 1; d[2] = 6;
    put32(d + 4, nif->xid);
    put16(d + 10, 0x8000);                             /* просимо відповідати широкомовно */
    if (nif->cfg == CFG_BOUND) put32(d + 12, nif->ip); /* продовження оренди */
    memcpy(d + 28, nif->mac, 6);
    put32(d + 236, 0x63825363);
    uint8_t *o = d + 240;
    *o++ = 53; *o++ = 1; *o++ = (uint8_t)type;
    if (type == 3 && nif->cfg == CFG_REQUEST) {
        *o++ = 50; *o++ = 4; put32(o, nif->offer); o += 4;
        *o++ = 54; *o++ = 4; put32(o, nif->server); o += 4;
    }
    *o++ = 12; *o++ = 9; memcpy(o, "freedomos", 9); o += 9;
    *o++ = 55; *o++ = 4; *o++ = 1; *o++ = 3; *o++ = 6; *o++ = 51;
    *o++ = 255;
    udp_out(nif, mac_bcast, BCAST, 68, 67, 300);
}
static void dhcp_restart(struct netif *nif) {
    nif->ip = nif->mask = nif->gw = nif->dns = 0;
    nif->cfg = CFG_DISCOVER; nif->tries = 0; nif->next = sched_now(); nif->xid = rnd32();
}
static void dhcp_timer(struct netif *nif) {
    if (nif->cfg == CFG_BOUND) {
        uint32_t age = sched_now() - nif->bound_at;
        if (age > nif->lease) dhcp_restart(nif);
        else if (age > nif->lease / 2 && due(nif->next)) { dhcp_send(nif, 3); nif->next = sched_now() + 60 * HZ; }
        return;
    }
    if ((nif->cfg != CFG_DISCOVER && nif->cfg != CFG_REQUEST) || !due(nif->next)) return;
    if (nif->cfg == CFG_REQUEST && nif->tries >= 4) dhcp_restart(nif);
    dhcp_send(nif, nif->cfg == CFG_DISCOVER ? 1 : 3);
    nif->next = sched_now() + (HZ << (nif->tries < 4 ? nif->tries : 4));
    nif->tries++;
}
static void dhcp_rx(struct netif *nif, const uint8_t *d, uint32_t len) {
    if (len < 244 || d[0] != 2 || get32(d + 4) != nif->xid || memcmp(d + 28, nif->mac, 6) || get32(d + 236) != 0x63825363) return;
    uint32_t type = 0, mask = 0, gw = 0, dns = 0, lease = 3600, server = 0;
    for (uint32_t i = 240; i < len && d[i] != 255;) {
        if (d[i] == 0) { i++; continue; }
        if (i + 2 > len || i + 2 + d[i + 1] > len) return;
        const uint8_t *v = d + i + 2; uint32_t n = d[i + 1];
        switch (d[i]) {
        case 53: if (n >= 1) type = v[0]; break;
        case 1:  if (n >= 4) mask = get32(v); break;
        case 3:  if (n >= 4) gw = get32(v); break;
        case 6:  if (n >= 4) dns = get32(v); break;
        case 51: if (n >= 4) lease = get32(v); break;
        case 54: if (n >= 4) server = get32(v); break;
        }
        i += 2 + n;
    }
    uint32_t yip = get32(d + 16);
    if (type == 2 && nif->cfg == CFG_DISCOVER && yip) {
        nif->offer = yip; nif->server = server;
        nif->cfg = CFG_REQUEST; nif->tries = 0; nif->next = sched_now();
        dhcp_timer(nif);
    } else if (type == 5 && (nif->cfg == CFG_REQUEST || nif->cfg == CFG_BOUND) && yip) {
        if (lease < 60) lease = 60;
        if (lease > 604800) lease = 604800;            /* щоб тіки не переповнились */
        nif->ip = yip; nif->mask = mask ? mask : 0xFFFFFF00u; nif->gw = gw; nif->dns = dns ? dns : gw;
        nif->lease = lease * HZ; nif->bound_at = nif->next = sched_now();
        nif->cfg = CFG_BOUND;
    } else if (type == 6 && nif->cfg != CFG_DISCOVER) dhcp_restart(nif);
}

/* ---- запит по UDP, один за раз ---- */
static struct { int used; uint32_t ip; uint16_t port, sport; uint8_t *buf; uint32_t max; volatile int got; } uq;

/* ================= DNS ================= */
#define DNS_Q 4
#define DNS_C 8
static struct dnsq { int used, done; uint16_t id, port; uint32_t server, ip; int qlen; uint8_t q[260]; } dq[DNS_Q];
static struct { char host[64]; uint32_t ip, until; } dcache[DNS_C];
static int dcache_i = 0;

static int dns_encode(const char *h, uint8_t *out) {      /* "a.bc" -> 1 a 2 b c 0; довжина або -1 */
    int n = 0;
    while (*h) {
        int l = 0;
        while (h[l] && h[l] != '.') {
            char c = ks_lower(h[l]);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return -1;
            if (++l > 63) return -1;
        }
        if (!l || n + l + 2 > 254) return -1;
        out[n++] = (uint8_t)l;
        for (int i = 0; i < l; i++) out[n++] = (uint8_t)ks_lower(h[i]);
        h += l;
        if (*h == '.') h++;
    }
    if (!n) return -1;
    out[n++] = 0;
    return n;
}
static uint32_t dns_skip(const uint8_t *d, uint32_t len, uint32_t i) {   /* пропустити ім'я; 0 = помилка */
    while (i < len) {
        if ((d[i] & 0xC0) == 0xC0) return i + 2 <= len ? i + 2 : 0;
        if (d[i] & 0xC0) return 0;
        if (!d[i]) return i + 1;
        i += 1u + d[i];
    }
    return 0;
}
static void dns_rx(uint32_t src, uint16_t dport, const uint8_t *d, uint32_t len) {
    if (len < 12 || !(d[2] & 0x80)) return;
    struct dnsq *q = 0;
    for (int i = 0; i < DNS_Q; i++)
        if (dq[i].used && !dq[i].done && dq[i].port == dport && dq[i].id == get16(d) && dq[i].server == src) q = &dq[i];
    if (!q || get16(d + 4) != 1 || len < 12 + (uint32_t)q->qlen + 4) return;
    for (int i = 0; i < q->qlen; i++) if ((uint8_t)ks_lower((char)d[12 + i]) != q->q[i]) return;    /* відповідь на інше питання */
    if (d[2] & 2) return;                              /* обрізана відповідь (потрібен TCP) - не підтримуємо */
    uint32_t i = 12 + (uint32_t)q->qlen + 4;
    int res = NET_EDNS;
    if ((d[3] & 15) == 0)
        for (uint32_t k = get16(d + 6); k; k--) {      /* CNAME пропускаємо: сервер додає і кінцеву A */
            i = dns_skip(d, len, i);
            if (!i || i + 10 > len) break;
            uint32_t type = get16(d + i), cls = get16(d + i + 2), rl = get16(d + i + 8);
            i += 10;
            if (i + rl > len) break;
            if (type == 1 && cls == 1 && rl == 4) { q->ip = get32(d + i); res = 1; break; }
            i += rl;
        }
    q->done = res;
}

/* ================= ICMP ================= */
static struct { uint32_t ip, sent, got; uint16_t id, seq; int wait; } ping;

static void icmp_rx(struct netif *nif, const uint8_t *smac, uint32_t src, const uint8_t *p, uint32_t len) {
    if (len < 8 || csum_end(sum16(p, len, 0))) return;
    if (p[0] == 8 && len <= 1480) {                    /* echo request -> відповідаємо */
        uint8_t m[6];
        memcpy(m, smac, 6);
        memcpy(pkt + 34, p, len);
        pkt[34] = 0; put16(pkt + 36, 0); put16(pkt + 36, csum_end(sum16(pkt + 34, len, 0)));
        ip_out(nif, m, src, 1, len);
    } else if (p[0] == 0 && ping.wait && ping.ip == src && get16(p + 4) == ping.id && get16(p + 6) == ping.seq) {
        ping.got = sched_now(); ping.wait = 0;
    }
}

/* ================= TCP ================= */
#define TCP_N 16
#define RXCAP 65536u
#define TXCAP 4096u
enum { TS_FREE, TS_SYN, TS_EST, TS_CLOSING };
enum { F_FIN = 1, F_SYN = 2, F_RST = 4, F_PSH = 8, F_ACK = 16 };

static struct tcp {
    int state, err;
    struct netif *nif;
    uint8_t mac[6];
    uint32_t rip;
    uint16_t lport, rport;
    uint32_t una, nxt, max;                            /* підтверджено / надіслано / найдальше надіслане */
    uint32_t rcv, edge;                                /* наступний очікуваний байт / оголошений край вікна */
    uint32_t mss, wnd;
    uint8_t tx[TXCAP]; uint32_t txlen;                 /* tx[0] відповідає номеру una */
    uint8_t *rx; uint32_t rh, rl;                      /* кільце прийому */
    int fin_rcvd, fin_want, need_ack;
    uint32_t rto_at, rto; int tries;
} tcb[TCP_N];

static void tcp_out(struct tcp *c, uint8_t flags, uint32_t seq, const uint8_t *data, uint32_t len) {
    uint8_t *t = pkt + 34;
    uint32_t hl = (flags & F_SYN) ? 24 : 20, w = c->rx ? RXCAP - c->rl : 0;
    if (w > 65535) w = 65535;
    put16(t, c->lport); put16(t + 2, c->rport); put32(t + 4, seq); put32(t + 8, (flags & F_ACK) ? c->rcv : 0);
    t[12] = (uint8_t)(hl << 2); t[13] = flags; put16(t + 14, w); put16(t + 16, 0); put16(t + 18, 0);
    if (flags & F_SYN) { t[20] = 2; t[21] = 4; put16(t + 22, 1460); }
    if (len) memcpy(t + hl, data, len);
    put16(t + 16, l4_csum(c->nif->ip, c->rip, 6, t, hl + len));
    if (flags & F_ACK) { c->need_ack = 0; c->edge = c->rcv + w; }
    ip_out(c->nif, c->mac, c->rip, 6, hl + len);
}
static void tcp_free(struct tcp *c) { kfree(c->rx); c->rx = 0; c->state = TS_FREE; }
static void tcp_fail(struct tcp *c, int err) { if (c->state == TS_CLOSING) tcp_free(c); else c->err = err; }

static void tcp_flush(struct tcp *c) {                 /* надіслати все, що дозволяє вікно */
    uint32_t off = c->nxt - c->una;
    while (off < c->txlen) {
        uint32_t n = c->txlen - off;
        if (n > c->mss) n = c->mss;
        if (off + n > c->wnd) { if (off >= c->wnd) break; n = c->wnd - off; }
        tcp_out(c, F_ACK | (off + n == c->txlen ? F_PSH : 0), c->nxt, c->tx + off, n);
        c->nxt += n; off += n;
    }
    if (c->fin_want && off == c->txlen) { tcp_out(c, F_FIN | F_ACK, c->nxt, 0, 0); c->nxt++; }
    if ((int32_t)(c->nxt - c->max) > 0) c->max = c->nxt;
    if (c->una != c->nxt || c->txlen) c->rto_at = sched_now() + c->rto;
}

static void tcp_timer(struct tcp *c) {
    if (c->state == TS_FREE || c->err) return;
    if (c->need_ack) tcp_out(c, F_ACK, c->nxt, 0, 0);
    int waiting = c->state == TS_SYN || c->una != c->nxt || c->txlen;
    if (!waiting || !due(c->rto_at)) return;
    if (++c->tries > (c->state == TS_SYN ? 3 : 6)) { tcp_fail(c, NET_ETIMEOUT); return; }
    c->rto = c->rto < 8 * HZ ? c->rto * 2 : c->rto;
    c->rto_at = sched_now() + c->rto;
    if (c->state == TS_SYN) { tcp_out(c, F_SYN, c->una, 0, 0); return; }
    c->nxt = c->una;                                   /* повторити все непідтверджене */
    if (!c->wnd) c->wnd = 1;                           /* проба нульового вікна */
    tcp_flush(c);
}

static void tcp_reject(struct netif *nif, const uint8_t *smac, uint32_t src, const uint8_t *t, uint32_t dlen) {
    static struct tcp c;                               /* RST на сегмент, для якого немає з'єднання (4 КБ - не для стека) */
    if (t[13] & F_RST) return;
    c.nif = nif; memcpy(c.mac, smac, 6); c.rip = src; c.rx = 0; c.rl = 0;
    c.lport = (uint16_t)get16(t + 2); c.rport = (uint16_t)get16(t);
    c.rcv = get32(t + 4) + dlen + ((t[13] & F_SYN) ? 1 : 0) + ((t[13] & F_FIN) ? 1 : 0);
    if (t[13] & F_ACK) tcp_out(&c, F_RST, get32(t + 8), 0, 0);
    else tcp_out(&c, F_RST | F_ACK, 0, 0, 0);
}

static void tcp_rx(struct netif *nif, const uint8_t *smac, uint32_t src, const uint8_t *t, uint32_t len) {
    if (len < 20 || l4_csum(src, nif->ip, 6, t, len)) return;
    uint32_t hl = (uint32_t)(t[12] >> 4) * 4;
    if (hl < 20 || hl > len) return;
    const uint8_t *d = t + hl;
    uint32_t n = len - hl, seq = get32(t + 4), ack = get32(t + 8);
    uint8_t fl = t[13];
    struct tcp *c = 0;
    for (int i = 0; i < TCP_N; i++)
        if (tcb[i].state != TS_FREE && !tcb[i].err && tcb[i].nif == nif && tcb[i].rip == src &&
            tcb[i].rport == get16(t) && tcb[i].lport == get16(t + 2)) c = &tcb[i];
    if (!c) { tcp_reject(nif, smac, src, t, n); return; }

    if (c->state == TS_SYN) {
        if (!(fl & F_ACK) || ack != c->una + 1) return;
        if (fl & F_RST) { tcp_fail(c, NET_EREFUSED); return; }
        if (!(fl & F_SYN)) return;
        for (uint32_t i = 20; i + 1 < hl && t[i];) {   /* опції: MSS */
            if (t[i] == 1) { i++; continue; }
            if (t[i + 1] < 2 || i + t[i + 1] > hl) break;
            if (t[i] == 2 && t[i + 1] == 4) { uint32_t m = get16(t + i + 2); if (m >= 64 && m < c->mss) c->mss = m; }
            i += t[i + 1];
        }
        c->rcv = seq + 1; c->una = c->nxt = c->max = ack; c->wnd = get16(t + 14);
        c->state = TS_EST; c->tries = 0; c->rto = HZ;
        tcp_out(c, F_ACK, c->nxt, 0, 0);
        return;
    }
    if (fl & F_RST) { if (seq == c->rcv) tcp_fail(c, NET_ERESET); return; }
    if ((fl & F_SYN) || !(fl & F_ACK)) { c->need_ack = 1; return; }

    uint32_t adv = ack - c->una;
    if (adv <= c->max - c->una) {
        c->wnd = get16(t + 14);
        if (adv) {
            uint32_t k = adv < c->txlen ? adv : c->txlen;
            memmove(c->tx, c->tx + k, c->txlen - k);
            c->txlen -= k; c->una = ack; c->tries = 0; c->rto = HZ;
            if ((int32_t)(c->nxt - c->una) < 0) c->nxt = c->una;
            c->rto_at = sched_now() + c->rto;
            if (c->state == TS_CLOSING && !c->txlen && c->una == c->max) { tcp_free(c); return; }   /* FIN підтверджено */
        }
        if (c->nxt - c->una < c->txlen) tcp_flush(c);
    }

    if (!n && !(fl & F_FIN)) return;
    uint32_t skip = c->rcv - seq;                      /* скільки байтів сегмента вже маємо */
    if ((int32_t)skip < 0 || c->fin_rcvd || !c->rx) { tcp_out(c, F_ACK, c->nxt, 0, 0); return; }     /* діра: повторний ACK */
    if (skip > n) { tcp_out(c, F_ACK, c->nxt, 0, 0); return; }
    d += skip; n -= skip;
    uint32_t room = RXCAP - c->rl, take = n < room ? n : room;
    for (uint32_t i = 0; i < take;) {
        uint32_t w = (c->rh + c->rl) % RXCAP, k = RXCAP - w;
        if (k > take - i) k = take - i;
        memcpy(c->rx + w, d + i, k);
        c->rl += k; i += k;
    }
    c->rcv += take;
    if ((fl & F_FIN) && take == n) { c->rcv++; c->fin_rcvd = 1; }
    c->need_ack = 1;                                   /* одне підтвердження на пачку кадрів (tcp_timer) */
}

/* ================= прийом ================= */
void net_rx(int idx, const uint8_t *f, uint32_t len) {
    struct netif *nif = &ifs[idx];
    if (len < 14 || !nif->present) return;
    if (memcmp(f, nif->mac, 6) && memcmp(f, mac_bcast, 6)) return;
    nif->rx_frames++;
    uint32_t type = get16(f + 12);
    const uint8_t *h = f + 14;
    len -= 14;
    if (type == 0x0806) { arp_rx(nif, h, len); return; }
    if (type != 0x0800 || len < 20 || (h[0] >> 4) != 4) return;
    uint32_t hl = (uint32_t)(h[0] & 15) * 4, tot = get16(h + 2);
    if (hl < 20 || tot < hl || tot > len || csum_end(sum16(h, hl, 0))) return;
    if (get16(h + 6) & 0x3FFF) return;                 /* фрагменти не збираємо */
    uint32_t src = get32(h + 12), dst = get32(h + 16);
    const uint8_t *p = h + hl;
    uint32_t n = tot - hl;
    if (h[9] == 17) {
        if (n < 8 || get16(p + 4) < 8 || get16(p + 4) > n) return;
        n = get16(p + 4);
        if (get16(p + 6) && l4_csum(src, dst, 17, p, n)) return;
        uint32_t dp = get16(p + 2), sp = get16(p);
        if (dp == 68 && sp == 67) dhcp_rx(nif, p + 8, n - 8);
        else if (uq.used && uq.got < 0 && sp == uq.port && dp == uq.sport && src == uq.ip && dst == nif->ip) {
            uint32_t k = n - 8 < uq.max ? n - 8 : uq.max;
            memcpy(uq.buf, p + 8, k); uq.got = (int)k;
        }
        else if (sp == 53 && nif->ip && dst == nif->ip) dns_rx(src, (uint16_t)dp, p + 8, n - 8);
        return;
    }
    if (!nif->ip || dst != nif->ip) return;
    if (h[9] == 1) icmp_rx(nif, f + 6, src, p, n);
    else if (h[9] == 6) tcp_rx(nif, f + 6, src, p, n);
}

static void wire_rx(const uint8_t *f, uint32_t len) {
    if (net_wire_tap) net_wire_tap(f, len);
    net_rx(IF_ETH, f, len);
}
int net_wire_send(const uint8_t *f, uint32_t len) { return have_wire ? wire.send(f, len) : -1; }
void net_wire_promisc(int on) { if (have_wire) wire.promisc(on); }

int net_poll(void) {
    uint32_t f = irq_save();
    int n = have_wire ? wire.poll(wire_rx) : 0;
    n += wifi_poll();
    for (int i = 0; i < NET_IFS; i++) {
        struct netif *nif = &ifs[i];
        if (!nif->present) continue;
        int l = nif->link();
        if (l != nif->link_up) {
            nif->link_up = l;
            if (l && nif->cfg != CFG_STATIC) dhcp_restart(nif);
            if (!l && nif->cfg != CFG_STATIC) { nif->ip = 0; nif->cfg = CFG_NONE; }
        }
        if (l) dhcp_timer(nif);
    }
    for (int i = 0; i < TCP_N; i++) tcp_timer(&tcb[i]);
    irq_restore(f);
    return n;
}

/* Шелл (задача 0) не можна присипляти: планувальник розраховує, що він завжди готовий */
void net_idle(void) {
    if (task_current() == 0) __asm__ volatile("hlt");
    else task_sleep(1);
}

/* ================= інтерфейси ================= */
struct netif *net_if(int i) { return i >= 0 && i < NET_IFS && ifs[i].present ? &ifs[i] : 0; }

struct netif *net_active(void) {                       /* Wi-Fi, якщо під'єднано, інакше кабель */
    for (int i = NET_IFS - 1; i >= 0; i--) if (ifs[i].present && ifs[i].link_up && ifs[i].ip) return &ifs[i];
    return 0;
}
void net_register(int i, const char *name, const char *model, const uint8_t mac[6],
                  int (*send)(const uint8_t *, uint32_t), int (*link)(void)) {
    uint32_t f = irq_save();
    struct netif *n = &ifs[i];
    memset(n, 0, sizeof *n);
    n->name = name; n->model = model; memcpy(n->mac, mac, 6); n->send = send; n->link = link;
    n->present = 1;
    irq_restore(f);
}
void net_unregister(int i) {
    uint32_t f = irq_save();
    for (int k = 0; k < TCP_N; k++) if (tcb[k].state != TS_FREE && tcb[k].nif == &ifs[i]) tcp_fail(&tcb[k], NET_ERESET);
    for (int k = 0; k < ARP_N; k++) if (arp[k].nif == &ifs[i]) arp[k].nif = 0;
    ifs[i].present = 0; ifs[i].ip = 0;
    irq_restore(f);
}
void net_dhcp(int i) {
    uint32_t f = irq_save();
    if (ifs[i].present) dhcp_restart(&ifs[i]);
    irq_restore(f);
}
void net_static(int i, uint32_t ip, uint32_t mask, uint32_t gw, uint32_t dns) {
    uint32_t f = irq_save();
    ifs[i].ip = ip; ifs[i].mask = mask; ifs[i].gw = gw; ifs[i].dns = dns; ifs[i].cfg = CFG_STATIC;
    irq_restore(f);
}

static void net_task(void *arg) {
    (void)arg;
    for (;;) { while (net_poll()) { } task_sleep(1); }
}

void net_init(void) {
    pci_scan();
    for (int i = 0; i < pci_count() && !have_wire; i++)
        have_wire = e1000_probe(pci_get(i), &wire) || rtl8139_probe(pci_get(i), &wire);
    if (have_wire) net_register(IF_ETH, "eth0", wire.model, wire.mac, wire.send, wire.link);
    task_create("net", net_task, 0);
}

/* ================= блокуючі виклики ================= */
static int aborted(volatile int *a) { return a && *a; }

/* Знайти інтерфейс і MAC наступного вузла до ip (з ARP-запитом, якщо треба) */
static int route(uint32_t ip, struct netif **out, uint8_t mac[6], volatile int *abort) {
    struct netif *nif = net_active();
    if (!nif) return NET_ENOIF;
    uint32_t hop = ((ip ^ nif->ip) & nif->mask) ? nif->gw : ip;
    if (!hop || ip == nif->ip || (ip >> 24) == 127 || ip == BCAST) return NET_EARP;
    *out = nif;
    for (int t = 0; t < 4; t++) {
        uint32_t t0 = sched_now();
        do {
            if (aborted(abort)) return NET_EABORT;
            uint32_t f = irq_save();
            int k = arp_find(nif, hop);
            int ok = k >= 0 && sched_now() - arp[k].at < 300 * HZ;
            if (ok) memcpy(mac, arp[k].mac, 6);
            else if (sched_now() == t0) arp_send(nif, 1, 0, hop);
            irq_restore(f);
            if (ok) return NET_OK;
            if (!net_poll()) net_idle();
        } while (sched_now() - t0 < HZ);
    }
    return NET_EARP;
}

int net_ping(uint32_t ip, uint32_t *ms, volatile int *abort) {
    struct netif *nif; uint8_t mac[6];
    int r = route(ip, &nif, mac, abort);
    if (r) return r;
    uint32_t f = irq_save();
    ping.ip = ip; ping.id = (uint16_t)rnd32(); ping.seq++; ping.sent = sched_now(); ping.wait = 1;
    uint8_t *p = pkt + 34;
    memset(p, 'F', 40); p[0] = 8; p[1] = 0; put16(p + 2, 0); put16(p + 4, ping.id); put16(p + 6, ping.seq);
    put16(p + 2, csum_end(sum16(p, 40, 0)));
    ip_out(nif, mac, ip, 1, 40);
    irq_restore(f);
    while (ping.wait) {
        if (aborted(abort)) return NET_EABORT;
        if (sched_now() - ping.sent > 2 * HZ) { ping.wait = 0; return NET_ETIMEOUT; }
        if (!net_poll()) net_idle();
    }
    *ms = (ping.got - ping.sent) * (1000 / HZ);
    return NET_OK;
}

int net_udp_query(uint32_t ip, uint16_t port, const void *req, uint32_t n, void *resp, uint32_t max, uint32_t timeout) {
    struct netif *nif; uint8_t mac[6];
    if (n > 512) return NET_EINVAL;
    int r = route(ip, &nif, mac, 0);
    if (r) return r;
    uint32_t f = irq_save();
    if (uq.used) { irq_restore(f); return NET_EBUSY; }
    uq.used = 1; uq.ip = ip; uq.port = port; uq.sport = (uint16_t)(49152 + rnd32() % 16000);
    uq.buf = resp; uq.max = max; uq.got = -1;
    memcpy(pkt + 42, req, n);
    udp_out(nif, mac, ip, uq.sport, port, n);
    irq_restore(f);
    uint32_t t0 = sched_now();
    while (uq.got < 0 && sched_now() - t0 < timeout) if (!net_poll()) net_idle();
    f = irq_save();
    r = uq.got < 0 ? NET_ETIMEOUT : uq.got;
    uq.used = 0;
    irq_restore(f);
    return r;
}

int net_resolve(const char *host, uint32_t *ip, volatile int *abort) {
    if (ip_parse(host, ip)) return NET_OK;
    uint8_t name[260];
    int qlen = dns_encode(host, name);
    if (qlen < 0) return NET_EDNS;
    uint32_t f = irq_save();
    for (int i = 0; i < DNS_C; i++)
        if (dcache[i].ip && !due(dcache[i].until) && ks_eq(dcache[i].host, host)) { *ip = dcache[i].ip; irq_restore(f); return NET_OK; }
    irq_restore(f);
    struct netif *nif = net_active();
    if (!nif) return NET_ENOIF;
    uint8_t mac[6];
    uint32_t server = nif->dns;
    int r = route(server, &nif, mac, abort);
    if (r) return r;

    f = irq_save();
    struct dnsq *q = 0;
    for (int i = 0; i < DNS_Q; i++) if (!dq[i].used) { q = &dq[i]; q->used = 1; break; }
    irq_restore(f);
    if (!q) return NET_EBUSY;
    q->done = 0; q->server = server; q->qlen = qlen;
    memcpy(q->q, name, (uint32_t)qlen);
    q->id = (uint16_t)rnd32(); q->port = (uint16_t)(49152 + rnd32() % 16000);
    r = NET_ETIMEOUT;
    for (int t = 0; t < 4 && r == NET_ETIMEOUT; t++) {
        f = irq_save();
        uint8_t *d = pkt + 42;
        memset(d, 0, 12);
        put16(d, q->id); d[2] = 1; put16(d + 4, 1);    /* рекурсивний запит, одне питання */
        memcpy(d + 12, name, (uint32_t)qlen);
        put16(d + 12 + qlen, 1); put16(d + 14 + qlen, 1);
        udp_out(nif, mac, server, q->port, 53, (uint32_t)qlen + 16);
        irq_restore(f);
        uint32_t t0 = sched_now();
        while (sched_now() - t0 < 2 * HZ) {
            if (q->done) { r = q->done == 1 ? NET_OK : q->done; break; }
            if (aborted(abort)) { r = NET_EABORT; break; }
            if (!net_poll()) net_idle();
        }
    }
    if (r == NET_OK) {
        *ip = q->ip;
        f = irq_save();
        if (strlen(host) < sizeof dcache[0].host) {
            ks_cpy(dcache[dcache_i].host, host, sizeof dcache[0].host);
            dcache[dcache_i].ip = q->ip; dcache[dcache_i].until = sched_now() + 300 * HZ;
            dcache_i = (dcache_i + 1) % DNS_C;
        }
        irq_restore(f);
    }
    q->used = 0;
    return r;
}

int tcp_open(uint32_t ip, uint16_t port, volatile int *abort) {
    struct netif *nif; uint8_t mac[6];
    int r = route(ip, &nif, mac, abort);
    if (r) return r;
    uint8_t *buf = kmalloc(RXCAP);
    if (!buf) return NET_ENOMEM;
    uint32_t f = irq_save();
    int id = -1;
    for (int i = 0; i < TCP_N; i++) if (tcb[i].state == TS_FREE) { id = i; break; }
    if (id < 0) { irq_restore(f); kfree(buf); return NET_EBUSY; }
    struct tcp *c = &tcb[id];
    memset(c, 0, sizeof *c);
    c->nif = nif; memcpy(c->mac, mac, 6); c->rip = ip; c->rport = port;
    for (int clash = 1; clash;) {                      /* випадковий вільний порт */
        c->lport = (uint16_t)(49152 + rnd32() % 16000); clash = 0;
        for (int i = 0; i < TCP_N; i++) if (i != id && tcb[i].state != TS_FREE && tcb[i].lport == c->lport) clash = 1;
    }
    c->rx = buf; c->mss = 1460; c->rto = HZ; c->una = rnd32(); c->nxt = c->max = c->una + 1;
    c->state = TS_SYN; c->rto_at = sched_now() + HZ;
    tcp_out(c, F_SYN, c->una, 0, 0);
    irq_restore(f);
    while (c->state == TS_SYN && !c->err) {
        if (aborted(abort)) { c->err = NET_EABORT; break; }
        if (!net_poll()) net_idle();
    }
    if (c->err) { r = c->err; f = irq_save(); tcp_free(c); irq_restore(f); return r; }
    return id;
}

int tcp_send(int id, const void *data, uint32_t len) {
    struct tcp *c = &tcb[id];
    const uint8_t *p = data;
    uint32_t t0 = sched_now();
    for (;;) {                                         /* довге - частинами, в міру того як сервер підтверджує прийняте */
        uint32_t f = irq_save();
        int r = c->err;
        uint32_t k = TXCAP - c->txlen < len ? TXCAP - c->txlen : len;
        if (!r && k) { memcpy(c->tx + c->txlen, p, k); c->txlen += k; p += k; len -= k; tcp_flush(c); t0 = sched_now(); }
        irq_restore(f);
        if (r || !len) return r;
        if (sched_now() - t0 > 20 * HZ) return NET_ETIMEOUT;
        if (!net_poll()) net_idle();
    }
}

int tcp_recv(int id, void *buf, uint32_t max, uint32_t timeout, volatile int *abort) {
    struct tcp *c = &tcb[id];
    uint32_t t0 = sched_now();
    for (;;) {
        uint32_t f = irq_save();
        if (c->rl) {
            uint32_t n = c->rl < max ? c->rl : max;
            if (n > RXCAP - c->rh) n = RXCAP - c->rh;
            memcpy(buf, c->rx + c->rh, n);
            c->rh = (c->rh + n) % RXCAP; c->rl -= n;
            uint32_t w = RXCAP - c->rl;
            if (w > 65535) w = 65535;
            if (!c->err && c->rcv + w - c->edge >= RXCAP / 4) c->need_ack = 1;     /* вікно помітно відкрилось */
            irq_restore(f);
            return (int)n;
        }
        int r = c->fin_rcvd ? 0 : c->err;
        irq_restore(f);
        if (c->fin_rcvd || r) return r;
        if (aborted(abort)) return NET_EABORT;
        if (sched_now() - t0 > timeout) return NET_ETIMEOUT;
        if (!net_poll()) net_idle();
    }
}

void tcp_close(int id) {
    struct tcp *c = &tcb[id];
    uint32_t f = irq_save();
    if (c->err) tcp_free(c);
    else if (!c->fin_rcvd) { tcp_out(c, F_RST | F_ACK, c->nxt, 0, 0); tcp_free(c); }   /* сервер ще шле: обриваємо */
    else {
        kfree(c->rx); c->rx = 0; c->rl = 0;
        c->state = TS_CLOSING; c->fin_want = 1;
        tcp_flush(c);
    }
    irq_restore(f);
}

const char *net_strerror(int e) {
    switch (e) {
    case NET_OK: return "ok";
    case NET_ENOIF: return "no network connection (see 'net')";
    case NET_EARP: return "host or gateway is unreachable";
    case NET_ETIMEOUT: return "timed out";
    case NET_EREFUSED: return "connection refused";
    case NET_ERESET: return "connection reset";
    case NET_EDNS: return "host name not found";
    case NET_EABORT: return "cancelled";
    case NET_EBUSY: return "too many connections";
    case NET_ENOMEM: return "out of memory";
    case NET_EINVAL: return "invalid address";
    default: return "network error";
    }
}
