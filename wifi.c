/* Клієнт Wi-Fi: сканування, автентифікація, асоціація, чотиристороннє рукостискання WPA2, CCMP.
 * Весь код виконується з net_poll або з irq_save, тож стан ніхто не змінює паралельно. */
#include "wifi.h"
#include "net.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

const uint8_t wifi_rsn_ie[22] = { 0x30, 20, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 4, 1, 0, 0x00, 0x0F, 0xAC, 2, 0, 0 };
static const uint8_t rates_ie[10] = { 1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x18, 0x30, 0x48 };
static const uint8_t llc[6] = { 0xAA, 0xAA, 3, 0, 0, 0 };
static const uint8_t bcast[6] = { 255, 255, 255, 255, 255, 255 };

/* ================= спільне: CCMP і EAPOL-Key ================= */
static uint32_t ccmp_params(const uint8_t *f, uint32_t hdr, uint64_t pn, uint8_t nonce[13], uint8_t aad[24]) {
    aad[0] = f[0] & 0x8F; aad[1] = (uint8_t)((f[1] & 0xC7) | 0x40);        /* змінні в дорозі біти не захищаються */
    memcpy(aad + 2, f + 4, 18);
    aad[20] = f[22] & 0x0F; aad[21] = 0;
    uint8_t tid = 0;
    if (hdr == 26) { tid = f[24] & 0x0F; aad[22] = tid; aad[23] = 0; }
    nonce[0] = tid;
    memcpy(nonce + 1, f + 10, 6);
    for (int i = 0; i < 6; i++) nonce[7 + i] = (uint8_t)(pn >> (8 * (5 - i)));
    return hdr == 26 ? 24 : 22;
}
uint32_t ccmp_seal(const struct aes128 *k, uint64_t pn, int keyid, uint8_t *f, uint32_t hdr, uint32_t body) {
    uint8_t nonce[13], aad[24], *c = f + hdr;
    f[1] |= 0x40;
    memmove(c + 8, c, body);
    c[0] = (uint8_t)pn; c[1] = (uint8_t)(pn >> 8); c[2] = 0; c[3] = (uint8_t)(0x20 | (keyid << 6));
    for (int i = 0; i < 4; i++) c[4 + i] = (uint8_t)(pn >> (16 + 8 * i));
    uint32_t al = ccmp_params(f, hdr, pn, nonce, aad);
    ccm_encrypt(k, nonce, aad, al, c + 8, body, c + 8 + body);
    return hdr + 8 + body + 8;
}
int ccmp_open(const struct aes128 *k, uint8_t *f, uint32_t hdr, uint32_t len, uint64_t *pn) {
    if (len < hdr + 16) return -1;
    uint8_t nonce[13], aad[24], *c = f + hdr;
    if (!(c[3] & 0x20)) return -1;
    uint32_t n = len - hdr - 16;
    *pn = (uint64_t)c[0] | ((uint64_t)c[1] << 8);
    for (int i = 0; i < 4; i++) *pn |= (uint64_t)c[4 + i] << (16 + 8 * i);
    uint32_t al = ccmp_params(f, hdr, *pn, nonce, aad);
    if (ccm_decrypt(k, nonce, aad, al, c + 8, n, c + 8 + n)) return -1;
    memmove(c, c + 8, n);
    return (int)n;
}
void wpa_ptk(const uint8_t pmk[32], const uint8_t *aa, const uint8_t *spa, const uint8_t *an, const uint8_t *sn, uint8_t ptk[48]) {
    uint8_t d[76];
    int a = memcmp(aa, spa, 6) < 0, n = memcmp(an, sn, 32) < 0;
    memcpy(d, a ? aa : spa, 6); memcpy(d + 6, a ? spa : aa, 6);
    memcpy(d + 12, n ? an : sn, 32); memcpy(d + 44, n ? sn : an, 32);
    wpa_prf(pmk, 32, "Pairwise key expansion", d, 76, ptk, 48);
}
/* Зібрати кадр EAPOL-Key; kck = 0 - без MIC. Повертає довжину. */
uint32_t eapol_key(uint8_t *e, uint32_t info, uint64_t replay, const uint8_t *nonce, const uint8_t *kck, const uint8_t *data, uint32_t dlen) {
    uint8_t mic[20];
    uint32_t len = EAPOL_KEY_LEN + dlen;
    memset(e, 0, EAPOL_KEY_LEN);
    e[0] = 2; e[1] = 3; put16(e + 2, len - 4);
    e[4] = 2; put16(e + 5, info | KI_VER);
    put16(e + 7, (info & KI_ACK) ? 16 : 0);
    put32(e + 9, (uint32_t)(replay >> 32)); put32(e + 13, (uint32_t)replay);
    if (nonce) memcpy(e + 17, nonce, 32);
    put16(e + 97, dlen);
    if (dlen) memcpy(e + 99, data, dlen);
    if (kck) { hmac_sha1(kck, 16, e, len, mic); memcpy(e + 81, mic, 16); }
    return len;
}
int eapol_mic_ok(const uint8_t *e, uint32_t len, const uint8_t *kck) {
    uint8_t mic[20], zero[16];
    static uint8_t t[600];
    if (len > sizeof t) return 0;
    memset(zero, 0, 16);
    memcpy(t, e, len); memcpy(t + 81, zero, 16);
    hmac_sha1(kck, 16, t, len, mic);
    return !ct_differ(mic, e + 81, 16);
}

/* ================= стан клієнта ================= */
static struct wifi_radio radio;
static int st = WS_OFF, err = WE_NONE;
static struct wifi_bss bss[WIFI_MAXBSS];
static int nbss = 0;
static struct wifi_bss ap;                             /* вибрана точка доступу */
static char pass[64];
static uint32_t timer, last_beacon;
static int tries, scan_ch;
static uint16_t seqno;
static uint8_t out[WIFI_MAXFRAME], in[WIFI_MAXFRAME];

static struct pbkdf2 kdf;
static char pmk_ssid[33], pmk_pass[64];                /* для якої пари порахований pmk */
static uint8_t pmk[32], snonce[32], ptk_new[48], ptk[48];
static int have_ptk_new, have_ptk, have_gtk[4];
static struct aes128 tk, gtk[4];
static uint8_t gtk_raw[4][16];
static uint64_t pn_tx, pn_rx, gpn_rx[4], replay;
static int replay_set;

static int due(uint32_t t) { return (int32_t)(sched_now() - t) >= 0; }
static void arm(uint32_t ticks) { timer = sched_now() + ticks; }

static uint8_t *mgmt(uint8_t subtype, const uint8_t *dst, const uint8_t *bssid) {
    memset(out, 0, 24);
    out[0] = (uint8_t)(subtype << 4);
    memcpy(out + 4, dst, 6); memcpy(out + 10, radio.mac, 6); memcpy(out + 16, bssid, 6);
    out[22] = (uint8_t)(seqno << 4); out[23] = (uint8_t)(seqno >> 4); seqno++;
    return out + 24;
}
static void send_to(const uint8_t *end) { radio.tx(out, (uint32_t)(end - out)); }

static void tx_probe(void) {
    uint8_t *p = mgmt(4, bcast, bcast);
    *p++ = 0; *p++ = 0;                                /* порожній SSID - відповідають усі */
    memcpy(p, rates_ie, 10); send_to(p + 10);
}
static void tx_auth(void) {
    uint8_t *p = mgmt(11, ap.bssid, ap.bssid);
    memset(p, 0, 6); p[2] = 1;                         /* Open System, крок 1 */
    send_to(p + 6);
}
static void tx_assoc(void) {
    uint8_t *p = mgmt(0, ap.bssid, ap.bssid);
    uint8_t n = (uint8_t)strlen(ap.ssid);
    *p++ = (uint8_t)(1 | (ap.sec ? 0x10 : 0)); *p++ = 0; *p++ = 10; *p++ = 0;
    *p++ = 0; *p++ = n; memcpy(p, ap.ssid, n); p += n;
    memcpy(p, rates_ie, 10); p += 10;
    if (ap.sec == SEC_WPA2) { memcpy(p, wifi_rsn_ie, 22); p += 22; }
    send_to(p);
}

/* Кадр даних до точки доступу: payload - після типу Ethernet */
static int tx_data(const uint8_t *dst, uint32_t type, const uint8_t *payload, uint32_t n) {
    if (24 + 8 + 8 + n + 8 > sizeof out) return -1;
    memset(out, 0, 24);
    out[0] = 0x08; out[1] = 1;                         /* Data, ToDS */
    memcpy(out + 4, ap.bssid, 6); memcpy(out + 10, radio.mac, 6); memcpy(out + 16, dst, 6);
    out[22] = (uint8_t)(seqno << 4); out[23] = (uint8_t)(seqno >> 4); seqno++;
    memcpy(out + 24, llc, 6); put16(out + 30, type);
    memcpy(out + 32, payload, n);
    uint32_t len = 32 + n;
    if (have_ptk) len = ccmp_seal(&tk, ++pn_tx, 0, out, 24, 8 + n);
    return radio.tx(out, len);
}
static int if_send(const uint8_t *f, uint32_t len) {
    if (st != WS_UP || len < 14) return -1;
    return tx_data(f, get16(f + 12), f + 14, len - 14);
}
static int if_link(void) { return st == WS_UP; }

static void wipe_keys(void) {
    have_ptk = have_ptk_new = replay_set = 0;
    memset(have_gtk, 0, sizeof have_gtk);
    memset(ptk, 0, sizeof ptk); memset(ptk_new, 0, sizeof ptk_new); memset(&tk, 0, sizeof tk);
    memset(gtk, 0, sizeof gtk); memset(gtk_raw, 0, sizeof gtk_raw);
}
static void fail(int e) { st = WS_IDLE; err = e; wipe_keys(); }

/* ================= розбір beacon / probe response ================= */
static uint8_t rsn_security(const uint8_t *ie, uint32_t n) {   /* вміст RSN IE після id і довжини */
    static const uint8_t ccmp[4] = { 0x00, 0x0F, 0xAC, 4 }, psk[4] = { 0x00, 0x0F, 0xAC, 2 };
    int pair = 0, akm = 0;
    if (n < 8 || memcmp(ie + 2, ccmp, 4)) return SEC_UNSUPPORTED;   /* груповий шифр теж має бути CCMP */
    uint32_t i, k = ie[6] | ((uint32_t)ie[7] << 8);
    for (i = 8; k && i + 4 <= n; k--, i += 4) if (!memcmp(ie + i, ccmp, 4)) pair = 1;
    if (k || i + 2 > n) return SEC_UNSUPPORTED;
    k = ie[i] | ((uint32_t)ie[i + 1] << 8);
    for (i += 2; k && i + 4 <= n; k--, i += 4) if (!memcmp(ie + i, psk, 4)) akm = 1;
    if (i + 2 <= n && (ie[i] & 0x40)) return SEC_UNSUPPORTED;       /* точка вимагає PMF (802.11w) */
    return pair && akm ? SEC_WPA2 : SEC_UNSUPPORTED;
}
static void rx_beacon(const uint8_t *f, uint32_t len, int signal) {
    if (len < 36) return;
    struct wifi_bss b;
    memset(&b, 0, sizeof b);
    memcpy(b.bssid, f + 16, 6);
    b.sec = (f[34] & 0x10) ? SEC_UNSUPPORTED : SEC_OPEN;            /* Privacy без RSN = WEP/WPA1 */
    b.signal = signal;
    for (uint32_t i = 36; i + 2 <= len;) {
        uint32_t id = f[i], n = f[i + 1];
        const uint8_t *v = f + i + 2;
        if (i + 2 + n > len) break;
        if (id == 0 && n <= 32) for (uint32_t k = 0; k < n; k++) b.ssid[k] = v[k] < 32 ? '?' : (char)v[k];
        if (id == 3 && n == 1) b.chan = v[0];
        if (id == 48) {
            b.sec = rsn_security(v, n);
            if (n + 2 <= sizeof b.rsn) { memcpy(b.rsn, f + i, n + 2); b.rsn_len = (uint8_t)(n + 2); } else b.sec = SEC_UNSUPPORTED;
        }
        i += 2 + n;
    }
    if (st >= WS_AUTH && !memcmp(b.bssid, ap.bssid, 6)) { last_beacon = sched_now(); ap.signal = signal; }
    if (!b.ssid[0] || !b.chan) return;                 /* приховані мережі не показуємо */
    int k = 0;
    while (k < nbss && memcmp(bss[k].bssid, b.bssid, 6)) k++;
    if (k == nbss) { if (nbss == WIFI_MAXBSS) return; nbss++; }
    bss[k] = b;
}

/* ================= рукостискання WPA2 ================= */
static int install_group(const uint8_t *d, uint32_t n, int need_rsn) {
    int got = 0, rsn_ok = !need_rsn;
    for (uint32_t i = 0; i + 2 <= n;) {
        uint32_t l = d[i + 1];
        if (d[i] == 0xDD && l == 0) break;             /* заповнювач */
        if (i + 2 + l > n) return 0;
        if (d[i] == 0x30 && l + 2 == ap.rsn_len && !memcmp(d + i, ap.rsn, l + 2)) rsn_ok = 1;
        if (d[i] == 0xDD && l == 22 && !memcmp(d + i + 2, "\x00\x0F\xAC\x01", 4)) {
            int id = d[i + 6] & 3;
            const uint8_t *key = d + i + 8;
            if (!have_gtk[id] || memcmp(gtk_raw[id], key, 16)) {     /* той самий ключ не встановлюємо вдруге (KRACK) */
                memcpy(gtk_raw[id], key, 16); aes_key(&gtk[id], key);
                gpn_rx[id] = 0; have_gtk[id] = 1;
            }
            got = 1;
        }
        i += 2 + l;
    }
    return got && rsn_ok;                              /* інший RSN IE = підміна beacon-ів */
}
static void rx_eapol(const uint8_t *e, uint32_t len) {
    static uint8_t plain[512], reply[EAPOL_KEY_LEN + 32];
    if (st < WS_KEYS || ap.sec != SEC_WPA2 || len < EAPOL_KEY_LEN || e[1] != 3 || e[4] != 2) return;
    uint32_t info = get16(e + 5), dlen = get16(e + 97), n = get16(e + 2) + 4;
    if (n > len || n < EAPOL_KEY_LEN || EAPOL_KEY_LEN + dlen > n || (info & 7) != KI_VER || !(info & KI_ACK)) return;
    len = n;
    uint64_t rc = ((uint64_t)get32(e + 9) << 32) | get32(e + 13);

    if ((info & KI_PAIR) && !(info & KI_MIC)) {        /* 1 з 4: ANonce */
        wpa_ptk(pmk, ap.bssid, radio.mac, e + 17, snonce, ptk_new);
        have_ptk_new = 1;
        n = eapol_key(reply, KI_PAIR | KI_MIC, rc, snonce, ptk_new, wifi_rsn_ie, 22);
        tx_data(ap.bssid, 0x888E, reply, n);
        return;
    }
    const uint8_t *k = (info & KI_PAIR) ? ptk_new : ptk;           /* KCK | KEK | TK */
    if (!(info & KI_MIC) || !((info & KI_PAIR) ? have_ptk_new : have_ptk) || !eapol_mic_ok(e, len, k)) return;
    if (replay_set && rc <= replay) return;
    if (!(info & KI_ENC) || dlen > sizeof plain || aes_unwrap(k + 16, e + 99, dlen, plain)) return;
    int pair = (info & KI_PAIR) != 0;
    if (!install_group(plain, dlen - 8, pair)) return;
    replay = rc; replay_set = 1;
    n = eapol_key(reply, (pair ? KI_PAIR : 0) | KI_MIC | KI_SECURE, rc, 0, k, 0, 0);
    tx_data(ap.bssid, 0x888E, reply, n);               /* 4 з 4 іде ще старими ключами */
    if (pair && (!have_ptk || memcmp(ptk, ptk_new, 48))) {
        memcpy(ptk, ptk_new, 48); aes_key(&tk, ptk + 32);
        pn_tx = pn_rx = 0; have_ptk = 1;
    }
    if (st == WS_KEYS) { st = WS_UP; err = WE_NONE; }
}

/* ================= прийом ================= */
static void rx_data(const uint8_t *f, uint32_t len) {
    uint32_t hdr = (f[0] & 0x80) ? 26 : 24;
    if ((f[0] & 0x70) || (f[1] & 3) != 2 || len < hdr + 8 || len > sizeof in) return;   /* без вмісту, WDS, від клієнтів */
    int group = f[4] & 1;
    if (memcmp(f + 10, ap.bssid, 6) || (!group && memcmp(f + 4, radio.mac, 6)) || !memcmp(f + 16, radio.mac, 6)) return;
    if ((f[1] & 4) || (f[22] & 0x0F)) return;          /* фрагменти не збираємо */
    if (hdr == 26 && (f[24] & 0x80)) return;           /* A-MSDU теж */
    memcpy(in, f, len);
    int n = (int)(len - hdr), secure = 0;
    if (f[1] & 0x40) {
        uint64_t pn;
        int id = f[hdr + 3] >> 6;
        if (group ? !have_gtk[id] : !have_ptk) return;
        n = ccmp_open(group ? &gtk[id] : &tk, in, hdr, len, &pn);
        uint64_t *last = group ? &gpn_rx[id] : &pn_rx;
        if (n < 8 || pn <= *last) return;              /* підроблений або повторений кадр */
        *last = pn; secure = 1;
    }
    const uint8_t *b = in + hdr;
    if (memcmp(b, llc, 6)) return;
    uint32_t type = get16(b + 6);
    if (type == 0x888E) { if (!group) rx_eapol(b + 8, (uint32_t)n - 8); return; }
    if (st != WS_UP || (ap.sec == SEC_WPA2 && !secure)) return;    /* відкритий кадр у захищеній мережі - відкидаємо */
    static uint8_t eth[WIFI_MAXFRAME];
    memcpy(eth, f + 4, 6); memcpy(eth + 6, f + 16, 6); put16(eth + 12, type);
    memcpy(eth + 14, b + 8, (uint32_t)n - 8);
    net_rx(IF_WLAN, eth, (uint32_t)n + 6);
}

static void rx_frame(const uint8_t *f, uint32_t len, int signal) {
    if (len < 24 || (f[0] & 3)) return;
    int type = (f[0] >> 2) & 3, sub = f[0] >> 4;
    if (type == 2) { if (st >= WS_KEYS) rx_data(f, len); return; }
    if (type != 0) return;
    if (sub == 8 || sub == 5) { rx_beacon(f, len, signal); return; }
    if (st < WS_AUTH || memcmp(f + 10, ap.bssid, 6) || memcmp(f + 4, radio.mac, 6)) return;
    if (sub == 11 && st == WS_AUTH && len >= 30 && f[26] == 2) {
        if (f[28] | f[29]) { fail(WE_REJECTED); return; }
        st = WS_ASSOC; tries = 0; arm(0);
    } else if (sub == 1 && st == WS_ASSOC && len >= 30) {
        if (f[26] | f[27]) { fail(WE_REJECTED); return; }
        if (ap.sec == SEC_WPA2) { rnd_bytes(snonce, 32); st = WS_KEYS; arm(500); }
        else { st = WS_UP; err = WE_NONE; }
    } else if (sub == 12 || sub == 10)                 /* deauth / disassoc */
        fail(st == WS_KEYS ? WE_BADPASS : st == WS_UP ? WE_LOST : WE_REJECTED);
}

/* ================= автомат станів ================= */
int wifi_poll(void) {
    if (st == WS_OFF) return 0;
    int n = radio.poll(rx_frame);
    switch (st) {
    case WS_SCAN:
        if (!due(timer)) break;
        if (++scan_ch > 13) { st = WS_IDLE; break; }
        radio.set_channel(scan_ch); tx_probe(); arm(12);           /* 120 мс на канал: точка шле beacon кожні ~100 мс */
        break;
    case WS_PMK:
        if (pbkdf2_step(&kdf, 64)) {
            memcpy(pmk, kdf.out, 32);
            ks_cpy(pmk_ssid, ap.ssid, sizeof pmk_ssid); ks_cpy(pmk_pass, pass, sizeof pmk_pass);
            memset(&kdf, 0, sizeof kdf);
            st = WS_AUTH; tries = 0; arm(0);
        }
        n++;                                           /* рахувати далі без паузи */
        break;
    case WS_AUTH: case WS_ASSOC:
        if (!due(timer)) break;
        if (tries++ >= 4) { fail(WE_TIMEOUT); break; }
        radio.set_channel(ap.chan);
        if (st == WS_AUTH) tx_auth(); else tx_assoc();
        arm(50);
        break;
    case WS_KEYS:
        if (due(timer)) fail(have_ptk_new ? WE_BADPASS : WE_TIMEOUT);   /* точка мовчить на наш MIC - невірний пароль */
        break;
    case WS_UP:
        if (sched_now() - last_beacon > 500) fail(WE_LOST);
        break;
    }
    return n;
}

static void leave(void) {
    if (st < WS_AUTH) return;
    uint8_t *p = mgmt(12, ap.bssid, ap.bssid);
    p[0] = 3; p[1] = 0;                                /* причина: клієнт іде */
    send_to(p + 2);
}

void wifi_attach(const struct wifi_radio *r) {
    uint32_t f = irq_save();
    radio = *r; st = WS_IDLE; err = WE_NONE; nbss = 0; ap.ssid[0] = 0;
    wipe_keys();
    irq_restore(f);
    net_register(IF_WLAN, "wlan0", r->name, r->mac, if_send, if_link);
}
void wifi_detach(void) {
    wifi_disconnect();
    uint32_t f = irq_save();
    st = WS_OFF; nbss = 0;
    irq_restore(f);
    net_unregister(IF_WLAN);
}
int wifi_scan(void) {
    uint32_t f = irq_save();
    int ok = st == WS_IDLE;                            /* під час роботи канал не перемикаємо */
    if (ok) { nbss = 0; scan_ch = 0; st = WS_SCAN; arm(0); }
    irq_restore(f);
    return ok ? 0 : -1;
}
int wifi_connect(const char *ssid, const char *pw) {
    uint32_t n = (uint32_t)strlen(pw), f = irq_save();
    int k = 0, e = WE_NONE;
    while (k < nbss && !ks_eq(bss[k].ssid, ssid)) k++;
    if (st == WS_OFF || k == nbss) e = WE_NOTFOUND;
    else if (bss[k].sec == SEC_UNSUPPORTED) e = WE_UNSUPPORTED;
    else if (bss[k].sec == SEC_WPA2 && (n < 8 || n > 63)) e = WE_PASSWORD;
    if (!e) {
        leave();
        wipe_keys();
        ap = bss[k];
        for (int i = k + 1; i < nbss; i++)             /* кілька точок з одним іменем: найсильніша */
            if (ks_eq(bss[i].ssid, ssid) && bss[i].sec == ap.sec && bss[i].signal > ap.signal) ap = bss[i];
        err = WE_NONE; tries = 0; last_beacon = sched_now(); arm(0);
        st = WS_AUTH;
        if (ap.sec == SEC_WPA2) {
            ks_cpy(pass, pw, sizeof pass);
            if (!ks_eq(pmk_ssid, ap.ssid) || !ks_eq(pmk_pass, pass)) {
                pbkdf2_start(&kdf, pass, (const uint8_t *)ap.ssid, (uint32_t)strlen(ap.ssid));
                st = WS_PMK;
            }
        }
    }
    irq_restore(f);
    return e;
}
void wifi_disconnect(void) {
    uint32_t f = irq_save();
    leave();
    if (st > WS_IDLE) st = WS_IDLE;
    err = WE_NONE;
    wipe_keys();
    irq_restore(f);
}

int wifi_state(void) { return st; }
int wifi_error(void) { return err; }
const char *wifi_ssid(void) { return ap.ssid; }
const struct wifi_radio *wifi_radio(void) { return st == WS_OFF ? 0 : &radio; }
int wifi_bss_count(void) { return nbss; }
const struct wifi_bss *wifi_bss_get(int i) { return i >= 0 && i < nbss ? &bss[i] : 0; }
const char *wifi_state_name(int s) {
    static const char *const n[] = { "off", "disconnected", "scanning", "computing key", "authenticating", "associating", "key handshake", "connected" };
    return n[s];
}
const char *wifi_error_name(int e) {
    switch (e) {
    case WE_PASSWORD: return "password must be 8-63 characters";
    case WE_TIMEOUT: return "access point does not respond";
    case WE_REJECTED: return "access point refused the connection";
    case WE_LOST: return "connection lost";
    case WE_NOTFOUND: return "no such network (scan first)";
    case WE_UNSUPPORTED: return "only open and WPA2-PSK (CCMP) networks are supported";
    case WE_BADPASS: return "wrong password";
    default: return "";
    }
}
