/* FAT32 (а також FAT12 і FAT16): читання, запис, форматування. Довгі імена - записи VFAT в UTF-16.
 *
 * Надійність: новий вміст файлу спершу пишеться у вільні кластери, потім однією дією міняється запис каталогу,
 * і лише тоді звільняються старі кластери. Перед першою зміною том позначаємо "брудним", після - знову справним:
 * якщо живлення зникне посередині, Windows сама запропонує перевірити диск. */
#include "vol.h"
#include "mem.h"
#include "klib.h"

int64_t (*vol_clock)(void);

#define WIN 8u                                    /* вікно таблиці FAT у пам'яті: 8 секторів */
struct fat {
    int bits;                                     /* 12, 16, 32 */
    uint32_t spc, clusters, root;                 /* секторів по 512 у кластері; кількість кластерів; перший кластер кореня (FAT32) */
    uint64_t fat, data, rdir; uint32_t fatsz, nfat, rsec, info;      /* сектори; rdir, rsec - корінь фіксованого розміру (FAT12/16) */
    int one;                                      /* дзеркала FAT вимкнено: працюємо лише з активною */
    uint8_t win[WIN * 512]; uint64_t wat; int wset, wdirty;      /* вікно: номер першого сектора у FAT */
    uint32_t next; int64_t avail;                 /* звідки шукати вільний кластер; вільних кластерів (-1 - ще не рахували) */
    int open;                                     /* том позначено "брудним" нами */
    uint32_t hf, hi, hc;                          /* підказка: у ланцюжку hf кластер номер hi - це hc */
};
#define ENT 32u
enum { A_RO = 1, A_HID = 2, A_SYS = 4, A_VOL = 8, A_DIR = 16, A_ARC = 32, A_LFN = 15 };

/* ================= таблиця FAT ================= */
static int win_flush(struct vol *v) {
    struct fat *f = v->p;
    if (!f->wdirty) return 0;
    uint32_t n = f->fatsz - f->wat < WIN ? (uint32_t)(f->fatsz - f->wat) : WIN;
    for (uint32_t k = 0; k < (f->one ? 1 : f->nfat); k++) if (blk_write(&v->b, f->fat + (uint64_t)k * f->fatsz + f->wat, n, f->win)) return FS_EIO;
    f->wdirty = 0;
    return 0;
}
static uint8_t *win_byte(struct vol *v, uint32_t off) {      /* байт таблиці; 0 = помилка диска */
    struct fat *f = v->p;
    uint64_t at = off / 512 / WIN * WIN;
    if (!f->wset || f->wat != at) {
        if (win_flush(v)) return 0;
        uint32_t n = f->fatsz - at < WIN ? (uint32_t)(f->fatsz - at) : WIN;
        f->wset = 0;
        if (blk_read(&v->b, f->fat + at, n, f->win)) return 0;
        f->wat = at; f->wset = 1;
    }
    return f->win + (off - at * 512);
}
#define BAD 0xFFFFFFFFu                           /* помилка диска */
#define EOC 0x0FFFFFF8u                           /* від цього значення - кінець ланцюжка (зведено до вигляду FAT32) */
static uint32_t get(struct vol *v, uint32_t c) {
    struct fat *f = v->p; uint8_t *p;
    if (f->bits == 12) {
        uint8_t *q; uint32_t a, o = c + c / 2;
        if (!(p = win_byte(v, o))) return BAD;
        a = *p;
        if (!(q = win_byte(v, o + 1))) return BAD;
        a |= (uint32_t)*q << 8; a = c & 1 ? a >> 4 : a & 0xFFF;
        return a >= 0xFF7 ? a | 0x0FFFF000u : a;
    }
    if (!(p = win_byte(v, c * (uint32_t)(f->bits / 8)))) return BAD;
    if (f->bits == 16) { uint32_t a = le16(p); return a >= 0xFFF7 ? a | 0x0FFF0000u : a; }
    return le32(p) & 0x0FFFFFFF;
}
static int put(struct vol *v, uint32_t c, uint32_t x) {
    struct fat *f = v->p; uint8_t *p;
    if (f->bits == 12) {
        for (uint32_t k = 0, o = c + c / 2; k < 2; k++) {
            if (!(p = win_byte(v, o + k))) return FS_EIO;
            uint32_t m = c & 1 ? (k ? 0xFFu : 0xF0u) : (k ? 0x0Fu : 0xFFu), y = c & 1 ? (k ? x >> 4 : x << 4) : (k ? x >> 8 : x);
            *p = (uint8_t)((*p & ~m) | (y & m)); f->wdirty = 1;
        }
        return 0;
    }
    if (!(p = win_byte(v, c * (uint32_t)(f->bits / 8)))) return FS_EIO;
    if (f->bits == 16) wle16(p, x); else wle32(p, (le32(p) & 0xF0000000u) | (x & 0x0FFFFFFF));
    f->wdirty = 1;
    return 0;
}
static int good(const struct fat *f, uint32_t c) { return c >= 2 && c < f->clusters + 2; }
static uint64_t lba_of(const struct fat *f, uint32_t c) { return f->data + (uint64_t)(c - 2) * f->spc; }

/* i-й кластер ланцюжка, що починається з c; 0 = ланцюжок коротший, BAD = помилка */
static uint32_t nth(struct vol *v, uint32_t c, uint32_t i) {
    struct fat *f = v->p; uint32_t k = 0, first = c;
    if (f->hf == c && f->hi <= i && f->hc) { k = f->hi; c = f->hc; }
    for (; k < i; k++) {
        if (!good(f, c)) return c >= EOC ? 0 : BAD;
        c = get(v, c);
        if (c == BAD) return BAD;
    }
    if (!good(f, c)) return c >= EOC ? 0 : BAD;       /* петля безпечна: рахуємо не більше, ніж просили */
    f->hf = first; f->hi = i; f->hc = c;
    return c;
}
static int touch(struct vol *v) {                     /* перед першою зміною: том "брудний" */
    struct fat *f = v->p;
    if (f->open) return 0;
    f->open = 1;
    if (v->unclean || f->bits == 12) return 0;        /* чужу позначку не знімаємо й не ставимо вдруге */
    uint32_t a = get(v, 1);
    if (a == BAD || put(v, 1, a & (f->bits == 32 ? 0x07FFFFFFu : 0x7FFFu)) || win_flush(v) || blk_flush(&v->b)) return FS_EIO;
    return 0;
}
static uint32_t grab(struct vol *v, uint32_t prev) {      /* новий кластер у кінець ланцюжка; 0 = немає місця, BAD = помилка */
    struct fat *f = v->p;
    uint32_t c = prev && good(f, prev + 1) ? prev + 1 : f->next;      /* підряд - щоб файл читався одним зверненням */
    for (uint32_t k = 0; k < f->clusters; k++, c++) {
        if (!good(f, c)) c = 2;
        uint32_t a = get(v, c);
        if (a == BAD) return BAD;
        if (a) continue;
        if (put(v, c, 0x0FFFFFFF) || (prev && put(v, prev, c))) return BAD;
        f->next = c + 1;
        if (f->avail > 0) f->avail--;
        return c;
    }
    return 0;
}
static int drop(struct vol *v, uint32_t c) {              /* звільнити ланцюжок */
    struct fat *f = v->p;
    f->hc = 0;
    for (uint32_t k = 0; good(f, c) && k <= f->clusters; k++) {
        uint32_t n = get(v, c);
        if (n == BAD || put(v, c, 0)) return FS_EIO;
        if (f->avail >= 0) f->avail++;
        if (c < f->next) f->next = c;
        if (!n) break;                                    /* уже вільний: ланцюжки перетнулись */
        c = n;
    }
    return 0;
}

/* ================= каталоги ================= */
/* Зсув запису i каталогу dir від початку тому, байти; 0 = каталог скінчився, 1 = помилка */
static uint64_t ent_at(struct vol *v, uint64_t dir, uint32_t i) {
    struct fat *f = v->p;
    if (!dir) return i / (512 / ENT) < f->rsec ? f->rdir * 512 + i * ENT : 0;      /* корінь FAT12/16 */
    uint32_t per = f->spc * 512 / ENT;
    if (i >= 65536u * 2) return 0;
    uint32_t c = nth(v, (uint32_t)dir, i / per);
    return c == BAD ? 1 : c ? lba_of(f, c) * 512 + i % per * ENT : 0;
}
static uint8_t sum_of(const uint8_t *s) { uint8_t a = 0; for (int i = 0; i < 11; i++) a = (uint8_t)((a >> 1) + (a << 7) + s[i]); return a; }
static const uint16_t cp866_80[] = {                          /* F0..FF: решта - підряд */
    0x0401, 0x0451, 0x0404, 0x0454, 0x0407, 0x0457, 0x040E, 0x045E, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x2116, 0x00A4, 0x25A0, 0x00A0 };
static uint16_t oem(uint8_t c) { return c < 0x80 ? c : c < 0xB0 ? (uint16_t)(0x410 + c - 0x80) : c >= 0xE0 && c < 0xF0 ? (uint16_t)(0x440 + c - 0xE0) : c >= 0xF0 ? cp866_80[c - 0xF0] : '_'; }
static int short_name(const uint8_t *e, uint16_t *o) {        /* "ФАЙЛ    TXT" -> файл.txt; байт 12: частини малими літерами (так пише Windows) */
    int n = 0;
    for (int part = 0; part < 2; part++) {
        int a = part ? 8 : 0, b = part ? 11 : 8;
        while (b > a && e[b - 1] == ' ') b--;
        if (part && b > a) o[n++] = '.';
        for (int i = a; i < b; i++) {
            uint16_t c = oem(!i && e[0] == 5 ? 0xE5 : e[i]);
            if (e[12] & (part ? 0x10 : 8)) c = c >= 'A' && c <= 'Z' ? (uint16_t)(c + 32) : c;
            o[n++] = c;
        }
    }
    return n;
}
static int64_t from_dos(uint32_t d, uint32_t t) {
    if (!d) return 0;
    int m = (int)(d >> 5 & 15);
    return ks_days_from_civil((int)(d >> 9) + 1980, m < 1 ? 1 : m, (int)(d & 31)) * 86400 + (int64_t)(t >> 11) * 3600 + (t >> 5 & 63) * 60 + (t & 31) * 2;
}
static uint32_t to_dos(void) {                                /* дата << 16 | час */
    int64_t t = vol_clock ? vol_clock() : 0, z = t / 86400 + 719468;
    if (t < 315532800) return 0x21u << 16;                    /* до 1980 року: 1.01.1980 */
    int64_t era = z / 146097; uint32_t doe = (uint32_t)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint32_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153, day = doy - (153 * mp + 2) / 5 + 1, mon = mp < 10 ? mp + 3 : mp - 9;
    uint32_t y = yoe + (uint32_t)era * 400 + (mon <= 2), s = (uint32_t)(t % 86400);
    return ((y - 1980) << 9 | mon << 5 | day) << 16 | (s / 3600) << 11 | (s / 60 % 60) << 5 | (s % 60) / 2;
}
struct walk { uint16_t name[261]; int len; struct vnode n; const uint8_t *raw; };
/* Обійти каталог. f: 1 = досить. Для вільних записів і міток f не викликається */
static int walk(struct vol *v, uint64_t dir, int (*f)(void *u, struct walk *w), void *u) {
    struct walk *w = kmalloc(sizeof *w);
    uint8_t e[ENT]; int need = 0, sum = 0, total = 0; uint32_t from = 0;
    if (!w) return FS_ENOMEM;
    int r = 0;
    for (uint32_t i = 0;; i++) {
        uint64_t at = ent_at(v, dir, i);
        if (at == 1 || (at && blk_bytes(&v->b, at, e, ENT))) { r = FS_EIO; break; }
        if (!at || !e[0]) break;
        if (e[0] == 0xE5) { need = 0; total = 0; continue; }
        if ((e[11] & 63) == A_LFN) {                          /* шматок довгого імені; лежать від останнього до першого */
            int q = e[0] & 31;
            if (e[0] & 0x40) { need = total = q; sum = e[13]; from = i; }
            else if (!total || q != need || e[13] != sum) { need = total = 0; continue; }
            if (q < 1 || q > 20) { need = total = 0; continue; }
            for (int k = 0; k < 13; k++) w->name[(q - 1) * 13 + k] = (uint16_t)le16(e + (k < 5 ? 1 + 2 * k : k < 11 ? 14 + 2 * (k - 5) : 28 + 2 * (k - 11)));
            need = q - 1;
            continue;
        }
        int lfn = total && !need && sum_of(e) == sum;
        if (!lfn) from = i;
        w->len = 0;
        if (lfn) while (w->len < total * 13 && w->name[w->len]) w->len++;
        if (!w->len) w->len = short_name(e, w->name);
        need = total = 0;
        if ((e[11] & A_VOL) || e[0] == '.') continue;         /* мітка тому, "." і ".." */
        memset(&w->n, 0, sizeof w->n);
        w->n.type = e[11] & A_DIR ? FS_DIR : FS_FILE; w->n.ro = v->ro || (e[11] & A_RO);
        w->n.id = le16(e + 26) | (((struct fat *)v->p)->bits == 32 ? le16(e + 20) << 16 : 0);
        w->n.size = w->n.was = e[11] & A_DIR ? 0 : le32(e + 28); w->n.mtime = from_dos(le16(e + 24), le16(e + 22));
        w->n.dir = dir; w->n.ent = from; w->n.nent = i - from + 1; w->raw = e;
        if (f(u, w)) break;
    }
    kfree(w);
    return r;
}
struct lister { vlist_cb f; void *u; char name[800]; };
static int list_cb(void *u, struct walk *w) {
    struct lister *l = u;
    if (u16_to_utf8((const uint8_t *)w->name, w->len, l->name, sizeof l->name) < 1) return 0;
    return l->f(l->u, l->name, &w->n);
}
static int fat_list(struct vol *v, const struct vnode *d, vlist_cb f, void *u) {
    struct lister *l = kmalloc(sizeof *l);
    if (!l) return FS_ENOMEM;
    l->f = f; l->u = u;
    int r = walk(v, d->id, list_cb, l);
    kfree(l);
    return r;
}
struct finder { uint16_t name[256]; int len, hit; const uint8_t *sfn; struct vnode *out; };
static int same(const uint16_t *a, int na, const uint16_t *b, int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; i++) if (u16_upper(a[i]) != u16_upper(b[i])) return 0;
    return 1;
}
static int find_cb(void *u, struct walk *w) {
    struct finder *q = u; uint16_t s[13];
    if (q->sfn) q->hit = !memcmp(w->raw, q->sfn, 11);         /* чи зайняте коротке ім'я */
    else q->hit = same(w->name, w->len, q->name, q->len) || same(s, short_name(w->raw, s), q->name, q->len);
    if (q->hit && q->out) *q->out = w->n;
    return q->hit;
}
static int fat_find(struct vol *v, const struct vnode *d, const char *name, struct vnode *out) {
    struct finder *q = kmalloc(sizeof *q);
    if (!q) return FS_ENOMEM;
    q->len = utf8_to_u16(name, q->name, 256); q->hit = 0; q->sfn = 0; q->out = out;
    int r = q->len < 1 ? FS_ENOENT : walk(v, d->id, find_cb, q);
    if (!r && !q->hit) r = FS_ENOENT;
    kfree(q);
    return r;
}

/* ---- нове ім'я ---- */
static int plain(uint16_t c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || (c < 128 && c > 32 && ((c == '-') | (c == '_') | (c == '~') | (c == '!') | (c == '#') | (c == '$') | (c == '%') | (c == '&') | (c == '(') | (c == ')') | (c == '@') | (c == '^') | (c == '{') | (c == '}') | (c == '\'') | (c == '`'))); }
static int bad_name(const uint16_t *s, int n) {
    if (n < 1 || n > 255 || s[n - 1] == ' ' || s[n - 1] == '.') return 1;
    for (int i = 0; i < n; i++) { uint16_t c = s[i]; if (c < 32 || c == '"' || c == '*' || c == '/' || c == ':' || c == '<' || c == '>' || c == '?' || c == '\\' || c == '|' || c == 127) return 1; }
    return 0;
}
/* Коротке ім'я 8.3 для довгого. Повертає 1, якщо воно точне і довгий запис не потрібен */
static int make_short(const uint16_t *s, int n, uint8_t *o, int *lossy) {
    int dot = -1, exact = 1, k = 0, from = 0;
    memset(o, ' ', 11);
    while (from < n && s[from] == '.') { from++; exact = 0; }
    for (int i = n - 1; i > from; i--) if (s[i] == '.') { dot = i; break; }
    *lossy = !exact;
    for (int i = from; i < (dot < 0 ? n : dot); i++) {
        uint16_t c = s[i], up = c >= 'a' && c <= 'z' ? (uint16_t)(c - 32) : c;
        if (c == ' ' || c == '.') { *lossy = 1; exact = 0; continue; }
        if (up != c) exact = 0;
        if (!plain(up)) { up = '_'; *lossy = 1; exact = 0; }
        if (k < 8) o[k++] = (uint8_t)up; else { *lossy = 1; exact = 0; }
    }
    if (!k) { o[k++] = '_'; *lossy = 1; exact = 0; }
    for (int i = dot + 1, q = 0; dot >= 0 && i < n; i++) {
        uint16_t c = s[i], up = c >= 'a' && c <= 'z' ? (uint16_t)(c - 32) : c;
        if (c == ' ') { *lossy = 1; exact = 0; continue; }
        if (up != c) exact = 0;
        if (!plain(up)) { up = '_'; *lossy = 1; exact = 0; }
        if (q < 3) o[8 + q++] = (uint8_t)up; else { *lossy = 1; exact = 0; }
    }
    return exact;
}
static int taken(struct vol *v, uint64_t dir, const uint8_t *sfn) {      /* 1 так, 0 ні, <0 помилка */
    struct finder q; memset(&q, 0, sizeof q);
    q.sfn = sfn;
    int r = walk(v, dir, find_cb, &q);
    return r ? r : q.hit;
}
static int unique_short(struct vol *v, uint64_t dir, const uint16_t *name, int n, uint8_t *o, int lossy) {
    uint8_t base[11]; int r, len = 8;
    if (!lossy) { if ((r = taken(v, dir, o)) <= 0) return r; }
    memcpy(base, o, 11);
    while (len > 1 && base[len - 1] == ' ') len--;
    uint32_t h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ name[i]) * 16777619u;
    for (uint32_t k = 1; k < 200; k++) {                      /* ІМ'Я~1 .. ~4, далі - з хешем, щоб не перебирати тисячі схожих */
        char t[9]; int tl = 0, keep = len;
        if (k > 4) { static const char hx[] = "0123456789ABCDEF"; uint32_t x = h + k * 40503u; for (int i = 12; i >= 0; i -= 4) t[tl++] = hx[x >> i & 15]; if (keep > 2) keep = 2; }
        t[tl++] = '~'; t[tl++] = (char)('0' + (k <= 4 ? k : 1));
        if (keep > 8 - tl) keep = 8 - tl;
        memset(o, ' ', 8); memcpy(o, base, (uint32_t)keep); memcpy(o + keep, t, (uint32_t)tl);
        if ((r = taken(v, dir, o)) <= 0) return r;
    }
    return FS_ENOSPC;
}
static int fat_create(struct vol *v, const struct vnode *d, const char *name, int type, struct vnode *out) {
    struct fat *f = v->p; uint16_t *u = kmalloc(256 * 2 + 32); uint8_t sfn[11], e[ENT]; int lossy, r;
    if (!u) return FS_ENOMEM;
    int n = utf8_to_u16(name, u, 256);
    if (n < 0 || bad_name(u, n)) { kfree(u); return FS_EINVAL; }
    r = fat_find(v, d, name, 0);
    if (r != FS_ENOENT) { kfree(u); return r ? r : FS_EEXIST; }
    int exact = make_short(u, n, sfn, &lossy), parts = exact ? 0 : (n + 12) / 13;
    if ((r = unique_short(v, d->id, u, n, sfn, lossy)) || (r = touch(v))) { kfree(u); return r; }
    /* знайти parts + 1 вільних записів підряд; за потреби - доростити каталог */
    uint32_t run = 0, i = 0, at0 = 0, c = 0;
    int end = 0;
    for (r = 0; run < (uint32_t)parts + 1; i++) {
        uint64_t at = ent_at(v, d->id, i);
        if (at == 1) { r = FS_EIO; break; }
        if (!at) {
            uint32_t per = f->spc * 512 / ENT;
            if (!d->id || i >= 65536) { r = FS_ENOSPC; break; }
            c = nth(v, (uint32_t)d->id, i / per - 1);
            c = c == BAD || !c ? BAD : grab(v, c);
            if (!c || c == BAD) { r = c ? FS_EIO : FS_ENOSPC; break; }
            if (blk_zero(&v->b, lba_of(f, c), f->spc)) { r = FS_EIO; break; }
            end = 1; i--;
            continue;
        }
        if (!end && blk_bytes(&v->b, at, e, 1)) { r = FS_EIO; break; }
        if (end || !e[0] || e[0] == 0xE5) { if (!run++) at0 = i; if (!e[0]) end = 1; } else run = 0;
    }
    uint32_t dc = 0;
    if (!r && type == FS_DIR) {                               /* новий каталог: кластер із "." і ".." */
        uint32_t t = to_dos();
        dc = grab(v, 0);
        if (!dc || dc == BAD) r = dc ? FS_EIO : FS_ENOSPC;
        else if (blk_zero(&v->b, lba_of(f, dc), f->spc)) r = FS_EIO;
        else for (uint32_t k = 0; k < 2 && !r; k++) {
            uint32_t to = k ? (f->bits == 32 && d->id == f->root ? 0 : (uint32_t)d->id) : dc;
            memset(e, 0, ENT); memset(e, ' ', 11); memset(e, '.', k + 1);
            e[11] = A_DIR; wle16(e + 26, to); wle16(e + 20, f->bits == 32 ? to >> 16 : 0);
            wle16(e + 14, t); wle16(e + 16, t >> 16); wle16(e + 18, t >> 16); wle16(e + 22, t); wle16(e + 24, t >> 16);
            if (blk_put(&v->b, lba_of(f, dc) * 512 + k * ENT, e, ENT)) r = FS_EIO;
        }
    }
    if (!r && win_flush(v)) r = FS_EIO;
    for (int q = parts; q > 0 && !r; q--) {
        memset(e, 0, ENT);
        e[0] = (uint8_t)(q | (q == parts ? 0x40 : 0)); e[11] = A_LFN; e[13] = sum_of(sfn);
        for (int k = 0; k < 13; k++) { int p = (q - 1) * 13 + k; wle16(e + (k < 5 ? 1 + 2 * k : k < 11 ? 14 + 2 * (k - 5) : 28 + 2 * (k - 11)), p < n ? u[p] : p == n ? 0 : 0xFFFF); }
        uint64_t at = ent_at(v, d->id, at0 + (uint32_t)(parts - q));
        if (at < 2 || blk_put(&v->b, at, e, ENT)) r = FS_EIO;
    }
    if (!r) {
        uint32_t t = to_dos();
        memset(e, 0, ENT);
        memcpy(e, sfn, 11); e[11] = type == FS_DIR ? A_DIR : A_ARC; wle16(e + 26, dc); wle16(e + 20, f->bits == 32 ? dc >> 16 : 0);
        wle16(e + 14, t); wle16(e + 16, t >> 16); wle16(e + 18, t >> 16); wle16(e + 22, t); wle16(e + 24, t >> 16);
        uint64_t at = ent_at(v, d->id, at0 + (uint32_t)parts);
        if (at < 2 || blk_put(&v->b, at, e, ENT)) r = FS_EIO;
        if (out) { memset(out, 0, sizeof *out); out->type = (uint8_t)type; out->id = dc; out->dir = d->id; out->ent = at0; out->nent = (uint32_t)parts + 1; }
    } else if (dc && dc != BAD) drop(v, dc);
    kfree(u);
    return r;
}

/* ================= вміст ================= */
static int fat_read(struct vol *v, struct vnode *n, uint64_t off, void *buf, uint32_t len) {
    struct fat *f = v->p; uint8_t *o = buf; uint32_t cb = f->spc * 512, done = 0;
    if (n->type != FS_FILE) return FS_EISDIR;
    if (off >= n->size) return 0;
    if (len > n->size - off) len = (uint32_t)(n->size - off);
    if (len > 0x40000000u) len = 0x40000000u;
    while (done < len) {
        uint32_t i = (uint32_t)(off / cb), in = (uint32_t)(off % cb), c = nth(v, (uint32_t)n->id, i), run = 1, last = c;
        if (!c || c == BAD) return FS_ECORRUPT;
        while (run * cb - in < len - done && run < 2048) { uint32_t x = get(v, last); if (x != last + 1 || !good(f, x)) break; last = x; run++; }      /* сусідні кластери - одним зверненням */
        uint32_t k = run * cb - in < len - done ? run * cb - in : len - done;
        if (blk_bytes(&v->b, lba_of(f, c) * 512 + in, o + done, k)) return FS_EIO;
        if (run > 1) { f->hf = (uint32_t)n->id; f->hi = i + run - 1; f->hc = last; }
        done += k; off += k;
    }
    return (int)done;
}
static int fat_write(struct vol *v, struct vnode *n, const void *buf, uint32_t len) {      /* дописати в кінець */
    struct fat *f = v->p; const uint8_t *p = buf; uint32_t cb = f->spc * 512;
    if (n->type != FS_FILE) return FS_EISDIR;
    if (n->size + len > 0xFFFFFFFFull) return FS_ETOOBIG;     /* межа FAT: 4 ГБ на файл */
    int r = touch(v);
    if (r) return r;
    n->touched = 1;
    while (len) {
        uint32_t in = (uint32_t)(n->size % cb), c, first, run = 1;
        if (in) { if (!(c = nth(v, (uint32_t)n->id, (uint32_t)(n->size / cb))) || c == BAD) return FS_ECORRUPT; first = c; }
        else {
            uint32_t prev = n->size ? nth(v, (uint32_t)n->id, (uint32_t)(n->size / cb) - 1) : 0;
            if (prev == BAD || (n->size && !prev)) return FS_ECORRUPT;
            first = c = grab(v, prev);
            if (!c || c == BAD) return c ? FS_EIO : FS_ENOSPC;
            if (!n->size) n->id = c;
            while ((uint64_t)run * cb < len && run < 2048) {
                uint32_t x = grab(v, c);
                if (x == BAD) return FS_EIO;
                if (!x) break;
                if (x != c + 1) { if (put(v, c, 0x0FFFFFFF) || put(v, x, 0)) return FS_EIO; if (f->avail >= 0) f->avail++; f->next = x; break; }      /* не підряд: запишемо наступним колом */
                c = x; run++;
            }
            f->hf = (uint32_t)n->id; f->hi = (uint32_t)(n->size / cb) + run - 1; f->hc = c;
        }
        uint32_t k = run * cb - in < len ? run * cb - in : len, tail = (in + k) % 512;
        if (blk_put(&v->b, lba_of(f, first) * 512 + in, p, k)) return FS_EIO;
        (void)tail;
        p += k; len -= k; n->size += k;
    }
    return 0;
}
static int fat_empty(struct vol *v, struct vnode *n) {
    (void)v;
    if (n->type != FS_FILE) return FS_EISDIR;
    if (!n->fresh) { n->old = n->id; n->fresh = 1; }
    n->id = 0; n->size = 0; n->touched = 1;
    return 0;
}
static int fat_commit(struct vol *v, struct vnode *n, int ok) {
    struct fat *f = v->p; uint8_t e[ENT]; int r = 0;
    if (!n->touched) return 0;
    if (!ok) {                                                /* не вийшло: файл лишається, яким був */
        if (n->fresh) { r = n->size || n->id ? drop(v, (uint32_t)n->id) : 0; n->id = n->old; }
        else if (n->was) {
            uint32_t c = nth(v, (uint32_t)n->id, (uint32_t)((n->was - 1) / (f->spc * 512)));
            if (c && c != BAD) { uint32_t x = get(v, c); if (good(f, x)) { r = put(v, c, 0x0FFFFFFF); if (!r) r = drop(v, x); } }
        } else { r = n->id ? drop(v, (uint32_t)n->id) : 0; n->id = 0; }
        n->size = n->was; n->fresh = n->touched = 0; f->hc = 0;
        return r ? r : win_flush(v);
    }
    if ((r = touch(v)) || (r = win_flush(v))) return r;
    uint64_t at = ent_at(v, n->dir, n->ent + n->nent - 1);
    if (at < 2 || blk_bytes(&v->b, at, e, ENT)) return FS_EIO;
    uint32_t t = to_dos(), c = n->size ? (uint32_t)n->id : 0;
    wle16(e + 26, c); wle16(e + 20, f->bits == 32 ? c >> 16 : 0); wle32(e + 28, (uint32_t)n->size);
    wle16(e + 22, t); wle16(e + 24, t >> 16); wle16(e + 18, t >> 16); e[11] |= A_ARC;
    if (blk_put(&v->b, at, e, ENT)) return FS_EIO;
    if (n->fresh && n->old) r = drop(v, (uint32_t)n->old);
    n->fresh = n->touched = 0; n->was = n->size;
    return r ? r : win_flush(v);
}
static int any_cb(void *u, struct walk *w) { (void)w; *(int *)u = 1; return 1; }
static int fat_remove(struct vol *v, struct vnode *n) {
    int any = 0, r;
    if (!n->nent) return FS_EINVAL;                           /* корінь */
    if (n->type == FS_DIR) { if ((r = walk(v, n->id, any_cb, &any))) return r; if (any) return FS_ENOTEMPTY; }
    if ((r = touch(v))) return r;
    for (uint32_t i = n->nent; i-- > 0;) {                    /* від короткого запису: без нього довгі - просто сміття */
        uint8_t x = 0xE5; uint64_t at = ent_at(v, n->dir, n->ent + i);
        if (at < 2 || blk_put(&v->b, at, &x, 1)) return FS_EIO;
    }
    if (n->id) r = drop(v, (uint32_t)n->id);
    return r ? r : win_flush(v);
}

/* ================= том ================= */
static int fat_space(struct vol *v, uint64_t *total, uint64_t *avail) {
    struct fat *f = v->p;
    if (f->avail < 0) {                                       /* числу з FSInfo не довіряємо: рахуємо самі, один раз */
        int64_t k = 0;
        for (uint32_t c = 2; c < f->clusters + 2; c++) { uint32_t a = get(v, c); if (a == BAD) return FS_EIO; k += !a; }
        f->avail = k;
    }
    *total = (uint64_t)f->clusters * f->spc * 512; *avail = (uint64_t)f->avail * f->spc * 512;
    return 0;
}
static int fat_sync(struct vol *v) {
    struct fat *f = v->p;
    if (win_flush(v)) return FS_EIO;
    if (!f->open) return 0;
    if (f->info) {
        uint8_t s[512]; uint64_t a, b;
        if (fat_space(v, &a, &b) || blk_read(&v->b, f->info, 1, s)) return FS_EIO;
        if (le32(s) == 0x41615252 && le32(s + 484) == 0x61417272) { wle32(s + 488, (uint32_t)f->avail); wle32(s + 492, good(f, f->next) ? f->next : 2); if (blk_write(&v->b, f->info, 1, s)) return FS_EIO; }
    }
    if (blk_flush(&v->b)) return FS_EIO;
    if (!v->unclean && f->bits != 12) {
        uint32_t a = get(v, 1);
        if (a == BAD || put(v, 1, (a | (f->bits == 32 ? 0x08000000u : 0x8000u))) || win_flush(v) || blk_flush(&v->b)) return FS_EIO;
    }
    f->open = 0;
    return 0;
}
static void fat_umount(struct vol *v) { fat_sync(v); kfree(v->p); v->p = 0; }
static void fat_root(struct vol *v, struct vnode *n) { memset(n, 0, sizeof *n); n->type = FS_DIR; n->id = ((struct fat *)v->p)->root; n->ro = (uint8_t)v->ro; }

static const struct fsops ops = { fat_umount, fat_root, fat_list, fat_find, fat_read, fat_space, fat_create, fat_write, fat_empty, fat_commit, fat_remove, fat_sync };

static void trim_label(const uint8_t *s, char *o, uint32_t max) {
    uint16_t u[11]; int n = 11;
    while (n && s[n - 1] == ' ') n--;
    for (int i = 0; i < n; i++) u[i] = oem(s[i]);
    u16_to_utf8((const uint8_t *)u, n, o, (int)max);
}
int fat_mount(struct vol *v) {
    uint8_t s[512];
    if (blk_read(&v->b, 0, 1, s)) return FS_EIO;
    uint32_t bps = le16(s + 11), k = bps / 512, spc = s[13], res = le16(s + 14), nf = s[16], re = le16(s + 17), tot = le16(s + 19), fs = le16(s + 22);
    if (!tot) tot = le32(s + 32);
    if (!fs) fs = le32(s + 36);
    if (s[510] != 0x55 || s[511] != 0xAA || (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) || !spc || (spc & (spc - 1)) || !res || !nf || nf > 4 || !fs || !tot || s[21] < 0xF0) return FS_ENOTSUP;
    uint64_t rs = ((uint64_t)re * 32 + bps - 1) / bps, meta = res + (uint64_t)nf * fs + rs;
    if (meta >= tot || (uint64_t)tot * k > v->b.count) return FS_ENOTSUP;
    uint32_t cl = (uint32_t)((tot - meta) / spc);
    struct fat *f = kmalloc(sizeof *f);
    if (!f) return FS_ENOMEM;
    memset(f, 0, sizeof *f);
    f->bits = cl < 4085 ? 12 : cl < 65525 ? 16 : 32;
    if (!le16(s + 22)) f->bits = 32;                          /* розмір FAT лише у 32-бітному полі - ознака FAT32 */
    f->spc = spc * k; f->fatsz = fs * k; f->nfat = nf; f->fat = (uint64_t)res * k;
    f->rdir = f->fat + (uint64_t)nf * f->fatsz; f->rsec = (uint32_t)rs * k; f->data = f->rdir + f->rsec;
    uint64_t fit = (uint64_t)f->fatsz * 512 * 8 / (uint32_t)f->bits;      /* більше записів у таблицю не вміститься */
    f->clusters = cl + 2 > fit ? (uint32_t)fit - 2 : cl;
    f->avail = -1; f->next = 2;
    v->p = f; v->ops = &ops; v->fs = f->bits == 32 ? "FAT32" : f->bits == 16 ? "FAT16" : "FAT12";
    if (f->bits == 32) {
        uint32_t fl = le16(s + 40), inf = le16(s + 48);
        f->root = le32(s + 44) & 0x0FFFFFFF;
        if (fl & 0x80) { f->one = 1; if ((fl & 15) < nf) f->fat += (uint64_t)(fl & 15) * f->fatsz; }
        if (inf && inf < res) f->info = inf * k;
        if (!good(f, f->root)) { kfree(f); v->p = 0; return FS_ECORRUPT; }
        if (f->info && !blk_read(&v->b, f->info, 1, s) && le32(s + 484) == 0x61417272 && good(f, le32(s + 492))) f->next = le32(s + 492);
        if (blk_read(&v->b, 0, 1, s)) { kfree(f); v->p = 0; return FS_EIO; }
    }
    if (s[f->bits == 32 ? 66 : 38] == 0x29) trim_label(s + (f->bits == 32 ? 71 : 43), v->label, sizeof v->label);
    if (ks_eq(v->label, "NO NAME")) v->label[0] = 0;
    uint8_t e[ENT];                                           /* справжня мітка - запис у корені */
    for (uint32_t i = 0; i < 4096; i++) {
        uint64_t at = ent_at(v, f->root, i);
        if (at < 2 || blk_bytes(&v->b, at, e, ENT) || !e[0]) break;
        if (e[0] != 0xE5 && (e[11] & 63) != A_LFN && (e[11] & (A_VOL | A_DIR)) == A_VOL) { trim_label(e, v->label, sizeof v->label); break; }
    }
    if (f->bits != 12) { uint32_t a = get(v, 1); if (a == BAD) { kfree(f); v->p = 0; return FS_EIO; } v->unclean = !(a & (f->bits == 32 ? 0x08000000u : 0x8000u)); }
    return 0;
}

/* ================= форматування ================= */
int fat_format(const struct blk *b, const char *label, uint32_t seed) {
    uint64_t total = b->count > 0xFFFFFFFFull ? 0xFFFFFFFFull : b->count;
    if (total < 8u * 2048) return FS_ENOSPC;
    int small = total < 33u * 2048;                           /* FAT32 потребує щонайменше 65525 кластерів */
    uint64_t mb = total / 2048;
    uint32_t spc = small ? 2 : mb < 260 ? 1 : mb < 8192 ? 8 : mb < 16384 ? 16 : mb < 32768 ? 32 : 64, res = small ? 1 : 32, rs = small ? 32 : 0, fs = 1, cl;
    for (;;) {
        cl = (uint32_t)((total - res - rs - 2ull * fs) / spc);
        uint32_t need = (uint32_t)(((uint64_t)(cl + 2) * (small ? 2 : 4) + 511) / 512);
        if (need <= fs) break;
        fs = need;
    }
    if (!small && cl < 65525) return FS_ENOSPC;
    uint8_t s[512], lb[11]; uint16_t u[12]; int n = label ? utf8_to_u16(label, u, 12) : 0;
    if (n < 0) n = 0;
    memset(lb, ' ', 11);
    for (int i = 0; i < n && i < 11; i++) { uint16_t c = u16_upper(u[i]); lb[i] = plain(c) || c == ' ' ? (uint8_t)c : c >= 0x410 && c < 0x430 ? (uint8_t)(c - 0x410 + 0x80) : c == 0x404 ? 0xF2 : c == 0x407 ? 0xF4 : c == 0x406 ? 'I' : c == 0x490 ? 0x83 : '_'; }
    if (!n) memcpy(lb, "NO NAME    ", 11);
    if (blk_zero(b, 0, res + 2ull * fs + rs + spc)) return FS_EIO;
    memset(s, 0, sizeof s);
    s[0] = 0xEB; s[1] = small ? 0x3C : 0x58; s[2] = 0x90; memcpy(s + 3, "MSWIN4.1", 8);
    wle16(s + 11, 512); s[13] = (uint8_t)spc; wle16(s + 14, res); s[16] = 2; wle16(s + 17, small ? 512 : 0);
    if (total < 65536) wle16(s + 19, (uint32_t)total); else wle32(s + 32, (uint32_t)total);
    s[21] = 0xF8; wle16(s + 24, 63); wle16(s + 26, 255); wle32(s + 28, b->start > 0xFFFFFFFFull ? 0 : (uint32_t)b->start);
    uint8_t *x = s + (small ? 36 : 64);
    if (small) wle16(s + 22, fs); else { wle32(s + 36, fs); wle32(s + 44, 2); wle16(s + 48, 1); wle16(s + 50, 6); }
    x[0] = 0x80; x[2] = 0x29; wle32(x + 3, seed ^ to_dos()); memcpy(x + 7, lb, 11); memcpy(x + 18, small ? "FAT16   " : "FAT32   ", 8);
    x[26] = 0xEB; x[27] = 0xFE;                               /* том не завантажувальний: код просто зупиняється */
    s[510] = 0x55; s[511] = 0xAA;
    uint8_t h[512];
    memset(h, 0, sizeof h);
    for (uint32_t k = 0; k < 2; k++) {                        /* службові записи таблиць і корінь */
        if (small) { wle16(h, 0xFFF8); wle16(h + 2, 0xFFFF); } else { wle32(h, 0x0FFFFFF8); wle32(h + 4, 0x0FFFFFFF); wle32(h + 8, 0x0FFFFFFF); }
        if (blk_write(b, res + k * fs, 1, h)) return FS_EIO;
    }
    if (n) {
        uint32_t t = to_dos();
        memset(h, 0, sizeof h);
        memcpy(h, lb, 11); h[11] = A_VOL; wle16(h + 22, t); wle16(h + 24, t >> 16);
        if (blk_write(b, res + 2ull * fs, 1, h)) return FS_EIO;      /* FAT16: корінь; FAT32: кластер 2 - ті самі сектори */
    }
    if (!small) {
        memset(h, 0, sizeof h);
        wle32(h, 0x41615252); wle32(h + 484, 0x61417272); wle32(h + 488, cl - 1); wle32(h + 492, 3); wle32(h + 508, 0xAA550000u);
        if (blk_write(b, 1, 1, h) || blk_write(b, 7, 1, h) || blk_write(b, 6, 1, s)) return FS_EIO;
    }
    if (blk_flush(b) || blk_write(b, 0, 1, s) || blk_flush(b)) return FS_EIO;      /* головний сектор - останнім: недороблений том не схожий на справний */
    return 0;
}
