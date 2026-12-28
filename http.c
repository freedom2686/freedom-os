/* HTTP/1.1 клієнт: лише GET, переадресації, chunked. HTTPS - через tls.c (TLS 1.2, ECDHE+AES-GCM). */
#include "http.h"
#include "net.h"
#include "tls.h"
#include "klib.h"
#include "mem.h"

#define MAX_BODY (1024u * 1024u)

/* ================= адреси ================= */
static int has_scheme(const char *s) {                 /* довжина "схеми" перед ':' або 0 */
    int n = 0;
    while ((ks_lower(s[n]) >= 'a' && ks_lower(s[n]) <= 'z') || (n && ((s[n] >= '0' && s[n] <= '9') || s[n] == '+' || s[n] == '-' || s[n] == '.'))) n++;
    return n && s[n] == ':' ? n : 0;
}
/* Дописати символ шляху; пробіли, керівні та не-ASCII байти - у вигляді %XX (вони ламали б рядок запиту) */
static int put_path(char *out, uint32_t *n, uint32_t max, uint8_t c) {
    static const char hex[] = "0123456789ABCDEF";
    int esc = c <= 32 || c >= 127 || c == '"' || c == '<' || c == '>';
    if (*n + (esc ? 3 : 1) >= max) return -1;
    if (esc) { out[(*n)++] = '%'; out[(*n)++] = hex[c >> 4]; out[(*n)++] = hex[c & 15]; }
    else out[(*n)++] = (char)c;
    return 0;
}
int url_parse(const char *s, struct url *u) {
    while (*s == ' ') s++;
    u->https = 0; u->port = 80;
    int k = has_scheme(s);
    if (k && s[k + 1] == '/' && s[k + 2] == '/') {
        if (k == 5 && ks_ieqn(s, "https", 5)) { u->https = 1; u->port = 443; }
        else if (k != 4 || !ks_ieqn(s, "http", 4)) return HTTP_EURL;
        s += k + 3;
    }
    uint32_t n = 0;
    for (; *s && *s != '/' && *s != '?' && *s != '#' && *s != ':'; s++) {
        char c = ks_lower(*s);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return HTTP_EURL;
        if (n + 1 >= sizeof u->host) return HTTP_EURL;
        u->host[n++] = c;
    }
    u->host[n] = 0;
    if (!n) return HTTP_EURL;
    if (*s == ':') {
        uint32_t p = 0;
        for (s++; *s >= '0' && *s <= '9'; s++) { p = p * 10 + (uint32_t)(*s - '0'); if (p > 65535) return HTTP_EURL; }
        if (!p || (*s && *s != '/' && *s != '?' && *s != '#')) return HTTP_EURL;
        u->port = (uint16_t)p;
    }
    n = 0;
    if (*s != '/') u->path[n++] = '/';
    for (; *s && *s != '#'; s++) if (put_path(u->path, &n, sizeof u->path, (uint8_t)*s)) return HTTP_EURL;
    u->path[n] = 0;
    return 0;
}

int url_join(const char *base, const char *ref, char *out) {
    while (*ref == ' ' || *ref == '\n' || *ref == '\t' || *ref == '\r') ref++;
    int k = has_scheme(ref);
    if (k && !((k == 4 && ks_ieqn(ref, "http", 4)) || (k == 5 && ks_ieqn(ref, "https", 5)) || (k == 5 && ks_ieqn(ref, "about", 5)))) return HTTP_EURL;   /* mailto:, javascript: ... */
    if (strlen(ref) >= URL_MAX || strlen(base) >= URL_MAX) return HTTP_EURL;
    if (k) { ks_cpy(out, ref, URL_MAX); return 0; }

    uint32_t root = 0, end = 0, cut = 0;               /* root: кінець "http://host", cut: кінець каталогу */
    while (base[end] && base[end] != '#') end++;
    for (uint32_t i = 0; i + 2 < end && !root; i++) if (base[i] == ':' && base[i + 1] == '/' && base[i + 2] == '/') root = i + 3;
    if (!root) return HTTP_EURL;
    uint32_t scheme = root - 2;
    while (root < end && base[root] != '/' && base[root] != '?') root++;
    uint32_t q = root;
    while (q < end && base[q] != '?') q++;
    for (cut = q; cut > root && base[cut - 1] != '/'; cut--) { }

    uint32_t keep = ref[0] == '/' && ref[1] == '/' ? scheme : ref[0] == '/' ? root : ref[0] == '?' ? q : ref[0] == '#' || !ref[0] ? end : cut;
    if (keep + strlen(ref) + 2 > URL_MAX) return HTTP_EURL;
    memcpy(out, base, keep); out[keep] = 0;
    if (keep == cut && cut == root && ref[0] != '/' && ref[0] != '#' && ref[0] != '?') ks_cat(out, "/", URL_MAX);
    ks_cat(out, ref, URL_MAX);
    if (keep == scheme || ref[0] == '#') return 0;

    uint32_t w = root, i = root;                       /* прибрати "." і ".." зі шляху */
    while (out[i] && out[i] != '?' && out[i] != '#') {
        uint32_t s = i + 1, e = s;                     /* out[i] == '/' */
        while (out[e] && out[e] != '/' && out[e] != '?' && out[e] != '#') e++;
        int last = out[e] != '/';
        if (e - s == 1 && out[s] == '.') { if (last) out[w++] = '/'; }
        else if (e - s == 2 && out[s] == '.' && out[s + 1] == '.') {
            while (w > root && out[--w] != '/') { }
            if (last) out[w++] = '/';
        } else { memmove(out + w, out + i, e - i); w += e - i; }
        i = e;
    }
    memmove(out + w, out + i, strlen(out + i) + 1);
    return 0;
}

/* ================= відповідь ================= */
static uint32_t line_end(const uint8_t *b, uint32_t i, uint32_t n) { while (i < n && b[i] != '\n') i++; return i; }
static void copy_field(char *out, uint32_t max, const uint8_t *s, uint32_t n) {
    uint32_t k = 0;
    while (n && (*s == ' ' || *s == '\t')) { s++; n--; }
    for (; k < n && k + 1 < max && s[k] >= 32; k++) out[k] = (char)s[k];
    while (k && out[k - 1] == ' ') k--;
    out[k] = 0;
}
/* chunked -> суцільні дані на місці. 1 = повністю, 0 = обірвано */
static int dechunk(uint8_t *b, uint32_t n, uint32_t *out) {
    uint32_t i = 0, w = 0;
    for (;;) {
        uint32_t v = 0, digits = 0;
        for (; i < n; i++, digits++) {
            uint8_t c = b[i];
            uint32_t d = c >= '0' && c <= '9' ? c - 48u : (c | 32) >= 'a' && (c | 32) <= 'f' ? (uint32_t)(c | 32) - 'a' + 10 : 99;
            if (d == 99) break;
            if (v > 0x00FFFFFF) { *out = w; return 0; }
            v = v * 16 + d;
        }
        i = line_end(b, i, n);
        *out = w;
        if (!digits || i >= n) return 0;
        i++;
        if (!v) return 1;
        uint32_t k = v < n - i ? v : n - i;
        memmove(b + w, b + i, k);
        w += k; i += k; *out = w;
        if (k < v) return 0;
        i = line_end(b, i, n);
        if (i >= n) return 0;
        i++;
    }
}
int http_parse(struct http_resp *r, uint32_t total, char *location) {
    uint8_t *b = r->buf;
    uint32_t i = 0, clen = 0;
    int chunked = 0, has_len = 0;
    r->type[0] = r->charset[0] = r->reason[0] = location[0] = 0; r->truncated = 0;
    if (total < 12 || memcmp(b, "HTTP/", 5)) return HTTP_EPROTO;
    while (i < total && b[i] != ' ' && b[i] != '\n') i++;
    r->status = 0;
    while (i < total && b[i] == ' ') i++;
    for (int k = 0; k < 3 && i < total && b[i] >= '0' && b[i] <= '9'; k++, i++) r->status = r->status * 10 + b[i] - '0';
    if (r->status < 100) return HTTP_EPROTO;
    uint32_t e = line_end(b, i, total);
    copy_field(r->reason, sizeof r->reason, b + i, e - i);
    for (i = e + 1;; i = e + 1) {
        if (i >= total) return HTTP_EPROTO;            /* заголовки не дійшли до кінця */
        e = line_end(b, i, total);
        if (e >= total) return HTTP_EPROTO;
        if (e == i || (e == i + 1 && b[i] == '\r')) break;
        uint32_t c = i;
        while (c < e && b[c] != ':') c++;
        if (c == e) continue;
        const char *h = (const char *)b + i;
        const uint8_t *v = b + c + 1;
        uint32_t hn = c - i, vn = e - c - 1;
        char t[64];
        if (hn == 14 && ks_ieqn(h, "content-length", 14)) {
            copy_field(t, sizeof t, v, vn);
            has_len = 1; clen = 0;
            for (char *p = t; *p >= '0' && *p <= '9'; p++) clen = clen > 0x0FFFFFFF ? 0xFFFFFFFFu : clen * 10 + (uint32_t)(*p - '0');
        } else if (hn == 17 && ks_ieqn(h, "transfer-encoding", 17)) {
            copy_field(t, sizeof t, v, vn);
            chunked = ks_ieqn(t, "chunked", 7);
        } else if (hn == 8 && ks_ieqn(h, "location", 8)) copy_field(location, URL_MAX, v, vn);
        else if (hn == 12 && ks_ieqn(h, "content-type", 12)) {
            char f[128];
            copy_field(f, sizeof f, v, vn);
            uint32_t k = 0;
            while (f[k] && f[k] != ';' && f[k] != ' ' && k + 1 < sizeof r->type) { r->type[k] = ks_lower(f[k]); k++; }
            r->type[k] = 0;
            for (; f[k]; k++) if (ks_ieqn(f + k, "charset=", 8)) {
                uint32_t w = 0;
                k += 8;
                if (f[k] == '"') k++;
                while (f[k] && f[k] != '"' && f[k] != ';' && f[k] != ' ' && w + 1 < sizeof r->charset) r->charset[w++] = ks_lower(f[k++]);
                r->charset[w] = 0;
                break;
            }
        }
    }
    i = e + 1;
    r->body = b + i; r->len = total - i;
    if (chunked) { uint32_t n; r->truncated = !dechunk(r->body, r->len, &n); r->len = n; }
    else if (has_len) { if (r->len < clen) r->truncated = 1; else r->len = clen; }
    return 0;
}

/* Чи вже прийшла вся відповідь? (не чекати, доки сервер закриє з'єднання) */
static int complete(const uint8_t *b, uint32_t n) {
    uint32_t i = 0, clen = 0;
    int has_len = 0;
    while (i < n) {
        uint32_t e = line_end(b, i, n);
        if (e >= n) return 0;
        if (e == i || (e == i + 1 && b[i] == '\r')) return has_len && n - e - 1 >= clen;
        if (e - i > 15 && ks_ieqn((const char *)b + i, "content-length:", 15)) {
            has_len = 1;
            for (uint32_t k = i + 15; k < e; k++) if (b[k] >= '0' && b[k] <= '9' && clen < 100000000) clen = clen * 10 + b[k] - '0';
        }
        i = e + 1;
    }
    return 0;
}

static int fetch(const struct url *u, struct http_resp *r, struct http_progress *p, uint32_t *total) {
    static const char hdrs[] = "User-Agent: FreedomOS/1.3 (text browser)\r\nAccept: text/html, text/plain, */*;q=0.1\r\n"
                               "Accept-Encoding: identity\r\nAccept-Language: uk, en;q=0.8\r\nConnection: close\r\n\r\n";
    uint32_t ip, cap = 32768, n = 0;
    p->stage = 1;
    int e = net_resolve(u->host, &ip, &p->abort);
    if (e) return e;
    p->stage = 2;
    int c = u->https ? tls_open(ip, u->port, u->host, &p->abort) : tcp_open(ip, u->port, &p->abort);
    if (c < 0) return c;
    p->stage = 3;
    char *req = kmalloc(URL_MAX + 512);
    r->buf = kmalloc(cap);
    if (!req || !r->buf) { kfree(req); u->https ? tls_close(c) : tcp_close(c); return NET_ENOMEM; }
    ks_cpy(req, "GET ", URL_MAX + 512); ks_cat(req, u->path, URL_MAX + 512);
    ks_cat(req, " HTTP/1.1\r\nHost: ", URL_MAX + 512); ks_cat(req, u->host, URL_MAX + 512);
    if (u->port != (u->https ? 443u : 80u)) { ks_cat(req, ":", URL_MAX + 512); ks_catu(req, u->port, URL_MAX + 512); }
    ks_cat(req, "\r\n", URL_MAX + 512); ks_cat(req, hdrs, URL_MAX + 512);
    uint32_t reqlen = (uint32_t)strlen(req);
    e = u->https ? tls_send(c, req, reqlen) : tcp_send(c, req, reqlen);
    kfree(req);
    while (!e) {
        if (n == cap) {
            if (cap >= MAX_BODY) break;                /* завелика сторінка: показуємо початок */
            uint8_t *nb = kmalloc(cap * 2);
            if (!nb) break;
            memcpy(nb, r->buf, n);
            kfree(r->buf); r->buf = nb; cap *= 2;
        }
        int k = u->https ? tls_recv(c, r->buf + n, cap - n, 2000, &p->abort) : tcp_recv(c, r->buf + n, cap - n, 2000, &p->abort);
        if (k < 0) { if (!n || k == NET_EABORT) e = k; break; }        /* обрив посередині: що є, те й показуємо */
        if (!k) break;
        n += (uint32_t)k; p->bytes = n;
        if (complete(r->buf, n)) break;
    }
    if (u->https) tls_close(c); else tcp_close(c);
    *total = n;
    return e;
}

int http_get(const char *url, struct http_resp *r, struct http_progress *p) {
    memset(r, 0, sizeof *r);
    struct url *u = kmalloc(sizeof *u);
    char *loc = kmalloc(URL_MAX), *next = kmalloc(URL_MAX);
    int e = u && loc && next ? 0 : NET_ENOMEM;
    ks_cpy(r->url, url, sizeof r->url);
    for (int hop = 0; !e; hop++) {
        uint32_t total = 0;
        p->bytes = 0;
        if (hop > 8) { e = HTTP_EREDIR; break; }
        e = url_parse(r->url, u);
        if (!e) e = fetch(u, r, p, &total);
        if (!e) e = http_parse(r, total, loc);
        if (e) break;
        if (r->status < 300 || r->status > 308 || r->status == 304 || !loc[0]) break;
        e = url_join(r->url, loc, next);
        if (e) break;
        ks_cpy(r->url, next, sizeof r->url);
        kfree(r->buf); r->buf = r->body = 0; r->len = 0;
    }
    if (e) http_free(r);
    kfree(u); kfree(loc); kfree(next);
    return e;
}
void http_free(struct http_resp *r) { kfree(r->buf); r->buf = r->body = 0; r->len = 0; }

const char *http_strerror(int e) {
    switch (e) {
    case HTTP_EURL: return "invalid address";
    case HTTP_EPROTO: return "the server sent an invalid HTTP response";
    case HTTP_EREDIR: return "too many redirects";
    default: return tls_strerror(e);                    /* охоплює і TLS_E*, і (за замовчуванням там) NET_E* */
    }
}
