/* Сховище cookies (RFC 6265, спрощено). Користується ним одна задача - "browser". */
#include "cookie.h"
#include "klib.h"
#include "mem.h"

#define MAX_COOKIES 400
#define PER_SITE    60
#define MAX_LEN     4096u
struct cookie { struct cookie *next; char *host, *path, *name, *val; int hostonly, secure, httponly; uint32_t exp; };      /* exp 0 - до вимкнення */
static struct cookie *jar;                                   /* найсвіжіші - спереду */

/* Публічні суфікси, під якими домени належать різним людям: спільного cookie на "com.ua" бути не може */
static int is_suffix(const char *h) {
    static const char *const two[] = { "com", "net", "org", "gov", "edu", "mil", "int", "co", "ac", "or", "ne", "go", "in", "biz", "info", "name", "kiev", "kyiv", "lviv", "od", "odesa", "odessa", "dp", "dnipro", "kh", "kharkiv", "kharkov", "zp", "lg", "dn", "donetsk", "te", "ternopil", "if", "vn", "vinnica", "zt", "pl", "poltava", "sumy", "rv", "rovno", "rivne", "lutsk", "volyn", "uz", "uzhgorod", "cv", "ck", "cherkassy", "cn", "chernigov", "km", "khmelnitskiy", "mk", "nikolaev", "mykolaiv", "ks", "kherson", "kr", "ks", "crimea", "sebastopol", "pp" };
    static const char *const other[] = { "github.io", "gitlab.io", "herokuapp.com", "blogspot.com", "vercel.app", "netlify.app", "pages.dev", "workers.dev", "web.app", "firebaseapp.com", "appspot.com", "cloudfront.net", "azurewebsites.net", "s3.amazonaws.com" };
    const char *dot = 0; int n = 0;
    for (const char *c = h; *c; c++) if (*c == '.') { n++; dot = c; }
    if (!n) return 1;
    for (uint32_t i = 0; i < sizeof other / sizeof other[0]; i++) if (ks_eq(h, other[i])) return 1;
    if (n == 1 && strlen(dot + 1) == 2) for (uint32_t i = 0; i < sizeof two / sizeof two[0]; i++) if (strlen(two[i]) == (size_t)(dot - h) && ks_ieqn(h, two[i], (uint32_t)(dot - h))) return 1;
    return 0;
}
static int is_ip(const char *h) { for (; *h; h++) if ((*h < '0' || *h > '9') && *h != '.') return 0; return 1; }
static const char *site(const char *h) {                     /* суфікс + ще одна частина */
    if (is_ip(h)) return h;
    const char *r = h;
    for (const char *c = h; *c; c++) if (*c == '.') { if (is_suffix(c + 1)) return r; r = c + 1; }
    return r;
}
int cookie_same_site(const char *a, const char *b) { return ks_eq(site(a), site(b)); }
static int in_domain(const char *h, const char *d) {         /* h - сам d або його піддомен */
    size_t n = strlen(h), k = strlen(d);
    return ks_eq(h, d) || (!is_ip(h) && n > k && h[n - k - 1] == '.' && ks_eq(h + n - k, d));
}

static int number(const char **s) { int v = 0; while (**s >= '0' && **s <= '9') { if (v < 100000) v = v * 10 + **s - '0'; ++*s; } return v; }
static uint32_t date(const char *s, const char *e) {         /* "Wed, 21 Oct 2026 07:28:00 GMT", "21-Oct-26 ..."; 0 = незрозуміла */
    static const char mon[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    int d = 0, m = 0, y = -1, h = -1, mi = 0, se = 0;
    while (s < e) {
        if (*s >= '0' && *s <= '9') {
            int v = number(&s);
            if (*s == ':' && h < 0) { h = v; s++; mi = number(&s); if (*s == ':') { s++; se = number(&s); } }
            else if (!d && v >= 1 && v <= 31) d = v;
            else if (y < 0) y = v < 70 ? v + 2000 : v < 100 ? v + 1900 : v;
        } else if (ks_lower(*s) >= 'a' && ks_lower(*s) <= 'z') {
            for (int i = 0; i < 12 && !m; i++) if (ks_ieqn(s, mon + i * 3, 3)) m = i + 1;
            while (s < e && ks_lower(*s) >= 'a' && ks_lower(*s) <= 'z') s++;
        } else s++;
    }
    if (!d || !m || y < 1601 || h < 0 || h > 23 || mi > 59 || se > 59) return 0;
    int64_t t = ks_days_from_civil(y, m, d) * 86400 + h * 3600 + mi * 60 + se;
    return t < 1 ? 1 : t > 0xFFFFFFFFll ? 0xFFFFFFFFu : (uint32_t)t;
}
static void drop(struct cookie **q) { struct cookie *c = *q; *q = c->next; kfree(c); }
static void expire(uint32_t now) { for (struct cookie **q = &jar; *q;) if ((*q)->exp && (*q)->exp <= now) drop(q); else q = &(*q)->next; }
static int ws(char c) { return c == ' ' || c == '\t'; }

void cookie_set(const struct url *u, const char *v, uint32_t vn, int script, uint32_t now) {
    const char *e = v + vn, *p = v, *eq = 0;
    if (vn > MAX_LEN) return;
    for (const char *c = v; c < e; c++) if ((uint8_t)*c < 32 && *c != '\t') return;      /* зламало б рядок запиту */
    while (p < e && *p != ';') { if (*p == '=' && !eq) eq = p; p++; }
    const char *n0 = v, *n1 = eq, *v0 = eq ? eq + 1 : 0, *v1 = p;
    if (!eq) return;
    while (n0 < n1 && ws(*n0)) n0++;
    while (n1 > n0 && ws(n1[-1])) n1--;
    while (v0 < v1 && ws(*v0)) v0++;
    while (v1 > v0 && ws(v1[-1])) v1--;
    if (n0 == n1) return;
    char dom[128] = "", path[256] = ""; int secure = 0, httponly = 0, gone = 0, age = 0; uint32_t exp = 0;
    while (p < e) {                                          /* ; ім'я=значення */
        const char *a = p + 1, *q = a, *b;
        while (a < e && ws(*a)) a++;
        for (q = a; q < e && *q != ';' && *q != '='; q++) { }
        uint32_t an = (uint32_t)(q - a);
        b = q < e && *q == '=' ? q + 1 : q;
        for (p = b; p < e && *p != ';'; p++) { }
        const char *be = p;
        while (b < be && ws(*b)) b++;
        while (be > b && ws(be[-1])) be--;
        while (an && ws(a[an - 1])) an--;
        if (an == 6 && ks_ieqn(a, "secure", 6)) secure = 1;
        else if (an == 8 && ks_ieqn(a, "httponly", 8)) httponly = 1;
        else if (an == 7 && ks_ieqn(a, "expires", 7)) { if (!age) { uint32_t t = date(b, be); if (t) { exp = t; gone = t <= now; } } }
        else if (an == 7 && ks_ieqn(a, "max-age", 7)) {
            uint32_t s = 0; int neg = b < be && *b == '-';
            for (const char *c = b + neg; c < be && *c >= '0' && *c <= '9'; c++) if (s < 100000000) s = s * 10 + (uint32_t)(*c - '0');
            age = 1; gone = neg || !s; exp = s > 34560000 ? now + 34560000 : now + s;
        } else if (an == 6 && ks_ieqn(a, "domain", 6)) { if (b < be && *b == '.') b++; if ((uint32_t)(be - b) >= sizeof dom) return; uint32_t i = 0; for (; b < be; b++) dom[i++] = ks_lower(*b); dom[i] = 0; }
        else if (an == 4 && ks_ieqn(a, "path", 4) && b < be && *b == '/' && (uint32_t)(be - b) < sizeof path) { memcpy(path, b, (size_t)(be - b)); path[be - b] = 0; }
    }
    int hostonly = !dom[0];
    if (dom[0]) {
        if (!in_domain(u->host, dom)) return;                /* чужий домен */
        if (is_suffix(dom)) { if (!ks_eq(dom, u->host)) return; hostonly = 1; }
    } else ks_cpy(dom, u->host, sizeof dom);
    if ((secure && !u->https) || (script && httponly)) return;
    if (!path[0]) {                                          /* каталог поточної адреси */
        uint32_t k = 0, last = 0;
        for (; u->path[k] && u->path[k] != '?' && k < sizeof path - 1; k++) if (u->path[k] == '/') last = k;
        memcpy(path, u->path, last); path[last] = 0;
        if (!last) ks_cpy(path, "/", sizeof path);
    }
    uint32_t nn = (uint32_t)(n1 - n0), vl = (uint32_t)(v1 - v0), dn = (uint32_t)strlen(dom), pn = (uint32_t)strlen(path);
    if (nn >= 7 && ks_ieqn(n0, "__Host-", 7) && (!secure || !hostonly || !ks_eq(path, "/"))) return;
    if (nn >= 9 && ks_ieqn(n0, "__Secure-", 9) && !secure) return;
    int all = 0, mine = 0;
    for (struct cookie **q = &jar; *q;) {
        struct cookie *c = *q;
        if (strlen(c->name) == nn && !memcmp(c->name, n0, nn) && ks_eq(c->host, dom) && ks_eq(c->path, path)) {
            if ((script && c->httponly) || (c->secure && !u->https)) return;      /* скрипт або незахищений канал не підміняє чужого */
            drop(q);
            continue;
        }
        q = &c->next;
    }
    if (gone) return;
    for (struct cookie **q = &jar; *q;) {                    /* межі: на сайт і загалом; зайвими стають найдавніші */
        mine += cookie_same_site((*q)->host, dom); all++;
        if (all >= MAX_COOKIES || (mine >= PER_SITE && cookie_same_site((*q)->host, dom))) drop(q); else q = &(*q)->next;
    }
    struct cookie *c = kmalloc((uint32_t)sizeof *c + nn + vl + dn + pn + 4);
    if (!c) return;
    memset(c, 0, sizeof *c);
    char *s = (char *)(c + 1);
    c->name = s; memcpy(s, n0, nn); s[nn] = 0; s += nn + 1;
    c->val = s; memcpy(s, v0, vl); s[vl] = 0; s += vl + 1;
    c->host = s; memcpy(s, dom, dn + 1); s += dn + 1;
    c->path = s; memcpy(s, path, pn + 1);
    c->hostonly = hostonly; c->secure = secure; c->httponly = httponly; c->exp = exp;
    c->next = jar; jar = c;
}
void cookie_get(const struct url *u, int script, uint32_t now, char *o, uint32_t max) {
    uint32_t n = 0;
    o[0] = 0;
    expire(now);
    for (const struct cookie *c = jar; c; c = c->next) {
        uint32_t pn = (uint32_t)strlen(c->path), a = (uint32_t)strlen(c->name), b = (uint32_t)strlen(c->val);
        if (c->hostonly ? !ks_eq(u->host, c->host) : !in_domain(u->host, c->host)) continue;
        if ((c->secure && !u->https) || (c->httponly && script)) continue;
        if (strlen(u->path) < pn || memcmp(u->path, c->path, pn) || (c->path[pn - 1] != '/' && u->path[pn] && u->path[pn] != '/' && u->path[pn] != '?')) continue;
        if (n + a + b + 4 > max) continue;
        if (n) { o[n++] = ';'; o[n++] = ' '; }
        memcpy(o + n, c->name, a); n += a; o[n++] = '='; memcpy(o + n, c->val, b); n += b; o[n] = 0;
    }
}
int cookie_count(void) { int n = 0; for (const struct cookie *c = jar; c; c = c->next) n++; return n; }
void cookie_clear(void) { while (jar) drop(&jar); }
