/* HTTP/1.1 клієнт: GET і POST, переадресації, cookies, chunked, gzip. HTTPS - через tls.c (TLS 1.2, ECDHE+AES-GCM). */
#include "http.h"
#include "net.h"
#include "tls.h"
#include "inflate.h"
#include "cookie.h"
#include "clock.h"
#include "sched.h"
#include "klib.h"
#include "mem.h"

#define MAX_BODY (16u << 20)
#define MAX_PLAIN (3u * MAX_BODY)        /* після розпакування gzip */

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
    r->type[0] = r->charset[0] = r->reason[0] = r->cors[0] = location[0] = 0; r->truncated = r->gzip = 0;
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
        else if (hn == 27 && ks_ieqn(h, "access-control-allow-origin", 27)) copy_field(r->cors, sizeof r->cors, v, vn);
        else if (hn == 16 && ks_ieqn(h, "content-encoding", 16)) { copy_field(t, sizeof t, v, vn); r->gzip = ks_ieqn(t, "gzip", 4) || ks_ieqn(t, "x-gzip", 6); }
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

/* Чи вже прийшла вся відповідь? (не чекати, доки сервер закриє з'єднання). *keep = 0, якщо він закриє його сам */
static int complete(const uint8_t *b, uint32_t n, int *keep) {
    uint32_t i = 0, clen = 0;
    int has_len = 0, chunked = 0, st = n > 12 ? (b[9] - '0') * 100 + (b[10] - '0') * 10 + b[11] - '0' : 0;
    *keep = n > 8 && b[7] == '1';                       /* HTTP/1.1 */
    while (i < n) {
        uint32_t e = line_end(b, i, n);
        if (e >= n) return 0;
        const char *h = (const char *)b + i;
        if (e == i || (e == i + 1 && b[i] == '\r')) {
            i = e + 1;
            if (st == 204 || st == 304) return 1;
            if (!chunked) return has_len && n - i >= clen;
            for (;;) {                                  /* стрибаємо від шматка до шматка */
                uint32_t v = 0, k = i;
                for (; k < n; k++) { uint8_t c = b[k] | 32; if (b[k] >= '0' && b[k] <= '9') v = v * 16 + b[k] - '0'; else if (c >= 'a' && c <= 'f') v = v * 16 + c - 'a' + 10u; else break; if (v > 0x00FFFFFF) return 0; }
                k = line_end(b, k, n);
                if (k >= n) return 0;
                k++;
                if (!v) return n - k >= 2;              /* порожній рядок після останнього шматка (трейлерів не чекаємо) */
                if (n - k < v + 2) return 0;
                i = k + v + 2;
            }
        }
        if (e - i > 15 && ks_ieqn(h, "content-length:", 15)) {
            has_len = 1;
            for (uint32_t k = i + 15; k < e; k++) if (b[k] >= '0' && b[k] <= '9' && clen < 100000000) clen = clen * 10 + b[k] - '0';
        } else if (e - i > 18 && ks_ieqn(h, "transfer-encoding:", 18)) { for (uint32_t k = i + 18; k + 7 <= e; k++) if (ks_ieqn((const char *)b + k, "chunked", 7)) chunked = 1; }
        else if (e - i > 11 && ks_ieqn(h, "connection:", 11)) { for (uint32_t k = i + 11; k + 5 <= e; k++) if (ks_ieqn((const char *)b + k, "close", 5)) *keep = 0; }
        i = e + 1;
    }
    return 0;
}

/* З'єднання, які сервер дозволив лишити відкритими: наступний файл із того ж сайту не чекатиме DNS, TCP і TLS.
 * Користується ними лише браузер (http_progress.keep) - тобто одна задача, тож без замків. */
#define KEEP_N 6
#define KEEP_TICKS 3000u
static struct { char host[128]; uint16_t port; int https, c, used; uint32_t at; } idle[KEEP_N];

static void conn_close(int https, int c) { if (https) tls_close(c); else tcp_close(c); }
static int conn_take(const struct url *u) {            /* -1 = немає */
    int r = -1;
    for (int i = 0; i < KEEP_N; i++) {
        if (!idle[i].used) continue;
        int old = sched_now() - idle[i].at > KEEP_TICKS;
        if (!old && (r >= 0 || idle[i].port != u->port || idle[i].https != u->https || !ks_eq(idle[i].host, u->host))) continue;
        idle[i].used = 0;
        if (old) conn_close(idle[i].https, idle[i].c); else r = idle[i].c;
    }
    return r;
}
static void conn_keep(const struct url *u, int c) {
    int k = 0;
    for (int i = 0; i < KEEP_N; i++) { if (!idle[i].used) { k = i; break; } if (idle[i].at < idle[k].at) k = i; }
    if (idle[k].used) conn_close(idle[k].https, idle[k].c);
    ks_cpy(idle[k].host, u->host, sizeof idle[k].host);
    idle[k].port = u->port; idle[k].https = u->https; idle[k].c = c; idle[k].at = sched_now(); idle[k].used = 1;
}
void http_idle_close(void) { for (int i = 0; i < KEEP_N; i++) if (idle[i].used) { idle[i].used = 0; conn_close(idle[i].https, idle[i].c); } }

#define COOKIES 8192u
#define REQ (URL_MAX * 2 + 1024 + COOKIES)
static void add_origin(char *req, const char *page) {       /* Origin: схема і сервер сторінки, без шляху */
    ks_cat(req, "Origin: ", REQ);
    uint32_t k = (uint32_t)strlen(req), sl = 0;
    for (const char *q = page ? page : "null"; *q && !(*q == '/' && ++sl == 3) && k + 1 < REQ; q++) req[k++] = *q;
    req[k] = 0;
    ks_cat(req, "\r\n", REQ);
}
static int fetch(const struct url *u, const char *post, const char *page, int jar, struct http_resp *r, struct http_progress *p, uint32_t *total) {
    static const char hdrs[] = "User-Agent: Mozilla/5.0 (FreedomOS; x86_64) FreedomOS/1.6\r\n"
                               "Accept: text/html, application/xhtml+xml, text/css, application/javascript, image/webp, image/png, image/jpeg, image/gif, image/svg+xml, */*;q=0.5\r\n"
                               "Accept-Encoding: gzip\r\nAccept-Language: uk, en;q=0.8\r\nConnection: ";
    uint32_t ip, cap = 32768, n = 0;
    int e = 0, c = p->keep && !post ? conn_take(u) : -1, reused = c >= 0, done = 0, keep = 0;
again:
    if (c < 0) {
        p->stage = 1;
        e = net_resolve(u->host, &ip, &p->abort);
        if (e) return e;
        p->stage = 2;
        c = u->https ? tls_open(ip, u->port, u->host, &p->abort) : tcp_open(ip, u->port, &p->abort);
        if (c < 0) return c;
    }
    p->stage = 3;
    char *req = kmalloc(REQ);
    if (!r->buf) r->buf = kmalloc(cap);
    if (!req || !r->buf) { kfree(req); conn_close(u->https, c); return NET_ENOMEM; }
    ks_cpy(req, post ? "POST " : "GET ", REQ); ks_cat(req, u->path, REQ);
    ks_cat(req, " HTTP/1.1\r\nHost: ", REQ); ks_cat(req, u->host, REQ);
    if (u->port != (u->https ? 443u : 80u)) { ks_cat(req, ":", REQ); ks_catu(req, u->port, REQ); }
    ks_cat(req, "\r\n", REQ);
    const char *body = post; uint32_t bn = 0;
    if (post) {
        uint32_t k = (uint32_t)strlen(req);
        ks_cat(req, "Content-Type: ", REQ); k += 14;
        while (*body && *body != '\n') { if (k + 1 < REQ && (uint8_t)*body >= 32) req[k++] = *body; body++; }
        req[k] = 0;
        if (*body) body++;
        bn = (uint32_t)strlen(body);
        ks_cat(req, "\r\nContent-Length: ", REQ); ks_catu(req, bn, REQ);
        ks_cat(req, "\r\n", REQ);
        add_origin(req, page);                               /* сайти перевіряють, звідки прийшла форма */
    } else if (p->cors && page) add_origin(req, page);       /* без нього сервер не дасть дозволу CORS */
    if (jar) {
        uint32_t k = (uint32_t)strlen(req);
        cookie_get(u, 0, clock_now_unix(), req + k + 8, COOKIES - 16);
        if (req[k + 8]) { memcpy(req + k, "Cookie: ", 8); ks_cat(req, "\r\n", REQ); } else req[k] = 0;
    }
    ks_cat(req, hdrs, REQ); ks_cat(req, p->keep ? "keep-alive\r\n\r\n" : "close\r\n\r\n", REQ);
    uint32_t reqlen = (uint32_t)strlen(req);
    e = u->https ? tls_send(c, req, reqlen) : tcp_send(c, req, reqlen);
    if (!e && bn) e = u->https ? tls_send(c, body, bn) : tcp_send(c, body, bn);
    kfree(req);
    while (!e) {
        if (n == cap) {
            if (cap >= MAX_BODY) break;                /* завеликий файл: беремо початок */
            uint8_t *nb = kmalloc(cap * 2);
            if (!nb) break;
            memcpy(nb, r->buf, n);
            kfree(r->buf); r->buf = nb; cap *= 2;
        }
        int k = u->https ? tls_recv(c, r->buf + n, cap - n, 2000, &p->abort) : tcp_recv(c, r->buf + n, cap - n, 2000, &p->abort);
        if (k < 0) { if (!n || k == NET_EABORT) e = k; break; }        /* обрив посередині: що є, те й показуємо */
        if (!k) break;
        n += (uint32_t)k; p->bytes = n;
        if (complete(r->buf, n, &keep)) { done = 1; break; }
    }
    if (reused && !n && e != NET_EABORT) {              /* сервер тим часом закрив старе з'єднання: спробувати з новим */
        conn_close(u->https, c);
        c = -1; reused = 0; e = 0;
        goto again;
    }
    if (done && keep && !e && p->keep) conn_keep(u, c); else conn_close(u->https, c);
    *total = n;
    return e;
}

static void take_cookies(const struct url *u, const struct http_resp *r) {      /* усі рядки Set-Cookie відповіді */
    uint32_t n = (uint32_t)(r->body - r->buf);
    for (uint32_t i = 0; i < n;) {
        uint32_t e = line_end(r->buf, i, n), k = e;
        if (k > i && r->buf[k - 1] == '\r') k--;
        if (k - i > 11 && ks_ieqn((const char *)r->buf + i, "set-cookie:", 11)) cookie_set(u, (const char *)r->buf + i + 11, k - i - 11, 0, clock_now_unix());
        i = e + 1;
    }
}
int http_get(const char *url, struct http_resp *r, struct http_progress *p) { return http_request(url, 0, 0, r, p); }
int http_request(const char *url, const char *post, const char *page, struct http_resp *r, struct http_progress *p) {
    memset(r, 0, sizeof *r);
    struct url *u = kmalloc(sizeof *u), *from = page ? kmalloc(sizeof *from) : 0;
    if (from && url_parse(page, from)) from->host[0] = 0;
    char *loc = kmalloc(URL_MAX), *next = kmalloc(URL_MAX);
    int e = u && loc && next ? 0 : NET_ENOMEM;
    ks_cpy(r->url, url, sizeof r->url);
    for (int hop = 0; !e; hop++) {
        uint32_t total = 0;
        p->bytes = 0;
        if (hop > 8) { e = HTTP_EREDIR; break; }
        e = url_parse(r->url, u);
        int jar = !e && p->jar && (!page || (from && cookie_same_site(from->host, u->host)));
        if (!e) e = fetch(u, post, page, jar, r, p, &total);
        if (!e) e = http_parse(r, total, loc);
        if (e) break;
        if (jar) take_cookies(u, r);
        if (r->status < 300 || r->status > 308 || r->status == 304 || !loc[0]) break;
        e = url_join(r->url, loc, next);
        if (e) break;
        ks_cpy(r->url, next, sizeof r->url);
        if (r->status <= 303) post = 0;                      /* форму прийнято: далі звичайний GET */
        kfree(r->buf); r->buf = r->body = 0; r->len = 0;
    }
    if (!e && r->gzip && r->len) {
        uint32_t n;
        uint8_t *o = gunzip(r->body, r->len, MAX_PLAIN, &n);
        if (o) { kfree(r->buf); r->buf = r->body = o; r->len = n; } else e = HTTP_EPROTO;
    }
    if (e) http_free(r);
    kfree(u); kfree(from); kfree(loc); kfree(next);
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
