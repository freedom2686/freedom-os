/* TLS 1.2 клієнт: ECDHE (X25519) + AES-128-GCM, сертифікат перевіряється повним ланцюжком до вбудованого
 * кореня (roots.c), з перевіркою імені хоста й терміну дії (rtc.c). Усе з мережі - вороже: довжини й стани
 * перевіряються явно, парсер сертифікатів (x509.c) уже захищений окремо своїми тестами. */
#include "tls.h"
#include "net.h"
#include "crypto.h"
#include "x25519.h"
#include "x509.h"
#include "asn1.h"
#include "rsa.h"
#include "p256.h"
#include "roots.h"
#include "rtc.h"
#include "klib.h"
#include "mem.h"
#include "sched.h"

#define REC_HANDSHAKE 22
#define REC_ALERT 21
#define REC_CCS 20
#define REC_APP 23
#define MAX_REC 16640                          /* 2^14 відкритий текст + заголовки GCM (TLS 1.2 ліміт) */
#define MAX_CHAIN 6
#define HS_SIG_RSA256 0x0401
#define HS_SIG_RSA384 0x0501
#define HS_SIG_ECDSA256 0x0403
#define HS_SIG_ECDSA384 0x0503

struct tls_conn {
    int used, tcp, up, err;
    int renc, wenc;                            /* читання/запис уже зашифровані (після ChangeCipherSpec) */
    uint64_t rseq, wseq;
    struct aes128 rkey, wkey;
    uint8_t riv[4], wiv[4];
    uint8_t rec[MAX_REC];                       /* розшифрований вміст поточного запису, що читається */
    uint32_t rlen, rpos; uint8_t rtype;
    uint8_t appbuf[MAX_REC]; uint32_t applen, apppos;
    struct sha256 transcript;
    uint8_t msg[9000];                          /* буфер для handshake-повідомлень (Certificate - найбільше) */
    struct x509_cert chain[MAX_CHAIN];          /* ~1.3 КБ кожен - занадто багато для стека задачі (8 КБ) */
};
#define TLS_N 4                                 /* браузер тримає до двох відкритими про запас (http.c) */
static struct tls_conn conns[TLS_N];

/* ================= запис (рівень TLS record) ================= */
static int raw_send_all(struct tls_conn *c, const uint8_t *buf, uint32_t n) {
    return tcp_send(c->tcp, buf, n);
}
static int write_record(struct tls_conn *c, uint8_t type, const uint8_t *data, uint32_t len) {
    static uint8_t out[5 + 8 + MAX_REC + 16];
    if (!c->wenc) {
        if (len > MAX_REC) return TLS_EPROTO;
        out[0] = type; put16(out + 1, 0x0303); put16(out + 3, len);
        memcpy(out + 5, data, len);
        return raw_send_all(c, out, 5 + len);
    }
    if (len > MAX_REC - 24) return TLS_EPROTO;
    uint8_t nonce[12], aad[13];
    memcpy(nonce, c->wiv, 4); put32(nonce + 4, (uint32_t)(c->wseq >> 32)); put32(nonce + 8, (uint32_t)c->wseq);
    put32(aad, (uint32_t)(c->wseq >> 32)); put32(aad + 4, (uint32_t)c->wseq);
    aad[8] = type; put16(aad + 9, 0x0303); put16(aad + 11, (uint32_t)len);
    memcpy(out + 5 + 8, data, len);
    uint8_t tag[16];
    gcm_seal(&c->wkey, nonce, aad, 13, out + 5 + 8, len, tag);
    out[0] = type; put16(out + 1, 0x0303); put16(out + 3, 8 + len + 16);
    memcpy(out + 5, nonce + 4, 8);                          /* nonce_explicit = лічильник (8 байт) */
    memcpy(out + 5 + 8 + len, tag, 16);
    c->wseq++;
    return raw_send_all(c, out, 5 + 8 + len + 16);
}
static void hs_feed(struct tls_conn *c, const uint8_t *d, uint32_t n) { sha256_add(&c->transcript, d, n); }
static int write_handshake(struct tls_conn *c, const uint8_t *body, uint32_t n) {   /* body: msg_type(1)+len(3)+... */
    hs_feed(c, body, n);
    return write_record(c, REC_HANDSHAKE, body, n);
}

/* читати рівно n байт із TCP у buf, з таймаутом (тіки) */
static int tcp_fill(struct tls_conn *c, uint8_t *buf, uint32_t n, uint32_t timeout, volatile int *abort) {
    uint32_t got = 0;
    while (got < n) {
        int k = tcp_recv(c->tcp, buf + got, n - got, timeout, abort);
        if (k <= 0) return k == 0 ? TLS_ECLOSED : k;
        got += (uint32_t)k;
    }
    return TLS_OK;
}
/* прочитати один TLS-запис (розшифрувати, якщо renc); результат - у c->rec/rlen/rtype */
static int read_record(struct tls_conn *c, uint32_t timeout, volatile int *abort) {
    uint8_t hdr[5];
    int r = tcp_fill(c, hdr, 5, timeout, abort);
    if (r) return r;
    uint32_t len = get16(hdr + 3);
    if (hdr[1] != 3 || len == 0 || len > sizeof c->rec + 24) return TLS_EPROTO;
    static uint8_t buf[MAX_REC + 24];
    r = tcp_fill(c, buf, len, timeout, abort);
    if (r) return r;
    c->rtype = hdr[0];
    if (!c->renc) {
        if (len > sizeof c->rec) return TLS_EPROTO;
        memcpy(c->rec, buf, len); c->rlen = len; c->rpos = 0;
        return TLS_OK;
    }
    if (len < 8 + 16) return TLS_EPROTO;
    uint32_t clen = len - 8 - 16;
    uint8_t nonce[12], aad[13];
    memcpy(nonce, c->riv, 4); memcpy(nonce + 4, buf, 8);
    put32(aad, (uint32_t)(c->rseq >> 32)); put32(aad + 4, (uint32_t)c->rseq);
    aad[8] = hdr[0]; put16(aad + 9, 0x0303); put16(aad + 11, (uint32_t)clen);
    if (clen > sizeof c->rec) return TLS_EPROTO;
    memcpy(c->rec, buf + 8, clen);
    if (gcm_open(&c->rkey, nonce, aad, 13, c->rec, clen, buf + 8 + clen)) return TLS_EALERT;   /* підробка/спотворення */
    c->rseq++;
    c->rlen = clen; c->rpos = 0;
    return TLS_OK;
}
/* прочитати рівно n байт handshake-рівня (може охоплювати кілька записів); оновлює transcript */
static int hs_read(struct tls_conn *c, uint8_t *out, uint32_t n, uint32_t timeout, volatile int *abort) {
    uint32_t got = 0;
    while (got < n) {
        if (c->rpos >= c->rlen) {
            int r = read_record(c, timeout, abort);
            if (r) return r;
            if (c->rtype == REC_ALERT) return TLS_EALERT;
            if (c->rtype != REC_HANDSHAKE) return TLS_EPROTO;
        }
        uint32_t k = c->rlen - c->rpos;
        if (k > n - got) k = n - got;
        memcpy(out + got, c->rec + c->rpos, k);
        c->rpos += k; got += k;
    }
    hs_feed(c, out, n);
    return TLS_OK;
}
static int hs_read_msg(struct tls_conn *c, uint8_t want_type, uint8_t *body, uint32_t *blen, uint32_t maxlen,
                        uint32_t timeout, volatile int *abort) {
    uint8_t hdr[4];
    int r = hs_read(c, hdr, 4, timeout, abort);
    if (r) return r;
    uint32_t n = ((uint32_t)hdr[1] << 16) | ((uint32_t)hdr[2] << 8) | hdr[3];
    if (hdr[0] != want_type || n > maxlen) return TLS_EPROTO;
    r = hs_read(c, body, n, timeout, abort);
    if (r) return r;
    *blen = n;
    return TLS_OK;
}
/* очікувати ChangeCipherSpec (не handshake-повідомлення - окремий тип запису) */
static int expect_ccs(struct tls_conn *c, uint32_t timeout, volatile int *abort) {
    if (c->rpos < c->rlen) return TLS_EPROTO;               /* не повинно лишатись недочитаних handshake-байтів */
    int r = read_record(c, timeout, abort);
    if (r) return r;
    if (c->rtype == REC_ALERT) return TLS_EALERT;
    if (c->rtype != REC_CCS || c->rlen != 1 || c->rec[0] != 1) return TLS_EPROTO;
    c->rpos = c->rlen;
    return TLS_OK;
}

/* ================= розбір ServerHello / Certificate / ServerKeyExchange ================= */
static int read_u16_prefixed(const uint8_t *p, uint32_t n, uint32_t off, const uint8_t **data, uint32_t *len) {
    if (off + 2 > n) return 0;
    uint32_t l = get16(p + off);
    if (off + 2 + l > n) return 0;
    *data = p + off + 2; *len = l;
    return 1;
}

static int do_handshake(struct tls_conn *c, const char *hostname, uint32_t timeout, volatile int *abort) {
    uint8_t crandom[32], srandom[32];
    uint8_t priv[32], mypub[32];
    uint8_t *const msg = c->msg;
    uint32_t mlen, hlen = (uint32_t)strlen(hostname);
    if (hlen > 200) return TLS_EPROTO;

    /* ---- ClientHello ---- */
    rnd_bytes(crandom, 32);
    rnd_bytes(priv, 32); x25519_clamp(priv); x25519(mypub, priv, x25519_base);
    uint8_t *p = msg + 4;
    put16(p, 0x0303); p += 2;                               /* client_version */
    memcpy(p, crandom, 32); p += 32;
    *p++ = 0;                                               /* session_id - порожній */
    put16(p, 4); p += 2; put16(p, 0xC02F); p += 2; put16(p, 0xC02B); p += 2;   /* 2 набори шифрів */
    *p++ = 1; *p++ = 0;                                      /* compression: null */
    uint8_t *extlen_pos = p; p += 2;
    put16(p, 0x0000); p += 2; put16(p, 5 + hlen); p += 2;    /* server_name */
    put16(p, hlen + 3); p += 2; *p++ = 0; put16(p, hlen); p += 2; memcpy(p, hostname, hlen); p += hlen;
    put16(p, 0x000A); p += 2; put16(p, 4); p += 2; put16(p, 2); p += 2; put16(p, 0x001D); p += 2;  /* supported_groups: x25519 */
    put16(p, 0x000B); p += 2; put16(p, 2); p += 2; *p++ = 1; *p++ = 0;         /* ec_point_formats: uncompressed */
    put16(p, 0x000D); p += 2; put16(p, 10); p += 2; put16(p, 8); p += 2;       /* signature_algorithms */
    put16(p, HS_SIG_ECDSA256); p += 2; put16(p, HS_SIG_RSA256); p += 2;
    put16(p, HS_SIG_ECDSA384); p += 2; put16(p, HS_SIG_RSA384); p += 2;
    put16(p, 0xFF01); p += 2; put16(p, 1); p += 2; *p++ = 0;                   /* renegotiation_info: порожнє */
    put16(extlen_pos, (uint32_t)(p - extlen_pos - 2));
    mlen = (uint32_t)(p - msg - 4);
    msg[0] = 1; msg[1] = (uint8_t)(mlen >> 16); msg[2] = (uint8_t)(mlen >> 8); msg[3] = (uint8_t)mlen;
    sha256_init(&c->transcript);
    int r = write_handshake(c, msg, mlen + 4);
    if (r) return r;

    /* ---- ServerHello ---- */
    r = hs_read_msg(c, 2, msg, &mlen, sizeof c->msg, timeout, abort);
    if (r) return r;
    if (mlen < 34 || get16(msg) != 0x0303) return TLS_EPROTO;
    memcpy(srandom, msg + 2, 32);
    uint32_t sidlen = msg[34];
    if (35 + sidlen + 3 > mlen) return TLS_EPROTO;
    uint32_t cipher = get16(msg + 35 + sidlen);
    if (cipher != 0xC02F && cipher != 0xC02B) return TLS_ECIPHER;
    int want_rsa = cipher == 0xC02F;

    /* ---- Certificate ---- */
    r = hs_read_msg(c, 11, msg, &mlen, sizeof c->msg, timeout, abort);
    if (r) return r;
    if (mlen < 3) return TLS_EPROTO;
    uint32_t clen = ((uint32_t)msg[0] << 16) | ((uint32_t)msg[1] << 8) | msg[2];
    if (3 + clen != mlen) return TLS_EPROTO;
    struct x509_cert *const chain = c->chain;
    int nchain = 0;
    uint32_t off = 3;
    while (off < mlen && nchain < MAX_CHAIN) {
        if (off + 3 > mlen) return TLS_EPROTO;
        uint32_t cl = ((uint32_t)msg[off] << 16) | ((uint32_t)msg[off + 1] << 8) | msg[off + 2];
        off += 3;
        if (off + cl > mlen) return TLS_EPROTO;
        if (!x509_parse(msg + off, cl, &chain[nchain])) return TLS_ECERT;
        nchain++;
        off += cl;
    }
    if (!nchain || off != mlen) return TLS_EPROTO;
    if (!x509_hostname_match(&chain[0], hostname)) return TLS_EHOSTNAME;
    uint32_t now = rtc_now_unix();
    if (now) {                                               /* без годинника дати не перевіряємо (краще, ніж випадково відмовити) */
        for (int i = 0; i < nchain; i++) {
            if (!x509_time_check(chain[i].nb_tag, chain[i].nb, chain[i].nb_len, now, 0)) return TLS_EEXPIRED;
            if (!x509_time_check(chain[i].na_tag, chain[i].na, chain[i].na_len, now, 1)) return TLS_EEXPIRED;
        }
    }
    /* CA часто крос-підписують новий корінь старим для сумісності зі старими клієнтами (так само, як
     * ISRG Root YR/X1 чи GTS Root R1/GlobalSign): сервер може надіслати цей корінь як ОСТАННІЙ елемент
     * ланцюжка. Якщо ми вже знаємо його (за іменем, починаючи з індексу 1 - листок ніколи не є коренем),
     * довіряємо йому напряму й не перевіряємо той застарілий крос-підпис - так само, як і справжні браузери. */
    struct x509_pubkey rootpub;
    int anchor = nchain;
    for (int i = 1; i < nchain; i++)
        if (roots_find(chain[i].subject, chain[i].subject_len, &rootpub)) { anchor = i; break; }
    if (anchor == nchain && !roots_find(chain[nchain - 1].issuer, chain[nchain - 1].issuer_len, &rootpub)) return TLS_EUNTRUSTED;
    int verify_upto = anchor < nchain ? anchor : nchain - 1;
    for (int i = 0; i < verify_upto; i++) {
        if (!chain[i + 1].is_ca) return TLS_ECERT;
        /* останню ланку перевіряємо НАШИМ збереженим ключем кореня, а не тим, що прислав сервер */
        const struct x509_pubkey *signer = (i + 1 == anchor) ? &rootpub : &chain[i + 1].pub;
        if (!x509_verify_signature(&chain[i], signer)) return TLS_ECERT;
    }
    if (anchor == nchain && !x509_verify_signature(&chain[nchain - 1], &rootpub)) return TLS_EUNTRUSTED;
    if ((want_rsa && chain[0].pub.type != X509_KEY_RSA) ||
        (!want_rsa && chain[0].pub.type != X509_KEY_P256 && chain[0].pub.type != X509_KEY_P384)) return TLS_ECIPHER;

    /* ---- ServerKeyExchange ---- */
    r = hs_read_msg(c, 12, msg, &mlen, sizeof c->msg, timeout, abort);
    if (r) return r;
    if (mlen < 4 || msg[0] != 3 || get16(msg + 1) != 0x001D) return TLS_EPROTO;   /* named_curve x25519 */
    uint32_t publen = msg[3];
    if (publen != 32 || 4 + 32 + 2 + 2 > mlen) return TLS_EPROTO;
    const uint8_t *srvpub = msg + 4;
    uint32_t signed_len = 4 + 32;
    uint32_t sigalg = get16(msg + signed_len);
    uint32_t siglen;
    const uint8_t *sig;
    if (!read_u16_prefixed(msg, mlen, signed_len + 2, &sig, &siglen)) return TLS_EPROTO;
    if (signed_len + 2 + 2 + siglen != mlen) return TLS_EPROTO;
    uint8_t signed_buf[32 + 32 + 4 + 32], *sp = signed_buf;   /* crandom + srandom + ECParameters(3) + point_len(1) + point(32) */
    memcpy(sp, crandom, 32); sp += 32; memcpy(sp, srandom, 32); sp += 32; memcpy(sp, msg, signed_len); sp += signed_len;
    uint32_t sblen = (uint32_t)(sp - signed_buf);
    uint8_t h256[32], h384[48];
    struct sha256 sh2; struct sha384 sh3;
    sha256_init(&sh2); sha256_add(&sh2, signed_buf, sblen); sha256_end(&sh2, h256);
    sha384_init(&sh3); sha384_add(&sh3, signed_buf, sblen); sha384_end(&sh3, h384);
    int sigok = 0;
    if (sigalg == HS_SIG_RSA256 && want_rsa)
        sigok = rsa_pkcs1_verify_sha256(chain[0].pub.rsa_n, chain[0].pub.rsa_nlen, chain[0].pub.rsa_e, sig, siglen, h256);
    else if (sigalg == HS_SIG_RSA384 && want_rsa)
        sigok = rsa_pkcs1_verify_sha384(chain[0].pub.rsa_n, chain[0].pub.rsa_nlen, chain[0].pub.rsa_e, sig, siglen, h384);
    else if (sigalg == HS_SIG_ECDSA256 && !want_rsa && chain[0].pub.type == X509_KEY_P256) {
        struct asn1 seq, rr, ss; const uint8_t *q = sig, *qend = sig + siglen; uint8_t rb[32], sb[32];
        if (asn1_next(&q, qend, &seq) && seq.tag == ASN1_SEQ) {
            const uint8_t *iq = seq.data, *iqend = seq.data + seq.len;
            if (asn1_next(&iq, iqend, &rr) && rr.tag == ASN1_INT && asn1_next(&iq, iqend, &ss) && ss.tag == ASN1_INT) {
                uint32_t rn = rr.len, sn = ss.len; const uint8_t *rd = rr.data, *sd = ss.data;
                while (rn > 1 && *rd == 0) { rd++; rn--; } while (sn > 1 && *sd == 0) { sd++; sn--; }
                if (rn <= 32 && sn <= 32) {
                    memset(rb, 0, 32 - rn); memcpy(rb + 32 - rn, rd, rn);
                    memset(sb, 0, 32 - sn); memcpy(sb + 32 - sn, sd, sn);
                    sigok = p256_verify(chain[0].pub.ec_x, chain[0].pub.ec_y, h256, rb, sb);
                }
            }
        }
    } else if (sigalg == HS_SIG_ECDSA384 && !want_rsa && chain[0].pub.type == X509_KEY_P384) {
        struct asn1 seq, rr, ss; const uint8_t *q = sig, *qend = sig + siglen; uint8_t rb[48], sb[48];
        if (asn1_next(&q, qend, &seq) && seq.tag == ASN1_SEQ) {
            const uint8_t *iq = seq.data, *iqend = seq.data + seq.len;
            if (asn1_next(&iq, iqend, &rr) && rr.tag == ASN1_INT && asn1_next(&iq, iqend, &ss) && ss.tag == ASN1_INT) {
                uint32_t rn = rr.len, sn = ss.len; const uint8_t *rd = rr.data, *sd = ss.data;
                while (rn > 1 && *rd == 0) { rd++; rn--; } while (sn > 1 && *sd == 0) { sd++; sn--; }
                if (rn <= 48 && sn <= 48) {
                    memset(rb, 0, 48 - rn); memcpy(rb + 48 - rn, rd, rn);
                    memset(sb, 0, 48 - sn); memcpy(sb + 48 - sn, sd, sn);
                    sigok = p384_verify(chain[0].pub.ec_x, chain[0].pub.ec_y, h384, rb, sb);
                }
            }
        }
    }
    if (!sigok) return TLS_ECERT;

    /* ---- ServerHelloDone ---- */
    r = hs_read_msg(c, 14, msg, &mlen, sizeof c->msg, timeout, abort);
    if (r) return r;
    if (mlen != 0) return TLS_EPROTO;

    /* ---- спільний секрет і ключі ---- */
    uint8_t premaster[32];
    x25519(premaster, priv, srvpub);
    uint8_t seed[64]; memcpy(seed, crandom, 32); memcpy(seed + 32, srandom, 32);
    uint8_t master[48];
    tls_prf(premaster, 32, "master secret", seed, 64, master, 48);
    uint8_t seed2[64]; memcpy(seed2, srandom, 32); memcpy(seed2 + 32, crandom, 32);
    uint8_t keyblock[40];
    tls_prf(master, 48, "key expansion", seed2, 64, keyblock, 40);
    aes_key(&c->wkey, keyblock); aes_key(&c->rkey, keyblock + 16);
    memcpy(c->wiv, keyblock + 32, 4); memcpy(c->riv, keyblock + 36, 4);

    /* ---- ClientKeyExchange ---- */
    msg[4] = 32; memcpy(msg + 5, mypub, 32);
    mlen = 33;
    msg[0] = 16; msg[1] = 0; msg[2] = 0; msg[3] = (uint8_t)mlen;
    r = write_handshake(c, msg, mlen + 4);
    if (r) return r;

    /* ---- ChangeCipherSpec + Finished (клієнт) ---- */
    uint8_t one = 1;
    r = write_record(c, REC_CCS, &one, 1);
    if (r) return r;
    c->wenc = 1; c->wseq = 0;
    uint8_t txhash[32];
    struct sha256 tcopy = c->transcript;
    sha256_end(&tcopy, txhash);
    uint8_t verify[16];
    tls_prf(master, 48, "client finished", txhash, 32, verify + 4, 12);   /* тіло пишемо від байта 4 - перші 4 займе заголовок */
    verify[0] = 20; verify[1] = 0; verify[2] = 0; verify[3] = 12;
    r = write_handshake(c, verify, 16);
    if (r) return r;

    /* ---- сервер: ChangeCipherSpec + Finished ---- */
    r = expect_ccs(c, timeout, abort);
    if (r) return r;
    c->renc = 1; c->rseq = 0;
    struct sha256 tcopy2 = c->transcript;
    sha256_end(&tcopy2, txhash);
    uint8_t sfin[16];
    uint32_t flen;
    r = hs_read_msg(c, 20, sfin, &flen, sizeof sfin, timeout, abort);
    if (r) return r;
    uint8_t expect[12];
    tls_prf(master, 48, "server finished", txhash, 32, expect, 12);
    if (flen != 12 || ct_differ(sfin, expect, 12)) return TLS_EALERT;

    c->up = 1;
    return TLS_OK;
}

/* ================= публічний API ================= */
static void conn_reset(struct tls_conn *c) { memset(c, 0, sizeof *c); }

int tls_open(uint32_t ip, uint16_t port, const char *hostname, volatile int *abort) {
    int id = -1;
    for (int i = 0; i < TLS_N; i++) if (!conns[i].used) { id = i; break; }
    if (id < 0) return TLS_ENOMEM;
    struct tls_conn *c = &conns[id];
    conn_reset(c);
    int t = tcp_open(ip, port, abort);
    if (t < 0) return t;
    c->used = 1; c->tcp = t;
    int r = do_handshake(c, hostname, 8000, abort);
    if (r) { tcp_close(t); conn_reset(c); return r; }
    return id;
}
int tls_send(int id, const void *data, uint32_t len) {
    struct tls_conn *c = &conns[id];
    if (!c->used || !c->up) return TLS_ECLOSED;
    const uint8_t *p = data;
    while (len) {
        uint32_t k = len < MAX_REC - 256 ? len : MAX_REC - 256;
        int r = write_record(c, REC_APP, p, k);
        if (r) return r;
        p += k; len -= k;
    }
    return TLS_OK;
}
int tls_recv(int id, void *buf, uint32_t max, uint32_t timeout, volatile int *abort) {
    struct tls_conn *c = &conns[id];
    if (!c->used) return TLS_ECLOSED;
    for (;;) {
        if (c->apppos < c->applen) {
            uint32_t k = c->applen - c->apppos;
            if (k > max) k = max;
            memcpy(buf, c->appbuf + c->apppos, k);
            c->apppos += k;
            return (int)k;
        }
        if (!c->up) return TLS_ECLOSED;
        int r = read_record(c, timeout, abort);
        if (r == TLS_ECLOSED) return 0;
        if (r) return r;
        if (c->rtype == REC_ALERT) { if (c->rlen >= 2 && c->rec[1] == 0) return 0; return TLS_EALERT; }   /* рівень 0 = попередження (зазвичай close_notify) */
        if (c->rtype == REC_APP) {
            memcpy(c->appbuf, c->rec, c->rlen);
            c->applen = c->rlen; c->apppos = 0;
        }
        /* інші типи (напр. повторне рукостискання) - ігноруємо мовчки, як дозволяє RFC для клієнта без підтримки renego */
    }
}
void tls_close(int id) {
    struct tls_conn *c = &conns[id];
    if (!c->used) return;
    if (c->up) {
        uint8_t alert[2] = { 1, 0 };                    /* warning, close_notify - найкраще зусилля, без очікування відповіді */
        write_record(c, REC_ALERT, alert, 2);
    }
    tcp_close(c->tcp);
    conn_reset(c);
}
const char *tls_strerror(int e) {
    switch (e) {
    case TLS_OK: return "ok";
    case TLS_EALERT: return "the server rejected the connection";
    case TLS_EPROTO: return "the server sent an invalid TLS response";
    case TLS_EUNTRUSTED: return "certificate not trusted (unknown issuer)";
    case TLS_EHOSTNAME: return "certificate does not match this host name";
    case TLS_EEXPIRED: return "certificate is expired or not yet valid";
    case TLS_ECIPHER: return "server does not support any compatible TLS option";
    case TLS_ECERT: return "certificate chain is invalid";
    case TLS_ENOMEM: return "too many secure connections";
    case TLS_ECLOSED: return "connection closed";
    default: return net_strerror(e);
    }
}
