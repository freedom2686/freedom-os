/* URL, HTTP-відповіді, HTML і розкладка: make test */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../http.h"
#include "../html.h"
#include "../net.h"
#include "../mem.h"
#include "../cookie.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

void *kmalloc(uint32_t n) { return malloc(n); }
void kfree(void *p) { free(p); }

/* "сервер": віддає resp порціями по 7 байт; кожне tcp_open бере наступну відповідь */
static const char *resp[12]; static int opened, chop, nresp, cur = -1; static uint32_t pos; static char asked[16384]; static uint32_t askn;
int net_resolve(const char *h, uint32_t *ip, volatile int *a) { (void)h; (void)a; *ip = 1; return 0; }
int tcp_open(uint32_t ip, uint16_t p, volatile int *a) { (void)ip; (void)p; (void)a; pos = 0; askn = 0; opened++; return ++cur < nresp ? 0 : NET_EREFUSED; }
int tcp_send(int c, const void *d, uint32_t n) { (void)c; if (n > 4 && (!memcmp(d, "GET ", 4) || !memcmp(d, "POST", 4))) askn = 0; CHECK(askn + n < sizeof asked); memcpy(asked + askn, d, n); askn += n; asked[askn] = 0; return 0; }      /* заголовки й тіло можуть іти окремо */
int tcp_recv(int c, void *b, uint32_t max, uint32_t t, volatile int *a) {
    (void)c; (void)t; (void)a;
    uint32_t n = (uint32_t)strlen(resp[cur]) - pos;
    if (n > (chop ? 1u : 7u)) n = chop ? 1 : 7;                              /* chop: по байту - межа відповідей не всередині порції */
    if (n > max) n = max;
    memcpy(b, resp[cur] + pos, n); pos += n;
    return (int)n;
}
void tcp_close(int c) { (void)c; }
const char *net_strerror(int e) { (void)e; return "net"; }

/* tls.c тут не лінкується (TLS-протокол перевіряється окремо у tests/test_tls_live.c) - для перевірки лише
 * HTTP-логіки (переадресації, chunked, заголовки) https:// просто йде через той самий фальшивий сервер. */
int tls_open(uint32_t ip, uint16_t p, const char *host, volatile int *a) { (void)host; return tcp_open(ip, p, a); }
int tls_send(int c, const void *d, uint32_t n) { return tcp_send(c, d, n); }
int tls_recv(int c, void *b, uint32_t max, uint32_t t, volatile int *a) { return tcp_recv(c, b, max, t, a); }
void tls_close(int c) { tcp_close(c); }
const char *tls_strerror(int e) { return net_strerror(e); }

static void join(const char *b, const char *r, const char *want) {
    char o[URL_MAX];
    int e = url_join(b, r, o);
    if (!want ? e == 0 : (e || strcmp(o, want))) { printf("FAIL join %s + %s = %s\n", b, r, e ? "(error)" : o); exit(1); }
}
static void urls(void) {
    struct url u;
    CHECK(!url_parse("Example.com", &u) && !strcmp(u.host, "example.com") && u.port == 80 && !strcmp(u.path, "/"));
    CHECK(!url_parse("http://a.b:8080/x y?q=\xD1\x96#z", &u) && u.port == 8080 && !strcmp(u.path, "/x%20y?q=%D1%96"));
    CHECK(!url_parse("https://a.b?x", &u) && u.https && !strcmp(u.path, "/?x"));
    CHECK(!url_parse("http://a.b/\r\nEvil: 1", &u) && !strchr(u.path, '\n') && !strchr(u.path, '\r'));
    CHECK(url_parse("ftp://a", &u) && url_parse("http://", &u) && url_parse("http://a b/", &u) && url_parse("http://a:99999/", &u) && url_parse("http://u@h/", &u));
    const char *b = "http://h.com/d/e/f.html?q=1#frag";
    join(b, "g", "http://h.com/d/e/g"); join(b, "../g", "http://h.com/d/g"); join(b, "../../../g", "http://h.com/g");
    join(b, "/g", "http://h.com/g"); join(b, "//x.y/z", "http://x.y/z"); join(b, "?a=/../b", "http://h.com/d/e/f.html?a=/../b");
    join(b, "./", "http://h.com/d/e/"); join(b, "..", "http://h.com/d/"); join(b, "https://s/", "https://s/");
    join("http://h.com", "g", "http://h.com/g"); join("http://h.com?x=1", "g", "http://h.com/g"); join("http://h.com", "../g", "http://h.com/g");
    join(b, "mailto:a@b", 0); join(b, "javascript:alert(1)", 0); join(b, "about:home", "about:home");
    printf("url ok\n");
}

static int keep;
uint32_t sched_now(void) { return 5; }
uint32_t clock_now_unix(void) { return 1798588800; }                 /* 2026-12-30 */
static int get(const char *url, struct http_resp *r) { struct http_progress p = { 0, 0, 0, keep, 0 }; cur = -1; return http_get(url, r, &p); }
static void http(void) {
    struct http_resp r;
    nresp = 1;
    resp[0] = "HTTP/1.1 200 OK\r\nContent-Type: Text/HTML; charset=\"UTF-8\"\r\nContent-Length: 5\r\n\r\nhelloEXTRA";
    CHECK(!get("http://a/", &r) && r.status == 200 && r.len == 5 && !memcmp(r.body, "hello", 5) && !strcmp(r.type, "text/html") && !strcmp(r.charset, "utf-8") && !r.truncated);
    CHECK(strstr(asked, "GET / HTTP/1.1\r\nHost: a\r\n") == asked);
    http_free(&r);
    resp[0] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5;x=y\r\nhello\r\nA\r\n, chunked!\r\n0\r\n\r\n";
    CHECK(!get("http://a/", &r) && r.len == 15 && !memcmp(r.body, "hello, chunked!", 15) && !r.truncated); http_free(&r);
    resp[0] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\nFF\r\ncut";
    CHECK(!get("http://a/", &r) && r.len == 8 && r.truncated); http_free(&r);
    resp[0] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nFFFFFFFFF\r\nhello";
    CHECK(!get("http://a/", &r) && r.truncated); http_free(&r);
    resp[0] = "HTTP/1.0 404 Not Found\n\nno";
    CHECK(!get("http://a/", &r) && r.status == 404 && r.len == 2 && !strcmp(r.reason, "Not Found")); http_free(&r);
    resp[0] = "garbage that is not http at all"; CHECK(get("http://a/", &r) == HTTP_EPROTO);
    resp[0] = "HTTP/1.1 200 OK\r\nX: y"; CHECK(get("http://a/", &r) == HTTP_EPROTO);
    nresp = 2;
    resp[0] = "HTTP/1.1 302 Found\r\nLocation: ../b?c\r\n\r\n"; resp[1] = "HTTP/1.1 200 OK\r\n\r\nok";
    CHECK(!get("http://h/x/y/z", &r) && !strcmp(r.url, "http://h/x/b?c") && r.len == 2); http_free(&r);
    /* https:// тепер працює, навіть через переадресацію з http:// (fetch() сам бере tls_open за u->https) */
    nresp = 1; resp[0] = "HTTP/1.1 200 OK\r\n\r\nsecure";
    CHECK(get("https://h/", &r) == 0 && !strcmp(r.url, "https://h/") && r.len == 6); http_free(&r);
    nresp = 2;
    resp[0] = "HTTP/1.1 301 Moved\r\nLocation: https://h/\r\n\r\n"; resp[1] = "HTTP/1.1 200 OK\r\n\r\nsecure";
    CHECK(get("http://h/", &r) == 0 && !strcmp(r.url, "https://h/") && r.len == 6); http_free(&r);
    nresp = 12; for (int i = 0; i < 12; i++) resp[i] = "HTTP/1.1 302 Found\r\nLocation: /loop\r\n\r\n";
    CHECK(get("http://h/", &r) == HTTP_EREDIR);
    /* повторне використання з'єднання: сервер відповідає далі в тому ж потоці */
    keep = chop = 1; opened = 0; nresp = 1;
    resp[0] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\none\r\n0\r\n\r\nHTTP/1.1 200 OK\r\nContent-Length: 3\r\nConnection: close\r\n\r\ntwo";
    CHECK(!get("http://k/", &r) && r.len == 3 && !memcmp(r.body, "one", 3) && strstr(asked, "keep-alive")); http_free(&r);
    struct http_progress p = { 0, 0, 0, 1, 0 };
    CHECK(!http_get("http://k/2", &r, &p) && r.len == 3 && !memcmp(r.body, "two", 3) && opened == 1); http_free(&r);
    resp[0] = "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nA"; CHECK(!get("http://k/", &r) && opened == 2); http_free(&r);
    nresp = 2; resp[1] = "HTTP/1.1 200 OK\r\nContent-Length: 1\r\n\r\nB";          /* старе з'єднання вже закрите: має відкритись нове */
    CHECK(!http_get("http://k/", &r, &p) && r.body[0] == 'B' && opened == 3); http_free(&r);
    http_idle_close(); keep = chop = 0;
    printf("http ok\n");
}

static const char *jar(const char *url, int script) { static char o[9000]; struct url u; CHECK(!url_parse(url, &u)); cookie_get(&u, script, clock_now_unix(), o, sizeof o); return o; }
static void put(const char *url, const char *v, int script) { struct url u; CHECK(!url_parse(url, &u)); cookie_set(&u, v, (uint32_t)strlen(v), script, clock_now_unix()); }
static void cookies(void) {
    put("https://www.shop.com.ua/a/b", "id=1; Path=/; Secure; HttpOnly", 0); put("https://www.shop.com.ua/a/b", "t = x y ", 0); put("https://www.shop.com.ua/", "all=2; domain=.shop.com.ua", 0);
    CHECK(!strcmp(jar("https://www.shop.com.ua/a/c", 0), "all=2; t=x y; id=1")); CHECK(!strcmp(jar("https://www.shop.com.ua/", 0), "all=2; id=1")); CHECK(!strcmp(jar("https://m.shop.com.ua/", 0), "all=2")); CHECK(!strcmp(jar("https://www.shop.com.ua/", 1), "all=2"));
    CHECK(!strcmp(jar("http://www.shop.com.ua/", 0), "all=2") && !*jar("https://evilshop.com.ua/", 0) && !*jar("https://other.com.ua/", 0));
    put("https://www.shop.com.ua/", "s=1; domain=com.ua", 0); put("https://a.com/", "s=1; domain=b.com", 0); put("https://a.github.io/", "s=1; domain=github.io", 0); CHECK(!*jar("https://other.com.ua/", 0) && !*jar("https://b.com/", 0) && !*jar("https://b.github.io/", 0));
    put("http://www.shop.com.ua/", "id=evil; path=/", 0); put("https://www.shop.com.ua/", "id=js; path=/", 1); CHECK(strstr(jar("https://www.shop.com.ua/", 0), "id=1"));      /* Secure і HttpOnly не підмінити */
    put("https://www.shop.com.ua/", "all=; domain=shop.com.ua; max-age=0", 0); put("https://www.shop.com.ua/", "old=1; expires=Wed, 21 Oct 2015 07:28:00 GMT", 0); put("https://www.shop.com.ua/", "new=1; expires=Wed, 21-Oct-2037 07:28:00 GMT", 0);
    CHECK(!strcmp(jar("https://www.shop.com.ua/", 0), "new=1; id=1")); put("https://x.y/", "a=b\r\nEvil: 1", 0); put("https://x.y/", "__Host-a=1; Secure; path=/; domain=x.y", 0); put("https://x.y/", "noequals", 0); CHECK(!*jar("https://x.y/", 0));
    CHECK(cookie_same_site("www.a.com.ua", "b.a.com.ua") && !cookie_same_site("a.com.ua", "b.com.ua") && cookie_same_site("a.com", "x.a.com") && !cookie_same_site("10.0.0.1", "11.0.0.1"));
    for (int i = 0; i < 1000; i++) { char v[80]; sprintf(v, "c%d=%d", i, i); put(i % 2 ? "http://many.com/" : "http://few.org/", v, 0); } CHECK(cookie_count() < 200 && strstr(jar("https://www.shop.com.ua/", 0), "id=1"));
    cookie_clear(); CHECK(!cookie_count());
    /* у запитах: Set-Cookie, переадресація після POST, чужі сайти */
    struct http_resp r; struct http_progress p = { 0, 0, 0, 0, 1 };
    cur = -1; nresp = 2; resp[0] = "HTTP/1.1 303 See Other\r\nSet-Cookie: s=42; Path=/\r\nset-cookie: k=v\r\nLocation: /in\r\n\r\n"; resp[1] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
    CHECK(!http_request("http://my.site/login", "application/x-www-form-urlencoded\na=1&b=2", "http://my.site/form?x", &r, &p) && r.len == 2); http_free(&r);
    CHECK(strstr(asked, "GET /in ") == asked && strstr(asked, "\r\nCookie: k=v; s=42\r\n") && !strstr(asked, "a=1"));
    cur = -1; nresp = 1; resp[0] = "HTTP/1.1 200 OK\r\nSet-Cookie: spy=1\r\nContent-Length: 0\r\n\r\n";
    p.cors = 1; CHECK(!http_request("http://my.site/get", 0, "https://page.site/a/b?c", &r, &p)); http_free(&r); CHECK(strstr(asked, "GET /get ") == asked && strstr(asked, "\r\nOrigin: https://page.site\r\n"));
    cur = -1; p.cors = 0; CHECK(!http_request("http://my.site/get", 0, "https://page.site/a", &r, &p)); http_free(&r); CHECK(!strstr(asked, "Origin"));
    cur = -1; CHECK(!http_request("http://my.site/p", "text/plain\nbody\nline", "http://my.site/form?x", &r, &p)); http_free(&r); CHECK(strstr(asked, "POST /p ") == asked && strstr(asked, "Content-Type: text/plain\r\nContent-Length: 9\r\nOrigin: http://my.site\r\n") && strstr(asked, "\r\n\r\nbody\nline"));
    cur = -1; CHECK(!http_request("http://my.site/p", 0, "http://evil.com/", &r, &p)); http_free(&r); CHECK(!strstr(asked, "Cookie:"));
    int c = cookie_count(); cur = -1; CHECK(!http_request("http://ads.net/", 0, "http://my.site/", &r, &p)); http_free(&r); CHECK(cookie_count() == c);
    for (int i = 0; i < 20000; i++) { char v[60]; int n = rand() % 59; for (int k = 0; k < n; k++) v[k] = "a=; ,domainpthexrsmg-0123:./\"D"[rand() % 31]; v[n] = 0; put("http://f.uz.ua/x/y?z", v, rand() % 2); }
    cookie_clear();
    printf("cookies, POST ok\n");
}

/* сторінка -> текст: '|' новий рядок, '||' абзац, {посилання} */
static void render(const struct page *p, char *o) {
    int link = -1;
    *o = 0;
    for (uint32_t i = 0; i < p->nruns; i++) {
        const struct hrun *r = &p->runs[i];
        if (r->link != link && link >= 0) strcat(o, "}");
        strcat(o, r->brk == 2 ? "||" : r->brk ? "|" : "");
        if (r->link != link && r->link >= 0) strcat(o, "{");
        link = r->link;
        strncat(o, p->text + r->off, r->len);
    }
    if (link >= 0) strcat(o, "}");
}
static void html1(const char *src, const char *cs, const char *want) {
    char o[4096];
    struct page *p = html_parse((const uint8_t *)src, (uint32_t)strlen(src), cs, 0);
    render(p, o);
    if (strcmp(o, want)) { printf("FAIL html: %s\n got: %s\nwant: %s\n", src, o, want); exit(1); }
    page_free(p);
}
static void html(void) {
    html1("<p>Hello,\n   <b>big</b>  world<p>two", 0, "Hello, big world||two");
    html1("<title>T &amp; t</title><script>if (a<b) x('<p>no');</script><style>p{}</style>text<!-- <b>no --> end", 0, "text end");
    html1("<a href='/x?a=1&amp;b=2'>link</a>, more", 0, "{link}, more");
    html1("see <a href=x>this</a> page", 0, "see {this} page");
    html1("<ul><li>a<li>b<ol><li>c</ol></ul>z", 0, "\xE2\x80\xA2 a|\xE2\x80\xA2 b|1. c||z");
    html1("1 < 2 & 3 &gt; 2 &unknown; &#1110;&#x456; &eacute;", 0, "1 < 2 & 3 > 2 &unknown; \xD1\x96\xD1\x96 e");
    html1("<h1>Head</h1>body<br>next<br><br>far", 0, "Head||body|next||far");
    html1("\xCF\xF0\xE8\xE2\xB3\xF2", "windows-1251", "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD1\x96\xD1\x82");
    html1("<meta charset=windows-1251>\xB3", 0, "\xD1\x96");
    html1("caf\xE9 \x93q\x94", 0, "cafe \"q\"");
    html1("\xE2\x80\x9Cquote\xE2\x80\x9D \xE2\x80\x93 \xF0\x9F\x98\x80 \xC4\x8D\xC5\xBE", 0, "\"quote\" - cz");
    html1("<table><tr><td>a<td>b<tr><td>c</table>", 0, "a  b|c");
    html1("<pre>\n a\n  b</pre>c", 0, " a\n  b||c");
    html1("<img alt='pic'><img><a href=x><img></a>", 0, "[pic]{[img]}");
    html1("<a title=\"a>b\" href=q>x</a>", 0, "{x}");
    html1("<title>never closed <body>shown", 0, "shown");
    html1("", 0, ""); html1("<", 0, "<"); html1("<a", 0, ""); html1("&", 0, "&"); html1("<!--", 0, "");

    const char *s = "<a href='/x?a=1&amp;b=2'>l</a>";
    struct page *p = html_parse((const uint8_t *)s, (uint32_t)strlen(s), 0, 0);
    CHECK(p->nlinks == 1 && !strcmp(p->lpool + p->links[0], "/x?a=1&b=2"));
    page_free(p);

    s = "<p>aaaa bbbb cccc dddddddddddddddddddddddd<h1>HHHH HHHH</h1>";
    p = html_parse((const uint8_t *)s, (uint32_t)strlen(s), 0, 0);
    struct layout l = { 0, 0, 0, 0 };
    page_layout(p, 80, &l);                                          /* 10 символів у рядку */
    CHECK(l.n == 7 && l.f[0].len == 9 && l.f[1].len == 4 && l.f[1].y == LINE_H && l.f[2].y == 2 * LINE_H && l.f[2].len == 10 && l.f[4].len == 4);
    CHECK(l.f[6].y - l.f[5].y == 2 * LINE_H);
    layout_free(&l); page_free(p);
    printf("html ok\n");
}

static void fuzz(void) {
    static const char *const bits[] = { "<p>", "<a href=\"", "\">", "</a>", "<ul>", "<li>", "</ul>", "<ol>", "<pre>", "</pre>", "<!--", "-->", "<script>", "</script>", "&#x", "&amp", ";", "<h1>",
        "\xD0", "\xE2\x82", "\xF0\x9F", "word ", "longlonglonglonglonglonglonglonglong", "\n", "\t", "<img alt='", "'", "<title>", "</title>", "<", ">", "=", "/", "<hr>", "<td>", "<input type=text value=", "\"", "&", "HTTP/1.1 200", "\r\n", "charset=" };
    for (int it = 0; it < 30000; it++) {
        uint32_t n = 0, cap = (uint32_t)rand() % 400;
        uint8_t *b = malloc(cap + 1);
        while (n < cap) {
            const char *t = bits[(uint32_t)rand() % (sizeof bits / sizeof bits[0])];
            uint32_t k = (uint32_t)strlen(t);
            if (rand() % 5 == 0) { b[n++] = (uint8_t)rand(); continue; }
            if (k > cap - n) k = cap - n;
            memcpy(b + n, t, k); n += k;
        }
        uint8_t *e = malloc(n ? n : 1); memcpy(e, b, n);
        static const char *const cs[] = { "", "windows-1251", "iso-8859-1", "utf-8" };
        struct page *p = html_parse(e, n, cs[rand() % 4], rand() % 8 == 0);
        struct layout l = { 0, 0, 0, 0 };
        for (int w = 8; w < 700; w = w * 3 + 5) {
            page_layout(p, w, &l);
            for (uint32_t i = 0; i < l.n; i++) {
                CHECK(l.f[i].off + l.f[i].len <= p->tlen && l.f[i].run < p->nruns);
                CHECK(!i || l.f[i].y >= l.f[i - 1].y);
            }
        }
        layout_free(&l); page_free(p); free(b);
        struct http_resp r; char loc[URL_MAX];
        memset(&r, 0, sizeof r);
        r.buf = e;
        if (n > 20 && rand() % 2) memcpy(e, "HTTP/1.1 200 OK\r\n", 17);
        if (!http_parse(&r, n, loc)) CHECK(r.body + r.len <= e + n);
        free(e);
    }
    printf("fuzz ok\n");
}

int main(void) { srand(3); urls(); http(); cookies(); html(); fuzz(); return 0; }
