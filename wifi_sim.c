/* СИМУЛЯТОР Wi-Fi - не драйвер. "Радіо" - черга кадрів у пам'яті, на іншому кінці якої дві вигадані точки
 * доступу: захищена WPA2 і відкрита. Точка - міст у дротову карту, тож через wlan0 справді можна вийти в мережу.
 * Потрібен, щоб перевіряти wifi.c там, де справжньої карти немає (QEMU) або для неї немає драйвера. */
#include "wifi.h"
#include "net.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define QN 64
struct slot { uint16_t len; uint8_t ap; uint8_t f[WIFI_MAXFRAME]; };
static struct slot *q;                                 /* кадри точка -> клієнт */
static uint32_t qh, qt;
static int running = 0, channel = 1;

static const struct { const char *ssid; uint8_t bssid[6]; uint8_t chan, secure; int signal; } aps[2] = {
    { SIM_SSID, { 0x02, 0xF0, 0x05, 0, 0, 1 }, 6, 1, 82 },
    { SIM_OPEN, { 0x02, 0xF0, 0x05, 0, 0, 2 }, 11, 0, 55 },
};
static const uint8_t sta_mac[6] = { 0x02, 0xF0, 0x05, 0, 0, 0x10 };
static const uint8_t llc[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };

/* єдиний клієнт */
static int cl_ap = -1, cl_assoc, cl_hs, cl_keys, hs_tries;     /* cl_hs: 0, 1 або 3 - яке повідомлення надіслано останнім */
static uint32_t hs_timer, beacon_at;
static struct pbkdf2 kdf;
static int kdf_done;
static uint8_t anonce[32], ptk[48], gtk[16];
static struct aes128 tk, gk;
static uint64_t pn_tx, pn_rx, gpn_tx, replay;
static uint16_t seqno;
static uint8_t buf[WIFI_MAXFRAME];

static uint8_t *frame(int ap, uint8_t fc0, uint8_t fc1, const uint8_t *a1, const uint8_t *a3) {
    memset(buf, 0, 24);
    buf[0] = fc0; buf[1] = fc1;
    memcpy(buf + 4, a1, 6); memcpy(buf + 10, aps[ap].bssid, 6); memcpy(buf + 16, a3, 6);
    buf[22] = (uint8_t)(seqno << 4); buf[23] = (uint8_t)(seqno >> 4); seqno++;
    return buf + 24;
}
static void push(int ap, uint32_t len) {
    uint32_t n = (qh + 1) % QN;
    if (n == qt || len > WIFI_MAXFRAME) return;        /* переповнення: кадр "загубився в ефірі" */
    q[qh].len = (uint16_t)len; q[qh].ap = (uint8_t)ap;
    memcpy(q[qh].f, buf, len);
    qh = n;
}
static void tx_data(const uint8_t *dst, const uint8_t *src, uint32_t type, const uint8_t *p, uint32_t n) {
    if (n > 1504) return;
    uint8_t *b = frame(cl_ap, 0x08, 2, dst, src);
    memcpy(b, llc, 6); put16(b + 6, type); memcpy(b + 8, p, n);
    uint32_t len = 32 + n;
    if (cl_keys) len = (dst[0] & 1) ? ccmp_seal(&gk, ++gpn_tx, 1, buf, 24, 8 + n) : ccmp_seal(&tk, ++pn_tx, 0, buf, 24, 8 + n);
    push(cl_ap, len);
}
static void beacon(int ap, uint8_t fc0, const uint8_t *dst) {
    uint8_t *p = frame(ap, fc0, 0, dst, aps[ap].bssid), n = (uint8_t)strlen(aps[ap].ssid);
    memset(p, 0, 12); p[8] = 100; p[10] = (uint8_t)(1 | (aps[ap].secure ? 0x10 : 0));
    p += 12;
    *p++ = 0; *p++ = n; memcpy(p, aps[ap].ssid, n); p += n;
    *p++ = 1; *p++ = 4; *p++ = 0x82; *p++ = 0x84; *p++ = 0x8B; *p++ = 0x96;
    *p++ = 3; *p++ = 1; *p++ = aps[ap].chan;
    if (aps[ap].secure) { memcpy(p, wifi_rsn_ie, 22); p += 22; }
    push(ap, (uint32_t)(p - buf));
}

static void hs_send(void) {                            /* (повторно) надіслати поточне повідомлення рукостискання */
    static uint8_t e[EAPOL_KEY_LEN + 64];
    uint32_t n;
    replay++;
    if (cl_hs == 1) n = eapol_key(e, KI_PAIR | KI_ACK, replay, anonce, 0, 0, 0);
    else {
        uint8_t kd[48], w[56];
        memset(kd, 0, sizeof kd);
        memcpy(kd, wifi_rsn_ie, 22);
        memcpy(kd + 22, "\xDD\x16\x00\x0F\xAC\x01\x01\x00", 8); memcpy(kd + 30, gtk, 16);    /* GTK, номер ключа 1 */
        kd[46] = 0xDD;
        aes_wrap(ptk + 16, kd, 48, w);
        n = eapol_key(e, KI_PAIR | KI_INSTALL | KI_ACK | KI_MIC | KI_SECURE | KI_ENC, replay, anonce, ptk, w, 56);
    }
    tx_data(sta_mac, aps[cl_ap].bssid, 0x888E, e, n);
    hs_timer = sched_now() + 100;
}
static void drop_client(int reason) {
    if (cl_ap >= 0 && reason) {
        uint8_t *p = frame(cl_ap, 0xC0, 0, sta_mac, aps[cl_ap].bssid);
        p[0] = (uint8_t)reason; p[1] = 0;
        push(cl_ap, 26);
    }
    cl_ap = -1; cl_assoc = cl_hs = cl_keys = 0;
}
static void rx_eapol(const uint8_t *e, uint32_t len) {
    if (len < EAPOL_KEY_LEN || e[1] != 3 || get16(e + 2) + 4 > len) return;
    len = get16(e + 2) + 4;
    if (get32(e + 13) != (uint32_t)replay) return;
    if (cl_hs == 1) {                                  /* 2 з 4 */
        uint8_t t[48];
        wpa_ptk(kdf.out, aps[cl_ap].bssid, sta_mac, anonce, e + 17, t);
        if (!eapol_mic_ok(e, len, t)) return;          /* невірний пароль: повторимо і зрештою відключимо */
        memcpy(ptk, t, 48);
        cl_hs = 3; hs_tries = 0; hs_send();
    } else if (cl_hs == 3 && eapol_mic_ok(e, len, ptk)) {          /* 4 з 4 */
        aes_key(&tk, ptk + 32); aes_key(&gk, gtk);
        pn_tx = pn_rx = 0; cl_hs = 0; cl_keys = 1;
    }
}

/* кадр від клієнта */
static int sim_tx(const uint8_t *f, uint32_t len) {
    int type = (f[0] >> 2) & 3, sub = f[0] >> 4, ap = -1;
    if (type == 0 && sub == 4) {                       /* probe request */
        for (int i = 0; i < 2; i++) if (aps[i].chan == channel) beacon(i, 0x50, sta_mac);
        return 0;
    }
    for (int i = 0; i < 2; i++) if (aps[i].chan == channel && !memcmp(f + 4, aps[i].bssid, 6)) ap = i;
    if (ap < 0) return 0;
    if (type == 0 && sub == 11) {
        drop_client(0);
        cl_ap = ap;
        uint8_t *p = frame(ap, 0xB0, 0, sta_mac, aps[ap].bssid);
        memset(p, 0, 6); p[2] = 2;
        push(ap, 30);
    } else if (type == 0 && sub == 0 && ap == cl_ap) {
        uint8_t *p = frame(ap, 0x10, 0, sta_mac, aps[ap].bssid);
        memset(p, 0, 6); p[0] = 1; p[4] = 1; p[5] = 0xC0;
        push(ap, 30);
        cl_assoc = 1;
        if (aps[ap].secure) { rnd_bytes(anonce, 32); rnd_bytes(gtk, 16); gpn_tx = 0; cl_hs = 1; hs_tries = 0; hs_send(); }
    } else if (type == 0 && (sub == 12 || sub == 10)) drop_client(0);
    else if (type == 2 && ap == cl_ap && cl_assoc && len >= 32 && len <= WIFI_MAXFRAME) {
        static uint8_t in[WIFI_MAXFRAME];
        memcpy(in, f, len);
        int n = (int)len - 24;
        if (f[1] & 0x40) {
            uint64_t pn;
            if (!cl_keys || (n = ccmp_open(&tk, in, 24, len, &pn)) < 8 || pn <= pn_rx) return 0;
            pn_rx = pn;
        } else if (aps[ap].secure && get16(in + 30) != 0x888E) return 0;
        if (get16(in + 30) == 0x888E) { rx_eapol(in + 32, (uint32_t)n - 8); return 0; }
        uint8_t *e = in + 18;                          /* DA(6) SA(6) тип(2) просто перед даними */
        uint8_t da[6];
        memcpy(da, f + 16, 6);
        memcpy(e, da, 6); memcpy(e + 6, sta_mac, 6);
        return net_wire_send(e, (uint32_t)n - 8 + 14);
    }
    return 0;
}

static void wire_tap(const uint8_t *f, uint32_t len) { /* кадр з дротової мережі -> клієнту */
    if (len < 14 || cl_ap < 0 || !cl_assoc || (aps[cl_ap].secure && !cl_keys)) return;
    if (((f[0] & 1) || !memcmp(f, sta_mac, 6)) && memcmp(f + 6, sta_mac, 6))
        tx_data(f, f + 6, get16(f + 12), f + 14, len - 14);
}

static void sim_channel(int ch) { channel = ch; }

static int sim_poll(void (*rx)(const uint8_t *, uint32_t, int)) {
    static const uint8_t bcast[6] = { 255, 255, 255, 255, 255, 255 };
    int n = 0;
    if (!kdf_done) { kdf_done = pbkdf2_step(&kdf, 64); n++; }
    if ((int32_t)(sched_now() - beacon_at) >= 0) {
        beacon_at = sched_now() + 10;
        for (int i = 0; i < 2; i++) if (aps[i].chan == channel) beacon(i, 0x80, bcast);
    }
    if (cl_hs && (int32_t)(sched_now() - hs_timer) >= 0) {
        if (++hs_tries > 2) drop_client(15);           /* 4-way handshake timeout */
        else if (kdf_done) hs_send();
    }
    for (int k = 0; k < QN && qt != qh; k++) {
        struct slot *s = &q[qt];
        if (aps[s->ap].chan == channel) rx(s->f, s->len, aps[s->ap].signal);
        qt = (qt + 1) % QN;
        n++;
    }
    return n;
}

int wifi_sim_start(void) {
    if (running) return 0;
    q = kmalloc(QN * sizeof(struct slot));
    if (!q) return -1;
    qh = qt = 0; seqno = 0; replay = 0; kdf_done = 0; beacon_at = sched_now();
    drop_client(0);
    pbkdf2_start(&kdf, SIM_PASS, (const uint8_t *)SIM_SSID, (uint32_t)strlen(SIM_SSID));
    struct wifi_radio r = { "SIMULATED radio (no real Wi-Fi)", 1, { 0 }, sim_tx, sim_channel, sim_poll };
    memcpy(r.mac, sta_mac, 6);
    net_wire_promisc(1);                               /* карта має приймати й кадри для MAC клієнта */
    net_wire_tap = wire_tap;
    wifi_attach(&r);
    running = 1;
    return 0;
}
void wifi_sim_stop(void) {
    if (!running) return;
    wifi_detach();
    uint32_t f = irq_save();
    net_wire_tap = 0; running = 0;
    irq_restore(f);
    net_wire_promisc(0);
    kfree(q); q = 0;
}
int wifi_sim_running(void) { return running; }
