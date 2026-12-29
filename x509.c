/* Розбір одного сертифіката X.509 і перевірка підпису видавця. Весь вхід - з мережі (сертифікат сервера
 * чи вбудований корінь), тож кожне поле перевіряємо через asn1_next, ніколи не припускаючи порядок чи
 * розмір наперед без перевірки. */
#include "x509.h"
#include "asn1.h"
#include "crypto.h"
#include "rsa.h"
#include "p256.h"
#include "klib.h"

static const uint8_t OID_SHA256_RSA[] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0B };
static const uint8_t OID_ECDSA_SHA256[] = { 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x02 };
static const uint8_t OID_SHA384_RSA[] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x0C };
static const uint8_t OID_ECDSA_SHA384[] = { 0x2A,0x86,0x48,0xCE,0x3D,0x04,0x03,0x03 };
static const uint8_t OID_RSA_ENC[] = { 0x2A,0x86,0x48,0x86,0xF7,0x0D,0x01,0x01,0x01 };
static const uint8_t OID_EC_PUBKEY[] = { 0x2A,0x86,0x48,0xCE,0x3D,0x02,0x01 };
static const uint8_t OID_P256[] = { 0x2A,0x86,0x48,0xCE,0x3D,0x03,0x01,0x07 };
static const uint8_t OID_P384[] = { 0x2B,0x81,0x04,0x00,0x22 };
static const uint8_t OID_SAN[] = { 0x55,0x1D,0x11 };
static const uint8_t OID_BASIC_CONSTRAINTS[] = { 0x55,0x1D,0x13 };
static const uint8_t OID_CN[] = { 0x55,0x04,0x03 };
#define OIDN(o) (o), (uint32_t)sizeof(o)

/* AlgorithmIdentifier SEQUENCE { OID, параметри ANY OPTIONAL } -> алгоритм підпису (-1, якщо не підтримуємо) */
static int parse_sig_alg(const uint8_t *p, const uint8_t *end) {
    struct asn1 oid;
    if (!asn1_next(&p, end, &oid) || oid.tag != ASN1_OID) return -1;
    if (oid_eq(&oid, OIDN(OID_SHA256_RSA))) return X509_RSA_SHA256;
    if (oid_eq(&oid, OIDN(OID_ECDSA_SHA256))) return X509_ECDSA_SHA256;
    if (oid_eq(&oid, OIDN(OID_SHA384_RSA))) return X509_RSA_SHA384;
    if (oid_eq(&oid, OIDN(OID_ECDSA_SHA384))) return X509_ECDSA_SHA384;
    return -1;
}

static int parse_pubkey(const uint8_t **pp, const uint8_t *end, struct x509_pubkey *pk) {
    struct asn1 seq, alg, oid, bits;
    const uint8_t *q;
    if (!asn1_next(pp, end, &seq) || seq.tag != ASN1_SEQ) return 0;
    q = seq.data;
    const uint8_t *qend = seq.data + seq.len;
    if (!asn1_next(&q, qend, &alg) || alg.tag != ASN1_SEQ) return 0;
    const uint8_t *a = alg.data, *aend = alg.data + alg.len;
    if (!asn1_next(&a, aend, &oid) || oid.tag != ASN1_OID) return 0;
    if (!asn1_next(&q, qend, &bits) || bits.tag != ASN1_BITSTR || !bits.len || bits.data[0] != 0) return 0;
    const uint8_t *kd = bits.data + 1; uint32_t klen = bits.len - 1;

    if (oid_eq(&oid, OIDN(OID_RSA_ENC))) {
        struct asn1 rseq, mod, exp;
        const uint8_t *r = kd, *rend = kd + klen;
        if (!asn1_next(&r, rend, &rseq) || rseq.tag != ASN1_SEQ) return 0;
        const uint8_t *m = rseq.data, *mend = rseq.data + rseq.len;
        if (!asn1_next(&m, mend, &mod) || mod.tag != ASN1_INT || !mod.len) return 0;
        if (!asn1_next(&m, mend, &exp) || exp.tag != ASN1_INT) return 0;
        const uint8_t *nd = mod.data; uint32_t nl = mod.len;
        while (nl > 1 && nd[0] == 0) { nd++; nl--; }                /* прибрати провідний 0x00 (знаковий байт) */
        if (nl > sizeof pk->rsa_n) return 0;
        int e = asn1_small_int(&exp);
        if (e <= 0) return 0;
        pk->type = X509_KEY_RSA; pk->rsa_nlen = nl; pk->rsa_e = (uint32_t)e;
        memcpy(pk->rsa_n, nd, nl);
        return 1;
    }
    if (oid_eq(&oid, OIDN(OID_EC_PUBKEY))) {
        struct asn1 curve;
        if (!asn1_next(&a, aend, &curve)) return 0;
        if (oid_eq(&curve, OIDN(OID_P256))) {
            if (klen != 65 || kd[0] != 0x04) return 0;              /* лише незтиснена точка */
            pk->type = X509_KEY_P256;
            memcpy(pk->ec_x, kd + 1, 32);
            memcpy(pk->ec_y, kd + 33, 32);
            return 1;
        }
        if (oid_eq(&curve, OIDN(OID_P384))) {
            if (klen != 97 || kd[0] != 0x04) return 0;
            pk->type = X509_KEY_P384;
            memcpy(pk->ec_x, kd + 1, 48);
            memcpy(pk->ec_y, kd + 49, 48);
            return 1;
        }
        return 0;                                                   /* інша крива - не підтримуємо */
    }
    return 0;
}

static void parse_extensions(const uint8_t *p, const uint8_t *end, struct x509_cert *c) {
    struct asn1 ext;
    while (asn1_next(&p, end, &ext)) {
        if (ext.tag != ASN1_SEQ) continue;
        const uint8_t *q = ext.data, *qend = ext.data + ext.len;
        struct asn1 oid, val;
        if (!asn1_next(&q, qend, &oid) || oid.tag != ASN1_OID) continue;
        if (q < qend) {                                              /* critical BOOLEAN - необов'язковий, пропустити */
            const uint8_t *save = q; struct asn1 b;
            if (asn1_next(&q, qend, &b) && b.tag != ASN1_BOOL) q = save;
        }
        if (!asn1_next(&q, qend, &val) || val.tag != ASN1_OCTSTR) continue;
        const uint8_t *v = val.data, *vend = val.data + val.len;
        if (oid_eq(&oid, OIDN(OID_SAN))) {
            struct asn1 names;
            if (!asn1_next(&v, vend, &names) || names.tag != ASN1_SEQ) continue;
            const uint8_t *s = names.data, *send = names.data + names.len;
            struct asn1 gn;
            while (c->nsan < X509_MAX_SAN && asn1_next(&s, send, &gn))
                if (gn.tag == ASN1_CTXP(2)) { c->san[c->nsan].s = gn.data; c->san[c->nsan].n = gn.len; c->nsan++; }
        } else if (oid_eq(&oid, OIDN(OID_BASIC_CONSTRAINTS))) {
            struct asn1 bc;
            if (!asn1_next(&v, vend, &bc) || bc.tag != ASN1_SEQ) continue;
            const uint8_t *b = bc.data, *bend = bc.data + bc.len;
            struct asn1 f;
            if (asn1_next(&b, bend, &f)) {
                if (f.tag == ASN1_BOOL) { c->is_ca = f.len && f.data[0]; if (!asn1_next(&b, bend, &f)) f.tag = 0; }
                if (f.tag == ASN1_INT) { int pl = asn1_small_int(&f); if (pl >= 0) { c->has_path_len = 1; c->path_len = pl; } }
            }
        }
    }
}
static void find_cn(const uint8_t *p, const uint8_t *end, struct x509_cert *c) {   /* перший commonName у Name (RDNSequence) */
    struct asn1 rdn;
    while (asn1_next(&p, end, &rdn)) {
        if (rdn.tag != ASN1_SET) continue;
        const uint8_t *q = rdn.data, *qend = rdn.data + rdn.len;
        struct asn1 atv;
        while (asn1_next(&q, qend, &atv)) {
            if (atv.tag != ASN1_SEQ) continue;
            const uint8_t *a = atv.data, *aend = atv.data + atv.len;
            struct asn1 oid, val;
            if (asn1_next(&a, aend, &oid) && oid_eq(&oid, OIDN(OID_CN)) && asn1_next(&a, aend, &val) && !c->cn) {
                c->cn = val.data; c->cn_len = val.len;
            }
        }
    }
}

int x509_parse(const uint8_t *der, uint32_t len, struct x509_cert *out) {
    memset(out, 0, sizeof *out);
    const uint8_t *end = der + len;
    struct asn1 cert, tbs, sig_alg_outer, sig_bits;
    const uint8_t *p = der;
    if (!asn1_next(&p, end, &cert) || cert.tag != ASN1_SEQ) return 0;
    const uint8_t *cp = cert.data, *cend = cert.data + cert.len;
    if (!asn1_next(&cp, cend, &tbs) || tbs.tag != ASN1_SEQ) return 0;
    if (!asn1_next(&cp, cend, &sig_alg_outer) || sig_alg_outer.tag != ASN1_SEQ) return 0;
    if (!asn1_next(&cp, cend, &sig_bits) || sig_bits.tag != ASN1_BITSTR || !sig_bits.len || sig_bits.data[0] != 0) return 0;
    out->tbs = tbs.tlv; out->tbs_len = tbs.tlv_len;
    out->sig_alg = parse_sig_alg(sig_alg_outer.data, sig_alg_outer.data + sig_alg_outer.len);
    if (out->sig_alg < 0) return 0;
    uint32_t sl = sig_bits.len - 1;
    if (sl > sizeof out->sig) return 0;
    memcpy(out->sig, sig_bits.data + 1, sl);
    out->sig_len = sl;

    const uint8_t *q = tbs.data, *qend = tbs.data + tbs.len;
    struct asn1 e;
    if (!asn1_next(&q, qend, &e)) return 0;
    if (e.tag == ASN1_CTX(0)) { if (!asn1_next(&q, qend, &e)) return 0; }      /* [0] version - необов'язковий */
    if (e.tag != ASN1_INT) return 0;                                           /* serialNumber */
    struct asn1 sig_inner;
    if (!asn1_next(&q, qend, &sig_inner) || sig_inner.tag != ASN1_SEQ) return 0;
    if (parse_sig_alg(sig_inner.data, sig_inner.data + sig_inner.len) != out->sig_alg) return 0;  /* захист від підміни алгоритму */
    struct asn1 issuer;
    if (!asn1_next(&q, qend, &issuer) || issuer.tag != ASN1_SEQ) return 0;
    out->issuer = issuer.tlv; out->issuer_len = issuer.tlv_len;
    struct asn1 validity;
    if (!asn1_next(&q, qend, &validity) || validity.tag != ASN1_SEQ) return 0;
    const uint8_t *v = validity.data, *vend = validity.data + validity.len;
    struct asn1 nb, na;
    if (!asn1_next(&v, vend, &nb) || (nb.tag != ASN1_UTCTIME && nb.tag != ASN1_GENTIME)) return 0;
    if (!asn1_next(&v, vend, &na) || (na.tag != ASN1_UTCTIME && na.tag != ASN1_GENTIME)) return 0;
    out->nb = nb.data; out->nb_len = nb.len; out->nb_tag = nb.tag;
    out->na = na.data; out->na_len = na.len; out->na_tag = na.tag;
    struct asn1 subject;
    if (!asn1_next(&q, qend, &subject) || subject.tag != ASN1_SEQ) return 0;
    out->subject = subject.tlv; out->subject_len = subject.tlv_len;
    find_cn(subject.data, subject.data + subject.len, out);
    if (!parse_pubkey(&q, qend, &out->pub)) return 0;
    for (;;) {                                                       /* issuerUniqueID / subjectUniqueID - необов'язкові, пропустити */
        const uint8_t *save = q;
        struct asn1 t;
        if (!asn1_next(&q, qend, &t)) { q = save; break; }
        if (t.tag == ASN1_CTXP(1) || t.tag == ASN1_CTXP(2)) continue;
        q = save; break;
    }
    struct asn1 ext_wrap;
    if (q < qend && asn1_next(&q, qend, &ext_wrap) && ext_wrap.tag == ASN1_CTX(3)) {
        struct asn1 exts;
        const uint8_t *w = ext_wrap.data, *wend = ext_wrap.data + ext_wrap.len;
        if (asn1_next(&w, wend, &exts) && exts.tag == ASN1_SEQ) parse_extensions(exts.data, exts.data + exts.len, out);
    }
    return 1;
}

/* INTEGER (DER, можливий провідний 0x00) -> точно nbytes байт, старший байт перший */
static int int_to_fixed(const struct asn1 *a, uint8_t *out, uint32_t nbytes) {
    const uint8_t *d = a->data; uint32_t n = a->len;
    if (!n || (d[0] & 0x80)) return 0;                  /* від'ємне чи порожнє - не наш випадок */
    while (n > 1 && d[0] == 0) { d++; n--; }
    if (n > nbytes) return 0;
    memset(out, 0, nbytes - n);
    memcpy(out + (nbytes - n), d, n);
    return 1;
}

int x509_ecdsa_verify(const struct x509_pubkey *pub, const uint8_t *hash, uint32_t hlen, const uint8_t *sig, uint32_t slen) {
    uint32_t nb = pub->type == X509_KEY_P256 ? 32 : pub->type == X509_KEY_P384 ? 48 : 0;
    struct asn1 seq, r, sv;
    const uint8_t *p = sig, *end = sig + slen;
    uint8_t rb[48], sb[48], h[48];
    if (!nb || !asn1_next(&p, end, &seq) || seq.tag != ASN1_SEQ) return 0;
    const uint8_t *q = seq.data, *qend = seq.data + seq.len;
    if (!asn1_next(&q, qend, &r) || r.tag != ASN1_INT || !int_to_fixed(&r, rb, nb)) return 0;
    if (!asn1_next(&q, qend, &sv) || sv.tag != ASN1_INT || !int_to_fixed(&sv, sb, nb)) return 0;
    memset(h, 0, sizeof h);                             /* довший хеш обрізаємо справа, коротший доповнюємо нулями зліва */
    if (hlen >= nb) memcpy(h, hash, nb); else memcpy(h + nb - hlen, hash, hlen);
    return nb == 32 ? p256_verify(pub->ec_x, pub->ec_y, h, rb, sb) : p384_verify(pub->ec_x, pub->ec_y, h, rb, sb);
}
int x509_verify_signature(const struct x509_cert *subj, const struct x509_pubkey *issuer_pub) {
    uint8_t hash256[32], hash384[48];
    struct sha256 s2; struct sha384 s3;
    sha256_init(&s2); sha256_add(&s2, subj->tbs, subj->tbs_len); sha256_end(&s2, hash256);
    sha384_init(&s3); sha384_add(&s3, subj->tbs, subj->tbs_len); sha384_end(&s3, hash384);

    if (subj->sig_alg == X509_RSA_SHA256 || subj->sig_alg == X509_RSA_SHA384) {
        if (issuer_pub->type != X509_KEY_RSA) return 0;
        if (subj->sig_alg == X509_RSA_SHA256)
            return rsa_pkcs1_verify_sha256(issuer_pub->rsa_n, issuer_pub->rsa_nlen, issuer_pub->rsa_e, subj->sig, subj->sig_len, hash256);
        return rsa_pkcs1_verify_sha384(issuer_pub->rsa_n, issuer_pub->rsa_nlen, issuer_pub->rsa_e, subj->sig, subj->sig_len, hash384);
    }
    if (subj->sig_alg == X509_ECDSA_SHA256 || subj->sig_alg == X509_ECDSA_SHA384) {
        return subj->sig_alg == X509_ECDSA_SHA256 ? x509_ecdsa_verify(issuer_pub, hash256, 32, subj->sig, subj->sig_len) : x509_ecdsa_verify(issuer_pub, hash384, 48, subj->sig, subj->sig_len);
    }
    return 0;
}

int x509_time_check(uint8_t tag, const uint8_t *s, uint32_t n, int64_t now, int after) {
    int year, i = 0;
    if (tag == ASN1_UTCTIME) {
        if (n != 13 || s[12] != 'Z') return 0;
        int yy = (s[0] - '0') * 10 + (s[1] - '0');
        year = yy < 50 ? 2000 + yy : 1900 + yy;
        i = 2;
    } else if (tag == ASN1_GENTIME) {
        if (n != 15 || s[14] != 'Z') return 0;
        year = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
        i = 4;
    } else return 0;
    for (uint32_t k = 0; k < n - 1; k++) if (s[k] < '0' || s[k] > '9') return 0;
    int mon = (s[i] - '0') * 10 + (s[i + 1] - '0'), day = (s[i + 2] - '0') * 10 + (s[i + 3] - '0');
    int hh = (s[i + 4] - '0') * 10 + (s[i + 5] - '0'), mi = (s[i + 6] - '0') * 10 + (s[i + 7] - '0'), ss = (s[i + 8] - '0') * 10 + (s[i + 9] - '0');
    if (mon < 1 || mon > 12 || day < 1 || day > 31 || hh > 23 || mi > 59 || ss > 60) return 0;
    int64_t t = ks_days_from_civil(year, mon, day) * 86400 + hh * 3600 + mi * 60 + ss;
    return after ? now <= t : now >= t;
}

static int label_match(const char *host, uint32_t hlen, const uint8_t *pat, uint32_t plen) {   /* один DNS-лейбл, без урахування регістру */
    if (hlen != plen) return 0;
    for (uint32_t i = 0; i < hlen; i++) if (ks_lower(host[i]) != ks_lower((char)pat[i])) return 0;
    return 1;
}
static int dns_match(const char *host, const uint8_t *pat, uint32_t plen) {
    uint32_t hlen = (uint32_t)strlen(host);
    if (plen >= 2 && pat[0] == '*' && pat[1] == '.') {                /* "*.example.com" - рівно один лейбл зліва */
        const char *hd = host;
        uint32_t k = 0;
        while (k < hlen && hd[k] != '.') k++;
        if (k == hlen) return 0;                                      /* у hostname немає крапки - "*. " не підходить */
        return label_match(hd + k, hlen - k, pat + 1, plen - 1);       /* порівняти решту (з крапкою) з ".example.com" */
    }
    if (hlen != plen) return 0;
    for (uint32_t i = 0; i < hlen; i++) if (ks_lower(host[i]) != ks_lower((char)pat[i])) return 0;
    return 1;
}
int x509_hostname_match(const struct x509_cert *c, const char *host) {
    for (int i = 0; i < c->nsan; i++) if (dns_match(host, c->san[i].s, c->san[i].n)) return 1;
    if (!c->nsan && c->cn && dns_match(host, c->cn, c->cn_len)) return 1;
    return 0;
}
