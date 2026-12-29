/* Адреси: розбір і складання відносних посилань (RFC 3986, спрощено). */
#include "http.h"
#include "klib.h"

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
