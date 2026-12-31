/* NTFS, лише читання: резидентні й фрагментовані файли, розріджені, стиснуті (LZNT1), списки атрибутів, каталоги-дерева.
 * Не читаємо зашифроване (EFS) і те, що зберігається поза звичайним вмістом файлу: посилання, файли OneDrive,
 * системні файли, стиснуті CompactOS (WOF). Такі записи видно в каталозі, але відкрити їх не можна.
 *
 * Усе, що прочитано з диска, вважаємо підозрілим: зсуви й довжини перевіряємо перед використанням. */
#include "vol.h"
#include "mem.h"
#include "klib.h"

enum { AT_LIST = 0x20, AT_LABEL = 0x60, AT_INFO = 0x70, AT_DATA = 0x80, AT_ROOT = 0x90, AT_ALLOC = 0xA0, AT_BITMAP = 0xB0 };
#define HOLE    (~0ull)
#define MAX_RUNS 2000000u
struct run { uint64_t vcn, lcn, len; };           /* lcn = HOLE: дірка, читається нулями */
struct attr {
    int found, res, flags; uint32_t cu;           /* flags: 1 стиснуто, 0x4000 зашифровано; cu - одиниця стиснення, кластерів */
    uint64_t size, init;                          /* init: далі - нулі, на диску ще не записані */
    uint8_t *data;                                /* вміст резидентного */
    struct run *r; uint32_t n, cap;
};
struct ntfs {
    uint32_t cs, rec, idx;                        /* байтів у кластері, записі MFT, блоці каталогу */
    uint64_t clusters;
    struct attr mft;
    uint16_t *up;                                 /* таблиця великих літер тому (65536) */
    struct attr cur; uint64_t cur_no; int cur_set;      /* останній відкритий файл: читаємо його шматками */
    uint8_t *unit; uint64_t unit_at; int unit_set;      /* остання розпакована одиниця стиснення цього файлу */
    int64_t avail;
};

static void attr_free(struct attr *a) { kfree(a->data); kfree(a->r); memset(a, 0, sizeof *a); }

/* ================= читання атрибута ================= */
static int raw_read(struct vol *v, uint64_t lcn, uint64_t in, uint8_t *o, uint32_t n) {
    struct ntfs *f = v->p;
    if (lcn >= f->clusters || in + n > (f->clusters - lcn) * f->cs) return FS_ECORRUPT;
    return blk_bytes(&v->b, lcn * f->cs + in, o, n) ? FS_EIO : 0;
}
static const struct run *run_of(const struct attr *a, uint64_t vcn) {
    uint32_t lo = 0, hi = a->n;
    while (lo < hi) { uint32_t m = (lo + hi) / 2; if (a->r[m].vcn + a->r[m].len <= vcn) lo = m + 1; else hi = m; }
    return lo < a->n && a->r[lo].vcn <= vcn ? &a->r[lo] : 0;
}
static int lznt1(const uint8_t *s, uint32_t n, uint8_t *o, uint32_t max) {      /* o обнулено заздалегідь */
    uint32_t i = 0, base = 0;
    while (i + 2 <= n && base < max) {
        uint32_t h = le16(s + i), end = i + 2 + (h & 0xFFF) + 1, k = base;
        if (!h) break;
        i += 2;
        if (end > n) return -1;
        if (!(h & 0x8000)) { uint32_t c = end - i; if (c > max - base) c = max - base; memcpy(o + base, s + i, c); i = end; base += 4096; continue; }
        while (i < end) {
            uint32_t fl = s[i++];
            for (int b = 0; b < 8 && i < end; b++, fl >>= 1) {
                if (!(fl & 1)) { if (k >= max || k - base >= 4096) return -1; o[k++] = s[i++]; continue; }
                if (i + 2 > end || k == base) return -1;
                uint32_t t = le16(s + i), sh = 12;
                i += 2;
                for (uint32_t p = k - base - 1; p >= 16; p >>= 1) sh--;      /* що далі від початку шматка, то більше бітів у відстані */
                uint32_t d = (t >> sh) + 1, l = (t & ((1u << sh) - 1)) + 3;
                if (d > k - base || k + l > max || k - base + l > 4096) return -1;
                while (l--) { o[k] = o[k - d]; k++; }
            }
        }
        i = end; base += 4096;
    }
    return 0;
}
static int unit_load(struct vol *v, struct attr *a, uint64_t u) {      /* розпакувати одиницю стиснення u у f->unit */
    struct ntfs *f = v->p; uint32_t ub = a->cu * f->cs;
    if (f->unit_set && f->unit_at == u) return 0;
    f->unit_set = 0;
    if (!f->unit && !(f->unit = kmalloc(16u * 65536))) return FS_ENOMEM;
    uint8_t *raw = kmalloc(ub); uint32_t have = 0; int r = raw ? 0 : FS_ENOMEM;
    for (uint32_t i = 0; i < a->cu && !r; i++) {
        const struct run *q = run_of(a, u * a->cu + i);
        if (!q || q->lcn == HOLE) break;                      /* хвіст одиниці - дірка: стільки зекономило стиснення */
        r = raw_read(v, q->lcn + (u * a->cu + i - q->vcn), 0, raw + have, f->cs);
        have += f->cs;
    }
    if (!r && have == ub) memcpy(f->unit, raw, ub);           /* не стиснулась - лежить як є */
    else if (!r) { memset(f->unit, 0, ub); if (have && lznt1(raw, have, f->unit, ub)) r = FS_ECORRUPT; }
    kfree(raw);
    if (!r) { f->unit_at = u; f->unit_set = 1; }
    return r;
}
static int attr_read(struct vol *v, struct attr *a, uint64_t off, void *buf, uint32_t len) {      /* рівно len байтів; за межами - помилка */
    struct ntfs *f = v->p; uint8_t *o = buf;
    if (off > a->size || len > a->size - off) return FS_ECORRUPT;
    if (a->res) { memcpy(o, a->data + off, len); return 0; }
    while (len) {
        uint32_t k; int r;
        if (off >= a->init) { memset(o, 0, len); return 0; }
        if (a->flags & 1) {
            uint32_t ub = a->cu * f->cs, in = (uint32_t)(off % ub);
            k = ub - in < len ? ub - in : len;
            if (k > a->init - off) k = (uint32_t)(a->init - off);
            if ((r = unit_load(v, a, off / ub))) return r;
            memcpy(o, f->unit + in, k);
        } else {
            uint64_t vcn = off / f->cs, in, left;
            const struct run *q = run_of(a, vcn);
            if (!q) return FS_ECORRUPT;
            in = off - q->vcn * f->cs; left = q->len * f->cs - in;
            k = left < len ? (uint32_t)left : len;
            if (k > a->init - off) k = (uint32_t)(a->init - off);
            if (q->lcn == HOLE) memset(o, 0, k); else if ((r = raw_read(v, q->lcn, in, o, k))) return r;
        }
        o += k; off += k; len -= k;
    }
    return 0;
}

/* ================= записи MFT ================= */
static int fixup(uint8_t *b, uint32_t n, const char *magic) {      /* останні 2 байти кожного сектора підмінено контрольним числом */
    uint32_t at = le16(b + 4), k = le16(b + 6);
    if (memcmp(b, magic, 4) || k != n / 512 + 1 || (at & 1) || at + 2 * k > 510) return FS_ECORRUPT;
    for (uint32_t i = 1; i < k; i++) {
        uint8_t *e = b + i * 512 - 2;
        if (e[0] != b[at] || e[1] != b[at + 1]) return FS_ECORRUPT;      /* запис обірвався посередині */
        e[0] = b[at + 2 * i]; e[1] = b[at + 2 * i + 1];
    }
    return 0;
}
static int rec_load(struct vol *v, uint64_t no, uint8_t *b) {
    struct ntfs *f = v->p;
    int r = attr_read(v, &f->mft, no * f->rec, b, f->rec);
    return r ? r : fixup(b, f->rec, "FILE");
}
static int runs_add(struct vol *v, struct attr *a, const uint8_t *p, const uint8_t *end, uint64_t vcn, uint64_t last) {
    struct ntfs *f = v->p; int64_t lcn = 0;
    if (vcn != (a->n ? a->r[a->n - 1].vcn + a->r[a->n - 1].len : 0)) return FS_ECORRUPT;      /* шматки мають іти підряд */
    while (p < end && *p) {
        uint32_t ln = *p & 15, on = *p >> 4; uint64_t len = 0; int64_t d = 0;
        p++;
        if (!ln || ln > 8 || on > 8 || (uint32_t)(end - p) < ln + on) return FS_ECORRUPT;
        for (uint32_t i = 0; i < ln; i++) len |= (uint64_t)p[i] << 8 * i;
        p += ln;
        for (uint32_t i = 0; i < on; i++) d |= (int64_t)((uint64_t)p[i] << 8 * i);
        if (on && on < 8 && (p[on - 1] & 0x80)) d |= (int64_t)(~0ull << 8 * on);
        p += on;
        lcn = (int64_t)((uint64_t)lcn + (uint64_t)d);
        if (!len || len > (1ull << 48) || (on && (lcn < 0 || (uint64_t)lcn >= f->clusters || len > f->clusters - (uint64_t)lcn))) return FS_ECORRUPT;
        if (a->n == a->cap) {
            uint32_t c = a->cap ? a->cap * 2 : 16;
            struct run *q = c > MAX_RUNS ? 0 : kmalloc(c * (uint32_t)sizeof *q);
            if (!q) return FS_ENOMEM;
            if (a->n) memcpy(q, a->r, a->n * sizeof *q);
            kfree(a->r); a->r = q; a->cap = c;
        }
        a->r[a->n].vcn = vcn; a->r[a->n].lcn = on ? (uint64_t)lcn : HOLE; a->r[a->n++].len = len;
        vcn += len;
    }
    return vcn == last + 1 || (last == HOLE && !vcn) ? 0 : FS_ECORRUPT;
}
static int name_is(const uint8_t *s, uint32_t n, const char *z) {      /* ім'я атрибута; порожнє - основний вміст файлу */
    for (uint32_t i = 0; i < n; i++) if (!z[i] || le16(s + 2 * i) != (uint8_t)z[i]) return 0;
    return !z[n];
}
/* Знайти в запису b атрибут і додати до a. id < 0 - перший придатний, інакше саме цей примірник */
static int take(struct vol *v, const uint8_t *b, uint32_t type, const char *name, int id, struct attr *a) {
    struct ntfs *f = v->p;
    uint32_t at = le16(b + 20), used = le32(b + 24);
    if (used > f->rec) return FS_ECORRUPT;
    while (at + 24 <= used) {
        const uint8_t *p = b + at; uint32_t t = le32(p), len = le32(p + 4), nl = p[9], no = le16(p + 10);
        if (t == 0xFFFFFFFFu) break;
        if (len < 24 || (len & 7) || len > used - at) return FS_ECORRUPT;
        at += len;
        if (t != type || no + 2 * nl > len || !name_is(p + no, nl, name) || (id >= 0 && le16(p + 14) != (uint32_t)id)) continue;
        if (!p[8]) {                                          /* резидентний: вміст просто в запису */
            uint32_t vl = le32(p + 16), vo = le16(p + 20);
            if (vo > len || vl > len - vo || a->found) return FS_ECORRUPT;
            if (!(a->data = kmalloc(vl + 1))) return FS_ENOMEM;
            memcpy(a->data, p + vo, vl);
            a->res = a->found = 1; a->size = a->init = vl; a->flags = (int)le16(p + 12) & 0x4000;
            return 0;
        }
        if (len < 64 || a->res) return FS_ECORRUPT;
        uint64_t vcn = le64(p + 16), last = le64(p + 24); uint32_t ro = le16(p + 32);
        if (ro > len) return FS_ECORRUPT;
        if (!vcn) {
            a->size = le64(p + 48); a->init = le64(p + 56); a->flags = (int)le16(p + 12);
            uint32_t cu = le16(p + 34);
            if (a->flags & 1) { if (cu < 1 || cu > 8 || (uint64_t)f->cs << cu > 16u * 65536) return FS_ENOTSUP; a->cu = 1u << cu; }
            if (a->init > a->size || a->size > (1ull << 60)) return FS_ECORRUPT;
        }
        a->found = 1;
        return runs_add(v, a, p + ro, p + len, vcn, last);
    }
    return 0;
}
static int attr_open(struct vol *v, const uint8_t *b, uint32_t type, const char *name, struct attr *a) {
    struct ntfs *f = v->p; struct attr l; uint8_t *lb = 0, *rb = 0;
    memset(a, 0, sizeof *a); memset(&l, 0, sizeof l);
    int r = take(v, b, AT_LIST, "", -1, &l);
    if (!r && !l.found) r = take(v, b, type, name, -1, a);
    else if (!r) {                                            /* атрибути не вмістились в один запис: іти за списком */
        if (l.size > 1u << 20) r = FS_ECORRUPT;
        else if (!(lb = kmalloc((uint32_t)l.size + 1)) || !(rb = kmalloc(f->rec))) r = FS_ENOMEM;
        else r = attr_read(v, &l, 0, lb, (uint32_t)l.size);
        uint32_t self = le32(b + 44);
        for (uint32_t at = 0; !r && at + 26 <= l.size;) {
            const uint8_t *p = lb + at; uint32_t len = le16(p + 4);
            if (len < 26 || len > l.size - at || p[7] + 2u * p[6] > len) { r = FS_ECORRUPT; break; }
            at += len;
            if (le32(p) != type || !name_is(p + p[7], p[6], name)) continue;
            uint64_t no = le64(p + 16) & 0xFFFFFFFFFFFFull;
            if (no == self) r = take(v, b, type, name, (int)le16(p + 24), a);
            else if (!(r = rec_load(v, no, rb))) r = take(v, rb, type, name, (int)le16(p + 24), a);
        }
    }
    attr_free(&l); kfree(lb); kfree(rb);
    if (r) attr_free(a);
    return r ? r : a->found ? 0 : FS_ENOENT;
}
/* Вміст файлу no, відкритий для читання шматками */
static int file_open(struct vol *v, uint64_t no, struct attr **out) {
    struct ntfs *f = v->p;
    *out = &f->cur;
    if (f->cur_set && f->cur_no == no) return 0;
    if (f->cur_set) attr_free(&f->cur);
    f->cur_set = f->unit_set = 0;
    uint8_t *b = kmalloc(f->rec);
    if (!b) return FS_ENOMEM;
    int r = rec_load(v, no, b);
    if (!r && !(le16(b + 22) & 1)) r = FS_ENOENT;             /* запис вільний */
    if (!r) r = attr_open(v, b, AT_DATA, "", &f->cur);
    kfree(b);
    if (!r) { f->cur_set = 1; f->cur_no = no; }
    return r;
}

/* ================= каталоги ================= */
#define REF(p) (le64(p) & 0xFFFFFFFFFFFFull)
static int64_t from_nt(uint64_t t) { return t ? (int64_t)(t / 10000000) - 11644473600ll : 0; }
static int entry_ok(const uint8_t *e, uint32_t left) {        /* 0 зіпсовано, 1 останній, 2 звичайний */
    uint32_t len = left >= 16 ? le16(e + 8) : 0;
    if (len < 16 || len > left || ((le16(e + 12) & 1) && len < 24)) return 0;
    if (le16(e + 12) & 2) return 1;
    return le16(e + 10) >= 66 && 16u + le16(e + 10) <= len && 66u + 2u * e[16 + 64] <= le16(e + 10) ? 2 : 0;
}
static void entry_node(const uint8_t *e, struct vnode *n) {
    const uint8_t *k = e + 16; uint32_t at = le32(k + 56), tag = le32(k + 60);
    memset(n, 0, sizeof *n);
    n->id = REF(e); n->ro = 1; n->type = at & 0x10000000 ? FS_DIR : FS_FILE; n->size = n->type == FS_DIR ? 0 : le64(k + 48);
    n->mtime = from_nt(le64(k + 16));
    if (at & 0x400) n->odd = n->type == FS_FILE || (tag & 0x20000000);      /* посилання, OneDrive, WOF... */
}
struct index { struct attr root, alloc, map; uint32_t bs; uint8_t *b; };
static void index_close(struct index *x) { attr_free(&x->root); attr_free(&x->alloc); attr_free(&x->map); kfree(x->b); }
static int index_open(struct vol *v, uint64_t no, struct index *x) {
    struct ntfs *f = v->p;
    memset(x, 0, sizeof *x);
    uint8_t *b = kmalloc(f->rec);
    if (!b) return FS_ENOMEM;
    int r = rec_load(v, no, b);
    if (!r && (le16(b + 22) & 3) != 3) r = FS_ENOTDIR;
    if (!r) r = attr_open(v, b, AT_ROOT, "$I30", &x->root);
    if (!r && (!x->root.res || x->root.size < 32)) r = FS_ECORRUPT;
    if (!r) {
        x->bs = le32(x->root.data + 8);
        if (x->bs < 512 || x->bs > 65536 || (x->bs & (x->bs - 1))) r = FS_ECORRUPT;
    }
    if (!r && (x->root.data[28] & 1)) {                       /* великий каталог: решта вузлів - окремо */
        r = attr_open(v, b, AT_ALLOC, "$I30", &x->alloc);
        if (!r) r = attr_open(v, b, AT_BITMAP, "$I30", &x->map);
        if (!r && !(x->b = kmalloc(x->bs))) r = FS_ENOMEM;
    }
    kfree(b);
    if (r) index_close(x);
    return r;
}
/* Записи вузла: заголовок вузла h, усього місця max байтів. Повертає початок записів і їх довжину */
static const uint8_t *node_ents(const uint8_t *h, uint64_t max, uint32_t *len) {
    uint32_t a = le32(h), z = le32(h + 4);
    if (a < 16 || z > max || a > z) return 0;
    *len = z - a;
    return h + a;
}
static int block_load(struct vol *v, struct index *x, uint64_t off) { int r = attr_read(v, &x->alloc, off, x->b, x->bs); return r ? r : fixup(x->b, x->bs, "INDX"); }

struct emit { vlist_cb f; void *u; uint64_t dir; char name[800]; int stop; };
static int emit_node(struct emit *m, const uint8_t *e, uint32_t left) {
    int k;
    while ((k = e ? entry_ok(e, left) : 0) == 2) {
        const uint8_t *n = e + 16; struct vnode vn; uint32_t len = le16(e + 8);
        entry_node(e, &vn);
        if (n[65] != 2 && !(m->dir == 5 && vn.id < 24) && u16_to_utf8(n + 66, n[64], m->name, sizeof m->name) > 0 && m->f(m->u, m->name, &vn)) { m->stop = 1; return 0; }      /* 2 - коротке ім'я DOS; до 24 - службові файли тому */
        e += len; left -= len;
    }
    return k ? 0 : FS_ECORRUPT;
}
static int ntfs_list(struct vol *v, const struct vnode *d, vlist_cb f, void *u) {
    struct index x; uint32_t len; struct emit *m;
    if (d->odd) return FS_ENOTSUP;
    int r = index_open(v, d->id, &x);
    if (r) return r;
    if (!(m = kmalloc(sizeof *m))) { index_close(&x); return FS_ENOMEM; }
    m->f = f; m->u = u; m->dir = d->id; m->stop = 0;
    const uint8_t *e = node_ents(x.root.data + 16, x.root.size - 16, &len);
    r = e ? emit_node(m, e, len) : FS_ECORRUPT;
    for (uint64_t i = 0; !r && !m->stop && x.b && (i + 1) * x.bs <= x.alloc.size; i++) {
        uint8_t bit;
        if (i / 8 >= x.map.size || attr_read(v, &x.map, i / 8, &bit, 1)) break;
        if (!(bit >> (i & 7) & 1)) continue;                  /* вузол вільний */
        if ((r = block_load(v, &x, i * x.bs))) break;
        e = node_ents(x.b + 24, x.bs - 24, &len);
        r = e ? emit_node(m, e, len) : FS_ECORRUPT;
    }
    kfree(m); index_close(&x);
    return r;
}
static uint16_t up(const struct ntfs *f, uint16_t c) { return f->up ? f->up[c] : u16_upper(c); }
static int ntfs_find(struct vol *v, const struct vnode *d, const char *name, struct vnode *out) {
    struct ntfs *f = v->p; struct index x; uint16_t *q; uint32_t len;
    if (d->odd) return FS_ENOTSUP;
    if (!(q = kmalloc(256 * 2))) return FS_ENOMEM;
    int nl = utf8_to_u16(name, q, 256), r = nl < 1 ? FS_ENOENT : index_open(v, d->id, &x);
    if (r) { kfree(q); return r; }
    const uint8_t *e = node_ents(x.root.data + 16, x.root.size - 16, &len);
    int any = 0;
    r = FS_ENOENT;
    for (int depth = 0; e && depth < 32;) {                   /* дерево впорядковане за великими літерами: спускаємось до потрібного місця */
        int k = entry_ok(e, len), c = -1; uint32_t el = le16(e + 8);
        if (!k) { r = FS_ECORRUPT; break; }
        if (k == 2) {
            const uint8_t *n = e + 16; int m = n[64];
            c = 0;
            for (int i = 0; !c && i < nl && i < m; i++) { int a = up(f, q[i]), b = up(f, (uint16_t)le16(n + 66 + 2 * i)); c = a < b ? -1 : a > b; }
            if (!c) c = nl < m ? -1 : nl > m;
            if (!c) {                                         /* збіг без урахування регістру; точний, якщо є, лежить поруч: шукаємо далі за кодами літер */
                r = 0; any = 1; if (out) entry_node(e, out);
                for (int i = 0; !c && i < nl; i++) { int a = q[i], b = (int)le16(n + 66 + 2 * i); c = a < b ? -1 : a > b; }
                if (!c) break;
            }
        }
        if (c > 0) { e += el; len -= el; continue; }
        if (!(le16(e + 12) & 1) || !x.b) break;               /* тут немає і глибше нікуди */
        uint64_t vcn = le64(e + el - 8);
        if (vcn > 1ull << 40) { r = FS_ECORRUPT; break; }
        if ((r = block_load(v, &x, vcn * (x.bs >= f->cs ? f->cs : 512)))) break;
        r = any ? 0 : FS_ENOENT; depth++;
        if (!(e = node_ents(x.b + 24, x.bs - 24, &len))) r = FS_ECORRUPT;
    }
    index_close(&x); kfree(q);
    struct attr *a;
    if (!r && out && out->type == FS_FILE && !out->odd && !file_open(v, out->id, &a)) { out->size = a->size; if (a->flags & 0x4000) out->odd = 1; }      /* у каталозі розмір буває застарілий */
    return r;
}
static int ntfs_read(struct vol *v, struct vnode *n, uint64_t off, void *buf, uint32_t len) {
    struct attr *a;
    if (n->type != FS_FILE) return FS_EISDIR;
    if (n->odd) return FS_ENOTSUP;
    int r = file_open(v, n->id, &a);
    if (r) return r;
    if (a->flags & 0x4000) return FS_ENOTSUP;
    if (off >= a->size) return 0;
    if (len > a->size - off) len = (uint32_t)(a->size - off);
    if (len > 0x40000000u) len = 0x40000000u;
    r = attr_read(v, a, off, buf, len);
    return r ? r : (int)len;
}

/* ================= том ================= */
static int ntfs_space(struct vol *v, uint64_t *total, uint64_t *avail) {
    struct ntfs *f = v->p; struct attr *a;
    if (f->avail < 0) {                                       /* $Bitmap: біт на кластер */
        int r = file_open(v, 6, &a); int64_t k = 0;
        uint8_t *b = r ? 0 : kmalloc(65536);
        if (!r && !b) r = FS_ENOMEM;
        for (uint64_t c = 0; !r && c < f->clusters;) {
            uint32_t n = (f->clusters - c + 7) / 8 < 65536 ? (uint32_t)((f->clusters - c + 7) / 8) : 65536;
            if ((r = attr_read(v, a, c / 8, b, n))) break;
            for (uint32_t i = 0; i < n; i++, c += 8) {
                if (b[i] == 0xFF) continue;
                for (uint32_t q = 0; q < 8 && c + q < f->clusters; q++) k += !(b[i] >> q & 1);
            }
        }
        kfree(b);
        if (r) return r;
        f->avail = k;
    }
    *total = f->clusters * f->cs; *avail = (uint64_t)f->avail * f->cs;
    return 0;
}
static void ntfs_umount(struct vol *v) {
    struct ntfs *f = v->p;
    attr_free(&f->mft); attr_free(&f->cur);
    kfree(f->up); kfree(f->unit); kfree(f); v->p = 0;
}
static void ntfs_root(struct vol *v, struct vnode *n) { (void)v; memset(n, 0, sizeof *n); n->type = FS_DIR; n->id = 5; n->ro = 1; }

static const struct fsops ops = { ntfs_umount, ntfs_root, ntfs_list, ntfs_find, ntfs_read, ntfs_space, 0, 0, 0, 0, 0, 0 };

static uint32_t rec_size(uint8_t c, uint32_t cs) { return c < 0x80 ? c * cs : c > 0xE0 ? 1u << (256 - c) : 0; }
int ntfs_mount(struct vol *v) {
    uint8_t s[512];
    if (blk_read(&v->b, 0, 1, s)) return FS_EIO;
    uint32_t bps = le16(s + 11), spc = s[13] > 0xE8 ? 1u << (256 - s[13]) : s[13];
    uint64_t total = le64(s + 40), mft = le64(s + 48);
    if (memcmp(s + 3, "NTFS    ", 8) || (bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) || !spc || (spc & (spc - 1)) || (uint64_t)bps * spc > 2u << 20) return FS_ENOTSUP;
    struct ntfs *f = kmalloc(sizeof *f);
    if (!f) return FS_ENOMEM;
    memset(f, 0, sizeof *f);
    f->cs = bps * spc; f->rec = rec_size(s[64], f->cs); f->idx = rec_size(s[68], f->cs); f->clusters = total / spc; f->avail = -1;
    v->p = f; v->ops = &ops; v->fs = "NTFS"; v->ro = 1;
    uint8_t *b = 0; int r = 0; struct attr a;
    if (f->rec < 512 || f->rec > 65536 || (f->rec & (f->rec - 1)) || total * (bps / 512) > v->b.count || mft >= f->clusters) r = FS_ECORRUPT;
    else if (!(b = kmalloc(f->rec))) r = FS_ENOMEM;
    else if (!(r = raw_read(v, mft, 0, b, f->rec)) && !(r = fixup(b, f->rec, "FILE"))) {
        /* MFT описує сама себе. Спершу - шматки з нульового запису, потім, якщо є список атрибутів, решта */
        struct attr l;
        memset(&l, 0, sizeof l);
        r = take(v, b, AT_DATA, "", -1, &f->mft);
        if (!r && (!f->mft.found || f->mft.res)) r = FS_ECORRUPT;
        if (!r) r = take(v, b, AT_LIST, "", -1, &l);
        if (!r && l.found && !(r = attr_open(v, b, AT_DATA, "", &a))) { attr_free(&f->mft); f->mft = a; }
        attr_free(&l);
    }
    if (!r && !rec_load(v, 3, b)) {                           /* $Volume: мітка і стан */
        if (!attr_open(v, b, AT_LABEL, "", &a)) { if (a.res) u16_to_utf8(a.data, (int)(a.size / 2), v->label, sizeof v->label); attr_free(&a); }
        if (!attr_open(v, b, AT_INFO, "", &a)) { if (a.res && a.size >= 12) v->unclean = a.data[10] & 1; attr_free(&a); }
    }
    struct attr *c;
    if (!r && !file_open(v, 10, &c) && c->size == 131072 && (f->up = kmalloc(131072)) && attr_read(v, c, 0, f->up, 131072)) { kfree(f->up); f->up = 0; }      /* $UpCase */
    struct index x;
    if (!r && !(r = index_open(v, 5, &x))) index_close(&x);   /* кореневий каталог мусить читатись */
    kfree(b);
    if (r) { ntfs_umount(v); v->ro = 0; v->label[0] = 0; }
    return r;
}
