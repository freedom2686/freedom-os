/* Шляхи до файлів у пам'яті та на розділах дисків (див. vfs.h) */
#include "vfs.h"
#include "mem.h"
#include "klib.h"

#define CHUNK (1u << 20)
#define DEEP  64                                  /* вкладеність каталогів під час копіювання й видалення */
static struct vmount mounts[VFS_MOUNTS];
static int nmounts;
static uint32_t gen;
void (*vfs_lock)(int on);
static uint32_t starts(const char *s, const char *pre) { uint32_t n = 0; while (pre[n]) { if (s[n] != pre[n]) return 0; n++; } return n; }      /* довжина pre або 0 */
static void lock(int on) { if (vfs_lock) vfs_lock(on); }

uint32_t vfs_generation(void) { return gen; }
const struct vmount *vfs_mount(int i) { return i >= 0 && i < nmounts ? &mounts[i] : 0; }
int vfs_attach(const char *name, struct vol *v) {
    if (nmounts == VFS_MOUNTS) return FS_ENOSPC;
    struct vmount *m = &mounts[nmounts++];
    ks_cpy(m->name, name, sizeof m->name); m->vol = v; m->busy = 0; gen++;
    return 0;
}
int vfs_detach(const char *name) {
    for (int i = 0; i < nmounts; i++) if (mounts[i].busy) return FS_EBUSY;      /* копіювання тримає вказівники на цю таблицю */
    for (int i = 0; i < nmounts; i++) if (ks_eq(mounts[i].name, name)) {
        for (nmounts--; i < nmounts; i++) mounts[i] = mounts[i + 1];
        gen++;
        return 0;
    }
    return FS_ENOENT;
}

/* ================= шляхи ================= */
int vfs_abs(const char *cwd, const char *arg, char *o) {
    uint32_t n = 0;
    for (int k = arg[0] == '/' ? 1 : 0; k < 2; k++) {
        const char *p = k ? arg : cwd;
        while (*p) {
            while (*p == '/') p++;
            uint32_t l = 0;
            while (p[l] && p[l] != '/') l++;
            if (!l) break;
            if (l == 2 && p[0] == '.' && p[1] == '.') { while (n && o[--n] != '/') { } }
            else if (!(l == 1 && p[0] == '.')) {
                if (n + l + 2 > VPATH_MAX) return FS_EINVAL;
                o[n++] = '/'; memcpy(o + n, p, l); n += l;
            }
            p += l;
        }
    }
    if (!n) o[n++] = '/';
    o[n] = 0;
    return 0;
}
const char *vfs_base(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }
void vfs_parent(char *p) { char *b = (char *)(uintptr_t)vfs_base(p); if (b > p + 1) b[-1] = 0; else p[1] = 0; }
static int join(char *o, const char *dir, const char *name) {
    uint32_t a = (uint32_t)strlen(dir), b = (uint32_t)strlen(name);
    if (a + b + 2 > VPATH_MAX) return FS_EINVAL;
    if (o != dir) memcpy(o, dir, a);
    if (a > 1) o[a++] = '/';
    memcpy(o + a, name, b + 1);
    return 0;
}
/* Том, до якого веде шлях, і решта шляху на ньому; 0 = файл у пам'яті */
static struct vmount *split(const char *p, const char **rest) {
    if (!starts(p, "/mnt/")) return 0;
    for (int i = 0; i < nmounts; i++) {
        uint32_t l = starts(p + 5, mounts[i].name);
        if (l && (!p[5 + l] || p[5 + l] == '/')) { *rest = p + 5 + l; return &mounts[i]; }
    }
    return 0;
}
static int is_mnt(const char *p) { return nmounts && ks_eq(p, "/mnt"); }      /* каталог із томами: його немає насправді */
static int walk_to(struct vol *v, const char *rest, struct vnode *n) {
    char *c = kmalloc(800); int r = 0;
    if (!c) return FS_ENOMEM;
    v->ops->root(v, n);
    while (*rest && !r) {
        uint32_t l = 0;
        while (*rest == '/') rest++;
        while (rest[l] && rest[l] != '/') l++;
        if (!l) break;
        if (l >= 800) { r = FS_ENOENT; break; }
        memcpy(c, rest, l); c[l] = 0; rest += l;
        struct vnode d = *n;
        r = d.type == FS_DIR ? v->ops->find(v, &d, c, n) : FS_ENOTDIR;
    }
    kfree(c);
    return r;
}
static int ram(const char *p) { return strlen(p) < FS_PATH_MAX ? fs_resolve(0, p) : FS_ENOENT; }

/* ================= запити ================= */
int vfs_stat(const char *p, struct vstat *s) {
    const char *rest; struct vnode n; struct vmount *m = split(p, &rest);
    memset(s, 0, sizeof *s);
    if (m) {
        lock(1);
        int r = walk_to(m->vol, rest, &n);
        lock(0);
        if (r) return r;
        s->size = n.size; s->mtime = n.mtime; s->type = n.type; s->ro = n.ro | (uint8_t)m->vol->ro; s->odd = n.odd;
        return 0;
    }
    if (is_mnt(p)) { s->type = FS_DIR; s->ro = 1; return 0; }
    int i = ram(p);
    if (i < 0) return i;
    const struct fs_node *f = fs_get(i);
    if (!f) return FS_ENOENT;
    s->size = f->size; s->type = f->type; s->ro = (uint8_t)fs_is_protected(i);
    return 0;
}
int vfs_ro(const char *p) { struct vstat s; return vfs_stat(p, &s) || s.ro; }
int vfs_space(const char *p, uint64_t *total, uint64_t *avail) {
    const char *rest; struct vmount *m = split(p, &rest);
    if (!m) return FS_EINVAL;
    lock(1);
    int r = m->vol->ops->space(m->vol, total, avail);
    lock(0);
    return r;
}

void vlist_free(struct vlist *l) { kfree(l->v); kfree(l->names); memset(l, 0, sizeof *l); }
static int push(struct vlist *l, const char *name, const struct vent *e) {      /* 0 = пам'ять скінчилась */
    uint32_t k = (uint32_t)strlen(name) + 1;
    if (l->n == l->cap) {
        uint32_t c = l->cap ? l->cap * 2 : 64;
        struct vent *v = kmalloc(c * (uint32_t)sizeof *v);
        if (!v) return 0;
        if (l->n) memcpy(v, l->v, l->n * sizeof *v);
        kfree(l->v); l->v = v; l->cap = c;
    }
    if (l->len + k > l->room) {
        uint32_t c = (l->room ? l->room * 2 : 2048) + k;
        char *s = kmalloc(c);
        if (!s) return 0;
        if (l->len) memcpy(s, l->names, l->len);
        kfree(l->names); l->names = s; l->room = c;
    }
    memcpy(l->names + l->len, name, k);
    l->v[l->n] = *e; l->v[l->n++].name = (const char *)(uintptr_t)l->len;      /* поки що зсув: names ще переїжджатиме */
    l->len += k;
    return 1;
}
struct gather { struct vlist *l; int full; };
static int gather_cb(void *u, const char *name, const struct vnode *n) {
    struct gather *g = u; struct vent e = { 0, n->size, n->mtime, n->type, n->ro, n->odd };
    if (!push(g->l, name, &e)) g->full = 1;
    return g->full;
}
static uint32_t next_char(const char **p) {
    uint8_t c = (uint8_t)*(*p)++; uint32_t v = c;
    if (c >= 0xC0) { v = c & (c >= 0xF0 ? 7u : c >= 0xE0 ? 15u : 31u); while (((uint8_t)**p & 0xC0) == 0x80) v = v << 6 | ((uint8_t)*(*p)++ & 63); }
    return v < 0x10000 ? u16_upper((uint16_t)v) : v;
}
static int before(const struct vent *a, const struct vent *b) {
    if (a->type != b->type) return a->type == FS_DIR;
    const char *x = a->name, *y = b->name;
    while (*x && *y) { uint32_t p = next_char(&x), q = next_char(&y); if (p != q) return p < q; }
    return !*x && *y;
}
static void sort(struct vlist *l) {                               /* злиття знизу вгору; без пам'яті - лишаємо як є */
    struct vent *t = kmalloc(l->n * (uint32_t)sizeof *t), *a = l->v, *b = t;
    if (!t) return;
    for (uint32_t w = 1; w < l->n; w *= 2) {
        for (uint32_t i = 0; i < l->n; i += 2 * w) {
            uint32_t p = i, pe = i + w < l->n ? i + w : l->n, q = pe, qe = i + 2 * w < l->n ? i + 2 * w : l->n;
            for (uint32_t k = i; k < qe; k++) b[k] = q < qe && (p >= pe || before(&a[q], &a[p])) ? a[q++] : a[p++];
        }
        struct vent *x = a; a = b; b = x;
    }
    if (a == t) memcpy(l->v, t, l->n * sizeof *t);
    kfree(t);
}
int vfs_list(const char *p, struct vlist *l) {
    const char *rest; struct vnode n; struct vmount *m = split(p, &rest); struct gather g = { l, 0 }; int r = 0;
    memset(l, 0, sizeof *l);
    if (m) {
        lock(1);
        r = walk_to(m->vol, rest, &n);
        if (!r) r = n.type != FS_DIR ? FS_ENOTDIR : m->vol->ops->list(m->vol, &n, gather_cb, &g);
        lock(0);
    } else {
        struct vent e = { 0, 0, 0, FS_DIR, 1, 0 };
        int d = ram(p), mnt = is_mnt(p);
        if (d < 0 && !mnt) return d;
        if (!mnt && fs_get(d)->type != FS_DIR) return FS_ENOTDIR;
        uint32_t f = irq_save();                                  /* дерево в пам'яті могла б змінити інша задача */
        for (int i = 1; d >= 0 && i < FS_MAX_NODES && !g.full; i++) {
            const struct fs_node *c = fs_get(i);
            if (!c || c->parent != d) continue;
            struct vent k = { 0, c->size, 0, c->type, (uint8_t)fs_is_protected(i), 0 };
            if (!push(l, c->name, &k)) g.full = 1;
        }
        irq_restore(f);
        if (mnt) for (int i = 0; i < nmounts && !g.full; i++) { e.ro = (uint8_t)mounts[i].vol->ro; if (!push(l, mounts[i].name, &e)) g.full = 1; }
        if (nmounts && !d && fs_resolve(0, "/mnt") < 0 && !push(l, "mnt", &e)) g.full = 1;
    }
    if (g.full) r = FS_ENOMEM;
    if (r) { vlist_free(l); return r; }
    for (uint32_t i = 0; i < l->n; i++) l->v[i].name = l->names + (uintptr_t)l->v[i].name;
    if (l->n > 1) sort(l);
    return 0;
}

int vfs_load(const char *p, uint8_t **data, uint32_t *len, uint32_t max) {
    const char *rest; struct vnode n; struct vmount *m = split(p, &rest); int r;
    *data = 0; *len = 0;
    if (is_mnt(p)) return FS_EISDIR;
    if (!m) {
        uint32_t f = irq_save();
        const struct fs_node *q = fs_get(r = ram(p));
        if (q && q->type != FS_FILE) r = FS_EISDIR;
        else if (q) {
            uint32_t k = q->size < max ? q->size : max;
            r = 0;
            if (!(*data = kmalloc(k + 1))) r = FS_ENOMEM; else { if (k) memcpy(*data, q->data, k); (*data)[k] = 0; *len = k; }
        }
        irq_restore(f);
        return r;
    }
    lock(1);
    if (!(r = walk_to(m->vol, rest, &n))) {
        uint32_t k = n.size < max ? (uint32_t)n.size : max;
        if (n.type != FS_FILE) r = FS_EISDIR;
        else if (n.odd) r = FS_ENOTSUP;
        else if (!(*data = kmalloc(k + 1))) r = FS_ENOMEM;
        else {
            r = k ? m->vol->ops->read(m->vol, &n, 0, *data, k) : 0;
            if (r >= 0 && (uint32_t)r != k) r = FS_ECORRUPT;
            if (r < 0) { kfree(*data); *data = 0; } else { (*data)[k] = 0; *len = k; r = 0; }
        }
    }
    lock(0);
    return r;
}

/* ================= зміни ================= */
static int writable(struct vmount *m) { return m->vol->ro || !m->vol->ops->create ? FS_EROFS : m->busy ? FS_EBUSY : 0; }
static int finish(struct vmount *m, int r) { int e = m->vol->ops->sync(m->vol); gen++; return r < 0 ? r : e < 0 ? e : r; }
/* Каталог шляху rest на томі; *name - останнє ім'я */
static int parent_of(struct vol *v, const char *rest, struct vnode *d, const char **name) {
    char *t = kmalloc(VPATH_MAX);
    if (!t) return FS_ENOMEM;
    *name = vfs_base(rest);
    uint32_t k = (uint32_t)(*name - rest);
    memcpy(t, rest, k); t[k] = 0;
    int r = !**name ? FS_EINVAL : walk_to(v, t, d);
    kfree(t);
    return r ? r : d->type == FS_DIR ? 0 : FS_ENOTDIR;
}
/* Відкрити файл для запису: створити або (не append) почати заново. *made: 1 - щойно створено */
static int open_out(struct vol *v, const char *rest, int append, struct vnode *n, int *made) {
    struct vnode d; const char *name;
    *made = 0;
    int r = parent_of(v, rest, &d, &name);
    if (r) return r;
    r = v->ops->find(v, &d, name, n);
    if (r == FS_ENOENT) { r = v->ops->create(v, &d, name, FS_FILE, n); *made = !r; return r; }
    if (r) return r;
    if (n->type != FS_FILE) return FS_EISDIR;
    if (n->ro) return FS_EROFS;
    return append ? 0 : v->ops->empty(v, n);
}
static int close_out(struct vol *v, struct vnode *n, int r, int made) {
    int e = v->ops->commit(v, n, r >= 0);
    if (r < 0 && made) v->ops->remove(v, n);                      /* недописаний новий файл не лишаємо */
    return r < 0 ? r : e;
}
int vfs_save(const char *p, const void *data, uint32_t len, int append) {
    const char *rest; struct vnode n; struct vmount *m = split(p, &rest); int made;
    if (is_mnt(p)) return FS_EISDIR;
    if (!m) return strlen(p) < FS_PATH_MAX ? fs_write_path(0, p, data, len, append) : FS_EINVAL;
    lock(1);
    int r = writable(m);
    if (!r) {
        r = open_out(m->vol, rest, append, &n, &made);
        if (!r) r = close_out(m->vol, &n, len ? m->vol->ops->write(m->vol, &n, data, len) : 0, made);
        r = finish(m, r);
    }
    lock(0);
    return r;
}
int vfs_create(const char *p, int type) {
    const char *rest, *name; struct vnode d; struct vmount *m = split(p, &rest);
    if (is_mnt(p)) return FS_EEXIST;
    if (!m) { int r = strlen(p) < FS_PATH_MAX ? fs_create(0, p, type) : FS_EINVAL; return r < 0 ? r : 0; }
    lock(1);
    int r = writable(m);
    if (!r) {
        r = parent_of(m->vol, rest, &d, &name);
        if (r == FS_EINVAL) r = FS_EEXIST;                        /* корінь тому */
        if (!r) r = m->vol->ops->create(m->vol, &d, name, type, 0);
        r = finish(m, r);
    }
    lock(0);
    return r;
}
static int rm_tree(struct vol *v, struct vnode *n, int recursive, int depth) {
    if (n->type == FS_DIR && recursive) {
        struct vlist l; struct gather g = { &l, 0 }; struct vnode c;
        if (depth > DEEP) return FS_EINVAL;
        memset(&l, 0, sizeof l);
        int r = v->ops->list(v, n, gather_cb, &g);
        if (g.full) r = FS_ENOMEM;
        for (uint32_t i = 0; i < l.n && !r; i++) if (!(r = v->ops->find(v, n, l.names + (uintptr_t)l.v[i].name, &c))) r = rm_tree(v, &c, 1, depth + 1);
        vlist_free(&l);
        if (r) return r;
    }
    return v->ops->remove(v, n);
}
int vfs_remove(const char *p, int recursive, const char *cwd) {
    const char *rest; struct vnode n; struct vmount *m = split(p, &rest);
    uint32_t l = cwd ? starts(cwd, p) : 0;
    if (l && (!cwd[l] || cwd[l] == '/' || l == 1)) return l == 1 ? FS_EINVAL : FS_EBUSY;
    if (is_mnt(p)) return FS_EROFS;
    if (!m) return strlen(p) >= FS_PATH_MAX ? FS_ENOENT : recursive ? fs_remove_tree(0, p, 0) : fs_remove(0, p, 0);
    lock(1);
    int r = writable(m);
    if (!r && !*vfs_base(rest)) r = FS_EINVAL;                    /* сам том */
    if (!r && !(r = walk_to(m->vol, rest, &n))) r = finish(m, rm_tree(m->vol, &n, recursive, 0));
    lock(0);
    return r;
}

/* ================= копіювання ================= */
struct job { int (*progress)(void *u, uint64_t done, uint64_t total); void *u; uint64_t done, total; uint8_t *buf; };
static int tell(struct job *k, uint32_t n) { k->done += n; return k->progress && k->progress(k->u, k->done, k->total > k->done ? k->total : k->done) ? FS_EINTR : 0; }

static int copy_file(struct job *k, const char *src, const char *dst) {      /* замок беремо на кожен шматок, щоб не зупиняти решту системи */
    const char *sr, *dr; struct vmount *s = split(src, &sr), *d = split(dst, &dr); struct vnode a, b; struct vstat st;
    int r = vfs_stat(src, &st), made = 0, e;
    if (r) return r;
    if (st.odd) return FS_ENOTSUP;
    if (!d) {                                                     /* у пам'ять */
        if (st.size > FS_MAX_FILE) return FS_ETOOBIG;
        uint8_t *q; uint32_t n;
        if ((r = vfs_load(src, &q, &n, FS_MAX_FILE))) return r;
        r = strlen(dst) < FS_PATH_MAX ? fs_write_path(0, dst, q, n, 0) : FS_EINVAL;
        kfree(q);
        return r ? r : tell(k, n);
    }
    if (st.size > 0xFFFFFFFFull) return FS_ETOOBIG;
    uint8_t *mem = 0; uint32_t mn = 0;
    if (!s && (r = vfs_load(src, &mem, &mn, FS_MAX_FILE))) return r;
    lock(1);
    r = s ? walk_to(s->vol, sr, &a) : 0;
    if (!r && s == d && !walk_to(d->vol, dr, &b) && b.type == FS_FILE && b.dir == a.dir && b.ent == a.ent) r = FS_EINVAL;      /* сам на себе */
    if (!r) r = open_out(d->vol, dr, 0, &b, &made);
    if (!r) {
        for (uint64_t off = 0; off < st.size && !r;) {
            uint32_t n = st.size - off < CHUNK ? (uint32_t)(st.size - off) : CHUNK;
            const uint8_t *q = k->buf;
            if (s) { e = s->vol->ops->read(s->vol, &a, off, k->buf, n); if (e < 0) r = e; else if ((uint32_t)e != n) r = FS_ECORRUPT; }
            else q = mem + off;
            if (!r) r = d->vol->ops->write(d->vol, &b, q, n);
            off += n;
            if (r) break;
            lock(0);
            r = tell(k, n);
            lock(1);
        }
        r = close_out(d->vol, &b, r, made);
    }
    lock(0);
    kfree(mem);
    return r;
}
static int measure(const char *path, uint64_t *sum, int depth) {      /* скільки байтів у дереві */
    struct vstat st; struct vlist l;
    int r = vfs_stat(path, &st);
    if (r) return r;
    if (st.type == FS_FILE) { *sum += st.size; return 0; }
    if (depth > DEEP) return FS_EINVAL;
    if (st.odd || (r = vfs_list(path, &l))) return r;
    char *c = kmalloc(VPATH_MAX);
    if (!c) r = FS_ENOMEM;
    for (uint32_t i = 0; i < l.n && !r; i++) {
        if (l.v[i].type == FS_FILE) *sum += l.v[i].size;
        else if (!(r = join(c, path, l.v[i].name))) r = measure(c, sum, depth + 1);
    }
    kfree(c); vlist_free(&l);
    return r;
}
static int copy_tree(struct job *k, const char *src, const char *dst, int depth) {
    struct vstat st; struct vlist l;
    int r = vfs_stat(src, &st);
    if (r) return r;
    if (st.type == FS_FILE) return copy_file(k, src, dst);
    if (depth > DEEP) return FS_EINVAL;
    if ((r = vfs_list(src, &l))) return r;                        /* список - до створення: ціль може лежати поруч */
    const char *rest; struct vmount *d = split(dst, &rest);
    if (d) d->busy = 0;                                           /* створюємо каталог самі, під власним замком */
    r = vfs_create(dst, FS_DIR);
    if (d) d->busy = 1;
    if (r == FS_EEXIST) r = 0;
    char *a = kmalloc(2 * VPATH_MAX), *b = a + VPATH_MAX;
    if (!a) r = FS_ENOMEM;
    for (uint32_t i = 0; i < l.n && !r; i++) if (!(r = join(a, src, l.v[i].name)) && !(r = join(b, dst, l.v[i].name))) r = copy_tree(k, a, b, depth + 1);
    kfree(a); vlist_free(&l);
    return r;
}
int vfs_copy(const char *src, const char *dst, int recursive, int (*progress)(void *u, uint64_t done, uint64_t total), void *u) {
    struct vstat s, d; struct job k = { progress, u, 0, 0, 0 }; const char *rest;
    int r = vfs_stat(src, &s);
    if (r) return r;
    if (s.type == FS_DIR && !recursive) return FS_EISDIR;
    char *to = kmalloc(VPATH_MAX);
    if (!to) return FS_ENOMEM;
    ks_cpy(to, dst, VPATH_MAX);
    if (!vfs_stat(dst, &d) && d.type == FS_DIR) r = *vfs_base(src) ? join(to, dst, vfs_base(src)) : FS_EINVAL;      /* копіювати всередину каталогу */
    uint32_t l = starts(to, src);
    if (!r && l && (!to[l] || (s.type == FS_DIR && (to[l] == '/' || l == 1)))) r = FS_EINVAL;      /* у себе самого */
    if (!r && s.type == FS_DIR && !vfs_stat(to, &d) && d.type != FS_DIR) r = FS_EEXIST;
    struct vmount *a = split(src, &rest), *b = split(to, &rest);
    if (!r && b) r = writable(b);
    if (!r && a && a->busy) r = FS_EBUSY;
    if (!r) r = measure(src, &k.total, 0);
    if (!r && !(k.buf = kmalloc(CHUNK))) r = FS_ENOMEM;
    if (!r) {
        if (a) a->busy = 1;
        if (b) b->busy = 1;
        r = copy_tree(&k, src, to, 0);
        if (b) { lock(1); r = finish(b, r); lock(0); b->busy = 0; }
        if (a) a->busy = 0;
        gen++;
    }
    kfree(k.buf); kfree(to);
    return r;
}
